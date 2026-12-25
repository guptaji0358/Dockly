//! Exports of the add-item helpers: URL completion, web names and drop categories. Same contract as the rest of `lib.rs`.

use crate::add_item;
use crate::ffi::{self, text};

/// # Safety
/// As for `dn_site_normalize_host`.
#[no_mangle]
pub unsafe extern "C" fn dn_url_complete(
    input: *const u16,
    input_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || Ok(add_item::complete_url(text(input, input_len)?)))
    })
}

/// # Safety
/// `host` and `target` as for `text`; the rest as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_web_name(
    host: *const u16,
    host_len: u32,
    target: *const u16,
    target_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || {
            Ok(add_item::web_name(text(host, host_len)?, text(target, target_len)?))
        })
    })
}

/// Returns an `LH::Category`, or a negative status.
///
/// # Safety
/// `extension` as for `text`.
#[no_mangle]
pub unsafe extern "C" fn dn_drop_category(extension: *const u16, extension_len: u32, hint: i32) -> i32 {
    ffi::guard(|| {
        // SAFETY: the caller's promise above.
        match unsafe { text(extension, extension_len) } {
            Ok(extension) => add_item::drop_category(extension, hint),
            Err(status) => status,
        }
    })
}
