"""Dockly web link validation engine.

Dockly starts this once per scan:  python -I -B dockly_linkcheck.py
stdin:   {"v": 1, "urls": [{"id", "url"}], "cache": {url: {"state", "status", "at"}}}
stdout:  {"v": 1, "ok": true, "results": [{"id", "url", "state", "status", "detail", "finalUrl", "at", "cached"}]}
    or   {"v": 1, "ok": false, "error": "text for the user"}

Only validates. It never changes Dockly's data: the C++ side decides what to clean, after the user approves.

States (defined in linkcheck_evidence.py; only CONFIRMED_BROKEN may be recommended for cleanup):
  VERIFIED_WORKING              2xx answered directly.
  REDIRECTED_TO_VALID_RESOURCE  2xx after redirects; the chain and final address are recorded.
  AUTHENTICATION_REQUIRED       401, or a redirect/page that is a sign-in page.
  ACCESS_RESTRICTED             403: the server refuses this client.
  TEMPORARY_FAILURE             429, 5xx, timeout, connection or DNS failure.
  POSSIBLY_MOVED                404/410 that is not confirmed (redirect chain, repeat check disagreed).
  UNVERIFIED                    Any other answer: not enough evidence.
  CONFIRMED_BROKEN              404/410 on two GETs spaced apart, domain still resolves, no redirect.
  INVALID_URL / SKIPPED         Malformed address; local address or time limit (no request sent).

Every result carries its evidence list (HTTP, DNS, repeat check, research), confidence, the redirect
chain and the recommended action. Research is recorded as not run: no search provider is configured,
so nothing is invented. Replacement addresses are only taken from official sources (none yet).

Standard library only.
"""

import ipaddress
import json
import os
import re
import socket
import ssl
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from urllib.parse import quote, urlsplit, urlunsplit

# -I drops the script folder from sys.path, so add it explicitly for the sibling module.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import linkcheck_evidence as ev  # noqa: E402

PROTOCOL = 1
CONFIRM_DELAY_S = 2.0    # a 404/410 must be repeated after this pause before it counts as confirmed
MAX_URLS = 2000
MAX_URL_LENGTH = 2048
TIMEOUT_S = 8.0          # per request
TIME_LIMIT_S = 240.0     # whole scan; URLs not reached in time are reported as skipped
SKIP_LOCAL = True        # never send requests to loopback/private addresses (tests switch it off)
WORKERS = 6              # parallel requests overall
PER_HOST = 2             # parallel requests to one host
MAX_REDIRECTS = 5
CACHE_TTL_S = 24 * 3600  # reuse of a definitive positive answer from an earlier scan
# Negative answers (including CONFIRMED_BROKEN) are never reused: they are always requested again.
CACHEABLE = ev.CACHEABLE
USER_AGENT = "Dockly link check/1.0"
MAX_DETAIL = 200

# State names are defined in linkcheck_evidence.py; re-exported for callers and tests.
VERIFIED_WORKING = ev.VERIFIED_WORKING
REDIRECTED_TO_VALID_RESOURCE = ev.REDIRECTED_TO_VALID_RESOURCE
AUTHENTICATION_REQUIRED = ev.AUTHENTICATION_REQUIRED
ACCESS_RESTRICTED = ev.ACCESS_RESTRICTED
TEMPORARY_FAILURE = ev.TEMPORARY_FAILURE
POSSIBLY_MOVED = ev.POSSIBLY_MOVED
UNVERIFIED = ev.UNVERIFIED
CONFIRMED_BROKEN = ev.CONFIRMED_BROKEN
INVALID_URL = ev.INVALID_URL
SKIPPED = ev.SKIPPED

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

class _RecordingRedirects(urllib.request.HTTPRedirectHandler):
    """Follows up to MAX_REDIRECTS redirects and records every address visited (per check)."""
    max_redirections = MAX_REDIRECTS
    max_repeats = MAX_REDIRECTS

    def __init__(self, chain):
        self.chain = chain

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        self.chain.append(urllib.parse.urljoin(req.full_url, newurl))
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def _opener(chain):
    return urllib.request.build_opener(_RecordingRedirects(chain),
                                       urllib.request.HTTPSHandler(context=ssl.create_default_context()))


_PASSWORD_FIELD = re.compile(rb'<input[^>]*type\s*=\s*["\']?password', re.IGNORECASE)
BODY_SNIFF_BYTES = 65536


def _request(url, method):
    """One GET/HEAD request on a fresh opener. Returns (status, final_url, detail, login_form, chain)."""
    chain = []
    req = urllib.request.Request(url, method=method, headers={"User-Agent": USER_AGENT, "Accept": "*/*"})
    try:
        with _opener(chain).open(req, timeout=TIMEOUT_S) as resp:
            login_form = False
            if method == "GET" and resp.status == 200:
                login_form = bool(_PASSWORD_FIELD.search(resp.read(BODY_SNIFF_BYTES)))
            return resp.status, resp.geturl(), "", login_form, chain
    except urllib.error.HTTPError as e:
        # HTTPError is also a response: its status code is the answer.
        return e.code, e.geturl() or url, (e.reason or "")[:MAX_DETAIL], False, chain
    except urllib.error.URLError as e:
        return 0, url, _reason(e.reason), False, chain
    except (socket.timeout, TimeoutError):
        return 0, url, "timed out", False, chain
    except (ssl.SSLError, OSError, ValueError) as e:
        return 0, url, _reason(e), False, chain


def _reason(reason):
    if isinstance(reason, (socket.timeout, TimeoutError)):
        return "timed out"
    if isinstance(reason, socket.gaierror):
        return "host name not found"
    if isinstance(reason, ssl.SSLError):
        return "secure connection failed"
    text = str(reason) or reason.__class__.__name__
    return text[:MAX_DETAIL]


def _http_evidence(url, status, final_url, detail, login_form):
    """Turn one HTTP answer into an Evidence item (outcome word, see linkcheck_evidence)."""
    if status == 0:
        return ev.Evidence("http", "temporary", detail or "no answer")
    if 200 <= status < 300:
        if final_url and final_url != url and looks_like_login(final_url) \
                and urlsplit(final_url).path != urlsplit(url).path:
            return ev.Evidence("http", "login", "redirected to a sign-in page")
        if login_form:
            return ev.Evidence("http", "login", "page shows a sign-in form")
        return ev.Evidence("http", "ok", "HTTP %d" % status)
    if status == 401:
        return ev.Evidence("http", "login", "HTTP 401")
    if status == 403:
        return ev.Evidence("http", "restricted", "HTTP 403")
    if status in (404, 410):
        return ev.Evidence("http", "gone", "HTTP %d" % status)
    if status == 429 or 500 <= status < 600:
        return ev.Evidence("http", "temporary", "HTTP %d" % status)
    return ev.Evidence("http", "unknown", "HTTP %d" % status)


def _dns_evidence(host):
    """Does the domain still resolve? Only a name that resolves counts as an active domain."""
    try:
        socket.getaddrinfo(host, None)
        return ev.Evidence("dns", "ok", "domain resolves")
    except socket.gaierror:
        return ev.Evidence("dns", "failed", "host name not found")
    except (OSError, UnicodeError, ValueError) as e:
        return ev.Evidence("dns", "failed", _reason(e))


def check_one(url, deadline):
    """Gather evidence for one well-formed URL. Returns (state, confidence, reason, evidence, chain, final_url, status).

    GET only (HEAD is not used: many servers refuse it while the page exists). A 404/410 is only
    confirmed by a second GET after CONFIRM_DELAY_S, plus a DNS check of the domain.
    The search/research method is recorded as not run: no search provider is configured.
    """
    if time.monotonic() > deadline:
        return ev.SKIPPED, "high", "not checked: time limit reached", [], [url], url, 0
    sent = request_url(url)
    status, final_url, detail, login_form, chain = _request(sent, "GET")
    chain_urls = [url] + [u for u in chain if u != url]
    if final_url == sent:  # answered directly: the only difference is the encoding we sent
        final_url = url
    evidence = [_http_evidence(url, status, final_url, detail, login_form)]
    if evidence[0]["outcome"] == "gone" or evidence[0]["outcome"] == "temporary":
        evidence.append(_dns_evidence(urlsplit(url).hostname or ""))
    if evidence[0]["outcome"] == "gone" and time.monotonic() < deadline:
        time.sleep(CONFIRM_DELAY_S)
        s2, f2, d2, l2, _ = _request(sent, "GET")
        evidence.append(dict(_http_evidence(url, s2, f2, d2, l2), method="http_confirm"))
    evidence.append(ev.Evidence("research", "not_run", "no search provider configured"))
    state, confidence, reason = ev.classify(evidence, chain_urls, final_url, url)
    return state, confidence, reason, evidence, chain_urls, final_url, status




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
            results[i] = dict(base, state=INVALID_URL, detail=problem, action=ev.ACTIONS[INVALID_URL],
                              confidence="high", evidence=[], redirectChain=[], replacement="")
            continue
        if SKIP_LOCAL and is_local(host):
            results[i] = dict(base, state=SKIPPED, detail="local address, not checked",
                              action=ev.ACTIONS[SKIPPED], confidence="high", evidence=[], redirectChain=[],
                              replacement="")
            continue
        known = cache.get(url)
        if isinstance(known, dict) and known.get("state") in CACHEABLE:
            age = now - float(known.get("at", 0))
            if 0 <= age < CACHE_TTL_S:
                results[i] = dict(base, state=known["state"], detail="checked earlier",
                                  status=int(known.get("status", 0)), cached=True,
                                  at=int(known.get("at", now)), action=ev.ACTIONS[known["state"]],
                                  confidence="high", evidence=[], redirectChain=[], replacement="")
                continue
        pending.setdefault(url, []).append(i)
        jobs[url] = host

    if pending:
        limiter = _HostLimiter()
        def task(url):
            sem = limiter.get(jobs[url])
            with sem:
                return check_one(url, deadline)

        with ThreadPoolExecutor(max_workers=WORKERS) as pool:
            futures = {url: pool.submit(task, url) for url in pending}
            for url, indexes in pending.items():
                try:
                    state, confidence, reason, evidence, chain, final_url, status = futures[url].result()
                except Exception as e:  # a bug must not lose the other results
                    state, confidence, reason, evidence, chain, final_url, status = (
                        ev.UNVERIFIED, "low", "internal error: " + _clean(e), [], [url], url, 0)
                for i in indexes:
                    results[i] = {"id": str(urls[i].get("id", "")), "url": url,
                                  "state": state, "status": status, "detail": _clean(reason),
                                  "confidence": confidence, "evidence": evidence,
                                  "redirectChain": chain if len(chain) > 1 else [],
                                  "finalUrl": final_url if final_url != url else "",
                                  "replacement": "", "action": ev.ACTIONS[state],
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
