//! Scanner rules for registry values, packaged targets, folder names and the first grouping pass
//! (were in scripts/src/softwarescanner.cpp). File access, environment variables, `QDir` and
//! Unicode letter classes stay with Qt.

use std::collections::HashMap;

use crate::add_item::trimmed;

const PERCENT: u16 = b'%' as u16;
const QUOTE: u16 = b'"' as u16;
const COMMA: u16 = b',' as u16;

fn same(text: &[u16], lit: &str) -> bool {
    text.iter().copied().eq(lit.encode_utf16())
}

/// ASCII caseless, plus the long s, which Qt folds to "s".
fn same_caseless(text: &[u16], lit: &str) -> bool {
    text.len() == lit.len()
        && lit.bytes().zip(text).all(|(a, &u)| {
            let u = if u == 0x17f { u16::from(b's') } else { u };
            u8::try_from(u).is_ok_and(|b| b.eq_ignore_ascii_case(&a))
        })
}

/// The next "%name%" at or after `from`: the positions of its two percent signs.
pub fn env_span(value: &[u16], from: usize) -> Option<(usize, usize)> {
    let mut start = from;
    loop {
        start += value.get(start..)?.iter().position(|&u| u == PERCENT)?;
        let end = start + 1 + value[start + 1..].iter().position(|&u| u == PERCENT)?;
        if end > start + 1 {
            return Some((start, end));
        }
        start += 1;
    }
}

#[derive(Debug, PartialEq)]
pub struct Command {
    pub exe: (usize, usize), // start and end inside the value
    pub args: (usize, usize),
}

/// The program and arguments of an expanded registry value; `None` when it names no .exe.
pub fn registry_command(value: &[u16]) -> Option<Command> {
    let ends_exe = |t: &[u16]| t.len() >= 4 && same_caseless(&t[t.len() - 4..], ".exe");
    let (exe, rest) = if value.first() == Some(&QUOTE) {
        match value[1..].iter().position(|&u| u == QUOTE) {
            Some(close) => ((1, 1 + close), close + 2),
            None => ((1, value.len()), value.len()),
        }
    } else {
        // unquoted: the path ends at the first ".exe" followed by end, space or comma
        let boundary = |u: u16| matches!(u, 9..=13 | 32) || u == COMMA;
        let end = (4..=value.len())
            .find(|&i| ends_exe(&value[..i]) && value.get(i).map_or(true, |&u| boundary(u)))?;
        ((0, end), end)
    };
    if !ends_exe(&value[exe.0..exe.1]) {
        return None;
    }
    let kept = trimmed(&value[rest..]);
    let mut args = (value.len(), value.len());
    // ",0" / ",-3" is an icon index, not an argument
    if !kept.is_empty() && kept[0] != COMMA {
        let skipped = value[rest..].len() - crate::add_item::trimmed_start(&value[rest..]).len();
        args = (rest + skipped, rest + skipped + kept.len());
    }
    Some(Command { exe, args })
}

/// "shell:AppsFolder\<something>", with either separator, in any case. `target` is trimmed.
pub fn is_packaged(target: &[u16]) -> bool {
    target.len() > 17
        && same_caseless(&target[..16], "shell:appsfolder")
        && (target[16] == u16::from(b'\\') || target[16] == u16::from(b'/'))
}

/// An Apps-folder parsing name without leading separators.
pub fn aumid_start(id: &[u16]) -> usize {
    id.iter().position(|&u| u != u16::from(b'\\') && u != u16::from(b'/')).unwrap_or(id.len())
}

/// An AUMID has no path or URL characters.
pub fn looks_like_aumid(id: &[u16]) -> bool {
    !id.is_empty()
        && id.first() != Some(&u16::from(b'{'))
        && !id.iter().any(|&u| matches!(u8::try_from(u), Ok(b'\\' | b'/' | b':')))
}

/// True when a name is only the executable's file name. `squashed_*` hold letters and digits.
pub fn is_exe_name(name: &[u16], squashed_name: &[u16], squashed_base: &[u16]) -> bool {
    name.is_empty()
        || (name.len() >= 4 && same_caseless(&name[name.len() - 4..], ".exe"))
        || squashed_name == squashed_base
}

/// Whether a folder in an exe's path can serve as the product name. `lower` is the folder name in
/// lower case.
pub fn product_folder(lower: &[u16], starts_with_digit: bool) -> bool {
    const GENERIC: [&str; 18] = [
        "bin", "app", "application", "program files", "program files (x86)", "programs", "x64", "x86", "win32",
        "win64", "release", "system32", "windows", "users", "appdata", "local", "roaming", "current",
    ];
    !lower.is_empty()
        && !lower.contains(&u16::from(b':'))
        && !starts_with_digit
        && !GENERIC.iter().any(|g| same(lower, g))
        && !same(lower, "latest")
        && !(lower.len() >= 4 && same(&lower[..4], "app-"))
}

// `AppSource`, in the order of the C++ enum
pub const START_MENU: u32 = 0;
pub const UNINSTALL: u32 = 1;
pub const APP_PATHS: u32 = 2;
pub const PACKAGED_SOURCE: u32 = 3;
pub const APPS_FOLDER: u32 = 4;

/// How much a source's names are usually trusted.
pub fn source_prior(source: u32) -> i32 {
    match source {
        APPS_FOLDER | PACKAGED_SOURCE => 60, // the name Windows itself shows in Start
        START_MENU => 50,
        UNINSTALL => 48,
        APP_PATHS => 20, // keys are file names
        _ => 0,
    }
}

// facts about one raw record
pub const NO_LAUNCH: u32 = 1 << 0;
pub const NOISE: u32 = 1 << 1;
pub const NO_ARGS: u32 = 1 << 2;

pub struct Record {
    pub source: u32,
    pub facts: u32,
    pub key: u32,  // equal ids = same launch path and arguments
    pub base: u32, // equal ids = same launch path
}

#[derive(Debug, PartialEq)]
pub enum Group {
    NoLaunch,
    Noise,
    /// The record that founded the group this one belongs to; itself for a new group.
    Of(usize),
}

/// The first pass of the scanner: which records describe the same program. The first record of a
/// program keeps its place.
pub fn group_plan(records: &[Record]) -> Vec<Group> {
    let mut by_key = HashMap::new();
    let mut by_base = HashMap::new();
    records
        .iter()
        .enumerate()
        .map(|(i, r)| {
            if r.facts & NO_LAUNCH != 0 {
                return Group::NoLaunch;
            }
            if r.facts & NOISE != 0 {
                return Group::Noise;
            }
            // Registry entries describe the program, not a shortcut: without arguments they add to the same
            // exe even when it is known through argument-bearing shortcuts.
            let registry = r.facts & NO_ARGS != 0 && matches!(r.source, UNINSTALL | APP_PATHS);
            let hit = by_key.get(&r.key).or_else(|| by_base.get(&r.base).filter(|_| registry));
            if let Some(&first) = hit {
                return Group::Of(first);
            }
            by_key.insert(r.key, i);
            by_base.entry(r.base).or_insert(i);
            Group::Of(i)
        })
        .collect()
}

/// 0 = not a known browser, 1 = Chromium, 2 = Gecko. In probe order.
pub const BROWSERS: [(&str, i32); 10] = [
    ("chrome.exe", 1),
    ("msedge.exe", 1),
    ("brave.exe", 1),
    ("opera.exe", 1),
    ("vivaldi.exe", 1),
    ("arc.exe", 1),
    ("firefox.exe", 2),
    ("librewolf.exe", 2),
    ("waterfox.exe", 2),
    ("floorp.exe", 2),
];

/// `file` is a file name in lower case.
pub fn browser_engine(file: &[u16]) -> i32 {
    BROWSERS.iter().find(|(name, _)| same(file, name)).map_or(0, |&(_, engine)| engine)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(text: &str) -> Vec<u16> {
        text.encode_utf16().collect()
    }

    #[test]
    fn registry_values() {
        let parts = |text: &str| {
            let v = w(text);
            registry_command(&v).map(|c| {
                let cut = |(a, b): (usize, usize)| String::from_utf16(&v[a..b]).unwrap();
                (cut(c.exe), cut(c.args))
            })
        };
        let pair = |a: &str, b: &str| Some((a.to_string(), b.to_string()));
        assert_eq!(parts("\"C:\\a.exe\",0"), pair("C:\\a.exe", ""));
        assert_eq!(parts("C:\\a b\\v.EXE /silent "), pair("C:\\a b\\v.EXE", "/silent"));
        assert_eq!(parts("C:\\a.ico"), None);
        assert_eq!(parts("C:\\a.exex"), None);
        assert_eq!(env_span(&w("a%%b%c%"), 0), Some((2, 4)));
        assert_eq!(env_span(&w("50%"), 0), None);
    }

    #[test]
    fn names_and_targets() {
        assert!(is_packaged(&w("SHELL:appsfolder/Foo!App")) && !is_packaged(&w("shell:AppsFolder\\")));
        assert!(looks_like_aumid(&w("Foo_1!App")) && !looks_like_aumid(&w("{guid}\\a.exe")));
        assert!(product_folder(&w("my tool"), false));
        assert!(!product_folder(&w("bin"), false) && !product_folder(&w("app-1.2"), false));
    }

    #[test]
    fn grouping_and_browsers() {
        let r = |source, facts, key, base| Record { source, facts, key, base };
        let plan = group_plan(&[
            r(START_MENU, 0, 1, 0),
            r(UNINSTALL, NO_ARGS, 0, 0),
            r(START_MENU, NO_ARGS, 0, 0),
            r(START_MENU, NOISE, 2, 2),
        ]);
        assert_eq!(plan, [Group::Of(0), Group::Of(0), Group::Of(2), Group::Noise]);
        assert_eq!(browser_engine(&w("arc.exe")), 1);
        assert_eq!(browser_engine(&w("floorp.exe")), 2);
        assert_eq!(browser_engine(&w("notepad.exe")), 0);
    }
}
