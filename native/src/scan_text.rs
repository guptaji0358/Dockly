//! Scanner text rules (were regular expressions in scripts/src/softwarescanner.cpp). They keep
//! the PCRE behaviour Qt had: `\w`, `\d`, `\s` and `\b` are ASCII, caseless letters also fold the
//! long s and the Kelvin sign, and `$` allows one final line feed.

const LF: u16 = 10;

fn fold(u: u16) -> u16 {
    match u {
        0x41..=0x5a => u + 32,
        0x17f => u16::from(b's'),
        0x212a => u16::from(b'k'),
        _ => u,
    }
}

fn byte(u: u16) -> u8 {
    u8::try_from(u).unwrap_or(0)
}

fn word(u: u16) -> bool {
    byte(u).is_ascii_alphanumeric() || byte(u) == b'_'
}

fn digit(u: u16) -> bool {
    byte(u).is_ascii_digit()
}

fn space(u: u16) -> bool {
    matches!(u, 9..=13 | 32)
}

/// `text` starts with the lower-case ASCII `lit`.
fn at(text: &[u16], lit: &str) -> bool {
    text.len() >= lit.len() && lit.bytes().zip(text).all(|(a, &u)| u == u16::from(a))
}

fn at_caseless(text: &[u16], lit: &str) -> bool {
    text.len() >= lit.len() && lit.bytes().zip(text).all(|(a, &u)| fold(u) == u16::from(a))
}

/// An uninstaller, installer, readme or help shortcut, judged by whole words of its name.
pub fn noise_name(name: &[u16]) -> bool {
    const WHOLE: [&str; 10] = [
        "readme", "release notes", "documentation", "manual", "help", "website", "license", "changelog",
        "what's new", "repair",
    ];
    let boundary = |i: usize| {
        let before = i > 0 && word(name[i - 1]);
        let after = i < name.len() && word(name[i]);
        before != after
    };
    (0..name.len()).filter(|&i| boundary(i)).any(|i| {
        let rest = &name[i..];
        // "uninst" may continue with any word characters
        at_caseless(rest, "uninst")
            || WHOLE.iter().chain(&["setup"]).any(|w| at_caseless(rest, w) && boundary(i + w.len()))
    })
}

/// `file` is the target's file name in lower case.
pub fn noise_target(file: &[u16]) -> bool {
    at(file, "unins") || file.iter().copied().eq("msiexec.exe".encode_utf16())
}

/// Installer by name. `base` is the lower-case file name without its last extension.
pub fn installer_base(base: &[u16]) -> bool {
    let t = base.strip_suffix(&[LF]).unwrap_or(base);
    // prefix followed by `[\w.]*` to the end
    let tail = |prefix: &str| at(t, prefix) && t[prefix.len()..].iter().all(|&u| word(u) || byte(u) == b'.');
    let run = |prefix: &str| at(t, prefix) && t[prefix.len()..].iter().all(|&u| word(u));
    if ["unins", "setup", "install", "vcredist", "vc_redist"].iter().any(|p| tail(p))
        || ["msiexec", "dxsetup"].iter().any(|n| t.iter().copied().eq(n.encode_utf16()))
        || run("dotnet")
        || (at(t, "dotnet-") && t[7..].iter().all(|&u| word(u)))
        || run("windowsdesktop-runtime")
    {
        return true;
    }
    // `.*[-_ ](setup|installer)([-_ ].*)?`
    let joint = |u: u16| matches!(byte(u), b'-' | b'_' | b' ');
    !t.contains(&LF)
        && (0..t.len()).filter(|&i| joint(t[i])).any(|i| {
            let rest = &t[i + 1..];
            ["setup", "installer"]
                .iter()
                .any(|w| at(rest, w) && rest.get(w.len()).map_or(true, |&u| joint(u)))
        })
}

/// Executables kept in the Windows Installer cache are stubs. `path` is lower case, with "/".
pub fn installer_path(path: &[u16]) -> bool {
    let cache: Vec<u16> = "/windows/installer/".encode_utf16().collect();
    path.windows(cache.len()).any(|w| w == cache)
}

/// Installer by its version-info description, given in lower case.
pub fn installer_description(text: &[u16]) -> bool {
    let has = |part: &str| {
        let part: Vec<u16> = part.encode_utf16().collect();
        text.windows(part.len()).any(|w| w == part)
    };
    let suffix: Vec<u16> = " installer".encode_utf16().collect();
    has("uninstall") || text.ends_with(&suffix) || (has("setup") && has("install"))
}

fn trim_end(text: &[u16]) -> &[u16] {
    &text[..text.iter().rposition(|&u| !space(u)).map_or(0, |i| i + 1)]
}

fn trim_start(text: &[u16]) -> &[u16] {
    &text[text.iter().position(|&u| !space(u)).unwrap_or(text.len())..]
}

fn opening(u: u16) -> bool {
    matches!(byte(u), b'(' | b'[')
}

fn closing(u: u16) -> bool {
    matches!(byte(u), b')' | b']')
}

/// Where a trailing "x64", "(x86)", "- 64-bit" and the like starts; the length when there is none.
fn architecture_start(text: &[u16]) -> usize {
    const ARCH: [&str; 6] = ["x64", "x86", "64-bit", "32-bit", "amd64", "arm64"];
    let strip = |t: &[u16]| {
        ARCH.iter()
            .find(|a| t.len() >= a.len() && at_caseless(&t[t.len() - a.len()..], a))
            .map(|a| t.len() - a.len())
    };
    let end = trim_end(text);
    if end.last().is_some_and(|&u| closing(u)) {
        let inner = trim_end(&end[..end.len() - 1]);
        if let Some(cut) = strip(inner) {
            let before = trim_end(&inner[..cut]);
            if before.last().is_some_and(|&u| opening(u)) {
                return trim_end(&before[..before.len() - 1]).len();
            }
        }
        return text.len();
    }
    let Some(cut) = strip(end) else {
        return text.len();
    };
    let before = trim_end(&end[..cut]);
    match before.last() {
        Some(&u) if byte(u) == b'-' => trim_end(&before[..before.len() - 1]).len(),
        _ => before.len(),
    }
}

/// `[\w.\-]`
fn version_char(u: u16) -> bool {
    word(u) || matches!(byte(u), b'.' | b'-')
}

/// `\d+(\.\d+)+[\w.\-]*` over the whole text.
fn dotted(t: &[u16]) -> bool {
    let digits = t.iter().take_while(|&&u| digit(u)).count();
    digits > 0
        && t.get(digits).is_some_and(|&u| byte(u) == b'.')
        && t.get(digits + 1).is_some_and(|&u| digit(u))
        && t.iter().all(|&u| version_char(u))
}

/// "1.2.3", "v2", "version 4", "(v1.2)" over the whole text.
fn version(t: &[u16]) -> bool {
    if dotted(t) {
        return true;
    }
    let Some((&first, rest)) = t.split_first() else {
        return false;
    };
    if fold(first) == u16::from(b'v') {
        let numbered = |r: &[u16]| {
            let r = trim_start(r);
            r.first().is_some_and(|&u| digit(u)) && r.iter().all(|&u| version_char(u))
        };
        return numbered(rest) || (at_caseless(rest, "ersion") && numbered(&rest[6..]));
    }
    if !opening(first) || !rest.last().is_some_and(|&u| closing(u)) {
        return false;
    }
    let mut inner = trim_start(&rest[..rest.len() - 1]);
    if inner.first().is_some_and(|&u| fold(u) == u16::from(b'v')) {
        inner = &inner[1..];
    }
    dotted(trim_end(inner))
}

/// Where a trailing version number starts; the length when there is none.
fn version_start(text: &[u16]) -> usize {
    let end = trim_end(text);
    (0..end.len())
        .find(|&i| !space(end[i]) && version(&end[i..]))
        .map_or(text.len(), |i| trim_end(&end[..i]).len())
}

/// How much of a trimmed name to keep after one round of removing the architecture, then the
/// version. The caller trims the result and repeats.
pub fn undecorated_length(name: &[u16]) -> usize {
    let kept = &name[..architecture_start(name)];
    version_start(kept)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(text: &str) -> Vec<u16> {
        text.encode_utf16().collect()
    }

    #[test]
    fn noise_is_whole_words() {
        for yes in ["Foo Help", "Foo Uninstaller", "Product SETUP", "what's new", "license.txt"] {
            assert!(noise_name(&w(yes)), "{yes}");
        }
        for no in ["Helpdesk Pro", "Manualist", "Setuptools", "foo_help", ""] {
            assert!(!noise_name(&w(no)), "{no}");
        }
        assert!(noise_target(&w("unins000.exe")) && !noise_target(&w("code.exe")));
    }

    #[test]
    fn installers() {
        for yes in ["setup_v2", "vc_redist.x64", "foo-installer", "dotnet-sdk", "my setup 2"] {
            assert!(installer_base(&w(yes)), "{yes}");
        }
        for no in ["settings", "installed-apps", "studio", "setup-2"] {
            assert!(!installer_base(&w(no)), "{no}");
        }
    }

    #[test]
    fn decorations() {
        let keep = |text: &str| String::from_utf16(&w(text)[..undecorated_length(&w(text))]).unwrap();
        assert_eq!(keep("Editor 12.4.1 (x64)"), "Editor");
        assert_eq!(keep("Racer x64"), "Racer");
        assert_eq!(keep("Mail v3.2"), "Mail");
        assert_eq!(keep("Helper 11"), "Helper 11");
        assert_eq!(keep("Qt 6.12.0 (MinGW 64-bit)"), "Qt 6.12.0 (MinGW 64-bit)");
    }
}
