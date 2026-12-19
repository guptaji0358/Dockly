"""Tests for scripts/Connectors/python/dockly_linkcheck.py (stdlib only).

Run:  python -I -B scripts/Tests/linkcheck_test.py
Uses a local HTTP server on 127.0.0.1 with one route per scenario. Exit code 0 = all passed.
Only BROKEN may be recommended for cleanup, so these tests pin down which answers may ever reach BROKEN.
"""

import os
import sys
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "Connectors", "python"))

import dockly_linkcheck as lc  # noqa: E402

HITS = {}
FLIP = {"count": 0}  # /flip answers 404 on its first request, 200 afterwards (page restored)

LOGIN_PAGE = b'<html><form><input type="password" name="pw"></form></html>'


class Handler(BaseHTTPRequestHandler):
    routes = {
        "/ok": 200, "/missing": 404, "/gone": 410, "/forbidden": 403, "/unauth": 401,
        "/broken": 500, "/rate": 429, "/teapot": 418, "/my%20file": 200,
    }
    redirects = {
        "/redir": "/ok",                 # one redirect to a working page
        "/chain1": "/chain2", "/chain2": "/chain3", "/chain3": "/ok",   # multiple redirects
        "/login-redirect": "/signin",    # redirect to a sign-in page
        "/signin": None,                 # the sign-in page itself (200 with a password form)
        "/xdomain": None,                # set in setUpClass: redirect to another host name
    }

    def _answer(self, head):
        path = self.path.split("?")[0]
        HITS[path] = HITS.get(path, 0) + 1
        if path in self.redirects and self.redirects[path] is not None:
            self.send_response(301)
            self.send_header("Location", self.redirects[path])
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/nohead":
            code = 404 if head else 200  # some servers refuse HEAD but serve GET
        elif path == "/flip":
            code = 404 if FLIP["count"] == 0 else 200
            FLIP["count"] += 1
        elif path == "/slow":
            time.sleep(lc.TIMEOUT_S + 1)
            code = 200
        elif path in ("/signin", "/form"):  # /form: a sign-in page served directly with HTTP 200
            body = LOGIN_PAGE
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if not head:
                self.wfile.write(body)
            return
        else:
            code = self.routes.get(path, 404)
        self.send_response(code)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_HEAD(self):
        self._answer(True)

    def do_GET(self):
        self._answer(False)

    def log_message(self, *args):
        pass


class LinkCheckTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        lc.SKIP_LOCAL = False  # the test server is on loopback
        cls.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        cls.server.daemon_threads = True
        cls.base = "http://localhost:%d" % cls.server.server_address[1]
        # A different host name (127.0.0.1 vs localhost) is a different domain for redirect checks.
        Handler.redirects["/xdomain"] = "http://127.0.0.1:%d/ok" % cls.server.server_address[1]
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        lc.SKIP_LOCAL = True

    def check(self, path, cache=None):
        return lc.scan([{"id": "x", "url": self.base + path}], cache)[0]

    # --- scenarios from the bug report -------------------------------------------------

    def test_01_login_required_in_edge_is_not_broken(self):
        # Works in Chrome (signed in), but a signed-out client gets 401 or a sign-in redirect.
        for path in ["/unauth", "/login-redirect"]:
            with self.subTest(path=path):
                self.assertEqual(self.check(path)["state"], lc.AUTHENTICATION_REQUIRED)

    def test_02_redirect_to_authentication_page_is_not_broken(self):
        r = self.check("/login-redirect")
        self.assertEqual(r["state"], lc.AUTHENTICATION_REQUIRED)
        self.assertNotEqual(r["state"], lc.CONFIRMED_BROKEN)

    def test_03_http_403_with_existing_resource_is_access_restricted(self):
        self.assertEqual(self.check("/forbidden")["state"], lc.ACCESS_RESTRICTED)

    def test_04_http_401_with_existing_resource_is_requires_authentication(self):
        self.assertEqual(self.check("/unauth")["state"], lc.AUTHENTICATION_REQUIRED)

    def test_05_valid_url_200_is_working(self):
        r = self.check("/ok")
        self.assertEqual(r["state"], lc.VERIFIED_WORKING)
        self.assertEqual(r["finalUrl"], "")

    def test_13_http_200_sign_in_form_requires_authentication(self):
        # Reachable 200 that is really a sign-in page: never reported as a working link, never BROKEN.
        self.assertEqual(self.check("/form")["state"], lc.AUTHENTICATION_REQUIRED)

    def test_06_head_unsupported_but_get_works_is_working(self):
        self.assertEqual(self.check("/nohead")["state"], lc.VERIFIED_WORKING)

    def test_07_multiple_redirects_end_at_working_page(self):
        r = self.check("/chain1")
        self.assertEqual(r["state"], lc.REDIRECTED_TO_VALID_RESOURCE)
        self.assertTrue(r["finalUrl"].endswith("/ok"))

    def test_08_genuine_404_is_broken(self):
        self.assertEqual(self.check("/missing")["state"], lc.CONFIRMED_BROKEN)

    def test_09_genuine_410_is_broken(self):
        self.assertEqual(self.check("/gone")["state"], lc.CONFIRMED_BROKEN)

    def test_10_temporary_500_is_temporary_failure(self):
        r = self.check("/broken")
        self.assertEqual(r["state"], lc.TEMPORARY_FAILURE)
        self.assertNotEqual(r["state"], lc.CONFIRMED_BROKEN)

    def test_11_timeout_and_dns_failure_are_temporary_failure(self):
        old = lc.TIMEOUT_S
        lc.TIMEOUT_S = 0.5
        try:
            self.assertEqual(self.check("/slow")["state"], lc.TEMPORARY_FAILURE)
        finally:
            lc.TIMEOUT_S = old
        dns = lc.scan([{"id": "x", "url": "https://dockly-no-such-host.invalid/page"}])[0]
        self.assertEqual(dns["state"], lc.TEMPORARY_FAILURE)

    def test_12_cached_broken_url_that_now_works_is_revalidated(self):
        url = self.base + "/flip"
        FLIP["count"] = 1  # the page was restored: the live answer is 200 now
        stale = {url: {"state": lc.CONFIRMED_BROKEN, "status": 404, "at": time.time()}}
        r = lc.scan([{"id": "x", "url": url}], stale)[0]
        self.assertFalse(r["cached"])          # BROKEN is never reused from the cache
        self.assertEqual(r["state"], lc.VERIFIED_WORKING)

    # --- additional rules ---------------------------------------------------------------

    def test_local_addresses_are_skipped_by_default(self):
        lc.SKIP_LOCAL = True
        try:
            for url in ["http://127.0.0.1:1/x", "http://localhost:1/x", "http://192.168.1.10/x"]:
                with self.subTest(url=url):
                    self.assertEqual(lc.scan([{"id": "x", "url": url}])[0]["state"], lc.SKIPPED)
        finally:
            lc.SKIP_LOCAL = False

    def test_teapot_and_unknown_codes_are_unknown_not_broken(self):
        self.assertEqual(self.check("/teapot")["state"], lc.UNVERIFIED)

    def test_rate_limit_is_temporary_failure(self):
        self.assertEqual(self.check("/rate")["state"], lc.TEMPORARY_FAILURE)

    def test_malformed_and_unsupported_are_invalid_without_request(self):
        for url in ["not a url", "ftp://example.com/x", "http://", "http://bad_host!/x", "https://a..b/",
                    "http://example.com:99999/", "", "http://exa mple.com/"]:
            with self.subTest(url=url):
                self.assertEqual(lc.scan([{"id": "x", "url": url}])[0]["state"], lc.INVALID_URL)

    def test_valid_browser_addresses_are_not_format_errors(self):
        # Browsers accept these, so the format check must not call them invalid.
        for url in ["https://münchen.de/", "https://my_site.example.com/", "https://example.com/my file.pdf",
                    "https://example.com/search?q=a b", "https://example.com/ünïcode", "https://[::1]:8080/x",
                    "https://example.com./x", "https://xn--mnchen-3ya.de/"]:
            with self.subTest(url=url):
                self.assertIsNone(lc.validate_format(url)[0])

    def test_space_in_path_is_encoded_and_checked_as_working(self):
        self.assertEqual(lc.request_url("https://example.com/my file.pdf"), "https://example.com/my%20file.pdf")
        self.assertEqual(self.check("/my file")["state"], lc.VERIFIED_WORKING)

    def test_working_answers_are_cached_and_reused(self):
        url = self.base + "/ok"
        HITS.clear()
        first = lc.scan([{"id": "a", "url": url}])[0]
        cache = {url: {"state": first["state"], "status": first["status"], "at": first["at"]}}
        second = lc.scan([{"id": "a", "url": url}], cache)[0]
        self.assertEqual(second["state"], lc.VERIFIED_WORKING)
        self.assertTrue(second["cached"])
        self.assertEqual(HITS.get("/ok"), 1)

    def test_old_cache_entry_is_ignored(self):
        url = self.base + "/ok"
        old = {url: {"state": lc.VERIFIED_WORKING, "status": 200, "at": time.time() - lc.CACHE_TTL_S - 60}}
        self.assertFalse(lc.scan([{"id": "a", "url": url}], old)[0]["cached"])

    def test_temporary_failure_is_never_cached(self):
        url = "https://dockly-no-such-host.invalid/p"
        r = lc.scan([{"id": "a", "url": url}], {url: {"state": lc.TEMPORARY_FAILURE, "status": 0, "at": time.time()}})[0]
        self.assertFalse(r["cached"])

    def test_duplicate_urls_share_one_check_and_keep_each_id(self):
        url = self.base + "/ok"
        HITS.clear()
        rows = lc.scan([{"id": "one", "url": url}, {"id": "two", "url": url}])
        self.assertEqual([r["id"] for r in rows], ["one", "two"])
        self.assertEqual(HITS.get("/ok"), 1)

    # --- URL-agnostic validation: no base URL, no browser, cross-domain redirects ------------

    def test_absolute_url_is_checked_as_given_without_base(self):
        # The engine has no base URL: an absolute URL is sent exactly as written (only encoded).
        url = self.base + "/ok"
        self.assertEqual(lc.request_url(url), url)
        r = self.check("/ok")
        self.assertEqual(r["url"], url)
        self.assertEqual(r["state"], lc.VERIFIED_WORKING)

    def test_relative_urls_are_not_resolved_without_a_known_base(self):
        # Without an originating base URL a relative address cannot be checked and is never completed
        # with a default host.
        for url in ["/relative/page", "relative/page.html", "//example.com/protocol-relative"]:
            with self.subTest(url=url):
                r = lc.scan([{"id": "x", "url": url}])[0]
                self.assertEqual(r["state"], lc.INVALID_URL)
                self.assertEqual(r["finalUrl"], "")

    def test_cross_domain_redirect_is_followed_and_recorded(self):
        r = self.check("/xdomain")
        self.assertEqual(r["state"], lc.REDIRECTED_TO_VALID_RESOURCE)
        self.assertEqual(r["url"], self.base + "/xdomain")          # original kept
        self.assertTrue(r["finalUrl"].startswith("http://127.0.0.1:"))  # final destination tracked
        self.assertTrue(r["finalUrl"].endswith("/ok"))
        self.assertNotEqual(r["state"], lc.CONFIRMED_BROKEN)

    def test_different_domains_are_checked_independently(self):
        # Two hosts for the same server: one answers 404, the other 200. Neither affects the other.
        rows = lc.scan([{"id": "a", "url": "http://localhost:%d/missing" % self.server.server_address[1]},
                        {"id": "b", "url": "http://127.0.0.1:%d/ok" % self.server.server_address[1]}])
        self.assertEqual(rows[0]["state"], lc.CONFIRMED_BROKEN)
        self.assertEqual(rows[1]["state"], lc.VERIFIED_WORKING)

    def test_engine_has_no_browser_dependency(self):
        # Browser inspection is a separate, user-facing action: the engine must not launch or name a browser.
        with open(lc.__file__, encoding="utf-8") as f:
            source = f.read()
        for banned in ("import webbrowser", "subprocess", "chrome", "msedge", "firefox", "os.startfile"):
            with self.subTest(banned=banned):
                self.assertNotIn(banned, source.lower())

    def test_request_protocol(self):
        raw = '{"v": 1, "urls": [{"id": "a", "url": "not a url"}]}'
        urls, cache = lc._read_request(raw)
        self.assertEqual(urls[0]["id"], "a")
        self.assertEqual(cache, {})
        with self.assertRaises(lc.ScanError):
            lc._read_request('{"v": 2, "urls": []}')
        with self.assertRaises(lc.ScanError):
            lc.scan([{"id": str(i), "url": "http://a.com"} for i in range(lc.MAX_URLS + 1)])


class EvidenceRuleTests(unittest.TestCase):
    """Pure rules from linkcheck_evidence: no network."""

    def test_single_failed_request_is_never_confirmed(self):
        http = lc.ev.Evidence("http", "gone", "HTTP 404")
        state, _, _ = lc.ev.classify([http, lc.ev.Evidence("dns", "ok")], ["u"], "u", "u")
        self.assertEqual(state, lc.POSSIBLY_MOVED)

    def test_dns_failure_is_temporary_not_broken(self):
        http = lc.ev.Evidence("http", "gone", "HTTP 404")
        state, _, _ = lc.ev.classify([http, lc.ev.Evidence("dns", "failed"),
                                      lc.ev.Evidence("http_confirm", "gone")], ["u"], "u", "u")
        self.assertEqual(state, lc.TEMPORARY_FAILURE)

    def test_redirect_chain_ending_in_404_is_possibly_moved(self):
        http = lc.ev.Evidence("http", "gone", "HTTP 404")
        state, _, _ = lc.ev.classify([http, lc.ev.Evidence("dns", "ok"),
                                      lc.ev.Evidence("http_confirm", "gone")], ["a", "b"], "b", "a")
        self.assertEqual(state, lc.POSSIBLY_MOVED)

    def test_research_alone_never_sets_a_state(self):
        state, _, _ = lc.ev.classify([lc.ev.Evidence("research", "found", "search hit")], ["u"], "u", "u")
        self.assertEqual(state, lc.UNVERIFIED)

    def test_replacement_only_from_official_source(self):
        self.assertEqual(lc.ev.replacement_from([{"official": False, "replacement": "https://guess.example/x"}]), "")
        self.assertEqual(lc.ev.replacement_from([{"official": True, "replacement": "https://docs.example/new"}]),
                         "https://docs.example/new")

    def test_result_carries_evidence_and_action(self):
        r = lc.scan([{"id": "x", "url": "not a url"}])[0]
        self.assertEqual(r["evidence"], [])
        self.assertTrue(r["action"])
        self.assertIn("confidence", r)

    def test_cleanable_is_only_confirmed_broken(self):
        self.assertEqual(lc.ev.CLEANABLE, frozenset([lc.CONFIRMED_BROKEN]))


if __name__ == "__main__":
    unittest.main(verbosity=2)
