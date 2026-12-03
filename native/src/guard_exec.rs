//! Guard decisions around execution and recovery (were in scripts/src/guardexec.cpp and
//! guardledger.cpp): the open-app plan, the identity check before acting and the restore verdict.
//! Pure logic. C++ still talks to Windows, drives the executor and writes every sentence.

use std::slice;

use crate::ffi;

/// `OpenProc::flags`.
pub const OPEN_AMBIGUOUS: u32 = 1 << 0;
pub const OPEN_HAS_WINDOW: u32 = 1 << 1;
pub const OPEN_HAS_FACTS: u32 = 1 << 2;
pub const OPEN_QUERY_DENIED: u32 = 1 << 3;
pub const OPEN_HAS_CREATED: u32 = 1 << 4;
pub const OPEN_MASTER_ON: u32 = 1 << 5;
pub const OPEN_CARD_GUARD_ON: u32 = 1 << 6;
pub const OPEN_ENABLED: u32 = 1 << 7;
pub const OPEN_SELECTED: u32 = 1 << 8;
pub const OPEN_FORCE_ACK: u32 = 1 << 9;
pub const OPEN_CAN_TERMINATE: u32 = 1 << 10;

const CLASS_MAIN: u32 = 0;
const CLASS_ESSENTIAL: u32 = 1;
const CLASS_CANDIDATE: u32 = 2;

const CONTROL_LOWER: u32 = 1;
const CONTROL_FORCE: u32 = 2;

/// Open-app answers. 1..=6 protected, 7..=12 observed, 13..=14 eligible.
pub const OPEN_PROTECT_MAIN: u32 = 1;
pub const OPEN_PROTECT_ESSENTIAL: u32 = 2;
pub const OPEN_PROTECT_SHARED: u32 = 3;
pub const OPEN_PROTECT_UNKNOWN: u32 = 4;
pub const OPEN_PROTECT_WINDOW: u32 = 5;
pub const OPEN_PROTECT_UNINSPECTABLE: u32 = 6;
pub const OPEN_OBSERVE_GUARD_OFF: u32 = 7;
pub const OPEN_OBSERVE_DISABLED: u32 = 8;
pub const OPEN_OBSERVE_NOT_SELECTED: u32 = 9;
pub const OPEN_OBSERVE_NOT_ACKNOWLEDGED: u32 = 10;
pub const OPEN_OBSERVE_NO_TERMINATE: u32 = 11;
pub const OPEN_OBSERVE_NO_CONTROL: u32 = 12;
pub const OPEN_ELIGIBLE_LOWER: u32 = 13;
pub const OPEN_ELIGIBLE_FORCE: u32 = 14;

/// Mirrors `dn_open_proc` in the header.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct OpenProc {
    /// `ProcInspect::Class`.
    pub class: u32,
    /// `OPEN_*` flags.
    pub flags: u32,
    /// -1 when unreadable.
    pub session_id: i32,
    /// Negative when unknown.
    pub current_session_id: i32,
    /// The control the user picked: 0 none, 1 lower priority, 2 force stop.
    pub control: u32,
}

/// One process of a card: protected, observed or eligible, and why. The first failing rule wins.
pub fn open_answer(p: &OpenProc) -> u32 {
    let has = |bit: u32| p.flags & bit != 0;
    if p.class == CLASS_MAIN {
        return OPEN_PROTECT_MAIN;
    }
    if p.class == CLASS_ESSENTIAL {
        return OPEN_PROTECT_ESSENTIAL;
    }
    if has(OPEN_AMBIGUOUS) {
        return OPEN_PROTECT_SHARED;
    }
    if p.class != CLASS_CANDIDATE {
        return OPEN_PROTECT_UNKNOWN;
    }
    if has(OPEN_HAS_WINDOW) {
        return OPEN_PROTECT_WINDOW;
    }
    let other_session = p.current_session_id >= 0 && p.session_id != p.current_session_id;
    if !has(OPEN_HAS_FACTS) || has(OPEN_QUERY_DENIED) || p.session_id <= 0 || other_session || !has(OPEN_HAS_CREATED) {
        return OPEN_PROTECT_UNINSPECTABLE;
    }
    if !has(OPEN_MASTER_ON) || !has(OPEN_CARD_GUARD_ON) {
        OPEN_OBSERVE_GUARD_OFF
    } else if !has(OPEN_ENABLED) {
        OPEN_OBSERVE_DISABLED
    } else if !has(OPEN_SELECTED) {
        OPEN_OBSERVE_NOT_SELECTED
    } else if p.control == CONTROL_FORCE && !has(OPEN_FORCE_ACK) {
        OPEN_OBSERVE_NOT_ACKNOWLEDGED
    } else if p.control == CONTROL_FORCE && !has(OPEN_CAN_TERMINATE) {
        OPEN_OBSERVE_NO_TERMINATE
    } else if p.control == CONTROL_LOWER {
        OPEN_ELIGIBLE_LOWER
    } else if p.control == CONTROL_FORCE {
        OPEN_ELIGIBLE_FORCE
    } else {
        OPEN_OBSERVE_NO_CONTROL
    }
}

/// Identity check facts.
pub const ID_ACCESS_DENIED: u32 = 1 << 0;
pub const ID_UNREADABLE: u32 = 1 << 1;
pub const ID_ALIVE: u32 = 1 << 2;
pub const ID_BOTH_PATHS: u32 = 1 << 3;
pub const ID_SAME_PATH: u32 = 1 << 4;

/// Identity check answers.
pub const ID_SAME: i32 = 0;
pub const ID_EXITED: i32 = 1;
pub const ID_DENIED: i32 = 2;
pub const ID_NOT_QUERYABLE: i32 = 3;
pub const ID_FIELDS_UNREADABLE: i32 = 4;
pub const ID_PID_REUSED: i32 = 5;
pub const ID_OTHER_EXE: i32 = 6;

/// Is the live process still the inspected one? Only `ID_SAME` permits acting on it.
pub fn identity(facts: u32, inspected_created: u64, live_created: u64) -> i32 {
    let has = |bit: u32| facts & bit != 0;
    if has(ID_ACCESS_DENIED) {
        ID_DENIED
    } else if has(ID_UNREADABLE) {
        ID_NOT_QUERYABLE
    } else if !has(ID_ALIVE) {
        ID_EXITED
    } else if inspected_created == 0 || live_created == 0 || !has(ID_BOTH_PATHS) {
        ID_FIELDS_UNREADABLE
    } else if live_created != inspected_created {
        ID_PID_REUSED
    } else if !has(ID_SAME_PATH) {
        ID_OTHER_EXE
    } else {
        ID_SAME
    }
}

/// `Guard::StartupSource` values.
const SOURCE_RUN_HKCU: u32 = 0;
const SOURCE_FOLDER: u32 = 2;
const SOURCE_PACKAGED: u32 = 3;

/// Restore facts.
pub const RESTORE_STATE_APPLIED: u32 = 1 << 0;
pub const RESTORE_PRESENT: u32 = 1 << 1;
pub const RESTORE_IS_ORIGINAL: u32 = 1 << 2;
pub const RESTORE_WAS_REMOVED: u32 = 1 << 3;
pub const RESTORE_IS_APPLIED: u32 = 1 << 4;

/// `Guard::RestoreVerdict` values.
pub const VERDICT_SAFE: i32 = 0;
pub const VERDICT_ALREADY: i32 = 1;
pub const VERDICT_RECREATED: i32 = 2;
pub const VERDICT_MODIFIED: i32 = 3;
pub const VERDICT_MISSING: i32 = 4;
pub const VERDICT_MANAGED: i32 = 5;
pub const VERDICT_UNSUPPORTED: i32 = 6;
pub const VERDICT_NOT_APPLIED: i32 = 7;

/// The user's later change always wins: any difference from what the ledger expects is a conflict.
pub fn restore_verdict(source: u32, facts: u32) -> i32 {
    let has = |bit: u32| facts & bit != 0;
    if source == SOURCE_PACKAGED {
        VERDICT_MANAGED
    } else if source != SOURCE_RUN_HKCU && source != SOURCE_FOLDER {
        VERDICT_UNSUPPORTED
    } else if !has(RESTORE_STATE_APPLIED) {
        VERDICT_NOT_APPLIED
    } else if has(RESTORE_PRESENT) && has(RESTORE_IS_ORIGINAL) {
        VERDICT_ALREADY
    } else if has(RESTORE_WAS_REMOVED) {
        if has(RESTORE_PRESENT) { VERDICT_RECREATED } else { VERDICT_SAFE }
    } else if !has(RESTORE_PRESENT) {
        VERDICT_MISSING
    } else if has(RESTORE_IS_APPLIED) {
        VERDICT_SAFE
    } else {
        VERDICT_MODIFIED
    }
}

/// # Safety
/// `procs` and `out` are null only when `count` is 0; otherwise they hold `count` elements.
pub unsafe fn open_all(procs: *const OpenProc, count: u32, out: *mut u32) -> i32 {
    if count == 0 {
        return ffi::OK;
    }
    if procs.is_null() || out.is_null() || !procs.is_aligned() || !out.is_aligned() {
        return ffi::ERR_ARG;
    }
    // SAFETY: non-null and aligned (checked); `count` readable elements by the caller's promise.
    let procs = unsafe { slice::from_raw_parts(procs, count as usize) };
    // SAFETY: non-null and aligned; `count` writable elements by the caller's promise.
    let out = unsafe { slice::from_raw_parts_mut(out, count as usize) };
    for (p, slot) in procs.iter().zip(out.iter_mut()) {
        *slot = open_answer(p);
    }
    ffi::OK
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_a_fully_matching_process_is_the_same_one() {
        let all = ID_ALIVE | ID_BOTH_PATHS | ID_SAME_PATH;
        assert_eq!(identity(all, 5, 5), ID_SAME);
        assert_eq!(identity(all, 5, 6), ID_PID_REUSED);
        assert_eq!(identity(all, 0, 0), ID_FIELDS_UNREADABLE);
        assert_eq!(identity(all | ID_ACCESS_DENIED, 5, 5), ID_DENIED);
        assert_eq!(identity(ID_BOTH_PATHS, 5, 5), ID_EXITED);
    }

    #[test]
    fn force_stop_needs_selection_acknowledgement_and_access() {
        let base = OpenProc { class: CLASS_CANDIDATE, flags: 0, session_id: 1, current_session_id: 1, control: CONTROL_FORCE };
        let ready = OPEN_HAS_FACTS | OPEN_HAS_CREATED | OPEN_MASTER_ON | OPEN_CARD_GUARD_ON | OPEN_ENABLED | OPEN_SELECTED;
        let answer = |flags| open_answer(&OpenProc { flags, ..base });
        assert_eq!(answer(ready), OPEN_OBSERVE_NOT_ACKNOWLEDGED);
        assert_eq!(answer(ready | OPEN_FORCE_ACK), OPEN_OBSERVE_NO_TERMINATE);
        assert_eq!(answer(ready | OPEN_FORCE_ACK | OPEN_CAN_TERMINATE), OPEN_ELIGIBLE_FORCE);
    }

    #[test]
    fn a_users_later_change_is_never_overwritten() {
        let applied = RESTORE_STATE_APPLIED | RESTORE_PRESENT;
        assert_eq!(restore_verdict(0, applied | RESTORE_WAS_REMOVED), VERDICT_RECREATED);
        assert_eq!(restore_verdict(0, applied), VERDICT_MODIFIED);
        assert_eq!(restore_verdict(1, applied), VERDICT_UNSUPPORTED);
    }
}
