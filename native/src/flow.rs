//! Step machines for ordered, safety-critical work. C++ performs one command, passes the answer
//! back and gets the next one, so Rust never calls into C++. This file holds the shared types.

use crate::ffi;

/// `State::flow`.
pub const FLOW_CLOSED: u32 = 1;
pub const FLOW_OPEN: u32 = 2;
pub const FLOW_DISABLE: u32 = 3;
pub const FLOW_RESTORE: u32 = 4;
pub const FLOW_RECOVER: u32 = 5;

/// `Step::command`. `FINISH` ends the flow and carries `outcome` and `reason`.
pub const FINISH: u32 = 0;

/// Mirrors `dn_flow` in the header. C++ sets `struct_size`, `flow` and the inputs and zeroes the rest.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct State {
    pub struct_size: u32,
    pub flow: u32,
    pub flags: u32,
    pub grace_ms: i32,
    /// 0 before the first call.
    pub stage: u32,
    pub waited_ms: i32,
    /// Closed flow: windows asked to close.
    pub asked: i32,
}

/// Mirrors `dn_flow_step`.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq, Eq)]
pub struct Step {
    pub command: u32,
    pub outcome: u32,
    pub reason: u32,
    pub value: i32,
}

pub fn run(command: u32) -> Step {
    Step { command, ..Step::default() }
}

pub fn finish(outcome: u32, reason: u32) -> Step {
    Step { command: FINISH, outcome, reason, value: 0 }
}

fn advance(state: &mut State, reply: i32) -> Option<Step> {
    match state.flow {
        FLOW_CLOSED => Some(crate::flow_exec::closed(state, reply)),
        FLOW_OPEN => Some(crate::flow_exec::open(state, reply)),
        FLOW_DISABLE => Some(crate::flow_startup::disable(state, reply)),
        FLOW_RESTORE => Some(crate::flow_startup::restore(state, reply)),
        FLOW_RECOVER => Some(crate::flow_startup::recover(state, reply)),
        _ => None,
    }
}

/// `reply` answers the previous command and is ignored on the first call.
///
/// # Safety
/// `state` is null or points to a writable object of at least `state->struct_size` bytes. `step`
/// is null or points to a writable `Step`.
#[no_mangle]
pub unsafe extern "C" fn dn_flow_next(state: *mut State, reply: i32, step: *mut Step) -> i32 {
    ffi::guard(|| {
        if state.is_null() || step.is_null() || !state.is_aligned() || !step.is_aligned() {
            return ffi::ERR_ARG;
        }
        // SAFETY: non-null and aligned; `State` starts with a u32 the caller has initialised.
        if (unsafe { state.cast::<u32>().read() } as usize) < size_of::<State>() {
            return ffi::ERR_SIZE;
        }
        // SAFETY: at least `size_of::<State>()` bytes (checked above).
        let mut copy = unsafe { state.read() };
        let Some(next) = advance(&mut copy, reply) else {
            return ffi::ERR_ARG;
        };
        // SAFETY: both writable by the caller's promise.
        unsafe {
            state.write(copy);
            step.write(next);
        }
        ffi::OK
    })
}
