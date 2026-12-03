//! Add-item rules (were in scripts/src/appcore.cpp). URL parsing and file checks stay with Qt:
//! hosts and extensions arrive here already split out.

use crate::item::is_space;

/// `LH::Category` values used here.
const SOFTWARE: i32 = 0;
const DOCUMENT: i32 = 1;
const ENTERTAINMENT: i32 = 2;
const WEB: i32 = 3;
const COLLECTION: i32 = 4;

const PROGRAMS: &[&str] = &["exe", "lnk", "bat", "cmd"];
const MEDIA: &[&str] = &[
    "mp4", "mkv", "avi", "mov", "webm", "mp3", "wav", "flac", "ogg", "m4a", "png", "jpg", "jpeg", "gif", "bmp",
    "webp", "svg",
];

fn units(text: &str) -> Vec<u16> {
    text.encode_utf16().collect()
}

/// `QString::trimmed`
pub(crate) fn trimmed(text: &[u16]) -> &[u16] {
    let text = trimmed_start(text);
    let end = text.iter().rposition(|&u| !is_space(u)).map_or(0, |i| i + 1);
    &text[..end]
}

pub(crate) fn trimmed_start(text: &[u16]) -> &[u16] {
    &text[text.iter().position(|&u| !is_space(u)).unwrap_or(text.len())..]
}

/// What a user typed as a link: trimmed, with "https://" in front when it names no scheme.
pub fn complete_url(text: &[u16]) -> Vec<u16> {
    let t = trimmed(text);
    let separator = units("://");
    if t.is_empty() || t.windows(separator.len()).any(|w| w == separator) || t.starts_with(&units("mailto:")) {
        return t.to_vec();
    }
    let mut out = units("https://");
    out.extend_from_slice(t);
    out
}

/// A web card's automatic name: the host without "www.", or the whole target when there is none.
pub fn web_name(host: &[u16], target: &[u16]) -> Vec<u16> {
    let host = host.strip_prefix(units("www.").as_slice()).unwrap_or(host);
    if host.is_empty() { target } else { host }.to_vec()
}

/// The category of a dropped file from its lower-case extension. `hint` (the page it was dropped
/// on) only counts for files that are neither programs nor media.
pub fn drop_category(extension: &[u16], hint: i32) -> i32 {
    let listed = |list: &[&str]| list.iter().any(|e| extension.iter().copied().eq(e.encode_utf16()));
    if listed(PROGRAMS) {
        SOFTWARE
    } else if listed(MEDIA) {
        ENTERTAINMENT
    } else if hint >= 0 && hint != COLLECTION && hint != WEB {
        hint
    } else {
        DOCUMENT
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(text: &str) -> Vec<u16> {
        units(text)
    }

    #[test]
    fn links_get_a_scheme_once() {
        assert_eq!(complete_url(&w("  github.com ")), w("https://github.com"));
        assert_eq!(complete_url(&w("ftp://x")), w("ftp://x"));
        assert_eq!(complete_url(&w("mailto:a@b.c")), w("mailto:a@b.c"));
        assert_eq!(complete_url(&w(" \t ")), w(""));
    }

    #[test]
    fn names_and_categories() {
        assert_eq!(web_name(&w("www.github.com"), &w("t")), w("github.com"));
        assert_eq!(web_name(&w("www."), &w("t")), w("t"));
        assert_eq!(drop_category(&w("lnk"), ENTERTAINMENT), SOFTWARE);
        assert_eq!(drop_category(&w("png"), -1), ENTERTAINMENT);
        assert_eq!(drop_category(&w("txt"), ENTERTAINMENT), ENTERTAINMENT);
        assert_eq!(drop_category(&w("txt"), WEB), DOCUMENT);
        assert_eq!(drop_category(&w(""), -1), DOCUMENT);
    }
}
