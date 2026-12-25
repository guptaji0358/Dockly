//! Exports of the dock intent and leave rules. Same contract as the rest of `lib.rs`.

use crate::{dock, ffi};

/// Returns 1 to open the dock now, 0 to wait, or a negative status.
///
/// # Safety
/// `new_score` is null or points to a writable f64.
#[no_mangle]
pub unsafe extern "C" fn dn_dock_intent(score: f64, speed: f64, facts: u32, new_score: *mut f64) -> i32 {
    ffi::guard(|| {
        if new_score.is_null() || !new_score.is_aligned() {
            return ffi::ERR_ARG;
        }
        let (next, open) = dock::intent(score, speed, facts);
        // SAFETY: non-null and aligned (checked), writable by the caller's promise.
        unsafe { new_score.write(next) };
        i32::from(open)
    })
}

/// Returns a `DN_LEAVE_*` answer.
#[no_mangle]
pub extern "C" fn dn_dock_leave(facts: u32, distance: f64, speed: f64, away_ms: i64) -> i32 {
    ffi::guard(|| dock::leave(facts, distance, speed, away_ms))
}
