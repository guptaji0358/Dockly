"""Tests for the importers in scripts/Connectors/python/dockly_import.py.

Run:  python -I -B scripts/Tests/import_test.py
Uses temporary folders and a local HTTP server only; no network and no real browser profiles.
"""

import http.server
import importlib.util
import json
import os
import sqlite3
import tempfile
import threading
import unittest
import urllib.parse
from pathlib import Path

HERE = Path(__file__).resolve().parent
HELPER = HERE.parent / "Connectors" / "python" / "dockly_import.py"

spec = importlib.util.spec_from_file_location("dockly_import", HELPER)
di = importlib.util.module_from_spec(spec)
spec.loader.exec_module(di)


def request(source, args=None):
    raw = json.dumps({"v": 1, "source": source, "args": args or {}}).encode("utf-8")
    return json.loads(di.encode_reply(di.answer(raw)).decode("utf-8"))


class ChromiumTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.old_local = os.environ.get("LOCALAPPDATA")
        os.environ["LOCALAPPDATA"] = self.tmp.name
        self.data = Path(self.tmp.name) / "Google" / "Chrome" / "User Data"

    def tearDown(self):
        if self.old_local is None:
            os.environ.pop("LOCALAPPDATA", None)
        else:
            os.environ["LOCALAPPDATA"] = self.old_local
        self.tmp.cleanup()

    def write(self, rel, text):
        path = self.data / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def test_every_profile_is_read_with_its_name(self):
        self.write("Default/Bookmarks", json.dumps({"roots": {"bookmark_bar": {
            "name": "Bookmarks bar", "type": "folder", "children": [
                {"name": "Qt", "type": "url", "url": "https://qt.io"}]}}}))
        self.write("Profile 2/Bookmarks", json.dumps({"roots": {"other": {
            "name": "Other", "type": "folder", "children": [
                {"name": "Work", "type": "url", "url": "https://work.example"}]}}}))
        self.write("Local State", json.dumps({"profile": {"info_cache": {"Profile 2": {"name": "Work"}}}}))
        self.write("Guest/Bookmarks", json.dumps({"roots": {}}))  # not a profile folder

        reply = request("chrome")
        self.assertTrue(reply["ok"], reply)
        self.assertEqual(reply["skipped"], 0)
        got = {e["target"]: e["sub"] for e in reply["entries"]}
        self.assertEqual(got, {"https://qt.io": "Default / Bookmarks bar",
                               "https://work.example": "Work / Other"})

    def test_a_single_profile_has_no_profile_prefix(self):
        self.write("Default/Bookmarks", json.dumps({"roots": {"other": {
            "name": "Other", "type": "folder", "children": [
                {"name": "A", "type": "url", "url": "https://a.example"}]}}}))
        reply = request("chrome")
        self.assertEqual(reply["entries"][0]["sub"], "Other")

    def test_a_damaged_profile_does_not_hide_the_others(self):
        self.write("Default/Bookmarks", "{ this is not json")           # unparseable
        self.write("Profile 1/Bookmarks", json.dumps({"roots": []}))    # valid JSON, wrong shape
        self.write("Profile 2/Bookmarks", json.dumps([1, 2]))           # top level is not an object
        self.write("Profile 3/Bookmarks", json.dumps({"roots": {"other": {
            "name": "Other", "type": "folder", "children": [
                {"name": "Good", "type": "url", "url": "https://good.example"}]}}}))
        reply = request("chrome")
        self.assertTrue(reply["ok"], reply)
        self.assertEqual([(e["target"], e["sub"]) for e in reply["entries"]],
                         [("https://good.example", "Profile 3 / Other")])

    def test_only_damaged_profiles_reports_that_they_could_not_be_read(self):
        self.write("Default/Bookmarks", "{ broken")
        reply = request("chrome")
        self.assertFalse(reply["ok"])
        self.assertEqual(reply["error"], "Chrome bookmarks could not be read. Try again with it closed.")

    def test_no_profile_is_reported(self):
        reply = request("edge")
        self.assertFalse(reply["ok"])
        self.assertEqual(reply["error"], "No Edge bookmarks were found.")


class LimitTests(unittest.TestCase):
    def test_entries_past_the_limit_are_counted_not_dropped_silently(self):
        old = di.MAX_ENTRIES
        di.MAX_ENTRIES = 3
        try:
            out = di.Collector()
            for i in range(5):
                out.add(f"n{i}", f"https://ex.example/{i}", "")
            out.add("dup", "https://ex.example/0", "")  # a duplicate is not counted as skipped
            self.assertEqual(len(out.entries), 3)
            self.assertEqual(out.skipped, 2)
        finally:
            di.MAX_ENTRIES = old

    def test_the_real_limit_keeps_20000_and_counts_the_rest(self):
        self.assertEqual(di.MAX_ENTRIES, 20000)
        out = di.Collector()
        for i in range(20003):
            out.add("n", f"https://ex.example/{i}", "")
        out.add("dup", "https://ex.example/0", "")  # a duplicate past the limit is not counted
        reply = json.loads(di.encode_reply({"v": 1, "ok": True, "entries": out.entries,
                                            "skipped": out.skipped}).decode("utf-8"))
        self.assertEqual(len(reply["entries"]), 20000)
        self.assertEqual(reply["skipped"], 3)

    def test_reply_carries_the_skipped_count(self):
        old = di.MAX_ENTRIES
        di.MAX_ENTRIES = 2
        try:
            out = di.Collector()
            for i in range(4):
                out.add("n", f"https://ex.example/{i}", "")
            reply = json.loads(di.encode_reply({"v": 1, "ok": True, "entries": out.entries,
                                                "skipped": out.skipped}).decode("utf-8"))
            self.assertEqual(reply["skipped"], 2)
            self.assertEqual(len(reply["entries"]), 2)
        finally:
            di.MAX_ENTRIES = old


class LimitCountTests(unittest.TestCase):
    """Feeds more than the import limit through a real importer and checks the skipped count is exact."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.old_local = os.environ.get("LOCALAPPDATA")
        os.environ["LOCALAPPDATA"] = self.tmp.name

    def tearDown(self):
        if self.old_local is None:
            os.environ.pop("LOCALAPPDATA", None)
        else:
            os.environ["LOCALAPPDATA"] = self.old_local
        self.tmp.cleanup()

    def test_skipped_count_is_exact_past_20000(self):
        total = 20000 + 7          # 7 more unique web addresses than the limit allows
        children = [{"name": f"n{i}", "type": "url", "url": f"https://ex.example/{i}"} for i in range(total)]
        # duplicates and non-web entries are not imported and must not be counted as skipped
        children += [{"name": "dup", "type": "url", "url": "https://ex.example/0"},
                     {"name": "dup", "type": "url", "url": "https://ex.example/19999"},
                     {"name": "ftp", "type": "url", "url": "ftp://ex.example/file"}]
        data = Path(self.tmp.name) / "Google" / "Chrome" / "User Data" / "Default"
        data.mkdir(parents=True)
        (data / "Bookmarks").write_text(json.dumps({"roots": {"other": {
            "name": "Other", "type": "folder", "children": children}}}), encoding="utf-8")

        reply = request("chrome")
        self.assertTrue(reply["ok"], reply)
        self.assertEqual(len(reply["entries"]), di.MAX_ENTRIES)
        self.assertEqual(reply["skipped"], total - di.MAX_ENTRIES)
        self.assertEqual(reply["entries"][0]["target"], "https://ex.example/0")

    def test_profiles_share_one_limit(self):
        # two profiles together pass the limit: the count must cover both
        per_profile = 12000
        for folder in ("Default", "Profile 1"):
            d = Path(self.tmp.name) / "Google" / "Chrome" / "User Data" / folder
            d.mkdir(parents=True)
            nodes = [{"name": "n", "type": "url", "url": f"https://{folder.replace(' ', '')}.example/{i}"}
                     for i in range(per_profile)]
            (d / "Bookmarks").write_text(json.dumps({"roots": {"other": {
                "name": "Other", "type": "folder", "children": nodes}}}), encoding="utf-8")
        reply = request("chrome")
        self.assertTrue(reply["ok"], reply)
        self.assertEqual(len(reply["entries"]), di.MAX_ENTRIES)
        self.assertEqual(reply["skipped"], 2 * per_profile - di.MAX_ENTRIES)


class VscodeTests(unittest.TestCase):
    def test_local_paths_from_uris(self):
        self.assertEqual(di.local_path_from_uri("file:///c%3A/Users/me/proj"), "c:/Users/me/proj")
        self.assertEqual(di.local_path_from_uri("https://example.com/x"), "")

    def test_recent_projects_are_read_from_state_db(self):
        with tempfile.TemporaryDirectory() as appdata:
            folder = Path(appdata) / "Code" / "User" / "globalStorage"
            folder.mkdir(parents=True)
            db = sqlite3.connect(folder / "state.vscdb")
            db.execute("CREATE TABLE ItemTable (key TEXT, value TEXT)")
            value = json.dumps({"entries": [
                {"folderUri": "file:///c%3A/Users/me/proj"},
                {"workspace": {"configPath": "file:///c%3A/Users/me/ws.code-workspace"}},
                {"folderUri": "https://not-local.example/"},
            ]})
            db.execute("INSERT INTO ItemTable VALUES ('history.recentlyOpenedPathsList', ?)", (value,))
            db.commit()
            db.close()
            old = os.environ.get("APPDATA")
            os.environ["APPDATA"] = appdata
            try:
                reply = request("vscode")
            finally:
                if old is None:
                    os.environ.pop("APPDATA", None)
                else:
                    os.environ["APPDATA"] = old
            self.assertTrue(reply["ok"], reply)
            self.assertEqual([e["name"] for e in reply["entries"]], ["proj", "ws"])
            self.assertEqual(reply["entries"][0]["target"], "vscode://file/c:/Users/me/proj")

    def test_current_builds_are_read_from_storage_json(self):
        # newer builds: state.vscdb has no recent-list key; storage.json lists opened folders/workspaces
        with tempfile.TemporaryDirectory() as appdata:
            folder = Path(appdata) / "Code" / "User" / "globalStorage"
            folder.mkdir(parents=True)
            db = sqlite3.connect(folder / "state.vscdb")
            db.execute("CREATE TABLE ItemTable (key TEXT, value TEXT)")
            db.execute("INSERT INTO ItemTable VALUES ('browser.history.entries.global', '[]')")
            db.commit()
            db.close()
            (folder / "storage.json").write_text(json.dumps({
                "profileAssociations": {"workspaces": {
                    "file:///c%3A/Users/me/PyTorch%20Course": "__default__profile__",
                    "file:///c%3A/Users/me/ws.code-workspace": "__default__profile__",
                    "https://not-local.example/": "__default__profile__",
                    "file:///c%3A/": "__default__profile__",
                }},
            }), encoding="utf-8")
            old = os.environ.get("APPDATA")
            os.environ["APPDATA"] = appdata
            try:
                reply = request("vscode")
            finally:
                if old is None:
                    os.environ.pop("APPDATA", None)
                else:
                    os.environ["APPDATA"] = old
            self.assertTrue(reply["ok"], reply)
            self.assertEqual([e["name"] for e in reply["entries"]], ["PyTorch Course", "ws"])
            self.assertEqual(reply["entries"][0]["target"], "vscode://file/c:/Users/me/PyTorch Course")

    def test_no_recent_projects_is_reported(self):
        with tempfile.TemporaryDirectory() as appdata:
            old = os.environ.get("APPDATA")
            os.environ["APPDATA"] = appdata
            try:
                reply = request("vscode")
            finally:
                if old is None:
                    os.environ.pop("APPDATA", None)
                else:
                    os.environ["APPDATA"] = old
            self.assertFalse(reply["ok"])
            self.assertEqual(reply["error"], "No recent VS Code projects were found.")


class GithubTests(unittest.TestCase):
    repos = [{"name": f"r{i}", "html_url": f"https://github.com/tester/r{i}", "description": ""}
             for i in range(250)]

    @classmethod
    def setUpClass(cls):
        repos = cls.repos

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                url = urllib.parse.urlsplit(self.path)
                query = urllib.parse.parse_qs(url.query)
                if url.path == "/users/tester/repos":
                    page = int(query.get("page", ["1"])[0])
                    per = int(query.get("per_page", ["30"])[0])
                    body = repos[(page - 1) * per: page * per]
                    status = 200
                elif url.path == "/users/limited/repos":
                    body, status = [], 403
                else:
                    body, status = [], 404
                data = json.dumps(body).encode("utf-8")
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

        cls.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()
        cls.base = f"http://127.0.0.1:{cls.server.server_address[1]}"

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()

    def setUp(self):
        self.old_api = di.GITHUB_API
        di.GITHUB_API = self.base

    def tearDown(self):
        di.GITHUB_API = self.old_api

    def test_pages_past_the_first_hundred(self):
        reply = request("github", {"user": "tester"})
        self.assertTrue(reply["ok"], reply)
        self.assertEqual(len(reply["entries"]), 250)
        self.assertEqual(reply["entries"][-1]["target"], "https://github.com/tester/r249")
        self.assertEqual(reply["skipped"], 0)

    def test_errors_are_reported(self):
        reply = request("github", {"user": "limited"})
        self.assertEqual(reply["error"], "GitHub rate limit reached - try again later.")
        reply = request("github", {"user": "nobody"})
        self.assertEqual(reply["error"], "No GitHub user called that.")

    def test_invalid_username_is_refused_before_any_request(self):
        reply = request("github", {"user": "not a valid name!"})
        self.assertEqual(reply["error"], "That doesn't look like a GitHub username.")


if __name__ == "__main__":
    unittest.main(verbosity=2)
