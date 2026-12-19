"""Evidence aggregation and classification for web link checks (stdlib only, no network).

Each verification method produces an Evidence item. No single method decides the final state:
classify() combines all of them. Rules:
  * A failed request is never proof of a missing resource (DNS, timeout, 403, 429, 5xx, 401).
  * CONFIRMED_BROKEN needs: two GET answers of 404/410 spaced apart, the domain still resolving,
    and no redirect that could lead to a working page.
  * Search results are evidence only; they never set a state on their own.
  * Replacement URLs are reported only when an official source states them. None are invented.
"""

from urllib.parse import urlsplit

VERIFIED_WORKING = "VERIFIED_WORKING"
REDIRECTED_TO_VALID_RESOURCE = "REDIRECTED_TO_VALID_RESOURCE"
AUTHENTICATION_REQUIRED = "AUTHENTICATION_REQUIRED"
ACCESS_RESTRICTED = "ACCESS_RESTRICTED"
TEMPORARY_FAILURE = "TEMPORARY_FAILURE"
POSSIBLY_MOVED = "POSSIBLY_MOVED"
UNVERIFIED = "UNVERIFIED"
CONFIRMED_BROKEN = "CONFIRMED_BROKEN"
INVALID_URL = "INVALID_URL"
SKIPPED = "SKIPPED"

STATES = (VERIFIED_WORKING, REDIRECTED_TO_VALID_RESOURCE, AUTHENTICATION_REQUIRED, ACCESS_RESTRICTED,
          TEMPORARY_FAILURE, POSSIBLY_MOVED, UNVERIFIED, CONFIRMED_BROKEN, INVALID_URL, SKIPPED)

# Only this state may be recommended for removal, and only after the user approves.
CLEANABLE = frozenset([CONFIRMED_BROKEN])
# Answers that may be reused from the cache on a later scan. Never a negative answer.
CACHEABLE = frozenset([VERIFIED_WORKING, REDIRECTED_TO_VALID_RESOURCE, INVALID_URL])

# Recommended action per state, shown to the user.
ACTIONS = {
    VERIFIED_WORKING: "Keep. The link works.",
    REDIRECTED_TO_VALID_RESOURCE: "Keep. Consider updating the saved address to the final destination.",
    AUTHENTICATION_REQUIRED: "Keep. The page needs a sign-in; open it in your browser to verify.",
    ACCESS_RESTRICTED: "Keep. The server refuses this client; open it in your browser to verify.",
    TEMPORARY_FAILURE: "Keep. The site did not answer properly; try the check again later.",
    POSSIBLY_MOVED: "Keep for manual review. The page may have moved; search for the current address.",
    UNVERIFIED: "Keep for manual review. The evidence is not enough to decide.",
    CONFIRMED_BROKEN: "Can be removed after your approval. Two checks found the page gone.",
    INVALID_URL: "Keep for manual review. The saved address is malformed.",
    SKIPPED: "Keep. The address was not checked.",
}


class Evidence(dict):
    """One verification result: {"method", "outcome", "detail"}. outcome is a short word such as
    "ok", "gone", "restricted", "failed", "login", "not_run"."""

    def __init__(self, method, outcome, detail=""):
        super().__init__(method=method, outcome=outcome, detail=str(detail)[:200])


def host_of(url):
    return (urlsplit(url).hostname or "").lower()


def classify(evidence, redirect_chain, final_url, original_url):
    """Combine the evidence into (state, confidence, reason).

    evidence: list of Evidence from the HTTP, DNS and research methods.
    redirect_chain: list of URLs visited (original first) — empty when none.
    Returns confidence "high" | "medium" | "low".
    """
    by = {e["method"]: e for e in evidence}
    http = by.get("http", {})
    dns = by.get("dns", {})
    second = by.get("http_confirm", {})
    outcome = http.get("outcome", "not_run")
    domain_ok = dns.get("outcome") == "ok"

    if outcome == "ok":
        if len(redirect_chain) > 1 or (final_url and final_url != original_url):
            return REDIRECTED_TO_VALID_RESOURCE, "high", "final page answered 2xx after redirect"
        return VERIFIED_WORKING, "high", "answered 2xx directly"
    if outcome == "login":
        return AUTHENTICATION_REQUIRED, "high", http.get("detail", "sign-in required")
    if outcome == "restricted":
        return ACCESS_RESTRICTED, "medium", "server refused this client (403)"
    if outcome == "temporary":
        return TEMPORARY_FAILURE, "medium", http.get("detail", "temporary failure")
    if outcome == "unknown":
        return UNVERIFIED, "low", http.get("detail", "unexpected answer")
    if outcome == "gone":
        if not domain_ok:
            return TEMPORARY_FAILURE, "low", "domain did not resolve; the page may not be gone"
        if len(redirect_chain) > 1:
            return POSSIBLY_MOVED, "medium", "redirect chain ends in a missing page"
        if second.get("outcome") != "gone":
            return POSSIBLY_MOVED, "low", "first answer was missing; the repeat check disagreed"
        return CONFIRMED_BROKEN, "high", "two checks answered %s, domain active" % http.get("detail", "404")
    return UNVERIFIED, "low", "no usable evidence"


def replacement_from(research):
    """Only an official, stated replacement URL is ever returned. Empty string otherwise."""
    for item in research or []:
        if item.get("official") and item.get("replacement"):
            return item["replacement"]
    return ""
