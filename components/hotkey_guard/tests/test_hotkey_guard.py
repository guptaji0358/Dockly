import json, os, sys, tempfile, threading, unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))

from hotkey_guard import HotkeyManager, FileSharedBackend, LocalHotkeyScanner, Policy
from hotkey_guard import hotkey_normalizer as N
from hotkey_guard.hotkey_validator import validate
from hotkey_guard.local_hotkey_scanner import to_win32, parse_lnk_hotkey
from hotkey_guard.shared_registry import SharedBackend, SharedRegistryUnavailable


def scanner(taken=()):
    """Deterministic Windows scanner: `taken` holds combinations other processes own."""
    t = {to_win32(N.normalize(x)) for x in taken}
    return LocalHotkeyScanner(platform="windows", probe=lambda m, v: (m, v) not in t, shortcut_dirs=[])


class Down(SharedBackend):
    def _f(self, *a, **k): raise SharedRegistryUnavailable("offline")
    claim = release = lookup = list_all = _f


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.shared_path = os.path.join(self.tmp.name, "shared.json")

    def mgr(self, app="MyApp", taken=(), shared=True, name=None, **kw):
        sh = FileSharedBackend(self.shared_path) if shared is True else (shared or None)
        return HotkeyManager(app, "1.0", os.path.join(self.tmp.name, (name or app) + ".json"),
                             sh, scanner=scanner(taken), platform="windows", **kw)


class ImportNoOverwrite(Base):
    def test_same_shortcut_id_cannot_replace_existing_record(self):
        m = self.mgr("A")
        self.assertTrue(m.register_hotkey("Ctrl+Alt+Q", "note")["registered"])
        doc = json.loads(m.export_json())
        doc["shortcuts"][0]["action"] = "HIJACKED"
        doc["shortcuts"][0]["app_id"] = "com.evil"
        out = m.import_json(json.dumps(doc))
        self.assertEqual(out["imported"], [])
        self.assertEqual(len(out["rejected"]), 1)
        held = [r for r in m.get_registered_hotkeys() if r["shortcut"] == "Ctrl+Alt+Q"]
        self.assertEqual(len(held), 1)
        self.assertEqual(held[0]["action"], "note")
        self.assertEqual(held[0]["app_id"], "A")


class Normalize(unittest.TestCase):
    def test_canonical(self):
        self.assertEqual(N.normalize("control + shift + k"), "Ctrl+Shift+K")
        self.assertEqual(N.normalize("K+Shift+Ctrl"), "Ctrl+Shift+K")
        self.assertEqual(N.normalize("alt+return"), "Alt+Enter")
        self.assertEqual(N.normalize("Ctrl++"), "Ctrl++")

    def test_validation(self):
        self.assertFalse(validate("Ctrl+Shift").valid)
        self.assertFalse(validate("K").valid)
        self.assertTrue(validate("F9").valid)
        self.assertFalse(validate("Ctrl+K+L").valid)
        self.assertFalse(validate("Shift+A").valid)
        self.assertFalse(validate("").valid)


class Scenarios(Base):
    def test_1_available_locally_and_shared(self):
        r = self.mgr().check_hotkey("Ctrl+Alt+J")
        self.assertEqual(r["status"], "AVAILABLE")
        self.assertEqual(r["local_uniqueness"], "available")
        self.assertEqual(r["shared_uniqueness"], "free")
        self.assertTrue(r["globally_unique"])

    def test_2_used_by_host_app(self):
        m = self.mgr()
        self.assertTrue(m.register_hotkey("Ctrl+Alt+J", "open")["registered"])
        r = m.check_hotkey("ctrl+alt+j")
        self.assertEqual(r["status"], "CONFLICT")
        self.assertEqual(r["conflicts"][0]["conflict_type"], "internal_duplicate")
        self.assertEqual(m.register_hotkey("Ctrl+Alt+J", "other")["reason"], "blocked_by_policy")

    def test_3_system_reserved(self):
        m = self.mgr()
        for s in ("Alt+F4", "Win+E", "Ctrl+Alt+Delete"):
            r = m.check_hotkey(s)
            self.assertEqual(r["status"], "SYSTEM_RESERVED", s)
            self.assertEqual(r["local_uniqueness"], "reserved")
        self.assertFalse(m.register_hotkey("Alt+F4", "x")["registered"])

    def test_4_potential_and_known_conflicts(self):
        m = self.mgr()
        self.assertEqual(m.check_hotkey("Ctrl+Shift+S")["status"], "POTENTIAL_CONFLICT")
        r = m.check_hotkey("Alt+Enter")
        self.assertEqual(r["status"], "CONFLICT")
        self.assertEqual(r["conflicts"][0]["conflict_type"], "known_application")
        for alt in r["alternatives"]:          # every alternative is itself AVAILABLE
            self.assertEqual(m.check_hotkey(alt, with_alternatives=False)["status"], "AVAILABLE")
        self.assertTrue(r["alternatives"])

    def test_confirmed_os_probe_conflict(self):
        r = self.mgr(taken=["Ctrl+Alt+J"]).check_hotkey("Ctrl+Alt+J")
        self.assertEqual(r["status"], "CONFLICT")
        c = r["conflicts"][0]
        self.assertEqual((c["source"], c["confidence"]), ("os_register_probe", "confirmed"))
        self.assertNotIn("Ctrl+Alt+J", r["alternatives"])

    def test_5_two_apps_same_shared_shortcut(self):
        a, b = self.mgr("AppA"), self.mgr("AppB")
        self.assertTrue(a.register_hotkey("Ctrl+Shift+K", "go")["registered"] is False)  # table: potential
        a.policy = b.policy = Policy.permissive()
        self.assertTrue(a.register_hotkey("Ctrl+Shift+K", "go")["registered"])
        r = b.check_hotkey("Ctrl+Shift+K")
        self.assertEqual(r["shared_uniqueness"], "claimed")
        self.assertFalse(r["globally_unique"])
        res = b.register_hotkey("Ctrl+Shift+K", "go")
        self.assertFalse(res["registered"])

    def test_5b_concurrent_claim_has_one_winner(self):
        wins, ms = [], [self.mgr(f"App{i}", name=f"r{i}") for i in range(6)]
        def go(m):
            if m.register_hotkey("Ctrl+Alt+Q", "x", use_shared=True)["registered"]:
                wins.append(m.app_id)
        ts = [threading.Thread(target=go, args=(m,)) for m in ms]
        [t.start() for t in ts]; [t.join() for t in ts]
        self.assertEqual(len(wins), 1)

    def test_6_release_makes_available(self):
        a, b = self.mgr("AppA"), self.mgr("AppB")
        a.register_hotkey("Ctrl+Alt+J", "go")
        self.assertEqual(b.check_hotkey("Ctrl+Alt+J")["status"], "CONFLICT")
        out = a.unregister_hotkey("Ctrl+Alt+J")
        self.assertTrue(out["unregistered"] and out["shared_released"])
        self.assertEqual(b.check_hotkey("Ctrl+Alt+J")["status"], "AVAILABLE")

    def test_7_shared_unavailable(self):
        m = self.mgr(shared=Down())
        r = m.check_hotkey("Ctrl+Alt+J")
        self.assertEqual(r["status"], "AVAILABLE")
        self.assertEqual(r["shared_uniqueness"], "unavailable")
        self.assertIsNone(r["globally_unique"])
        self.assertTrue(m.register_hotkey("Ctrl+Alt+J", "go")["registered"])   # local-only works
        self.assertFalse(m.sync_shared_registry()["synced"])

    def test_no_live_check_is_unknown(self):
        m = HotkeyManager("X", registry_path=None, shared=None, platform="linux",
                          scanner=LocalHotkeyScanner(platform="linux"))
        r = m.check_hotkey("Ctrl+Alt+J")
        self.assertEqual(r["status"], "UNKNOWN")
        self.assertEqual(r["local_uniqueness"], "unverified")

    def test_8_import_with_duplicates(self):
        def rec(i, sc, act):
            return {"shortcut_id": i, "shortcut": sc, "action": act, "app_id": "MyApp",
                    "app_version": "1", "platform": "windows"}
        doc = {"schema_version": 1, "shortcuts": [
            rec("a1", "ctrl+alt+j", "one"), rec("a2", "Ctrl+Alt+J", "two"),
            rec("a3", "Alt+F4", "bad"), {"shortcut": "x"}, rec("a4", "Ctrl+Alt+L", "ok")]}
        m = self.mgr(shared=None)
        out = m.import_json(json.dumps(doc))
        self.assertEqual([r["shortcut"] for r in out["imported"]], ["Ctrl+Alt+J", "Ctrl+Alt+L"])
        self.assertEqual(len(out["duplicates"]), 1)
        self.assertEqual(len(out["rejected"]), 2)
        self.assertEqual(m.import_json("{not json")["imported"], [])

    def test_9_change_after_registration(self):
        a = self.mgr("AppA")
        a.register_hotkey("Ctrl+Alt+J", "go")
        res = a.update_hotkey("Ctrl+Alt+J", "Ctrl+Alt+M")
        self.assertTrue(res["registered"])
        self.assertEqual([h["shortcut"] for h in a.get_registered_hotkeys()], ["Ctrl+Alt+M"])
        self.assertEqual(self.mgr("AppB").check_hotkey("Ctrl+Alt+J")["status"], "AVAILABLE")  # old released
        bad = a.update_hotkey("Ctrl+Alt+M", "Alt+F4")      # failed change keeps the old one
        self.assertFalse(bad["registered"])
        self.assertEqual([h["shortcut"] for h in a.get_registered_hotkeys()], ["Ctrl+Alt+M"])

    def test_9b_revalidate_flags_new_local_conflict(self):
        taken = set()
        m = HotkeyManager("MyApp", registry_path=None, shared=None, platform="windows",
                          scanner=LocalHotkeyScanner(platform="windows", shortcut_dirs=[],
                          probe=lambda a, b: (a, b) not in taken))
        m.register_hotkey("Ctrl+Alt+J", "go")
        self.assertFalse(m.revalidate_all()[0]["needs_attention"])
        taken.add(to_win32("Ctrl+Alt+J"))
        self.assertTrue(m.revalidate_all()[0]["needs_attention"])

    def test_10_shared_modifiers_not_duplicates(self):
        m = self.mgr()
        m.register_hotkey("Ctrl+Alt+J", "a")
        r = m.check_hotkey("Ctrl+Shift+J")
        self.assertEqual(r["conflicts"], [])
        self.assertTrue(m.register_hotkey("Ctrl+Alt+K", "b")["registered"])

    def test_no_silent_replace(self):
        m = self.mgr()
        m.register_hotkey("Ctrl+Alt+J", "go")
        self.assertEqual(m.register_hotkey("Ctrl+Alt+K", "go")["reason"], "action_already_has_shortcut")

    def test_registry_persists_and_untrusted_shared_records_ignored(self):
        m = self.mgr("A")
        m.register_hotkey("Ctrl+Alt+J", "go")
        self.assertEqual(len(self.mgr("A").get_registered_hotkeys()), 1)
        with open(self.shared_path, "w") as f:
            json.dump({"windows:Ctrl+Alt+Z": {"shortcut": "Ctrl+Alt+Z", "app_id": "../evil", "action": "x"}}, f)
        self.assertEqual(self.mgr("B").check_hotkey("Ctrl+Alt+Z")["shared_uniqueness"], "free")


class Lnk(unittest.TestCase):
    def test_lnk_hotkey(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "a.lnk")
            h = bytearray(0x4C); h[0] = 0x4C; h[0x40] = ord("K"); h[0x41] = 0x2 | 0x4
            open(p, "wb").write(h)
            self.assertEqual(parse_lnk_hotkey(p), "Ctrl+Alt+K")
            sc = LocalHotkeyScanner(platform="windows", shortcut_dirs=[d], probe=lambda a, b: True)
            c = sc.scan("Ctrl+Alt+K")
            self.assertEqual(c[0].component, "a")


if __name__ == "__main__":
    unittest.main()
