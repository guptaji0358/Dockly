//! Exports of the site rules: host normalising, matching, grouping and labels. Same contract as the rest of `lib.rs`.

use crate::ffi::{self, text};
use crate::sites;

/// # Safety
/// `input` as for `text`; the rest as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_site_normalize_host(
    input: *const u16,
    input_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || Ok(sites::normalize_host(text(input, input_len)?)))
    })
}

/// Returns 1 when the rule covers the host, 0 when not.
///
/// # Safety
/// `host` and `rule` as for `text`.
#[no_mangle]
pub unsafe extern "C" fn dn_site_host_matches(
    host: *const u16,
    host_len: u32,
    rule: *const u16,
    rule_len: u32,
) -> i32 {
    ffi::guard(|| {
        // SAFETY: the caller's promise above.
        match unsafe { (text(host, host_len), text(rule, rule_len)) } {
            (Ok(host), Ok(rule)) => i32::from(sites::host_matches(host, rule)),
            _ => ffi::ERR_ARG,
        }
    })
}

/// # Safety
/// The four strings as for `text`; the rest as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_site_group_name(
    group_by: u32,
    site: *const u16,
    site_len: u32,
    host: *const u16,
    host_len: u32,
    matched: *const u16,
    matched_len: u32,
    path: *const u16,
    path_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || {
            Ok(sites::group_name(
                group_by,
                text(site, site_len)?,
                text(host, host_len)?,
                text(matched, matched_len)?,
                text(path, path_len)?,
            ))
        })
    })
}

/// # Safety
/// As for `dn_site_normalize_host`.
#[no_mangle]
pub unsafe extern "C" fn dn_site_label(
    host: *const u16,
    host_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || Ok(sites::label(text(host, host_len)?)))
    })
}
