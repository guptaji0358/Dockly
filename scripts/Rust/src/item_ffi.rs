//! Exports of the item card keys and tags. Same contract as the rest of `lib.rs`.

use crate::ffi::{self, text};
use crate::item;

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
