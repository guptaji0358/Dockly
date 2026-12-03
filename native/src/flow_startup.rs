//! Startup management order and decisions (was scripts/src/guardstartup.cpp and `planStartup`):
//! disable, restore, crash recovery, what a source allows and which card an entry belongs to.
//! C++ owns the registry, the ledger database, path matching and every sentence. Startup values
//! never cross the boundary.

use std::slice;

use crate::ffi;
use crate::flow::{finish, run, State, Step};
use crate::guard_exec::{
    VERDICT_ALREADY, VERDICT_MISSING, VERDICT_NOT_APPLIED, VERDICT_RECREATED, VERDICT_SAFE,
};

/// `Guard::StartupSource` values.
const SOURCE_RUN_HKCU: u32 = 0;
const SOURCE_RUN_HKLM: u32 = 1;
const SOURCE_FOLDER: u32 = 2;
const SOURCE_PACKAGED: u32 = 3;
const SOURCE_TASK: u32 = 4;

pub const PLAN_MANAGED_BY_WINDOWS: u32 = 1;
pub const PLAN_NEEDS_ELEVATION: u32 = 2;
pub const PLAN_NOT_SUPPORTED: u32 = 3;
pub const PLAN_RESTORABLE: u32 = 4;
pub const PLAN_NOT_PRESENT: u32 = 5;

/// What may be done with an entry of this source. 0 for an unknown source.
pub fn plan(source: u32, present: bool) -> u32 {
    match source {
        SOURCE_PACKAGED => PLAN_MANAGED_BY_WINDOWS,
        SOURCE_RUN_HKLM => PLAN_NEEDS_ELEVATION,
        SOURCE_TASK => PLAN_NOT_SUPPORTED,
        SOURCE_RUN_HKCU | SOURCE_FOLDER if present => PLAN_RESTORABLE,
        SOURCE_RUN_HKCU | SOURCE_FOLDER => PLAN_NOT_PRESENT,
        _ => 0,
    }
}

fn manageable(source: u32) -> bool {
    source == SOURCE_RUN_HKCU || source == SOURCE_FOLDER
}

pub const ATTR_UNSUPPORTED_SOURCE: u32 = 1;
pub const ATTR_NO_PROGRAM: u32 = 2;
pub const ATTR_NO_CARD: u32 = 3;
pub const ATTR_SEVERAL_CARDS: u32 = 4;
pub const ATTR_ONE_CARD: u32 = 5;

/// A card matches when its own executable (bit 0) or its install folder (bit 1) does.
/// Returns the answer and the first matching card.
pub fn attribute(source: u32, has_program: bool, cards: &[u8]) -> (u32, u32) {
    if !manageable(source) {
        return (ATTR_UNSUPPORTED_SOURCE, 0);
    }
    if !has_program {
        return (ATTR_NO_PROGRAM, 0);
    }
    let mut hits = cards.iter().enumerate().filter(|(_, &signals)| signals != 0);
    match (hits.next(), hits.next()) {
        (None, _) => (ATTR_NO_CARD, 0),
        (Some((first, _)), None) => (ATTR_ONE_CARD, first as u32),
        (Some((first, _)), Some(_)) => (ATTR_SEVERAL_CARDS, first as u32),
    }
}

/// Disable flow flag; `State::flags` also holds the source in its upper byte.
pub const CONSENT: u32 = 1 << 0;
pub const SOURCE_SHIFT: u32 = 8;

/// Commands, numbered after the executor's. The comment gives the expected reply.
pub const CMD_READ: u32 = 20; // 0 unreadable, 1 absent, 2 present
pub const CMD_ATTRIBUTE: u32 = 21; // an ATTR_* answer
pub const CMD_RECORD: u32 = 22; // 1 the protected original is stored as planned
pub const CMD_REMOVE: u32 = 23; // 1 removed
pub const CMD_READ_AFTER: u32 = 24; // 1 still present (or unreadable)
pub const CMD_FIND: u32 = 25; // 1 the recovery entry exists
pub const CMD_VERDICT: u32 = 26; // `Guard::RestoreVerdict`
pub const CMD_LOAD: u32 = 27; // 1 the protected original was read
pub const CMD_WRITE: u32 = 28; // 1 written
pub const CMD_VERIFY: u32 = 29; // 1 the original is back
/// Ledger writes; replies are ignored.
pub const CMD_MARK_REMOVE_FAILED: u32 = 30;
pub const CMD_MARK_VERIFY_FAILED: u32 = 31;
pub const CMD_MARK_APPLIED: u32 = 32;
pub const CMD_MARK_ALREADY_RESTORED: u32 = 33;
pub const CMD_MARK_RESTORED: u32 = 34;
pub const CMD_EVENT_RESTORE_UNVERIFIED: u32 = 35;
pub const CMD_EVENT_CONFLICT: u32 = 36;
pub const CMD_MARK_RECOVERED_APPLIED: u32 = 37;
pub const CMD_MARK_RECOVERED_ABANDONED: u32 = 38;

pub const READ_FAILED: i32 = 0;
pub const READ_ABSENT: i32 = 1;
pub const READ_PRESENT: i32 = 2;

/// `Step::outcome` of a startup flow.
pub const NOT_DONE: u32 = 0;
pub const DONE_OK: u32 = 1;
pub const CONFLICT: u32 = 2;

/// `Step::reason`.
pub const WHY_NO_CONSENT: u32 = 40;
pub const WHY_SOURCE: u32 = 41;
pub const WHY_ABSENT: u32 = 42;
pub const WHY_NOT_ATTRIBUTED: u32 = 43;
pub const WHY_NOT_RECORDED: u32 = 44;
pub const WHY_REMOVE_FAILED: u32 = 45;
pub const WHY_STILL_PRESENT: u32 = 46;
pub const WHY_DISABLED: u32 = 47;
pub const WHY_NO_ENTRY: u32 = 48;
pub const WHY_UNREADABLE: u32 = 49;
pub const WHY_ALREADY_RESTORED: u32 = 50;
pub const WHY_ORIGINAL_UNREADABLE: u32 = 51;
pub const WHY_WRITE_FAILED: u32 = 52;
pub const WHY_UNVERIFIED: u32 = 53;
pub const WHY_RESTORED: u32 = 54;
pub const WHY_KEPT_NEWER: u32 = 55;
pub const WHY_LEFT_PLANNED: u32 = 56;
pub const WHY_RECOVERED_APPLIED: u32 = 57;
pub const WHY_RECOVERED_ABANDONED: u32 = 58;
/// The caller answered something the flow cannot continue from.
pub const WHY_LOST_TRACK: u32 = 59;

const START: u32 = 0;
const DONE: u32 = u32::MAX;
// every other stage is the command whose reply is awaited
/// The ledger write is on its way; `State::asked` holds the ending that follows it.
const AFTER_MARK: u32 = 1;

fn ask(state: &mut State, command: u32) -> Step {
    state.stage = command;
    run(command)
}

fn end(state: &mut State, outcome: u32, reason: u32) -> Step {
    state.stage = DONE;
    finish(outcome, reason)
}

/// One ledger write, then the end.
fn mark(state: &mut State, command: u32, outcome: u32, reason: u32) -> Step {
    state.stage = AFTER_MARK;
    state.asked = (outcome << 16 | reason) as i32;
    run(command)
}

fn after_mark(state: &mut State) -> Step {
    let packed = state.asked as u32;
    end(state, packed >> 16, packed & 0xFFFF)
}

/// The record is written before the change, and success is claimed only after reading back.
pub fn disable(state: &mut State, reply: i32) -> Step {
    let yes = reply == 1;
    match state.stage {
        START if state.flags & CONSENT == 0 => end(state, NOT_DONE, WHY_NO_CONSENT),
        START if !manageable(state.flags >> SOURCE_SHIFT) => end(state, NOT_DONE, WHY_SOURCE),
        START => ask(state, CMD_READ),
        CMD_READ if reply != READ_PRESENT => end(state, NOT_DONE, WHY_ABSENT),
        CMD_READ => ask(state, CMD_ATTRIBUTE),
        CMD_ATTRIBUTE if reply != ATTR_ONE_CARD as i32 => end(state, NOT_DONE, WHY_NOT_ATTRIBUTED),
        CMD_ATTRIBUTE => ask(state, CMD_RECORD),
        CMD_RECORD if !yes => end(state, NOT_DONE, WHY_NOT_RECORDED),
        CMD_RECORD => ask(state, CMD_REMOVE),
        CMD_REMOVE if !yes => mark(state, CMD_MARK_REMOVE_FAILED, NOT_DONE, WHY_REMOVE_FAILED),
        CMD_REMOVE => ask(state, CMD_READ_AFTER),
        CMD_READ_AFTER if reply != 0 => mark(state, CMD_MARK_VERIFY_FAILED, NOT_DONE, WHY_STILL_PRESENT),
        CMD_READ_AFTER => mark(state, CMD_MARK_APPLIED, DONE_OK, WHY_DISABLED),
        AFTER_MARK => after_mark(state),
        _ => end(state, NOT_DONE, WHY_LOST_TRACK),
    }
}

/// Writes only when the verdict says so: the user's later change always wins.
pub fn restore(state: &mut State, reply: i32) -> Step {
    let yes = reply == 1;
    match state.stage {
        START => ask(state, CMD_FIND),
        CMD_FIND if !yes => end(state, NOT_DONE, WHY_NO_ENTRY),
        CMD_FIND => ask(state, CMD_READ),
        CMD_READ if reply == READ_FAILED => end(state, NOT_DONE, WHY_UNREADABLE),
        CMD_READ => ask(state, CMD_VERDICT),
        CMD_VERDICT if reply == VERDICT_ALREADY => {
            mark(state, CMD_MARK_ALREADY_RESTORED, DONE_OK, WHY_ALREADY_RESTORED)
        }
        CMD_VERDICT if reply == VERDICT_SAFE => ask(state, CMD_LOAD),
        CMD_VERDICT if (VERDICT_RECREATED..=VERDICT_MISSING).contains(&reply) => {
            mark(state, CMD_EVENT_CONFLICT, CONFLICT, WHY_KEPT_NEWER)
        }
        CMD_VERDICT if reply > VERDICT_MISSING && reply <= VERDICT_NOT_APPLIED => {
            end(state, NOT_DONE, WHY_KEPT_NEWER)
        }
        CMD_LOAD if !yes => end(state, NOT_DONE, WHY_ORIGINAL_UNREADABLE),
        CMD_LOAD => ask(state, CMD_WRITE),
        CMD_WRITE if !yes => end(state, NOT_DONE, WHY_WRITE_FAILED),
        CMD_WRITE => ask(state, CMD_VERIFY),
        CMD_VERIFY if !yes => mark(state, CMD_EVENT_RESTORE_UNVERIFIED, NOT_DONE, WHY_UNVERIFIED),
        CMD_VERIFY => mark(state, CMD_MARK_RESTORED, DONE_OK, WHY_RESTORED),
        AFTER_MARK => after_mark(state),
        _ => end(state, NOT_DONE, WHY_LOST_TRACK),
    }
}

/// One row left "planned" by an interrupted disable.
pub fn recover(state: &mut State, reply: i32) -> Step {
    match state.stage {
        START => ask(state, CMD_READ),
        // we (probably) removed it before the interruption; the protected original is safe
        CMD_READ if reply == READ_ABSENT => {
            mark(state, CMD_MARK_RECOVERED_APPLIED, DONE_OK, WHY_RECOVERED_APPLIED)
        }
        CMD_READ if reply == READ_PRESENT => {
            mark(state, CMD_MARK_RECOVERED_ABANDONED, DONE_OK, WHY_RECOVERED_ABANDONED)
        }
        CMD_READ => end(state, NOT_DONE, WHY_LEFT_PLANNED),
        AFTER_MARK => after_mark(state),
        _ => end(state, NOT_DONE, WHY_LOST_TRACK),
    }
}

#[no_mangle]
pub extern "C" fn dn_startup_plan(source: u32, present: u32) -> i32 {
    ffi::guard(|| match plan(source, present != 0) {
        0 => ffi::ERR_ARG,
        answer => answer as i32,
    })
}

/// Returns an `ATTR_*` answer, or a negative status.
///
/// # Safety
/// `cards` is null only when `count` is 0, otherwise it holds `count` bytes. `first` is null or
/// points to a writable u32.
#[no_mangle]
pub unsafe extern "C" fn dn_startup_attribute(
    source: u32,
    has_program: u32,
    cards: *const u8,
    count: u32,
    first: *mut u32,
) -> i32 {
    ffi::guard(|| {
        if (cards.is_null() && count != 0) || first.is_null() || !first.is_aligned() {
            return ffi::ERR_ARG;
        }
        // SAFETY: non-null when `count` is non-zero, `count` bytes by the caller's promise.
        let cards: &[u8] = if count == 0 { &[] } else { unsafe { slice::from_raw_parts(cards, count as usize) } };
        let (answer, at) = attribute(source, has_program != 0, cards);
        // SAFETY: non-null and aligned (checked).
        unsafe { first.write(at) };
        answer as i32
    })
}
