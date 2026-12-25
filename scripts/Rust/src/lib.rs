//! Exports only. The contract is `include/dockly_native.h`.
#![deny(unsafe_op_in_unsafe_fn)]

mod add_item;
mod add_item_ffi;
mod attribute;
mod bridge;
mod devices;
mod devices_ffi;
mod dock;
mod dock_ffi;
mod ffi;
mod filter;
mod filter_ffi;
mod flow;
mod flow_exec;
mod flow_startup;
mod guard;
mod guard_exec;
mod item;
mod item_ffi;
mod memory;
mod memory_ffi;
mod naming;
mod naming_ffi;
mod scan;
mod scan_ffi;
mod scan_text;
mod search;
mod search_ffi;
mod sites;
mod sites_ffi;
mod sysinfo;
mod sysinfo_ffi;
mod watch;
mod watch_ffi;

pub use devices::Device;
pub use memory::MemoryInfo;
pub use sysinfo::SystemInfo;
pub use watch::WatchCounts;

/// Must equal `DN_ABI_VERSION` in the header.
const ABI_VERSION: u32 = 11;

#[no_mangle]
pub extern "C" fn dn_abi_version() -> u32 {
    ABI_VERSION
}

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

/// Which card owns each process, and its role. See `dn_attribute` in the header.
///
/// # Safety
/// As `attribute::attribute_all`.
#[no_mangle]
pub unsafe extern "C" fn dn_attribute(
    procs: *const attribute::AttrProc,
    proc_count: u32,
    cards: *const u8,
    card_count: u32,
    signals: *const u8,
    tied: *mut u8,
    out: *mut attribute::AttrVerdict,
) -> i32 {
    // SAFETY: the caller's promise above is exactly what `attribute_all` requires.
    ffi::guard(|| unsafe { attribute::attribute_all(procs, proc_count, cards, card_count, signals, tied, out) })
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
