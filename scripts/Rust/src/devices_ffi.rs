//! Export of the device lists. Same contract as the rest of `lib.rs`.

use crate::{devices, ffi, Device};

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
