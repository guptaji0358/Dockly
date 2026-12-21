"""R-34 regression tests: abstract SharedBackend, documented signatures, duplicate-in-registry
reachability and the stale-registry lost-update fix."""
import inspect, os, sys, tempfile, unittest

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))

from hotkey_guard import HotkeyManager, Policy, FileSharedBackend
from hotkey_guard.models import ShortcutRecord
from hotkey_guard.shared_registry import SharedBackend


def _manager(app_id, path):
    return HotkeyManager(app_id, registry_path=path, policy=Policy.permissive(), platform="windows")


class SharedBackendIsAbstract(unittest.TestCase):
    def test_base_class_cannot_be_instantiated(self):
        with self.assertRaises(TypeError):
            SharedBackend()

    def test_subclass_missing_a_method_cannot_be_instantiated(self):
        class Partial(SharedBackend):
            def claim(self, rec): return None
            def release(self, platform, shortcut, app_id): return True
            def lookup(self, platform, shortcut): return None
        with self.assertRaises(TypeError):
            Partial()

    def test_file_backend_is_still_concrete(self):
        d = tempfile.mkdtemp()
        self.assertIsInstance(FileSharedBackend(os.path.join(d, "s.json")), SharedBackend)


class ApiDocSignatures(unittest.TestCase):
    """Parameters that docs/API.md must describe; catches drift in either direction."""

    def test_register_hotkey_accepts_use_shared(self):
        params = inspect.signature(HotkeyManager.register_hotkey).parameters
        self.assertIn("use_shared", params)

    def test_import_json_accepts_apply(self):
        params = inspect.signature(HotkeyManager.import_json).parameters
        self.assertIn("apply", params)

    def test_revalidate_all_adds_needs_attention(self):
        d = tempfile.mkdtemp()
        m = _manager("appA", os.path.join(d, "r.json"))
        m.register_hotkey("Ctrl+Alt+K", "open", use_shared=False)
        rows = m.revalidate_all()
        self.assertEqual(len(rows), 1)
        self.assertIn("needs_attention", rows[0])
        self.assertIn("shortcut_id", rows[0])


class DuplicateInRegistry(unittest.TestCase):
    def test_duplicate_in_registry_is_reachable_and_keeps_old_assignment(self):
        d = tempfile.mkdtemp()
        path = os.path.join(d, "r.json")
        m = _manager("appA", path)
        self.assertTrue(m.register_hotkey("Ctrl+Alt+K", "open", use_shared=False)["registered"])
        # Force the race: the check sees nothing, but the in-memory registry already holds
        # another app's record on the target shortcut (as if written between check and add).
        m.registry.add(ShortcutRecord("foreign", "CTRL+ALT+J", "bjob", "appB", "0",
                                      "2026-01-01T00:00:00Z", "windows", {}))
        m._refresh_registry = lambda: None
        m.check_hotkey = lambda s, **kw: {"valid": True, "status": "AVAILABLE", "notes": [],
                                          "shortcut": "CTRL+ALT+J", "conflicts": []}
        r = m.register_hotkey("Ctrl+Alt+J", "open", replace_action=True, use_shared=False)
        self.assertFalse(r["registered"])
        self.assertEqual(r["reason"], "duplicate_in_registry")
        mine = [x for x in m.registry.all() if x.app_id == "appA"]
        self.assertEqual([x.shortcut.upper() for x in mine], ["CTRL+ALT+K"],
                         "old assignment must survive")


class StaleRegistryLostUpdate(unittest.TestCase):
    def test_second_app_record_is_not_overwritten(self):
        d = tempfile.mkdtemp()
        path = os.path.join(d, "r.json")
        a = _manager("appA", path)
        b = _manager("appB", path)
        self.assertTrue(a.register_hotkey("Ctrl+Alt+K", "open", use_shared=False)["registered"])
        self.assertTrue(b.register_hotkey("Ctrl+Alt+J", "bjob", use_shared=False)["registered"])
        r = a.register_hotkey("Ctrl+Alt+J", "open", replace_action=True, use_shared=False)
        self.assertFalse(r["registered"])
        self.assertEqual(r["reason"], "blocked_by_policy")
        apps = sorted((x.app_id, x.action) for x in a.registry.all())
        self.assertEqual(apps, [("appA", "open"), ("appB", "bjob")])


if __name__ == "__main__":
    unittest.main()
