//! Background Process Guard: the dry-run gate decision (was `Guard::dryRun` in
//! scripts/src/guardengine.cpp). Pure logic, no Windows calls and no strings.
//!
//! C++ still does the collection, the attribution and every piece of text: it reduces each
//! verdict to the facts below, and turns the blocker bits back into the same sentences as before.
//! Nothing here executes anything; `WouldStop` is a proposal only.

use std::slice;

/// `ProcInspect::Class` values, as C++ sends them.
const CLASS_CANDIDATE: u32 = 2;

/// `Action` values.
pub const ACTION_KEEP: u32 = 0;
pub const ACTION_OBSERVE: u32 = 1;
pub const ACTION_WOULD_STOP: u32 = 2;

/// Blocker bits. The C++ side maps each bit to its sentence; the order there is the order shown.
pub const BLOCK_MASTER_OFF: u32 = 1 << 0;
pub const BLOCK_NO_POLICY: u32 = 1 << 1;
pub const BLOCK_CARD_GUARD_OFF: u32 = 1 << 2;
pub const BLOCK_EXE_NOT_ALLOWED: u32 = 1 << 3;
pub const BLOCK_NO_IDENTITY: u32 = 1 << 4;
pub const BLOCK_NO_FACTS: u32 = 1 << 5;
pub const BLOCK_QUERY_DENIED: u32 = 1 << 6;
pub const BLOCK_SESSION_UNKNOWN: u32 = 1 << 7;
pub const BLOCK_SESSION_ZERO: u32 = 1 << 8;
pub const BLOCK_OTHER_SESSION: u32 = 1 << 9;
pub const BLOCK_TERMINATE_DENIED: u32 = 1 << 10;
pub const BLOCK_TERMINATE_UNVERIFIED: u32 = 1 << 11;
pub const BLOCK_TOO_YOUNG: u32 = 1 << 12;

/// `Guard::Tri` values for `terminate_access`.
pub const TRI_UNKNOWN: u32 = 0;
// part of the contract; only the tests name it
#[cfg_attr(not(test), allow(dead_code))]
pub const TRI_YES: u32 = 1;
pub const TRI_NO: u32 = 2;

/// Mirrors `dn_guard_policy` in the header.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct GuardPolicy {
    /// Current time in FILETIME ticks (age gate).
    pub now_filetime: u64,
    /// Nonzero when the master switch is on.
    pub master_on: u32,
    /// The user's session; negative when unknown (then no other-session gate).
    pub current_session_id: i32,
}

/// Mirrors `dn_guard_proc` in the header: one attributed process and its facts.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct GuardProc {
    pub pid: u32,
    /// `ProcInspect::Class`: 2 is Candidate-background; anything else is kept.
    pub class: u32,
    /// Creation time in FILETIME ticks; 0 when unreadable.
    pub created: u64,
    /// Nonzero when the card has an explicit policy.
    pub has_card: u32,
    pub card_guard_on: u32,
    /// Nonzero when the normalised exe path is on the card's allow-list (false when empty).
    pub exe_allowed: u32,
    pub min_age_seconds: i32,
    /// Nonzero when access facts were collected for this pid.
    pub has_facts: u32,
    /// -1 when unreadable.
    pub session_id: i32,
    pub query_denied: u32,
    /// `TRI_*`.
    pub terminate_access: u32,
}

/// Mirrors `dn_guard_decision` in the header.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct GuardDecision {
    pub action: u32,
    /// Failed gates, as `BLOCK_*` bits. Zero unless the action is `ACTION_WOULD_STOP`
    /// or the process is a Candidate that is only observed.
    pub blockers: u32,
}

/// Every gate, in the order the C++ code checked them. Pure: a process is `WouldStop` only when
/// no gate fails, and a Candidate that fails any gate is `Observe`, never silently skipped.
pub fn decide(policy: &GuardPolicy, p: &GuardProc) -> GuardDecision {
    if p.class != CLASS_CANDIDATE {
        return GuardDecision { action: ACTION_KEEP, blockers: 0 };
    }
    let mut blockers = 0;
    if policy.master_on == 0 {
        blockers |= BLOCK_MASTER_OFF;
    }
    if p.has_card == 0 {
        blockers |= BLOCK_NO_POLICY;
    } else {
        if p.card_guard_on == 0 {
            blockers |= BLOCK_CARD_GUARD_OFF;
        }
        if p.exe_allowed == 0 {
            blockers |= BLOCK_EXE_NOT_ALLOWED;
        }
    }
    if p.created == 0 {
        blockers |= BLOCK_NO_IDENTITY;
    }
    if p.has_facts == 0 {
        blockers |= BLOCK_NO_FACTS;
    } else {
        if p.query_denied != 0 {
            blockers |= BLOCK_QUERY_DENIED;
        }
        if p.session_id < 0 {
            blockers |= BLOCK_SESSION_UNKNOWN;
        } else if p.session_id == 0 {
            blockers |= BLOCK_SESSION_ZERO;
        } else if policy.current_session_id >= 0 && p.session_id != policy.current_session_id {
            blockers |= BLOCK_OTHER_SESSION;
        }
        match p.terminate_access {
            TRI_NO => blockers |= BLOCK_TERMINATE_DENIED,
            TRI_UNKNOWN => blockers |= BLOCK_TERMINATE_UNVERIFIED,
            _ => {}
        }
    }
    if p.has_card != 0 && p.created != 0 && policy.now_filetime >= p.created {
        // ticks are 100 ns: 10^7 per second
        let age_seconds = (policy.now_filetime - p.created) / 10_000_000;
        if age_seconds < p.min_age_seconds.max(0) as u64 {
            blockers |= BLOCK_TOO_YOUNG;
        }
    }
    let action = if blockers == 0 { ACTION_WOULD_STOP } else { ACTION_OBSERVE };
    GuardDecision { action, blockers }
}

#[cfg(test)]
mod tests {
    use super::*;

    const TICKS_PER_SECOND: u64 = 10_000_000;
    const NOW: u64 = 1_000_000_000_000_000; // arbitrary FILETIME-like value
    const OLD: u64 = NOW - 600 * TICKS_PER_SECOND; // ten minutes old

    fn policy() -> GuardPolicy {
        GuardPolicy { now_filetime: NOW, master_on: 1, current_session_id: 1 }
    }

    fn candidate() -> GuardProc {
        GuardProc {
            pid: 20,
            class: CLASS_CANDIDATE,
            created: OLD,
            has_card: 1,
            card_guard_on: 1,
            exe_allowed: 1,
            min_age_seconds: 60,
            has_facts: 1,
            session_id: 1,
            query_denied: 0,
            terminate_access: TRI_YES,
        }
    }

    #[test]
    fn everything_passing_is_a_proposal_only() {
        assert_eq!(decide(&policy(), &candidate()), GuardDecision { action: ACTION_WOULD_STOP, blockers: 0 });
    }

    #[test]
    fn non_candidates_are_kept_without_gates() {
        for class in [0, 1, 3] {
            let p = GuardProc { class, exe_allowed: 0, has_card: 0, ..candidate() };
            assert_eq!(decide(&policy(), &p), GuardDecision { action: ACTION_KEEP, blockers: 0 });
        }
    }

    #[test]
    fn each_gate_blocks_on_its_own() {
        let cases: Vec<(GuardPolicy, GuardProc, u32)> = vec![
            (GuardPolicy { master_on: 0, ..policy() }, candidate(), BLOCK_MASTER_OFF),
            (policy(), GuardProc { has_card: 0, exe_allowed: 0, ..candidate() }, BLOCK_NO_POLICY),
            (policy(), GuardProc { card_guard_on: 0, ..candidate() }, BLOCK_CARD_GUARD_OFF),
            (policy(), GuardProc { exe_allowed: 0, ..candidate() }, BLOCK_EXE_NOT_ALLOWED),
            (policy(), GuardProc { created: 0, ..candidate() }, BLOCK_NO_IDENTITY),
            (policy(), GuardProc { has_facts: 0, ..candidate() }, BLOCK_NO_FACTS),
            (policy(), GuardProc { query_denied: 1, ..candidate() }, BLOCK_QUERY_DENIED),
            (policy(), GuardProc { session_id: -1, ..candidate() }, BLOCK_SESSION_UNKNOWN),
            (policy(), GuardProc { session_id: 0, ..candidate() }, BLOCK_SESSION_ZERO),
            (policy(), GuardProc { session_id: 2, ..candidate() }, BLOCK_OTHER_SESSION),
            (policy(), GuardProc { terminate_access: TRI_NO, ..candidate() }, BLOCK_TERMINATE_DENIED),
            (policy(), GuardProc { terminate_access: TRI_UNKNOWN, ..candidate() }, BLOCK_TERMINATE_UNVERIFIED),
            (policy(), GuardProc { created: NOW - 10 * TICKS_PER_SECOND, ..candidate() }, BLOCK_TOO_YOUNG),
        ];
        for (pol, proc_, expected) in cases {
            let d = decide(&pol, &proc_);
            assert_eq!(d.action, ACTION_OBSERVE, "{expected:#x}");
            assert_eq!(d.blockers, expected, "{expected:#x}");
        }
    }

    #[test]
    fn unknown_session_switch_disables_other_session_gate() {
        let pol = GuardPolicy { current_session_id: -1, ..policy() };
        assert_eq!(decide(&pol, &GuardProc { session_id: 2, ..candidate() }).action, ACTION_WOULD_STOP);
    }

    #[test]
    fn age_gate_needs_a_card_and_a_known_time() {
        // no card: only the policy gate applies, not the age gate
        let p = GuardProc { has_card: 0, created: NOW - 1, ..candidate() };
        assert_eq!(decide(&policy(), &p).blockers, BLOCK_NO_POLICY);
        // clock behind the creation time: the age gate is skipped, as before
        let p = GuardProc { created: NOW + 1, ..candidate() };
        assert_eq!(decide(&policy(), &p).blockers, 0);
        // exactly at the grace period passes
        let p = GuardProc { created: NOW - 60 * 10_000_000, ..candidate() };
        assert_eq!(decide(&policy(), &p).action, ACTION_WOULD_STOP);
    }

    #[test]
    fn several_failures_are_all_recorded() {
        let p = GuardProc { exe_allowed: 0, terminate_access: TRI_UNKNOWN, ..candidate() };
        assert_eq!(decide(&policy(), &p).blockers, BLOCK_EXE_NOT_ALLOWED | BLOCK_TERMINATE_UNVERIFIED);
    }
}

/// Mirrors `dn_poll_record`: a process identity (pid + creation time).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct PollRecord {
    pub pid: u32,
    pub reserved: u32,
    /// FILETIME ticks; 0 when unreadable.
    pub created: u64,
}

/// Flags written per record by `diff_polls`.
pub const POLL_NONE: u8 = 0;
/// After-poll only: a new process.
pub const POLL_STARTED: u8 = 1;
/// After-poll only: creation time unreadable, so it cannot be called new.
pub const POLL_UNCERTAIN: u8 = 2;
/// Before-poll only: gone in the later poll (PID reuse appears as exit plus start).
pub const POLL_EXITED: u8 = 3;

/// Compares two polls by identity (pid + creation time). Records with an unreadable creation time
/// are never started or exited; the after-poll ones are counted as uncertain.
pub fn diff_polls(before: &[PollRecord], after: &[PollRecord], before_flags: &mut [u8], after_flags: &mut [u8]) -> u32 {
    use std::collections::HashSet;
    let before_keys: HashSet<(u32, u64)> = before.iter().map(|r| (r.pid, r.created)).collect();
    let after_keys: HashSet<(u32, u64)> = after.iter().map(|r| (r.pid, r.created)).collect();
    let mut uncertain = 0;
    for (r, flag) in after.iter().zip(after_flags.iter_mut()) {
        *flag = if r.created == 0 {
            uncertain += 1;
            POLL_UNCERTAIN
        } else if !before_keys.contains(&(r.pid, r.created)) {
            POLL_STARTED
        } else {
            POLL_NONE
        };
    }
    for (r, flag) in before.iter().zip(before_flags.iter_mut()) {
        *flag = if r.created != 0 && !after_keys.contains(&(r.pid, r.created)) { POLL_EXITED } else { POLL_NONE };
    }
    uncertain
}

#[cfg(test)]
mod poll_tests {
    use super::*;

    fn rec(pid: u32, created: u64) -> PollRecord {
        PollRecord { pid, reserved: 0, created }
    }

    #[test]
    fn starts_exits_and_pid_reuse() {
        let before = [rec(1, 10), rec(2, 20), rec(3, 0)];
        let after = [rec(2, 20), rec(3, 0), rec(4, 40), rec(1, 99), rec(5, 0)];
        let mut bf = [9u8; 3];
        let mut af = [9u8; 5];
        let uncertain = diff_polls(&before, &after, &mut bf, &mut af);
        assert_eq!(bf, [POLL_EXITED, POLL_NONE, POLL_NONE]); // pid 1 reused with another creation time
        assert_eq!(af, [POLL_NONE, POLL_UNCERTAIN, POLL_STARTED, POLL_STARTED, POLL_UNCERTAIN]);
        assert_eq!(uncertain, 2);
    }

    #[test]
    fn empty_polls() {
        assert_eq!(diff_polls(&[], &[], &mut [], &mut []), 0);
    }
}

/// Compares two process polls. Flags are written per record: `after_flags` (POLL_*) for `after`,
/// `before_flags` for `before`; `uncertain` receives the count of unreadable after-records.
///
/// # Safety
/// Each record pointer is null only when its count is 0; otherwise it points to that many readable
/// records. Each flag pointer is null only when its count is 0; otherwise it points to that many
/// writable bytes. `uncertain` is non-null and aligned.
pub unsafe fn diff_all(
    before: *const PollRecord,
    before_count: u32,
    after: *const PollRecord,
    after_count: u32,
    before_flags: *mut u8,
    after_flags: *mut u8,
    uncertain: *mut u32,
) -> i32 {
    if uncertain.is_null() || !uncertain.is_aligned() {
        return crate::ffi::ERR_ARG;
    }
    let slice_of = |p: *const PollRecord, n: u32| -> Result<&[PollRecord], i32> {
        if n == 0 {
            return Ok(&[]);
        }
        if p.is_null() || !p.is_aligned() {
            return Err(crate::ffi::ERR_ARG);
        }
        // SAFETY: non-null and aligned (checked); `n` readable records by the caller's promise.
        Ok(unsafe { slice::from_raw_parts(p, n as usize) })
    };
    let flags_of = |p: *mut u8, n: u32| -> Result<&mut [u8], i32> {
        if n == 0 {
            return Ok(&mut []);
        }
        if p.is_null() {
            return Err(crate::ffi::ERR_ARG);
        }
        // SAFETY: non-null (checked); `n` writable bytes by the caller's promise.
        Ok(unsafe { slice::from_raw_parts_mut(p, n as usize) })
    };
    let (before, after) = match (slice_of(before, before_count), slice_of(after, after_count)) {
        (Ok(b), Ok(a)) => (b, a),
        (Err(status), _) | (_, Err(status)) => return status,
    };
    let (bf, af) = match (flags_of(before_flags, before_count), flags_of(after_flags, after_count)) {
        (Ok(b), Ok(a)) => (b, a),
        (Err(status), _) | (_, Err(status)) => return status,
    };
    // SAFETY: non-null and aligned (checked).
    unsafe { uncertain.write(diff_polls(before, after, bf, af)) };
    crate::ffi::OK
}

/// Decides every process in `procs` into `out`. Both arrays hold `count` elements.
///
/// # Safety
/// `policy` is non-null and aligned. `procs` and `out` are null only when `count` is 0; otherwise
/// they point to `count` readable `GuardProc` and writable `GuardDecision` values.
pub unsafe fn decide_all(policy: *const GuardPolicy, procs: *const GuardProc, count: u32, out: *mut GuardDecision) -> i32 {
    if policy.is_null() || !policy.is_aligned() {
        return crate::ffi::ERR_ARG;
    }
    if count == 0 {
        return crate::ffi::OK;
    }
    if procs.is_null() || out.is_null() || !procs.is_aligned() || !out.is_aligned() {
        return crate::ffi::ERR_ARG;
    }
    // SAFETY: non-null and aligned (checked); the caller promises the policy is readable.
    let policy = unsafe { policy.read() };
    // SAFETY: non-null and aligned; `count` elements by the caller's promise.
    let procs = unsafe { slice::from_raw_parts(procs, count as usize) };
    // SAFETY: non-null and aligned; `count` writable elements by the caller's promise.
    let out = unsafe { slice::from_raw_parts_mut(out, count as usize) };
    for (proc_, slot) in procs.iter().zip(out.iter_mut()) {
        *slot = decide(&policy, proc_);
    }
    crate::ffi::OK
}
