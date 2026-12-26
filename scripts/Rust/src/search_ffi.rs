//! Export of the launcher search ranking. Same contract as the rest of `lib.rs`.

use crate::ffi::{self, text};
use crate::search;

/// # Safety
/// `name` and `needle` as for `text`.
#[no_mangle]
pub unsafe extern "C" fn dn_search_rank(
    name: *const u16,
    name_len: u32,
    needle: *const u16,
    needle_len: u32,
    favorite: u32,
) -> i32 {
    ffi::guard(|| {
        // SAFETY: the caller's promise above.
        match unsafe { (text(name, name_len), text(needle, needle_len)) } {
            (Ok(name), Ok(needle)) => search::rank(name, needle, favorite != 0),
            _ => ffi::ERR_ARG,
        }
    })
}
