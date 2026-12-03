//! Exports only. The contract is `include/dockly_native.h`.
#![deny(unsafe_op_in_unsafe_fn)]

mod attribute;
mod devices;
mod ffi;
mod guard;
mod guard_exec;
mod item;
mod memory;
mod sysinfo;
mod watch;

pub use devices::Device;
pub use memory::MemoryInfo;
pub use sysinfo::SystemInfo;
pub use watch::WatchCounts;

/// Must equal `DN_ABI_VERSION` in the header.
const ABI_VERSION: u32 = 7;

#[no_mangle]
pub extern "C" fn dn_abi_version() -> u32 {
    ABI_VERSION
}

/// # Safety
/// `out` is null, or points to a writable object of at least `out->struct_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn dn_system_info_read(out: *mut SystemInfo) -> i32 {
    // SAFETY: the caller's promise above is exactly what `write_out` requires.
    ffi::guard(|| unsafe { ffi::write_out(out, sysinfo::read) })
}

/// # Safety
/// `out` is null, or points to a writable object of at least `out->struct_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn dn_memory_info_read(out: *mut MemoryInfo) -> i32 {
    // SAFETY: as above.
    ffi::guard(|| unsafe { ffi::write_out(out, memory::read) })
}

/// # Safety
/// `items` is null with `capacity` 0, or points to `capacity` writable elements of `item_size`
/// bytes. `count` is null or points to a writable u32.
#[no_mangle]
pub unsafe extern "C" fn dn_device_list(
    kind: u32,
    items: *mut Device,
    capacity: u32,
    item_size: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above is exactly what `write_list` requires.
    ffi::guard(|| unsafe { ffi::write_list(items, capacity, item_size, count, || devices::list(kind)) })
}

/// # Safety
/// `handle` is null or points to a writable u64.
#[no_mangle]
pub unsafe extern "C" fn dn_watch_open(handle: *mut u64) -> i32 {
    ffi::guard(|| {
        if handle.is_null() || !handle.is_aligned() {
            return ffi::ERR_ARG;
        }
        match watch::open() {
            Ok(opened) => {
                // SAFETY: non-null and aligned (checked), writable by the caller's promise.
                unsafe { handle.write(opened) };
                ffi::OK
            }
            Err(status) => status,
        }
    })
}

/// # Safety
/// `out` is null, or points to a writable object of at least `out->struct_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn dn_watch_read(handle: u64, out: *mut WatchCounts) -> i32 {
    // SAFETY: as for `write_out`.
    ffi::guard(|| unsafe { ffi::write_out(out, || watch::counts(handle)) })
}

#[no_mangle]
pub extern "C" fn dn_watch_close(handle: u64) -> i32 {
    ffi::guard(|| watch::close(handle).map_or_else(|status| status, |()| ffi::OK))
}

/// # Safety
/// `data` is null with `len` 0, or points to `len` readable u16.
unsafe fn text<'a>(data: *const u16, len: u32) -> Result<&'a [u16], i32> {
    if len == 0 {
        return Ok(&[]);
    }
    if data.is_null() || !data.is_aligned() {
        return Err(ffi::ERR_ARG);
    }
    // SAFETY: non-null and aligned (checked), `len` elements by the caller's promise.
    Ok(unsafe { std::slice::from_raw_parts(data, len as usize) })
}

// The text exports share one contract: UTF-16 in with a length and no NUL; the result is written
// to `out` like a list of u16 (see `dn_device_list`).

/// # Safety
/// `target` as for `text`; `out`, `capacity` and `count` as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_item_normalized_target(
    target: *const u16,
    target_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || Ok(item::normalized_target(text(target, target_len)?)))
    })
}

/// # Safety
/// `target` and `args` as for `text`; the rest as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_item_normalized_launch(
    target: *const u16,
    target_len: u32,
    args: *const u16,
    args_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || {
            Ok(item::normalized_launch(text(target, target_len)?, text(args, args_len)?))
        })
    })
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

/// Tags come back joined with commas.
///
/// # Safety
/// As for `dn_item_normalized_target`.
#[no_mangle]
pub unsafe extern "C" fn dn_item_parse_tags(
    input: *const u16,
    input_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || Ok(item::parse_tags(text(input, input_len)?)))
    })
}
