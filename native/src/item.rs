//! Card identity keys and tags (was scripts/src/item.cpp). Works on UTF-16 so that Qt strings,
//! including unpaired surrogates, pass through unchanged. Keys are stored in library.db: a change
//! in behaviour needs a database migration.
//!
//! Targets arrive already trimmed, and file paths already through `QDir::cleanPath`: its edge
//! cases are Qt's own, so that step stays on the C++ side.

const SLASH: u16 = b'/' as u16;
const COLON: u16 = b':' as u16;

/// `QChar::isSpace`
pub(crate) fn is_space(unit: u16) -> bool {
    char::from_u32(unit.into()).is_some_and(char::is_whitespace)
}

/// Character by character, as Qt does: no context rules such as the Greek final sigma.
pub(crate) fn lower(text: &[u16]) -> Vec<u16> {
    let mut out = Vec::with_capacity(text.len());
    let mut units = [0; 2];
    for decoded in char::decode_utf16(text.iter().copied()) {
        match decoded {
            Ok(c) => {
                for l in c.to_lowercase() {
                    out.extend_from_slice(l.encode_utf16(&mut units));
                }
            }
            Err(unpaired) => out.push(unpaired.unpaired_surrogate()),
        }
    }
    out
}

/// `QString::contains`
pub(crate) fn contains(text: &[u16], part: &[u16]) -> bool {
    part.is_empty() || text.windows(part.len()).any(|w| w == part)
}

pub fn normalized_target(t: &[u16]) -> Vec<u16> {
    let Some(scheme) = t.windows(3).position(|w| w == [COLON, SLASH, SLASH]) else {
        return lower(t); // Windows paths ignore case
    };
    // in a link only the scheme and the host do; paths and queries are case-sensitive
    let host = scheme + 3;
    let end = t[host..]
        .iter()
        .position(|&u| u == SLASH || u == u16::from(b'?') || u == u16::from(b'#'))
        .map_or(t.len(), |i| host + i);
    let mut out = lower(&t[..end]);
    out.extend_from_slice(&t[end..]);
    out
}

/// Identity of a program card: target plus shortcut arguments.
pub fn normalized_launch(target: &[u16], args: &[u16]) -> Vec<u16> {
    let words: Vec<&[u16]> = args.split(|&u| is_space(u)).filter(|w| !w.is_empty()).collect();
    let mut out = normalized_target(target);
    if !words.is_empty() {
        out.push(0x1f);
        out.extend(lower(&words.join(&u16::from(b' '))));
    }
    out
}

/// Unique, sorted, lowercase tags (at most 12 of at most 24 units), joined with commas.
pub fn parse_tags(text: &[u16]) -> Vec<u16> {
    // only ASCII whitespace separates, as with the regular expression this replaces
    let separator = |u: &u16| matches!(*u, 0x2c | 0x3b | 0x20 | 0x09..=0x0d);
    let mut tags: Vec<Vec<u16>> = text
        .split(separator)
        .filter_map(|word| {
            let word = lower(word);
            let start = word.iter().position(|&u| u != u16::from(b'#'))?;
            let tag: Vec<u16> = word[start..]
                .iter()
                .map(|&u| if u == u16::from(b'_') { u16::from(b'-') } else { u })
                .collect();
            (tag.len() <= 24).then_some(tag)
        })
        .collect();
    tags.sort_unstable();
    tags.dedup();
    tags.truncate(12);
    tags.join(&u16::from(b','))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(text: &str) -> Vec<u16> {
        text.encode_utf16().collect()
    }

    #[test]
    fn paths_fold_case_and_links_keep_theirs() {
        assert_eq!(normalized_target(&w("C:/Apps/Tool.EXE")), w("c:/apps/tool.exe"));
        assert_eq!(normalized_target(&w("HTTPS://YouTube.com/watch?v=AbC")), w("https://youtube.com/watch?v=AbC"));
        assert_eq!(normalized_launch(&w("C:/A.exe"), &w("  --X \t Y ")), w("c:/a.exe\u{1f}--x y"));
    }

    #[test]
    fn tags_are_cleaned() {
        assert_eq!(parse_tags(&w("Work, #Design  side_project;work #")), w("design,side-project,work"));
        assert_eq!(parse_tags(&w("")), w(""));
    }

    #[test]
    fn unpaired_surrogates_survive() {
        assert_eq!(lower(&[0xD800, u16::from(b'A')]), [0xD800, u16::from(b'a')]);
    }
}
