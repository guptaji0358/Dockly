//! Exports of the scanner and browser rules. Same contract as the rest of `lib.rs`.

use crate::ffi::{self, array, text};
use crate::{scan, scan_text};

/// Runs a predicate or small number over one string.
///
/// # Safety
/// `data` and `len` as for `text`.
unsafe fn judge(data: *const u16, len: u32, rule: impl FnOnce(&[u16]) -> i32) -> i32 {
    // SAFETY: the caller's promise.
    ffi::guard(|| match unsafe { text(data, len) } {
        Ok(value) => rule(value),
        Err(status) => status,
    })
}

macro_rules! judged {
    ($($export:ident: $rule:expr;)*) => {$(
        /// 0 or a positive answer, or a negative status.
        ///
        /// # Safety
        /// The string is null with length 0, or points to that many readable u16.
        #[no_mangle]
        pub unsafe extern "C" fn $export(data: *const u16, len: u32) -> i32 {
            // SAFETY: the caller's promise above.
            unsafe { judge(data, len, $rule) }
        }
    )*};
}

judged! {
    dn_noise_name: |t| i32::from(scan_text::noise_name(t));
    dn_noise_target: |t| i32::from(scan_text::noise_target(t));
    dn_installer_description: |t| i32::from(scan_text::installer_description(t));
    dn_undecorated_length: |t| i32::try_from(scan_text::undecorated_length(t)).unwrap_or(ffi::ERR_LIMIT);
    dn_packaged_target: |t| i32::from(scan::is_packaged(t));
    dn_aumid_start: |t| i32::try_from(scan::aumid_start(t)).unwrap_or(ffi::ERR_LIMIT);
    dn_aumid_like: |t| i32::from(scan::looks_like_aumid(t));
    dn_browser_engine: scan::browser_engine;
}

/// # Safety
/// Both strings as for `text`.
#[no_mangle]
pub unsafe extern "C" fn dn_installer_file(base: *const u16, base_len: u32, path: *const u16, path_len: u32) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| match unsafe { (text(base, base_len), text(path, path_len)) } {
        (Ok(base), Ok(path)) => i32::from(scan_text::installer_base(base) || scan_text::installer_path(path)),
        _ => ffi::ERR_ARG,
    })
}

/// # Safety
/// `value` as for `text`; `start` and `end` are null or writable.
#[no_mangle]
pub unsafe extern "C" fn dn_env_span(
    value: *const u16,
    value_len: u32,
    from: u32,
    start: *mut u32,
    end: *mut u32,
) -> i32 {
    ffi::guard(|| {
        if [start, end].iter().any(|p| p.is_null() || !p.is_aligned()) {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        let Ok(value) = (unsafe { text(value, value_len) }) else {
            return ffi::ERR_ARG;
        };
        let Some((first, second)) = scan::env_span(value, from as usize) else {
            return 0;
        };
        // SAFETY: non-null and aligned (checked); both are below `value_len`.
        unsafe {
            start.write(first as u32);
            end.write(second as u32);
        }
        1
    })
}

/// # Safety
/// `value` as for `text`; `spans` is null or points to four writable u32.
#[no_mangle]
pub unsafe extern "C" fn dn_registry_command(value: *const u16, value_len: u32, spans: *mut u32) -> i32 {
    ffi::guard(|| {
        if spans.is_null() || !spans.is_aligned() {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        let Ok(value) = (unsafe { text(value, value_len) }) else {
            return ffi::ERR_ARG;
        };
        let Some(found) = scan::registry_command(value) else {
            return 0;
        };
        let parts = [found.exe.0, found.exe.1, found.args.0, found.args.1];
        for (i, part) in parts.into_iter().enumerate() {
            // SAFETY: four elements by the caller's promise; each part is at most `value_len`.
            unsafe { spans.add(i).write(part as u32) };
        }
        1
    })
}

/// # Safety
/// The three strings as for `text`.
#[no_mangle]
pub unsafe extern "C" fn dn_exe_name(
    name: *const u16,
    name_len: u32,
    squashed_name: *const u16,
    squashed_name_len: u32,
    squashed_base: *const u16,
    squashed_base_len: u32,
) -> i32 {
    ffi::guard(|| {
        // SAFETY: the caller's promise above.
        let parts = unsafe {
            (
                text(name, name_len),
                text(squashed_name, squashed_name_len),
                text(squashed_base, squashed_base_len),
            )
        };
        match parts {
            (Ok(name), Ok(own), Ok(base)) => i32::from(scan::is_exe_name(name, own, base)),
            _ => ffi::ERR_ARG,
        }
    })
}

/// # Safety
/// `lower` as for `text`.
#[no_mangle]
pub unsafe extern "C" fn dn_product_folder(lower: *const u16, lower_len: u32, starts_with_digit: u32) -> i32 {
    // SAFETY: the caller's promise above.
    unsafe { judge(lower, lower_len, |t| i32::from(scan::product_folder(t, starts_with_digit != 0))) }
}

#[no_mangle]
pub extern "C" fn dn_source_prior(source: u32) -> i32 {
    scan::source_prior(source)
}

/// `into[i]`: the record that founded record i's group, -1 without a launch target, -2 for noise.
///
/// # Safety
/// All arrays are null only when `count` is 0, else hold `count` elements (`into` writable).
#[no_mangle]
pub unsafe extern "C" fn dn_group_plan(
    sources: *const u32,
    facts: *const u32,
    keys: *const u32,
    bases: *const u32,
    count: u32,
    into: *mut i32,
) -> i32 {
    ffi::guard(|| {
        if count != 0 && (into.is_null() || !into.is_aligned()) {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        let parts = unsafe { (array(sources, count), array(facts, count), array(keys, count), array(bases, count)) };
        let (Ok(sources), Ok(facts), Ok(keys), Ok(bases)) = parts else {
            return ffi::ERR_ARG;
        };
        let records: Vec<_> = (0..sources.len())
            .map(|i| scan::Record { source: sources[i], facts: facts[i], key: keys[i], base: bases[i] })
            .collect();
        for (i, group) in scan::group_plan(&records).into_iter().enumerate() {
            let value = match group {
                scan::Group::NoLaunch => -1,
                scan::Group::Noise => -2,
                scan::Group::Of(first) => first as i32,
            };
            // SAFETY: i < count, and `into` holds `count` elements.
            unsafe { into.add(i).write(value) };
        }
        ffi::OK
    })
}

/// The known browser executables in probe order: the name goes to `out` (as for `dn_device_list`)
/// and the engine to `engine`. Returns `DN_ERR_ARG` past the last one.
///
/// # Safety
/// `engine` is null or writable; the rest as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_browser_exe(
    index: u32,
    engine: *mut i32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    ffi::guard(|| {
        if engine.is_null() || !engine.is_aligned() {
            return ffi::ERR_ARG;
        }
        // SAFETY: the caller's promise above.
        unsafe {
            ffi::write_list(out, capacity, 2, count, || {
                let &(name, kind) = scan::BROWSERS.get(index as usize).ok_or(ffi::ERR_ARG)?;
                // SAFETY: non-null and aligned (checked).
                engine.write(kind);
                Ok(name.encode_utf16().collect())
            })
        }
    })
}
