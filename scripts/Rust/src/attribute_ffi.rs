//! Export of the process attribution. Same contract as the rest of `lib.rs`.

use crate::{attribute, ffi};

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
