//! Exports of the Background Process Guard: dry run, diff, open-app answers, identity and restore. Same contract as the rest of `lib.rs`.

use crate::{ffi, guard, guard_exec};

/// Gate decisions for the Background Process Guard dry run. One `dn_guard_decision` per process,
/// in the same order.
///
/// # Safety
/// `policy` points to a readable `dn_guard_policy`. `procs` and `out` are null only when `count`
/// is 0; otherwise they point to `count` readable `dn_guard_proc` and writable `dn_guard_decision`.
#[no_mangle]
pub unsafe extern "C" fn dn_guard_decide(
    policy: *const guard::GuardPolicy,
    procs: *const guard::GuardProc,
    count: u32,
    out: *mut guard::GuardDecision,
) -> i32 {
    // SAFETY: the caller's promise above is exactly what `decide_all` requires.
    ffi::guard(|| unsafe { guard::decide_all(policy, procs, count, out) })
}

/// Compares two process polls by identity. See `dn_guard_diff` in the header.
///
/// # Safety
/// As `guard::diff_all`.
#[no_mangle]
pub unsafe extern "C" fn dn_guard_diff(
    before: *const guard::PollRecord,
    before_count: u32,
    after: *const guard::PollRecord,
    after_count: u32,
    before_flags: *mut u8,
    after_flags: *mut u8,
    uncertain: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above is exactly what `diff_all` requires.
    ffi::guard(|| unsafe {
        guard::diff_all(before, before_count, after, after_count, before_flags, after_flags, uncertain)
    })
}

/// The open-app answer for each process. See `dn_guard_open` in the header.
///
/// # Safety
/// As `guard_exec::open_all`.
#[no_mangle]
pub unsafe extern "C" fn dn_guard_open(procs: *const guard_exec::OpenProc, count: u32, out: *mut u32) -> i32 {
    // SAFETY: the caller's promise above is exactly what `open_all` requires.
    ffi::guard(|| unsafe { guard_exec::open_all(procs, count, out) })
}

/// Returns a `DN_ID_*` answer, or a negative status.
#[no_mangle]
pub extern "C" fn dn_guard_identity(facts: u32, inspected_created: u64, live_created: u64) -> i32 {
    ffi::guard(|| guard_exec::identity(facts, inspected_created, live_created))
}

/// Returns a `DN_VERDICT_*` answer, or a negative status.
#[no_mangle]
pub extern "C" fn dn_guard_restore(source: u32, facts: u32) -> i32 {
    ffi::guard(|| guard_exec::restore_verdict(source, facts))
}
