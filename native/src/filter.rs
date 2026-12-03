//! Quick-search "#" filters (was in `AppCore::quickSearch`). The list of categories and tags, and
//! the item query itself, stay in C++.

use crate::add_item::trimmed;
use crate::item::lower;

const SPACE: u16 = b' ' as u16;

pub struct Parsed {
    /// The filter word, in lower case.
    pub word: Vec<u16>,
    /// False while the word is still being typed (no space after it yet).
    pub picked: bool,
    /// Where the search text after the word sits in the query; empty when not picked.
    pub needle_start: usize,
    pub needle_len: usize,
}

/// Splits a query whose trimmed form starts with "#".
pub fn parse(query: &[u16]) -> Parsed {
    // only plain spaces are skipped, and the character after them is taken to be the "#"
    let lead = query.iter().position(|&u| u != SPACE).unwrap_or(query.len());
    let body_start = (lead + 1).min(query.len());
    let body = &query[body_start..];
    let space = body.iter().position(|&u| u == SPACE);
    let word = lower(&body[..space.unwrap_or(body.len())]);
    let Some(space) = space else {
        return Parsed { word, picked: false, needle_start: query.len(), needle_len: 0 };
    };
    let rest_start = body_start + space + 1;
    let rest = &query[rest_start..];
    let needle = trimmed(rest);
    let skipped = rest.iter().position(|&u| !crate::item::is_space(u)).unwrap_or(rest.len());
    Parsed { word, picked: true, needle_start: rest_start + skipped, needle_len: needle.len() }
}

/// Whether a filter with these two names is offered for the typed word.
pub fn offers(word: &[u16], name: &[u16], alias: &[u16]) -> bool {
    word.is_empty() || name.starts_with(word) || alias.starts_with(word)
}

pub enum Choice {
    Category(usize),
    Tag(usize),
}

/// The filter a finished word stands for. Exact names win over abbreviations, and categories over
/// tags within each, so a tag "work" is not swallowed by "workspaces".
pub fn choose(word: &[u16], categories: &[(&[u16], &[u16])], tags: &[&[u16]]) -> Option<Choice> {
    let category = |exact: bool| {
        categories
            .iter()
            .position(|&(name, alias)| {
                if exact {
                    word == name || word == alias
                } else {
                    name.starts_with(word) || alias.starts_with(word)
                }
            })
            .map(Choice::Category)
    };
    let tag = |exact: bool| {
        tags.iter().position(|&t| if exact { t == word } else { t.starts_with(word) }).map(Choice::Tag)
    };
    category(true).or_else(|| tag(true)).or_else(|| category(false)).or_else(|| tag(false))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(text: &str) -> Vec<u16> {
        text.encode_utf16().collect()
    }

    fn split(query: &str) -> (Vec<u16>, bool, Vec<u16>) {
        let q = w(query);
        let p = parse(&q);
        (p.word, p.picked, q[p.needle_start..p.needle_start + p.needle_len].to_vec())
    }

    #[test]
    fn word_and_needle() {
        assert_eq!(split("#"), (w(""), false, w("")));
        assert_eq!(split("  #WeB"), (w("web"), false, w("")));
        assert_eq!(split("#web "), (w("web"), true, w("")));
        assert_eq!(split("#work  git hub \t"), (w("work"), true, w("git hub")));
    }

    #[test]
    fn exact_names_beat_abbreviations() {
        let (a, b, c, d) = (w("collections"), w("workspaces"), w("web"), w("links"));
        let categories = [(&a[..], &b[..]), (&c[..], &d[..])];
        let (work, other) = (w("work"), w("website"));
        let tags = [&other[..], &work[..]];
        let pick = |word: &str| match choose(&w(word), &categories, &tags) {
            Some(Choice::Category(i)) => format!("c{i}"),
            Some(Choice::Tag(i)) => format!("t{i}"),
            None => "-".to_string(),
        };
        assert_eq!(["web", "work", "wor", "we", "websi", "x", ""].map(pick), ["c1", "t1", "c0", "c1", "t0", "-", "c0"]);
        assert!(offers(&w("wo"), &a, &b) && !offers(&w("x"), &a, &b));
    }
}
