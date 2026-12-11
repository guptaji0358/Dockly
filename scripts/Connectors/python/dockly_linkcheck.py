"""Dockly web link validation engine.

Dockly starts this once per scan:  python -I -B dockly_linkcheck.py
stdin:   {"v": 1, "urls": [{"id", "url"}], "cache": {url: {"state", "status", "at"}}}
stdout:  {"v": 1, "ok": true, "results": [{"id", "url", "state", "status", "detail", "finalUrl", "at", "cached"}]}
    or   {"v": 1, "ok": false, "error": "text for the user"}

Only validates. It never changes Dockly's data: the C++ side decides what to clean, after the user approves.

States (only BROKEN may be recommended for cleanup):
  WORKING                 2xx answered directly.
  REDIRECTED              2xx after a redirect to another address (finalUrl is set).
  REQUIRES_AUTHENTICATION 401, or a redirect that ends on a sign-in page. The page may work in the user's browser.
  ACCESS_RESTRICTED       403: the server refuses this client. The page may still exist.
  BROKEN                  404 or 410, confirmed by a GET request. The only cleanable state.
  TEMPORARY_FAILURE       429, 5xx, timeout, DNS or connection failure.
  UNKNOWN                 Any other answer, or an unfollowed redirect: not enough evidence.
  INVALID_URL             Malformed address or unsupported scheme (no request sent).
  SKIPPED                 Local/private address, or not checked because the time limit ran out.

Standard library only.
"""

import ipaddress
import json
import re
import socket
import ssl
import sys
import threading
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from urllib.parse import quote, urlsplit, urlunsplit

PROTOCOL = 1
MAX_URLS = 2000
MAX_URL_LENGTH = 2048
TIMEOUT_S = 8.0          # per request
TIME_LIMIT_S = 240.0     # whole scan; URLs not reached in time are reported as skipped
SKIP_LOCAL = True        # never send requests to loopback/private addresses (tests switch it off)
WORKERS = 6              # parallel requests overall
PER_HOST = 2             # parallel requests to one host
MAX_REDIRECTS = 5
CACHE_TTL_S = 24 * 3600  # reuse of a definitive answer from an earlier scan
# Only answers that cannot go stale in a harmful way are reused. BROKEN is never reused:
# a page that was gone yesterday may be back today, so it is always requested again.
CACHEABLE = {"WORKING", "REDIRECTED", "INVALID_URL"}
USER_AGENT = "Dockly link check/1.0"
MAX_DETAIL = 200

WORKING = "WORKING"
REDIRECTED = "REDIRECTED"
REQUIRES_AUTHENTICATION = "REQUIRES_AUTHENTICATION"
ACCESS_RESTRICTED = "ACCESS_RESTRICTED"
BROKEN = "BROKEN"
TEMPORARY_FAILURE = "TEMPORARY_FAILURE"
UNKNOWN = "UNKNOWN"
INVALID_URL = "INVALID_URL"
SKIPPED = "SKIPPED"

_HOST_LABEL = re.compile(r"^(?!-)[A-Za-z0-9_-]{1,63}(?<!-)$")  # underscores occur in real host names
_CONTROL = re.compile(r"[\x00-\x1f\x7f]")                      # never valid anywhere in an address
_HOST_PART_BAD = re.compile(r"[\x00-\x20\x7f]")                # no spaces inside the host part
_PATH_SAFE = "/%:@!$&'()*+,;=-._~"
_QUERY_SAFE = "%:@!$&'()*+,;=-._~/?"
_LOGIN_WORDS = ("login", "signin", "sign-in", "sign_in", "sso", "oauth", "authenticate", "auth", "accounts")
_LOGIN_HOSTS = ("login.", "sso.", "auth.", "accounts.", "signin.")


class ScanError(Exception):
    """The message is shown to the user."""


# ---------------------------------------------------------------------------
# Format validation (pure, no network)
# ---------------------------------------------------------------------------

def _ascii_host(host):
    """The host name in ASCII form (international names become punycode), or None if impossible."""
    try:
        return host.rstrip(".").encode("idna").decode("ascii").lower()
    except UnicodeError:
        return None


def validate_format(url):
    """Return (problem, None) when malformed, or (None, host) when the format is fine.

    Browsers accept spaces, non-ASCII characters and underscores in addresses, so those are
    valid here too (the path and query are percent-encoded before a request is sent).
    """
    if not isinstance(url, str) or not url:
        return "empty address", None
    if len(url) > MAX_URL_LENGTH:
        return "address is too long", None
    if _CONTROL.search(url):
        return "address contains control characters", None
    try:
        parts = urlsplit(url)
        port = parts.port  # raises ValueError for a bad port
    except ValueError:
        return "address cannot be parsed", None
    if parts.scheme.lower() not in ("http", "https"):
        return "only http and https addresses can be checked", None
    if _HOST_PART_BAD.search(parts.netloc):
        return "host name contains spaces", None
    host = parts.hostname or ""
    if not host:
        return "address has no host name", None
    if port is not None and not (0 < port < 65536):
        return "port number is out of range", None
    try:
        ipaddress.ip_address(host)
        return None, host.lower()
    except ValueError:
        pass
    ascii_host = _ascii_host(host)
    if ascii_host is None or len(ascii_host) > 253:
        return "host name is malformed", None
    if not all(_HOST_LABEL.match(label) for label in ascii_host.split(".")):
        return "host name is malformed", None
    return None, ascii_host


def request_url(url):
    """The address as sent over the network: ASCII host, percent-encoded path and query, no fragment."""
    parts = urlsplit(url)
    _, host = validate_format(url)
    netloc = parts.netloc
    if host and parts.hostname and host != parts.hostname:
        netloc = re.sub(re.escape(parts.hostname), host, netloc, flags=re.IGNORECASE)
    path = quote(parts.path, safe=_PATH_SAFE)
    query = quote(parts.query, safe=_QUERY_SAFE)
    return urlunsplit((parts.scheme, netloc, path, query, ""))


def is_local(host):
    """Loopback, private and link-local addresses are never sent over the network by this check."""
    if host == "localhost" or host.endswith(".localhost") or host.endswith(".local"):
        return True
    try:
        ip = ipaddress.ip_address(host)
    except ValueError:
        return False
    return ip.is_loopback or ip.is_private or ip.is_link_local or ip.is_unspecified


def looks_like_login(url):
    """True when an address points at a sign-in page (by host or path words)."""
    parts = urlsplit(url)
    host = (parts.hostname or "").lower()
    path = (parts.path or "").lower()
    query = (parts.query or "").lower()
    if host.startswith(_LOGIN_HOSTS):
        return True
    return any(w in path for w in _LOGIN_WORDS) or "returnurl=" in query or "redirect_uri=" in query


# ---------------------------------------------------------------------------
# Network checks
# ---------------------------------------------------------------------------

class _LimitedRedirects(urllib.request.HTTPRedirectHandler):
    max_redirections = MAX_REDIRECTS
    max_repeats = MAX_REDIRECTS


def _opener():
    return urllib.request.build_opener(_LimitedRedirects, urllib.request.HTTPSHandler(context=ssl.create_default_context()))


_PASSWORD_FIELD = re.compile(rb'<input[^>]*type\s*=\s*["\']?password', re.IGNORECASE)
BODY_SNIFF_BYTES = 65536


def _request(opener, url, method):
    """One request. Returns (status, final_url, detail, login_form).

    login_form is True when a GET answer is a page with a password field (a sign-in form).
    """
    req = urllib.request.Request(url, method=method, headers={"User-Agent": USER_AGENT,
                                                              "Accept": "*/*"})
    try:
        with opener.open(req, timeout=TIMEOUT_S) as resp:
            login_form = False
            if method == "GET" and resp.status == 200:
                login_form = bool(_PASSWORD_FIELD.search(resp.read(BODY_SNIFF_BYTES)))
            return resp.status, resp.geturl(), "", login_form
    except urllib.error.HTTPError as e:
        # HTTPError is also a response: its status code is the answer.
        return e.code, url, (e.reason or "")[:MAX_DETAIL], False
    except urllib.error.URLError as e:
        return 0, url, _reason(e.reason), False
    except (socket.timeout, TimeoutError):
        return 0, url, "timed out", False
    except (ssl.SSLError, OSError, ValueError) as e:
        return 0, url, _reason(e), False


def _reason(reason):
    if isinstance(reason, (socket.timeout, TimeoutError)):
        return "timed out"
    if isinstance(reason, socket.gaierror):
        return "host name not found"
    if isinstance(reason, ssl.SSLError):
        return "secure connection failed"
    text = str(reason) or reason.__class__.__name__
    return text[:MAX_DETAIL]


def _classify(url, status, final_url, detail, login_form=False):
    """Map one answer to (state, detail). final_url is where the answer came from."""
    if status == 0:
        return TEMPORARY_FAILURE, detail or "no answer"
    if 200 <= status < 300:
        if final_url and final_url != url:
            if looks_like_login(final_url) and urlsplit(final_url).path != urlsplit(url).path:
                return REQUIRES_AUTHENTICATION, "redirected to a sign-in page"
            if login_form:
                return REQUIRES_AUTHENTICATION, "sign-in form after redirect"
            return REDIRECTED, "HTTP %d after redirect" % status
        if login_form:
            return REQUIRES_AUTHENTICATION, "page shows a sign-in form"
        return WORKING, "HTTP %d" % status
    if status == 401:
        return REQUIRES_AUTHENTICATION, "HTTP 401"
    if status == 403:
        return ACCESS_RESTRICTED, "HTTP 403"
    if status in (404, 410):
        return BROKEN, "HTTP %d" % status
    if status == 429 or 500 <= status < 600:
        return TEMPORARY_FAILURE, "HTTP %d" % status
    if 300 <= status < 400:
        return UNKNOWN, "HTTP %d redirect was not followed" % status
    return UNKNOWN, "HTTP %d" % status


def check_one(url, opener, deadline):
    """Check one well-formed URL with GET only.

    HEAD is not used: a 200 to HEAD says nothing about a sign-in form, and many servers refuse
    HEAD while the page exists. Returns (state, detail, final_url, status).
    BROKEN is only ever returned from a GET answer.
    """
    if time.monotonic() > deadline:
        return SKIPPED, "not checked: time limit reached", url, 0
    sent = request_url(url)
    status, final_url, detail, login_form = _request(opener, sent, "GET")
    if final_url == sent:  # answered directly: the only difference is the encoding we sent
        final_url = url
    state, text = _classify(url, status, final_url, detail, login_form)
    return state, text, final_url, status


# ---------------------------------------------------------------------------
# Scan
# ---------------------------------------------------------------------------

class _HostLimiter:
    def __init__(self):
        self._lock = threading.Lock()
        self._sems = {}

    def get(self, host):
        with self._lock:
            if host not in self._sems:
                self._sems[host] = threading.BoundedSemaphore(PER_HOST)
            return self._sems[host]


def _clean(text):
    return str(text)[:MAX_DETAIL]


def scan(urls, cache=None, now=None):
    """Validate a list of {id, url}. Returns the result list (same order as input).

    cache maps url -> {state, status, at}. Only CACHEABLE states younger than CACHE_TTL_S are reused.
    """
    if len(urls) > MAX_URLS:
        raise ScanError("Too many web links for one check (%d, the limit is %d)." % (len(urls), MAX_URLS))
    cache = cache or {}
    now = time.time() if now is None else now
    deadline = time.monotonic() + TIME_LIMIT_S
    results = [None] * len(urls)
    pending = {}  # url -> [indexes]
    jobs = {}     # url -> host

    for i, entry in enumerate(urls):
        item_id = str(entry.get("id", ""))
        url = entry.get("url", "")
        problem, host = validate_format(url)
        base = {"id": item_id, "url": url if isinstance(url, str) else "", "finalUrl": "", "status": 0,
                "at": int(now), "cached": False}
        if problem:
            results[i] = dict(base, state=INVALID_URL, detail=problem)
            continue
        if SKIP_LOCAL and is_local(host):
            results[i] = dict(base, state=SKIPPED, detail="local address, not checked")
            continue
        known = cache.get(url)
        if isinstance(known, dict) and known.get("state") in CACHEABLE:
            age = now - float(known.get("at", 0))
            if 0 <= age < CACHE_TTL_S:
                results[i] = dict(base, state=known["state"], detail="checked earlier",
                                  status=int(known.get("status", 0)), cached=True,
                                  at=int(known.get("at", now)))
                continue
        pending.setdefault(url, []).append(i)
        jobs[url] = host

    if pending:
        limiter = _HostLimiter()
        opener = _opener()

        def task(url):
            sem = limiter.get(jobs[url])
            with sem:
                return check_one(url, opener, deadline)

        with ThreadPoolExecutor(max_workers=WORKERS) as pool:
            futures = {url: pool.submit(task, url) for url in pending}
            for url, indexes in pending.items():
                try:
                    state, text, final_url, status = futures[url].result()
                except Exception as e:  # a bug must not lose the other results
                    state, text, final_url, status = TEMPORARY_FAILURE, _clean(e), url, 0
                for i in indexes:
                    results[i] = {"id": str(urls[i].get("id", "")), "url": url,
                                  "state": state, "status": status, "detail": _clean(text),
                                  "finalUrl": final_url if final_url != url else "",
                                  "at": int(now), "cached": False}

    return results


def _read_request(raw):
    data = json.loads(raw)
    if not isinstance(data, dict) or data.get("v") != PROTOCOL:
        raise ScanError("The link check received a request it does not understand.")
    urls = data.get("urls")
    if not isinstance(urls, list):
        raise ScanError("The link check received no list of links.")
    cache = data.get("cache")
    return urls, cache if isinstance(cache, dict) else {}


def main():
    try:
        urls, cache = _read_request(sys.stdin.read(4 * 1024 * 1024))
        results = scan(urls, cache)
        out = {"v": PROTOCOL, "ok": True, "results": results}
    except ScanError as e:
        out = {"v": PROTOCOL, "ok": False, "error": str(e)}
    except (ValueError, TypeError):
        out = {"v": PROTOCOL, "ok": False, "error": "The link check could not read its request."}
    sys.stdout.write(json.dumps(out, ensure_ascii=False))
    sys.stdout.flush()


if __name__ == "__main__":
    main()
