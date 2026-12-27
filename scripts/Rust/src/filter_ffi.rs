//! Exports of the filter word parser and chooser. Same contract as the rest of `lib.rs`.

use crate::ffi::{self, array, text};
use crate::filter;

/// See `dn_filter_parse` in the header.
///
/// # Safety
/// `query` as for `text`; `picked`, `needle_start` and `needle_len` are null or writable; the rest
/// as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_filter_parse(
    query: *const u16,
    query_len: u32,
    picked: *mut u32,
    needle_start: *mut u32,
    needle_len: *mut u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    ffi::guard(|| {
        if [picked, needle_start, needle_len].iter().any(|p| p.is_null() || !p.is_aligned()) {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        unsafe {
            ffi::write_list(out, capacity, 2, count, || {
                let parsed = filter::parse(text(query, query_len)?);
                // SAFETY: non-null and aligned (checked); offsets are within `query_len`.
                picked.write(u32::from(parsed.picked));
                needle_start.write(parsed.needle_start as u32);
                needle_len.write(parsed.needle_len as u32);
                Ok(parsed.word)
            })
        }
    })
}

/// Returns 1 when the filter is offered for the typed word, 0 when not, or a negative status.
///
/// # Safety
/// The three strings as for `text`.
#[no_mangle]
pub unsafe extern "C" fn dn_filter_offers(
    word: *const u16,
    word_len: u32,
    name: *const u16,
    name_len: u32,
    alias: *const u16,
    alias_len: u32,
) -> i32 {
    ffi::guard(|| {
        // SAFETY: the caller's promise above.
        match unsafe { (text(word, word_len), text(name, name_len), text(alias, alias_len)) } {
            (Ok(word), Ok(name), Ok(alias)) => i32::from(filter::offers(word, name, alias)),
            _ => ffi::ERR_ARG,
        }
    })
}

/// See `dn_filter_choose` in the header.
///
/// # Safety
/// `word` and `units` as for `text`; `lengths` holds `2 * categories + tags` values (null only when
/// that is 0); `chosen` is null or writable.
#[no_mangle]
pub unsafe extern "C" fn dn_filter_choose(
    word: *const u16,
    word_len: u32,
    categories: u32,
    tags: u32,
    lengths: *const u32,
    units: *const u16,
    units_len: u32,
    chosen: *mut i32,
) -> i32 {
    ffi::guard(|| {
        if chosen.is_null() || !chosen.is_aligned() {
            return ffi::ERR_ARG;
        }
        let Some(total) = categories.checked_mul(2).and_then(|c| c.checked_add(tags)) else {
            return ffi::ERR_ARG;
        };
        // SAFETY: the caller's promise above.
        let parts = unsafe { (text(word, word_len), array(lengths, total), text(units, units_len)) };
        let (Ok(word), Ok(lengths), Ok(mut rest)) = parts else {
            return ffi::ERR_ARG;
        };
        let mut names = Vec::with_capacity(lengths.len());
        for &length in lengths {
            let Some((own, tail)) = rest.split_at_checked(length as usize) else {
                return ffi::ERR_ARG;
            };
            names.push(own);
            rest = tail;
        }
        let (pairs, tag_names) = names.split_at(categories as usize * 2);
        let pairs: Vec<_> = pairs.as_chunks::<2>().0.iter().map(|&[name, alias]| (name, alias)).collect();
        let found = match filter::choose(word, &pairs, tag_names) {
            Some(filter::Choice::Category(i)) => i as i32,
            Some(filter::Choice::Tag(i)) => (pairs.len() + i) as i32,
            None => -1,
        };
        // SAFETY: non-null and aligned (checked).
        unsafe { chosen.write(found) };
        ffi::OK
    })
}
