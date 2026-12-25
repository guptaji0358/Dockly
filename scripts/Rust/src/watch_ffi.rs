//! Exports of the device-change watcher. Same contract as the rest of `lib.rs`.

use crate::{ffi, watch, WatchCounts};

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
