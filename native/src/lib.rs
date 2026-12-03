//! Exports only. The contract is `include/dockly_native.h`.
#![deny(unsafe_op_in_unsafe_fn)]

mod add_item;
mod attribute;
mod bridge;
mod devices;
mod dock;
mod ffi;
mod filter;
mod flow;
mod flow_exec;
mod flow_startup;
mod guard;
mod guard_exec;
mod item;
mod memory;
mod naming;
mod scan;
mod scan_ffi;
mod scan_text;
mod search;
mod sites;
mod sysinfo;
mod watch;

pub use devices::Device;
pub use memory::MemoryInfo;
pub use sysinfo::SystemInfo;
pub use watch::WatchCounts;

/// Must equal `DN_ABI_VERSION` in the header.
const ABI_VERSION: u32 = 11;

#[no_mangle]
pub extern "C" fn dn_abi_version() -> u32 {
    ABI_VERSION
}

/// # Safety
/// `out` is null, or points to a writable object of at least `out->struct_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn dn_system_info_read(out: *mut SystemInfo) -> i32 {
    // SAFETY: the caller's promise above is exactly what `write_out` requires.
    ffi::guard(|| unsafe { ffi::write_out(out, sysinfo::read) })
}

/// # Safety
/// `out` is null, or points to a writable object of at least `out->struct_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn dn_memory_info_read(out: *mut MemoryInfo) -> i32 {
    // SAFETY: as above.
    ffi::guard(|| unsafe { ffi::write_out(out, memory::read) })
}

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

/// # Safety
/// `data` is null with `len` 0, or points to `len` readable u16.
unsafe fn text<'a>(data: *const u16, len: u32) -> Result<&'a [u16], i32> {
    if len == 0 {
        return Ok(&[]);
    }
    if data.is_null() || !data.is_aligned() {
        return Err(ffi::ERR_ARG);
    }
    // SAFETY: non-null and aligned (checked), `len` elements by the caller's promise.
    Ok(unsafe { std::slice::from_raw_parts(data, len as usize) })
}

// The text exports share one contract: UTF-16 in with a length and no NUL; the result is written
// to `out` like a list of u16 (see `dn_device_list`).

/// # Safety
/// `target` as for `text`; `out`, `capacity` and `count` as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_item_normalized_target(
    target: *const u16,
    target_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || Ok(item::normalized_target(text(target, target_len)?)))
    })
}

/// # Safety
/// `target` and `args` as for `text`; the rest as for `dn_device_list`.
#[no_mangle]
pub unsafe extern "C" fn dn_item_normalized_launch(
    target: *const u16,
    target_len: u32,
    args: *const u16,
    args_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || {
            Ok(item::normalized_launch(text(target, target_len)?, text(args, args_len)?))
        })
    })
}

/// Gate decisions for the Background Process Guard dry run. One `dn_guard_decision` per process,
/// in the same order.
///
/// # Safety
/// `policy` points to a readable `dn_guard_policy`. `procs` and `out` are null only when `count`
/// is 0; otherwise they point to `count` readable `dn_guard_proc` and writable `dn_guard_decision`.
#[no_mangle]
pub unsafe extern "C" fn dn_guard_decide(
    policy: *const guard::GuardPolicy,
    procs: *const guard::GuardProc,
    count: u32,
    out: *mut guard::GuardDecision,
) -> i32 {
    // SAFETY: the caller's promise above is exactly what `decide_all` requires.
    ffi::guard(|| unsafe { guard::decide_all(policy, procs, count, out) })
}

/// Compares two process polls by identity. See `dn_guard_diff` in the header.
///
/// # Safety
/// As `guard::diff_all`.
#[no_mangle]
pub unsafe extern "C" fn dn_guard_diff(
    before: *const guard::PollRecord,
    before_count: u32,
    after: *const guard::PollRecord,
    after_count: u32,
    before_flags: *mut u8,
    after_flags: *mut u8,
    uncertain: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above is exactly what `diff_all` requires.
    ffi::guard(|| unsafe {
        guard::diff_all(before, before_count, after, after_count, before_flags, after_flags, uncertain)
    })
}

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

/// The open-app answer for each process. See `dn_guard_open` in the header.
///
/// # Safety
/// As `guard_exec::open_all`.
#[no_mangle]
pub unsafe extern "C" fn dn_guard_open(procs: *const guard_exec::OpenProc, count: u32, out: *mut u32) -> i32 {
    // SAFETY: the caller's promise above is exactly what `open_all` requires.
    ffi::guard(|| unsafe { guard_exec::open_all(procs, count, out) })
}

/// Returns a `DN_ID_*` answer, or a negative status.
#[no_mangle]
pub extern "C" fn dn_guard_identity(facts: u32, inspected_created: u64, live_created: u64) -> i32 {
    ffi::guard(|| guard_exec::identity(facts, inspected_created, live_created))
}

/// Returns a `DN_VERDICT_*` answer, or a negative status.
#[no_mangle]
pub extern "C" fn dn_guard_restore(source: u32, facts: u32) -> i32 {
    ffi::guard(|| guard_exec::restore_verdict(source, facts))
}

/// Tags come back joined with commas.
///
/// # Safety
/// As for `dn_item_normalized_target`.
#[no_mangle]
pub unsafe extern "C" fn dn_item_parse_tags(
    input: *const u16,
    input_len: u32,
    out: *mut u16,
    capacity: u32,
    count: *mut u32,
) -> i32 {
    // SAFETY: the caller's promise above.
    ffi::guard(|| unsafe {
        ffi::write_list(out, capacity, 2, count, || Ok(item::parse_tags(text(input, input_len)?)))
    })
}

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

/// # Safety
/// `data` is null with `count` 0, or points to `count` readable values.
unsafe fn array<'a, T>(data: *const T, count: u32) -> Result<&'a [T], i32> {
    if count == 0 {
        return Ok(&[]);
    }
    if data.is_null() || !data.is_aligned() {
        return Err(ffi::ERR_ARG);
    }
    // SAFETY: non-null and aligned (checked), `count` elements by the caller's promise.
    Ok(unsafe { std::slice::from_raw_parts(data, count as usize) })
}
