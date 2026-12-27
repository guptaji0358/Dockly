//! Exports of the naming rules: quality, picking, executable score and merge plan. Same contract as the rest of `lib.rs`.

use crate::ffi::{self, array, text};
use crate::naming;

#[no_mangle]
pub extern "C" fn dn_name_quality(facts: u32, length: u32) -> i32 {
    naming::quality(facts, length)
}

/// `*chosen` receives the index of the winner, or -1.
///
/// # Safety
/// `scores` and `lengths` are null only when `count` is 0, else they point to `count` readable
/// values; `units` as for `text`, holding the strings one after another; `chosen` is writable.
#[no_mangle]
pub unsafe extern "C" fn dn_name_pick(
    scores: *const i32,
    lengths: *const u32,
    count: u32,
    units: *const u16,
    units_len: u32,
    chosen: *mut i32,
) -> i32 {
    ffi::guard(|| {
        if chosen.is_null() || !chosen.is_aligned() {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        let parts = unsafe { (array(scores, count), array(lengths, count), text(units, units_len)) };
        let (Ok(scores), Ok(lengths), Ok(mut rest)) = parts else {
            return ffi::ERR_ARG;
        };
        let mut candidates = Vec::with_capacity(scores.len());
        for (&score, &length) in scores.iter().zip(lengths) {
            let Some((own, tail)) = rest.split_at_checked(length as usize) else {
                return ffi::ERR_ARG;
            };
            candidates.push((score, own));
            rest = tail;
        }
        let found = naming::pick(&candidates).map_or(-1, |i| i as i32);
        // SAFETY: non-null and aligned (checked).
        unsafe { chosen.write(found) };
        ffi::OK
    })
}

/// `*score` of 0 or less means "not the program".
///
/// # Safety
/// The four strings as for `text`; `score` is null or writable.
#[no_mangle]
pub unsafe extern "C" fn dn_exe_score(
    app: *const u16,
    app_len: u32,
    publisher: *const u16,
    publisher_len: u32,
    base: *const u16,
    base_len: u32,
    description: *const u16,
    description_len: u32,
    nested: u32,
    score: *mut i32,
) -> i32 {
    ffi::guard(|| {
        if score.is_null() || !score.is_aligned() {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        let parts = unsafe {
            (
                text(app, app_len),
                text(publisher, publisher_len),
                text(base, base_len),
                text(description, description_len),
            )
        };
        let (Ok(app), Ok(publisher), Ok(base), Ok(description)) = parts else {
            return ffi::ERR_ARG;
        };
        let found = naming::exe_score(app, publisher, base, description, nested != 0);
        // SAFETY: non-null and aligned (checked).
        unsafe { score.write(found) };
        ffi::OK
    })
}

/// `into[i]` receives the earlier entry that entry i is folded into, or -1.
///
/// # Safety
/// All arrays are null only when `count` is 0, else hold `count` elements (`into` writable);
/// `dirs` as for `text`, holding the folders one after another.
#[no_mangle]
pub unsafe extern "C" fn dn_merge_plan(
    names: *const u32,
    args: *const u32,
    facts: *const u32,
    dir_lengths: *const u32,
    count: u32,
    dirs: *const u16,
    dirs_len: u32,
    into: *mut i32,
) -> i32 {
    ffi::guard(|| {
        if count != 0 && (into.is_null() || !into.is_aligned()) {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        let parts = unsafe {
            (
                array(names, count),
                array(args, count),
                array(facts, count),
                array(dir_lengths, count),
                text(dirs, dirs_len),
            )
        };
        let (Ok(names), Ok(args), Ok(facts), Ok(lengths), Ok(mut rest)) = parts else {
            return ffi::ERR_ARG;
        };
        let mut entries = Vec::with_capacity(names.len());
        for i in 0..names.len() {
            let Some((dir, tail)) = rest.split_at_checked(lengths[i] as usize) else {
                return ffi::ERR_ARG;
            };
            entries.push(naming::Entry { name: names[i], args: args[i], facts: facts[i], dir });
            rest = tail;
        }
        for (i, target) in naming::merge_plan(&entries).into_iter().enumerate() {
            // SAFETY: i < count, and `into` holds `count` elements.
            unsafe { into.add(i).write(target.map_or(-1, |t| t as i32)) };
        }
        ffi::OK
    })
}
