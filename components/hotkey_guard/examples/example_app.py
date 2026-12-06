"""Integration example: a separate desktop app using hotkey_guard (no UI framework needed).
Run:  python examples/example_app.py
"""
import json, os, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import hotkey_guard as hg

data = os.path.join(tempfile.gettempdir(), "example_app_hotkeys")
os.makedirs(data, exist_ok=True)

manager = hg.HotkeyManager(
    app_id="com.example.notes", app_version="2.3.0",
    registry_path=os.path.join(data, "hotkeys.json"),
    shared=hg.FileSharedBackend(os.path.join(data, "shared.json")),  # or HttpSharedBackend(url)
)
hg.configure(manager)          # enables the module-level functions

for combo in ("Alt+Enter", "Ctrl+Alt+Y"):
    r = hg.check_hotkey(combo)
    print(combo, "->", r["status"], "| local:", r["local_uniqueness"],
          "| shared:", r["shared_uniqueness"], "| alternatives:", r["alternatives"])

res = hg.register_hotkey("Ctrl+Alt+Y", "quick_note")
print("registered:", res["registered"], res["reason"])
print(json.dumps(hg.get_registered_hotkeys(), indent=1))
print("revalidate:", [(x["shortcut"], x["status"]) for x in manager.revalidate_all()])
print(hg.unregister_hotkey("Ctrl+Alt+Y"))
