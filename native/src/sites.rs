//! Site rule matching (was scripts/src/sites.cpp). URL parsing stays with QUrl: hosts and paths
//! arrive here already split out.

use crate::item::{is_space, lower};

const DOT: u16 = b'.' as u16;
const SLASH: u16 = b'/' as u16;

pub const GROUP_BY_PATH: u32 = 1;
pub const GROUP_BY_SUBDOMAIN: u32 = 2;

fn units(text: &str) -> Vec<u16> {
    text.encode_utf16().collect()
}

fn without_www(host: &[u16]) -> &[u16] {
    host.strip_prefix(units("www.").as_slice()).unwrap_or(host)
}

/// What a user typed as a host: no scheme, path or "www.", in lower case.
pub fn normalize_host(text: &[u16]) -> Vec<u16> {
    let start = text.iter().position(|&u| !is_space(u)).unwrap_or(text.len());
    let end = text.iter().rposition(|&u| !is_space(u)).map_or(start, |i| i + 1);
    let lowered = lower(&text[start..end]);
    let mut host = lowered.as_slice();
    if let Some(scheme) = host.windows(3).position(|w| w == units("://").as_slice()) {
        host = &host[scheme + 3..];
    }
    if let Some(slash) = host.iter().position(|&u| u == SLASH) {
        host = &host[..slash];
    }
    without_www(host).to_vec()
}

/// A rule covers its own host and every subdomain of it.
pub fn host_matches(host: &[u16], rule: &[u16]) -> bool {
    match host.strip_suffix(rule) {
        Some(rest) => rest.is_empty() || rest.last() == Some(&DOT),
        None => false,
    }
}

/// The group a link belongs to. Empty when it can't be placed (a path-grouped link needs two
/// path segments). `host` is the link's lower-case host, `matched` the rule that covered it.
pub fn group_name(group_by: u32, site: &[u16], host: &[u16], matched: &[u16], path: &[u16]) -> Vec<u16> {
    let below = |part: &[u16]| [site, &units(" \u{b7} "), part].concat();
    match group_by {
        GROUP_BY_PATH => {
            let mut segments = path.split(|&u| u == SLASH).filter(|s| !s.is_empty());
            return match (segments.next(), segments.next()) {
                (Some(first), Some(_)) => below(first),
                _ => Vec::new(),
            };
        }
        GROUP_BY_SUBDOMAIN => {
            let host = without_www(host);
            if host.len() > matched.len() + 1 {
                return below(&host[..host.len() - matched.len() - 1]);
            }
        }
        _ => {}
    }
    site.to_vec()
}

/// The part of a host that names it: "example" in "docs.example.com".
pub fn label(host: &[u16]) -> Vec<u16> {
    let parts: Vec<&[u16]> = host.split(|&u| u == DOT).collect();
    match parts.len() {
        0 | 1 => host.to_vec(),
        n => parts[n - 2].to_vec(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn hosts() {
        assert_eq!(normalize_host(&units("  HTTPS://WWW.Example.com/a/b ")), units("example.com"));
        assert!(host_matches(&units("a.example.com"), &units("example.com")));
        assert!(host_matches(&units("example.com"), &units("example.com")));
        assert!(!host_matches(&units("badexample.com"), &units("example.com")));
    }

    #[test]
    fn groups_and_labels() {
        let name = |by, host: &str, path: &str| {
            group_name(by, &units("S"), &units(host), &units("x.io"), &units(path))
        };
        assert_eq!(name(GROUP_BY_PATH, "x.io", "/me/repo"), units("S \u{b7} me"));
        assert_eq!(name(GROUP_BY_PATH, "x.io", "/me"), units(""));
        assert_eq!(name(GROUP_BY_SUBDOMAIN, "www.dev.x.io", ""), units("S \u{b7} dev"));
        assert_eq!(name(GROUP_BY_SUBDOMAIN, "x.io", ""), units("S"));
        assert_eq!(name(0, "x.io", "/a/b"), units("S"));
        assert_eq!(label(&units("docs.example.com")), units("example"));
        assert_eq!(label(&units("localhost")), units("localhost"));
    }
}
