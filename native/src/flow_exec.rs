//! The order of the guard executor for one process (was `enforceClosed` and `applyOpen` in
//! scripts/src/guardexec.cpp). Only `CMD_REQUEST_CLOSE`, `CMD_SET_LOWER`, `CMD_RESTORE_IDLE` and
//! `CMD_FORCE` change anything, and each comes only after its checks have passed.

use crate::flow::{finish, run, State, Step};
use crate::guard_exec::{ID_DENIED, ID_EXITED, ID_FIELDS_UNREADABLE, ID_NOT_QUERYABLE, ID_SAME};

/// Closed flow: `State::flags`.
pub const IN_CLOSED_CARD: u32 = 1 << 0;
pub const ALLOW_FORCE: u32 = 1 << 1;
/// Open flow: `State::flags`.
pub const CONTROL_LOWER: u32 = 1 << 0;
pub const CONTROL_FORCE: u32 = 1 << 1;
pub const FORCE_ACK: u32 = 1 << 2;
pub const HAS_STORE: u32 = 1 << 3;

/// Commands. The comment gives the expected reply.
pub const CMD_CANCELLED: u32 = 1; // 1 yes
pub const CMD_REOPENED: u32 = 2; // 1 yes
pub const CMD_IDENTITY: u32 = 3; // an ID_* answer
pub const CMD_REQUEST_CLOSE: u32 = 4; // windows asked
pub const CMD_SLEEP: u32 = 5; // sleep `value` ms; reply ignored
pub const CMD_PEEK: u32 = 6; // PEEK_*
pub const CMD_FORCE: u32 = 7; // 1 terminated
pub const CMD_PRIORITY: u32 = 8; // current class, 0 unreadable
pub const CMD_STORE: u32 = 9; // save class `value`; 1 saved
pub const CMD_SET_LOWER: u32 = 10; // previous class, -1 failed
pub const CMD_RESTORE_IDLE: u32 = 11; // reply ignored

pub const PEEK_THERE: i32 = 0;
pub const PEEK_GONE: i32 = 1;
pub const PEEK_LOST: i32 = 2;

/// `Guard::Outcome` values.
pub const SKIPPED: u32 = 0;
pub const IDENTITY_CHANGED: u32 = 1;
pub const ALREADY_GONE: u32 = 2;
pub const ACCESS_DENIED: u32 = 3;
pub const IDENTITY_UNAVAILABLE: u32 = 4;
pub const CLOSED_GRACEFULLY: u32 = 5;
pub const NO_GRACEFUL_PATH: u32 = 6;
pub const STILL_RUNNING: u32 = 7;
pub const FORCE_TERMINATED: u32 = 8;
pub const FAILED: u32 = 9;
pub const SOFT_APPLIED: u32 = 10;

/// Why a flow ended; C++ writes the sentence.
pub const WHY_CARD_OPEN: u32 = 1;
pub const WHY_QUITTING: u32 = 2;
pub const WHY_REOPENED: u32 = 3;
pub const WHY_NOT_ACTED: u32 = 4;
pub const WHY_LOST: u32 = 5;
pub const WHY_EXITED_AFTER_ASK: u32 = 6;
pub const WHY_STILL_RUNNING: u32 = 7;
pub const WHY_NO_WINDOW: u32 = 8;
pub const WHY_NOT_FORCED_REOPENED: u32 = 9;
pub const WHY_NOT_FORCED_IDENTITY: u32 = 10;
pub const WHY_FORCED_CLOSED: u32 = 11;
pub const WHY_FORCE_FAILED: u32 = 12;
pub const WHY_NOT_ACKNOWLEDGED: u32 = 13;
pub const WHY_NOT_SAVED: u32 = 14;
pub const WHY_ALREADY_LOW: u32 = 15;
pub const WHY_LOWERED: u32 = 16;
pub const WHY_LOWER_FAILED: u32 = 17;
pub const WHY_FORCED_OPEN: u32 = 18;
/// The caller answered something the flow cannot continue from.
pub const WHY_LOST_TRACK: u32 = 19;

const IDLE_CLASS: i32 = 0x40;
const BELOW_NORMAL_CLASS: i32 = 0x4000;
const POLL_MS: i32 = 100;

// stages: the name says which reply is awaited
const START: u32 = 0;
const C_CANCELLED: u32 = 1;
const C_REOPENED: u32 = 2;
const C_IDENTITY: u32 = 3;
const C_ASKED: u32 = 4;
const C_WAIT_CANCELLED: u32 = 5;
const C_SLEPT: u32 = 6;
const C_PEEKED: u32 = 7;
const C_FORCE_CANCELLED: u32 = 8;
const C_FORCE_REOPENED: u32 = 9;
const C_FORCE_IDENTITY: u32 = 10;
const C_FORCED: u32 = 11;
const O_IDENTITY: u32 = 1;
const O_PRIORITY: u32 = 2;
const O_STORED: u32 = 3;
const O_LOWERED: u32 = 4;
const O_RESTORED: u32 = 5;
const O_FORCED: u32 = 6;
const DONE: u32 = u32::MAX;

fn ask(state: &mut State, stage: u32, command: u32) -> Step {
    state.stage = stage;
    run(command)
}

fn end(state: &mut State, outcome: u32, reason: u32) -> Step {
    state.stage = DONE;
    finish(outcome, reason)
}

/// The outcome for an identity answer other than "same". Anything unknown means nothing was done.
fn outcome_for(identity: i32) -> u32 {
    match identity {
        ID_EXITED => ALREADY_GONE,
        ID_DENIED => ACCESS_DENIED,
        ID_NOT_QUERYABLE | ID_FIELDS_UNREADABLE => IDENTITY_UNAVAILABLE,
        i if i < 0 => IDENTITY_UNAVAILABLE,
        _ => IDENTITY_CHANGED,
    }
}

/// The grace period is over, or there was no window to ask.
fn after_grace(state: &mut State) -> Step {
    if state.flags & ALLOW_FORCE != 0 {
        return ask(state, C_FORCE_CANCELLED, CMD_CANCELLED);
    }
    if state.asked > 0 {
        end(state, STILL_RUNNING, WHY_STILL_RUNNING)
    } else {
        end(state, NO_GRACEFUL_PATH, WHY_NO_WINDOW)
    }
}

fn not_forced(state: &mut State) -> Step {
    let outcome = if state.asked > 0 { STILL_RUNNING } else { SKIPPED };
    end(state, outcome, WHY_NOT_FORCED_REOPENED)
}

/// One more 100 ms wait while the grace period lasts.
fn wait_more(state: &mut State) -> Step {
    if state.waited_ms < state.grace_ms {
        ask(state, C_WAIT_CANCELLED, CMD_CANCELLED)
    } else {
        after_grace(state)
    }
}

pub fn closed(state: &mut State, reply: i32) -> Step {
    let yes = reply == 1;
    match state.stage {
        START if state.flags & IN_CLOSED_CARD == 0 => end(state, SKIPPED, WHY_CARD_OPEN),
        START => ask(state, C_CANCELLED, CMD_CANCELLED),
        C_CANCELLED if yes => end(state, SKIPPED, WHY_QUITTING),
        C_CANCELLED => ask(state, C_REOPENED, CMD_REOPENED),
        C_REOPENED if yes => end(state, SKIPPED, WHY_REOPENED),
        C_REOPENED => ask(state, C_IDENTITY, CMD_IDENTITY),
        C_IDENTITY if reply != ID_SAME => end(state, outcome_for(reply), WHY_NOT_ACTED),
        C_IDENTITY => ask(state, C_ASKED, CMD_REQUEST_CLOSE),
        C_ASKED => {
            state.asked = reply.max(0);
            if state.asked > 0 { wait_more(state) } else { after_grace(state) }
        }
        // quitting ends the wait early
        C_WAIT_CANCELLED if yes => after_grace(state),
        C_WAIT_CANCELLED => {
            state.stage = C_SLEPT;
            Step { value: POLL_MS, ..run(CMD_SLEEP) }
        }
        C_SLEPT => {
            state.waited_ms = state.waited_ms.saturating_add(POLL_MS);
            ask(state, C_PEEKED, CMD_PEEK)
        }
        // state unknown: never call it exited
        C_PEEKED if reply == PEEK_LOST => end(state, IDENTITY_UNAVAILABLE, WHY_LOST),
        C_PEEKED if reply == PEEK_GONE => end(state, CLOSED_GRACEFULLY, WHY_EXITED_AFTER_ASK),
        C_PEEKED if reply == PEEK_THERE => wait_more(state),
        C_FORCE_CANCELLED if yes => not_forced(state),
        C_FORCE_CANCELLED => ask(state, C_FORCE_REOPENED, CMD_REOPENED),
        C_FORCE_REOPENED if yes => not_forced(state),
        // re-verify before the forced step
        C_FORCE_REOPENED => ask(state, C_FORCE_IDENTITY, CMD_IDENTITY),
        C_FORCE_IDENTITY if reply == ID_EXITED => end(state, CLOSED_GRACEFULLY, WHY_NOT_FORCED_IDENTITY),
        C_FORCE_IDENTITY if reply != ID_SAME => end(state, outcome_for(reply), WHY_NOT_FORCED_IDENTITY),
        C_FORCE_IDENTITY => ask(state, C_FORCED, CMD_FORCE),
        C_FORCED if yes => end(state, FORCE_TERMINATED, WHY_FORCED_CLOSED),
        C_FORCED => end(state, FAILED, WHY_FORCE_FAILED),
        _ => end(state, SKIPPED, WHY_LOST_TRACK),
    }
}

fn already_low(class: i32) -> bool {
    class == IDLE_CLASS || class == BELOW_NORMAL_CLASS
}

fn lower(state: &mut State) -> Step {
    ask(state, O_LOWERED, CMD_SET_LOWER)
}

/// A process with neither control gets no record: `FINISH` with reason 0.
pub fn open(state: &mut State, reply: i32) -> Step {
    let has = |bit: u32| state.flags & bit != 0;
    let (is_lower, is_force, ack, store) = (has(CONTROL_LOWER), has(CONTROL_FORCE), has(FORCE_ACK), has(HAS_STORE));
    match state.stage {
        // checked here too: a hand-built or stale plan cannot skip the acknowledgement
        START if is_force && !ack => end(state, SKIPPED, WHY_NOT_ACKNOWLEDGED),
        START => ask(state, O_IDENTITY, CMD_IDENTITY),
        O_IDENTITY if reply != ID_SAME => end(state, outcome_for(reply), WHY_NOT_ACTED),
        O_IDENTITY if is_lower && store => ask(state, O_PRIORITY, CMD_PRIORITY),
        O_IDENTITY if is_lower => lower(state),
        O_IDENTITY if is_force => ask(state, O_FORCED, CMD_FORCE),
        O_IDENTITY => end(state, SKIPPED, 0),
        O_PRIORITY if already_low(reply) => end(state, SKIPPED, WHY_ALREADY_LOW),
        // the class to put back is saved before anything changes
        O_PRIORITY if reply == 0 => end(state, SKIPPED, WHY_NOT_SAVED),
        O_PRIORITY => {
            state.stage = O_STORED;
            Step { value: reply, ..run(CMD_STORE) }
        }
        O_STORED if reply != 1 => end(state, SKIPPED, WHY_NOT_SAVED),
        O_STORED => lower(state),
        O_LOWERED if reply < 0 => end(state, FAILED, WHY_LOWER_FAILED),
        // "lowering" an Idle process raised it: put it back
        O_LOWERED if reply == IDLE_CLASS => {
            state.stage = O_RESTORED;
            Step { value: reply, ..run(CMD_RESTORE_IDLE) }
        }
        O_LOWERED if already_low(reply) => end(state, SKIPPED, WHY_ALREADY_LOW),
        O_LOWERED => {
            let mut done = end(state, SOFT_APPLIED, WHY_LOWERED);
            done.value = reply;
            done
        }
        O_RESTORED => end(state, SKIPPED, WHY_ALREADY_LOW),
        O_FORCED if reply == 1 => end(state, FORCE_TERMINATED, WHY_FORCED_OPEN),
        O_FORCED => end(state, FAILED, WHY_FORCE_FAILED),
        _ => end(state, SKIPPED, WHY_LOST_TRACK),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::flow::{FINISH, FLOW_CLOSED, FLOW_OPEN};

    /// Runs a flow on arbitrary replies and returns each command with the reply it got.
    fn drive(flow: u32, flags: u32, seed: &mut u64) -> (Vec<(u32, i32)>, Step) {
        let mut state = State { flow, flags, grace_ms: 300, ..State::default() };
        let (mut seen, mut reply) = (Vec::new(), 0);
        for _ in 0..200 {
            let step = if flow == FLOW_CLOSED { closed(&mut state, reply) } else { open(&mut state, reply) };
            if step.command == FINISH {
                return (seen, step);
            }
            *seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1);
            // mostly "same process" and "no", so the later steps are reached
            reply = [0, 0, 0, 1, 1, 2, -1, 64, 32][(*seed >> 40) as usize % 9];
            seen.push((step.command, reply));
        }
        panic!("the flow did not end");
    }

    #[test]
    fn nothing_changes_before_the_identity_check() {
        let mut seed = 7;
        for round in 0..40_000u32 {
            let flow = if round % 2 == 0 { FLOW_CLOSED } else { FLOW_OPEN };
            let flags = (round / 2) % 16;
            let (seen, _) = drive(flow, flags, &mut seed);
            let mut same = false;
            for &(command, reply) in &seen {
                match command {
                    CMD_IDENTITY => same = reply == ID_SAME,
                    CMD_REQUEST_CLOSE | CMD_SET_LOWER | CMD_FORCE => assert!(same, "{seen:?}"),
                    _ => {}
                }
                if command == CMD_FORCE {
                    let allowed = if flow == FLOW_CLOSED {
                        flags & ALLOW_FORCE != 0 && flags & IN_CLOSED_CARD != 0
                    } else {
                        flags & CONTROL_FORCE != 0 && flags & FORCE_ACK != 0
                    };
                    assert!(allowed, "{flags} {seen:?}");
                }
            }
        }
    }
}
