//! The browser bridge's request framing and access checks (were in scripts/src/connectors.cpp).
//! Any local program can send these bytes. C++ keeps the socket, the limits on clients and time,
//! the HMAC proof, the JSON and every answer text. Offsets point into the caller's buffer.

use std::slice;

use crate::ffi;

/// Largest request, and largest declared body.
pub const MAX_REQUEST: usize = 256 * 1024;

pub const WAIT: u32 = 0;
pub const TOO_LARGE: u32 = 1;
pub const BAD_LENGTH: u32 = 2;
pub const BAD_HOST: u32 = 3;
pub const PREFLIGHT: u32 = 4;
pub const HELLO: u32 = 5;
pub const BAD_NONCE: u32 = 6;
pub const UNAUTHORIZED: u32 = 7;
pub const PING: u32 = 8;
pub const MATCH: u32 = 9;
pub const SITE: u32 = 10;
pub const ADD: u32 = 11;
pub const NOT_FOUND: u32 = 12;

const HELLO_PREFIX: &[u8] = b"/hello?nonce=";

/// Mirrors `dn_bridge_request` in the header.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq, Eq)]
pub struct Request {
    pub struct_size: u32,
    /// `WAIT` .. `NOT_FOUND`.
    pub action: u32,
    pub body_start: u32,
    pub body_len: u32,
    /// Set for `HELLO` only.
    pub nonce_start: u32,
    pub nonce_len: u32,
    /// Set only for a browser extension's origin: nobody else gets CORS headers.
    pub origin_start: u32,
    pub origin_len: u32,
}

// SAFETY: repr(C), integers only, size first.
unsafe impl ffi::OutStruct for Request {
    fn set_struct_size(&mut self, size: u32) {
        self.struct_size = size;
    }
}

/// A part of the request: where it starts in the buffer, and its bytes.
#[derive(Clone, Copy, Default)]
struct Part<'a> {
    start: usize,
    bytes: &'a [u8],
}

fn is_space(b: u8) -> bool {
    matches!(b, b' ' | b'\t'..=b'\r')
}

fn trimmed(p: Part<'_>) -> Part<'_> {
    let Some(first) = p.bytes.iter().position(|&b| !is_space(b)) else {
        return Part { start: p.start, bytes: &[] };
    };
    let last = p.bytes.iter().rposition(|&b| !is_space(b)).unwrap_or(first);
    Part { start: p.start + first, bytes: &p.bytes[first..=last] }
}

fn split(p: Part<'_>, by: u8) -> impl Iterator<Item = Part<'_>> {
    let mut at = p.start;
    p.bytes.split(move |&b| b == by).map(move |bytes| {
        let part = Part { start: at, bytes };
        at += bytes.len() + 1;
        part
    })
}

/// A decimal number with an optional sign and surrounding white space.
fn number(text: &[u8]) -> Option<i64> {
    let text = trimmed(Part { start: 0, bytes: text }).bytes;
    std::str::from_utf8(text).ok()?.parse().ok()
}

/// Compares without stopping at the first different byte, so timing does not reveal the token.
fn same_secret(given: &[u8], expected: &[u8]) -> bool {
    given.len() == expected.len() && given.iter().zip(expected).fold(0u8, |acc, (a, b)| acc | (a ^ b)) == 0
}

/// DNS-rebinding guard: the Host header must name the loopback address exactly (a port may follow).
fn loopback_host(host: &[u8]) -> bool {
    let (name, port) = match host.iter().position(|&b| b == b':') {
        Some(colon) => (&host[..colon], Some(&host[colon + 1..])),
        None => (host, None),
    };
    let port_ok = port.is_none_or(|p| number(p).is_some_and(|n| (0..=65535).contains(&n) && !p.contains(&b'-')));
    port_ok && (name.eq_ignore_ascii_case(b"127.0.0.1") || name.eq_ignore_ascii_case(b"localhost"))
}

fn valid_nonce(nonce: &[u8]) -> bool {
    (16..=64).contains(&nonce.len()) && nonce.iter().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
}

/// What to do with the bytes received so far. `token` is the pairing token.
pub fn read_request(buf: &[u8], token: &[u8]) -> Request {
    let mut out = Request::default();
    let verdict = |mut out: Request, action: u32| {
        out.action = action;
        out
    };
    if buf.len() > MAX_REQUEST {
        return verdict(out, TOO_LARGE);
    }
    let Some(head_end) = buf.windows(4).position(|w| w == b"\r\n\r\n") else {
        return verdict(out, WAIT);
    };

    let mut lines = split(Part { start: 0, bytes: &buf[..head_end] }, b'\n');
    let mut words = split(trimmed(lines.next().unwrap_or_default()), b' ');
    let method = words.next().unwrap_or_default().bytes;
    let path = words.next().unwrap_or_default();

    // a repeated header counts as its last value
    let (mut length, mut host, mut origin, mut auth) = (None, Part::default(), Part::default(), Part::default());
    for line in lines {
        let Some(colon) = line.bytes.iter().position(|&b| b == b':').filter(|&c| c > 0) else {
            continue;
        };
        let name = trimmed(Part { start: line.start, bytes: &line.bytes[..colon] }).bytes;
        let value = trimmed(Part { start: line.start + colon + 1, bytes: &line.bytes[colon + 1..] });
        if name.eq_ignore_ascii_case(b"content-length") {
            length = Some(value.bytes);
        } else if name.eq_ignore_ascii_case(b"host") {
            host = value;
        } else if name.eq_ignore_ascii_case(b"origin") {
            origin = value;
        } else if name.eq_ignore_ascii_case(b"authorization") {
            auth = value;
        }
    }

    let length = match length.map_or(Some(0), number) {
        Some(n) if (0..=MAX_REQUEST as i64).contains(&n) => n as usize,
        _ => return verdict(out, BAD_LENGTH),
    };
    let body_start = head_end + 4;
    if buf.len() < body_start + length {
        return verdict(out, WAIT); // body still arriving
    }
    out.body_start = body_start as u32;
    out.body_len = length as u32;

    if !loopback_host(host.bytes) {
        return verdict(out, BAD_HOST);
    }
    if origin.bytes.starts_with(b"chrome-extension://") || origin.bytes.starts_with(b"moz-extension://") {
        out.origin_start = origin.start as u32;
        out.origin_len = origin.bytes.len() as u32;
    }
    if method == b"OPTIONS" {
        return verdict(out, PREFLIGHT);
    }
    // The only request answered without the token: the answer proves Dockly holds it.
    if method == b"GET" && path.bytes.starts_with(HELLO_PREFIX) {
        let nonce = &path.bytes[HELLO_PREFIX.len()..];
        if !valid_nonce(nonce) {
            return verdict(out, BAD_NONCE);
        }
        out.nonce_start = (path.start + HELLO_PREFIX.len()) as u32;
        out.nonce_len = nonce.len() as u32;
        return verdict(out, HELLO);
    }
    let paired = auth.bytes.strip_prefix(b"Bearer ").is_some_and(|given| same_secret(given, token));
    if !paired {
        return verdict(out, UNAUTHORIZED);
    }
    let action = match (method, path.bytes) {
        (b"GET", b"/ping") => PING,
        (b"POST", b"/match") => MATCH,
        (b"POST", b"/site") => SITE,
        (b"POST", b"/add") => ADD,
        _ => NOT_FOUND,
    };
    verdict(out, action)
}

/// # Safety
/// `data` and `token` are null only when their length is 0, otherwise they hold that many bytes.
/// `out` is null, or points to a writable object of at least `out->struct_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn dn_bridge_read(
    data: *const u8,
    len: u32,
    token: *const u8,
    token_len: u32,
    out: *mut Request,
) -> i32 {
    ffi::guard(|| {
        if (data.is_null() && len != 0) || (token.is_null() && token_len != 0) {
            return ffi::ERR_ARG;
        }
        // SAFETY: non-null when the length is non-zero, `len` bytes by the caller's promise.
        let buf: &[u8] = if len == 0 { &[] } else { unsafe { slice::from_raw_parts(data, len as usize) } };
        // SAFETY: as above.
        let token: &[u8] =
            if token_len == 0 { &[] } else { unsafe { slice::from_raw_parts(token, token_len as usize) } };
        // SAFETY: the caller's promise is what `write_out` requires.
        unsafe { ffi::write_out(out, || Ok(read_request(buf, token))) }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    const TOKEN: &[u8] = b"0123456789abcdef0123456789abcdef";

    fn request(line: &str, headers: &str, body: &str) -> Vec<u8> {
        format!("{line}\r\n{headers}Content-Length: {}\r\n\r\n{body}", body.len()).into_bytes()
    }

    fn action(raw: &[u8]) -> u32 {
        read_request(raw, TOKEN).action
    }

    const HOST: &str = "Host: 127.0.0.1:47821\r\n";

    fn paired() -> String {
        format!("{HOST}Authorization: Bearer {}\r\n", std::str::from_utf8(TOKEN).unwrap())
    }

    #[test]
    fn framing_waits_and_limits() {
        assert_eq!(action(b""), WAIT);
        assert_eq!(action(b"GET /ping HTTP/1.1\r\n"), WAIT);
        assert_eq!(action(b"POST /add HTTP/1.1\r\nContent-Length: 5\r\n\r\nab"), WAIT);
        for bad in ["x", "-1", "262145", "99999999999999999999", ""] {
            let raw = format!("POST /add HTTP/1.1\r\nContent-Length: {bad}\r\n\r\n");
            assert_eq!(action(raw.as_bytes()), BAD_LENGTH, "{bad}");
        }
        assert_eq!(action(&vec![b'a'; MAX_REQUEST + 1]), TOO_LARGE);
        assert_eq!(action(&vec![b'a'; MAX_REQUEST]), WAIT);
    }

    #[test]
    fn host_must_be_loopback() {
        for host in ["127.0.0.1", "LOCALHOST:80", "localhost:65535"] {
            assert!(loopback_host(host.as_bytes()), "{host}");
        }
        for host in ["", "evil.example", "127.0.0.1.evil", "localhost:65536", "localhost:", "localhost:-0", "[::1]"] {
            assert!(!loopback_host(host.as_bytes()), "{host}");
        }
    }

    #[test]
    fn only_the_token_opens_the_routes() {
        let routes = [
            ("GET /ping", PING),
            ("POST /match", MATCH),
            ("POST /site", SITE),
            ("POST /add", ADD),
            ("GET /add", NOT_FOUND),
        ];
        for (line, expected) in routes {
            let line = format!("{line} HTTP/1.1");
            assert_eq!(action(&request(&line, &paired(), "{}")), expected);
            assert_eq!(action(&request(&line, HOST, "{}")), UNAUTHORIZED);
            let wrong = format!("{HOST}Authorization: Bearer nope\r\n");
            assert_eq!(action(&request(&line, &wrong, "{}")), UNAUTHORIZED);
        }
        assert!(!same_secret(b"ab", b"ac"));
        assert!(!same_secret(b"a", b"ab"));
    }

    #[test]
    fn hello_needs_no_token_but_a_hex_nonce() {
        let raw = request("GET /hello?nonce=00112233445566aa HTTP/1.1", HOST, "");
        let r = read_request(&raw, TOKEN);
        assert_eq!(r.action, HELLO);
        let start = r.nonce_start as usize;
        assert_eq!(&raw[start..start + r.nonce_len as usize], b"00112233445566aa");
        for bad in ["xyz", "0011", "00112233445566AA"] {
            let raw = request(&format!("GET /hello?nonce={bad} HTTP/1.1"), HOST, "");
            assert_eq!(action(&raw), BAD_NONCE);
        }
    }

    #[test]
    fn only_extensions_get_their_origin_back() {
        for (origin, kept) in [("chrome-extension://abc", true), ("moz-extension://x", true), ("https://evil", false)] {
            let raw = request("OPTIONS /add HTTP/1.1", &format!("{HOST}Origin:  {origin} \r\n"), "");
            let r = read_request(&raw, TOKEN);
            assert_eq!(r.action, PREFLIGHT);
            let start = r.origin_start as usize;
            let got = &raw[start..start + r.origin_len as usize];
            assert_eq!(got, if kept { origin.as_bytes() } else { b"" });
        }
    }

    #[test]
    fn body_is_the_declared_slice() {
        let mut raw = request("POST /add HTTP/1.1", &paired(), "{\"a\":1}");
        raw.extend_from_slice(b"trailing");
        let r = read_request(&raw, TOKEN);
        let start = r.body_start as usize;
        assert_eq!(&raw[start..start + r.body_len as usize], b"{\"a\":1}");
    }
}
