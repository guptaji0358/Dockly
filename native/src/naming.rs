//! Software scanner decisions: how good a display name is, which candidate wins, which file in an
//! install folder is the program, and which entries are the same program (was
//! scripts/src/softwarescanner.cpp). Regular expressions and Unicode letter classes stay in Qt:
//! C++ reports what a string looks like, this module judges it.

use crate::item::contains;

// facts about one name
pub const EMPTY: u32 = 1 << 0;
pub const HAS_SPACE: u32 = 1 << 1;
pub const HAS_UPPER: u32 = 1 << 2;
pub const HAS_LOWER: u32 = 1 << 3;
pub const ENDS_EXE: u32 = 1 << 4;
pub const MATCHES_EXE: u32 = 1 << 5;
pub const PATHLIKE: u32 = 1 << 6;
pub const VERSIONISH: u32 = 1 << 7;
pub const OS_TEXT: u32 = 1 << 8;
pub const GUID: u32 = 1 << 9;

// facts about one scanned entry
pub const PACKAGED: u32 = 1 << 0;
pub const NO_ARGS: u32 = 1 << 1;

const SLASH: u16 = b'/' as u16;

/// Higher is more human-readable. `length` counts UTF-16 units of the trimmed name.
pub fn quality(facts: u32, length: u32) -> i32 {
    if facts & EMPTY != 0 {
        return -1000;
    }
    let has = |bit| facts & bit != 0;
    let mixed_case = has(HAS_UPPER) && has(HAS_LOWER);
    let human = has(HAS_SPACE) || mixed_case;
    let mut q = 0;
    // "notepad" next to notepad.exe is a file name; "Notepad" is written for people
    if has(ENDS_EXE) || (!human && has(MATCHES_EXE)) {
        q -= 100;
    }
    if has(PATHLIKE) {
        q -= 60;
    }
    if length < 2 {
        q -= 40;
    }
    if length > 64 {
        q -= 30;
    }
    if has(VERSIONISH) {
        q -= 25;
    }
    if has(OS_TEXT) {
        q -= 30;
    }
    if has(GUID) {
        q -= 100;
    }
    if human {
        q += 4;
    } else if has(HAS_LOWER) && !has(HAS_UPPER) {
        q -= 10;
    }
    q
}

/// The winning candidate. Each has a score (prior plus quality) and its letters and digits, used
/// to reward agreement between sources. Earlier candidates win ties.
pub fn pick(candidates: &[(i32, &[u16])]) -> Option<usize> {
    let mut best = None;
    let mut best_score = -100_000;
    for (i, &(prior, own)) in candidates.iter().enumerate() {
        let agreeing = candidates
            .iter()
            .enumerate()
            .filter(|&(j, &(_, other))| {
                i != j
                    && own.len() >= 3
                    && other.len() >= 3
                    && (contains(own, other) || contains(other, own))
            })
            .count();
        let score = prior.saturating_add(15 * agreeing as i32);
        if score > best_score {
            best_score = score;
            best = Some(i);
        }
    }
    best
}

/// How strongly one executable in an install folder looks like the product. 0 or less never wins.
/// All strings hold letters and digits only, in lower case: product, publisher, file base name,
/// and the file's own description.
pub fn exe_score(app: &[u16], publisher: &[u16], base: &[u16], description: &[u16], nested: bool) -> i32 {
    const AUXILIARY: [&str; 11] = [
        "update", "crash", "helper", "redist", "repair", "service", "agent", "report", "launcherhelper",
        "elevate", "notifier",
    ];
    if base.is_empty() {
        return 0;
    }
    let mut score = 0;
    if !app.is_empty() && base == app {
        score = 1000;
    } else if !app.is_empty() && base.len() >= 3 && (contains(app, base) || contains(base, app)) {
        score = 200 + base.len() as i32;
    }
    if !app.is_empty()
        && !description.is_empty()
        && (description == app
            || (description.len() >= 4 && (contains(app, description) || contains(description, app))))
    {
        score += 300;
    }
    if score == 0 && !publisher.is_empty() && base == publisher {
        score = 50; // a publisher-named launcher is a weak guess
    }
    if score == 0 {
        return 0; // no evidence: size or position alone never selects an executable
    }
    for word in AUXILIARY {
        let word: Vec<u16> = word.encode_utf16().collect();
        if contains(base, &word) {
            score /= 4;
        }
    }
    if nested {
        score -= 20;
    }
    score
}

pub struct Entry<'a> {
    pub name: u32, // equal ids = equal display names
    pub args: u32, // equal ids = equal arguments
    pub facts: u32,
    pub dir: &'a [u16], // lower-case install folder with forward slashes; empty when packaged
}

fn nested(x: &[u16], y: &[u16]) -> bool {
    let below = |a: &[u16], b: &[u16]| a.strip_prefix(b).is_some_and(|rest| rest.first() == Some(&SLASH));
    !x.is_empty() && !y.is_empty() && (x == y || below(x, y) || below(y, x))
}

/// The last pass of the scanner: for each entry, the earlier one it is folded into, if any. Merges
/// only on strong evidence: same name and arguments, plus a lone AUMID/exe pair or nested folders.
pub fn merge_plan(entries: &[Entry]) -> Vec<Option<usize>> {
    let packaged = |i: usize| entries[i].facts & PACKAGED != 0;
    let mut aumids = std::collections::HashMap::<u32, u32>::new();
    for e in entries {
        if e.facts & (PACKAGED | NO_ARGS) == PACKAGED | NO_ARGS {
            *aumids.entry(e.name).or_default() += 1;
        }
    }
    // only entries with the same name can merge, so each looks at those alone
    let mut named = std::collections::HashMap::<u32, Vec<usize>>::new();
    let mut into = vec![None; entries.len()];
    let mut folders: Vec<Vec<&[u16]>> = entries.iter().map(|e| vec![e.dir]).collect();
    let mut paired = vec![false; entries.len()]; // a packaged entry absorbs at most one exe
    for j in 0..entries.len() {
        let earlier = named.entry(entries[j].name).or_default();
        for &i in earlier.iter() {
            let mixed = packaged(i) != packaged(j);
            // an AUMID entry has no arguments by nature; between two exe entries they must agree
            if !mixed && entries[i].args != entries[j].args {
                continue;
            }
            let lone = aumids.get(&entries[i].name) == Some(&1);
            let pair = mixed && !paired[i] && !paired[j] && lone;
            let close_by = folders[i].iter().any(|d| nested(d, entries[j].dir));
            if (!pair && !close_by) || (mixed && !lone) {
                continue;
            }
            if mixed {
                paired[i] = true;
                paired[j] = true;
            }
            let moved = std::mem::take(&mut folders[j]);
            folders[i].extend(moved);
            into[j] = Some(i);
            break;
        }
        if into[j].is_none() {
            earlier.push(j);
        }
    }
    into
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(text: &str) -> Vec<u16> {
        text.encode_utf16().collect()
    }

    #[test]
    fn names() {
        assert_eq!(quality(EMPTY, 0), -1000);
        assert_eq!(quality(HAS_UPPER | HAS_LOWER | HAS_SPACE, 14), 4);
        assert_eq!(quality(HAS_LOWER | MATCHES_EXE, 7), -110);
        let (a, b, c) = (w("contoso"), w("contosostudio"), w("zz"));
        assert_eq!(pick(&[(20, &c), (20, &a), (20, &b)]), Some(1));
        assert_eq!(pick(&[]), None);
    }

    #[test]
    fn executables() {
        let none = w("");
        let score = |base: &str, nested| exe_score(&w("tool"), &w("acme"), &w(base), &none, nested);
        assert_eq!(score("tool", false), 1000);
        assert_eq!(score("toolupdate", false), (200 + 10) / 4);
        assert_eq!(score("acme", true), 30);
        assert_eq!(score("other", false), 0);
    }

    #[test]
    fn merging() {
        let (a, b, c) = (w("c:/p/app"), w("c:/p/app/bin"), w("d:/app"));
        let e = |facts, dir| Entry { name: 1, args: 0, facts, dir };
        assert_eq!(merge_plan(&[e(NO_ARGS, &a), e(NO_ARGS, &b), e(NO_ARGS, &c)]), [None, Some(0), None]);
        let empty: [u16; 0] = [];
        let store = Entry { name: 1, args: 0, facts: PACKAGED | NO_ARGS, dir: &empty };
        // the packaged entry takes one exe only
        assert_eq!(merge_plan(&[store, e(NO_ARGS, &a), e(NO_ARGS, &c)]), [None, Some(0), None]);
    }
}
