"""Tests for user plugins in scripts/Connectors/python/dockly_import.py.

Run:  python -I -B scripts/Tests/plugin_test.py
Uses temporary folders only: no network, no real profiles, no real data folder.
"""

import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
HELPER = HERE.parent / "Connectors" / "python" / "dockly_import.py"

spec = importlib.util.spec_from_file_location("dockly_import", HELPER)
di = importlib.util.module_from_spec(spec)
spec.loader.exec_module(di)


def ask(args, source="plugin"):
    """Run the helper's answer() exactly as main() does, and return the decoded reply."""
    raw = json.dumps({"v": 1, "source": source, "args": args}).encode("utf-8")
    return json.loads(di.encode_reply(di.answer(raw)).decode("utf-8"))


def write_plugin(folder, name, body):
    path = Path(folder) / (name + ".py")
    path.write_text(body, encoding="utf-8")
    return path


GOOD = """
def entries():
    return [
        {"name": "Qt", "target": "https://qt.io", "sub": "Dev"},
        {"name": "Bad", "target": "javascript:alert(1)", "sub": ""},
        "not a dict",
        {"name": "Again", "target": "https://qt.io", "sub": "Dupe"},
    ]
"""


class GateAndLoadingTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.plugins = self.root / "plugins"
        self.plugins.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def args(self, name="demo", **extra):
        base = {"enabled": True, "dir": str(self.plugins), "name": name}
        base.update(extra)
        return base

    def test_off_unless_the_request_enables_it(self):
        # The file exists, but without enabled=True it must not even be imported.
        marker = self.root / "imported.txt"
        write_plugin(self.plugins, "demo", f"open({str(marker)!r}, 'w').write('x')\n" + GOOD)
        for args in ({"dir": str(self.plugins), "name": "demo"},
                     {"enabled": False, "dir": str(self.plugins), "name": "demo"},
                     {"enabled": "yes", "dir": str(self.plugins), "name": "demo"}):
            reply = ask(args)
            self.assertFalse(reply["ok"])
            self.assertIn("turned off", reply["error"])
        self.assertFalse(marker.exists())

    def test_loads_entries_and_keeps_only_web_addresses(self):
        write_plugin(self.plugins, "demo", GOOD)
        reply = ask(self.args())
        self.assertTrue(reply["ok"], reply)
        targets = [e["target"] for e in reply["entries"]]
        self.assertEqual(targets, ["https://qt.io"])  # javascript:, non-dict and duplicate dropped
        self.assertEqual(reply["entries"][0], {"name": "Qt", "target": "https://qt.io", "sub": "Dev"})

    def test_plugin_is_loaded_from_the_given_folder_only(self):
        # A plugin next to the working directory must not be found.
        cwd = self.root / "cwd"
        cwd.mkdir()
        write_plugin(cwd, "stray", GOOD)
        old = os.getcwd()
        os.chdir(cwd)
        try:
            reply = ask(self.args(name="stray"))
        finally:
            os.chdir(old)
        self.assertFalse(reply["ok"])
        self.assertIn("was not found", reply["error"])

    def test_bad_names_and_relative_folders_are_refused(self):
        write_plugin(self.plugins, "demo", GOOD)
        for name in ("../demo", "a/b", "Demo", ".hidden", "", "x" * 41):
            reply = ask(self.args(name=name))
            self.assertFalse(reply["ok"], name)
            self.assertIn("isn't valid", reply["error"], name)
        reply = ask(self.args(dir="plugins"))
        self.assertFalse(reply["ok"])
        self.assertIn("not set", reply["error"])

    def test_a_file_linked_from_outside_the_folder_is_refused(self):
        outside = self.root / "outside.py"
        outside.write_text(GOOD, encoding="utf-8")
        link = self.plugins / "linked.py"
        try:
            os.symlink(outside, link)
        except (OSError, NotImplementedError):
            self.skipTest("this Windows account cannot create symbolic links")
        reply = ask(self.args(name="linked"))
        self.assertFalse(reply["ok"])
        self.assertIn("outside the plugins folder", reply["error"])

    def test_plugin_without_entries_is_an_error(self):
        write_plugin(self.plugins, "demo", "x = 1\n")
        reply = ask(self.args())
        self.assertFalse(reply["ok"])
        self.assertIn("no entries() function", reply["error"])


class TimeoutAndErrorTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.plugins = Path(self.tmp.name)
        self.saved_budget = di.PLUGIN_BUDGET_S
        di.PLUGIN_BUDGET_S = 0.5  # keep the test quick; the real budget is 10 s

    def tearDown(self):
        di.PLUGIN_BUDGET_S = self.saved_budget
        self.tmp.cleanup()

    def args(self, name):
        return {"enabled": True, "dir": str(self.plugins), "name": name}

    def test_a_hung_plugin_is_stopped_with_a_message(self):
        write_plugin(self.plugins, "hang", "import time\ndef entries():\n    time.sleep(60)\n    return []\n")
        started = time.monotonic()
        reply = ask(self.args("hang"))
        elapsed = time.monotonic() - started
        self.assertFalse(reply["ok"])
        self.assertIn("took too long", reply["error"])
        self.assertLess(elapsed, 5, "the helper must answer soon after the budget")

    def test_exceptions_are_reported_with_their_type(self):
        write_plugin(self.plugins, "boom", "def entries():\n    raise RuntimeError('line one\\nline two')\n")
        reply = ask(self.args("boom"))
        self.assertFalse(reply["ok"])
        self.assertIn("RuntimeError", reply["error"])
        self.assertNotIn("\n", reply["error"])  # one line for the user

    def test_a_plugin_that_raises_on_import_is_reported(self):
        write_plugin(self.plugins, "bad", "raise SystemExit(3)\n")
        reply = ask(self.args("bad"))
        self.assertFalse(reply["ok"])
        self.assertIn("failed", reply["error"])

    def test_a_syntax_error_is_reported(self):
        write_plugin(self.plugins, "syntax", "def entries(:\n")
        reply = ask(self.args("syntax"))
        self.assertFalse(reply["ok"])
        self.assertIn("SyntaxError", reply["error"])

    def test_wrong_return_type_and_empty_result_are_errors(self):
        write_plugin(self.plugins, "text", "def entries():\n    return 'nope'\n")
        self.assertIn("must return a list", ask(self.args("text"))["error"])
        write_plugin(self.plugins, "none", "def entries():\n    return []\n")
        self.assertIn("returned no web addresses", ask(self.args("none"))["error"])

    def test_plugin_print_does_not_corrupt_the_reply(self):
        # Run the real process (main()), as Dockly does: the reply must stay valid JSON.
        write_plugin(self.plugins, "chatty",
                     "print('hello from a plugin')\n"
                     "def entries():\n    print('more noise')\n"
                     "    return [{'name': 'A', 'target': 'https://a.example'}]\n")
        request = json.dumps({"v": 1, "source": "plugin", "args": self.args("chatty")}).encode("utf-8")
        done = subprocess.run([sys.executable, "-I", "-B", str(HELPER)], input=request,
                              capture_output=True, timeout=30)
        self.assertEqual(done.returncode, 0, done.stderr)
        reply = json.loads(done.stdout.decode("utf-8"))
        self.assertTrue(reply["ok"], reply)
        self.assertEqual(reply["entries"][0]["target"], "https://a.example")


if __name__ == "__main__":
    unittest.main(verbosity=2)
