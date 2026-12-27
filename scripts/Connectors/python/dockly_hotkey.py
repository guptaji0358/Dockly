"""Dockly hotkey check helper (wraps the hotkey_guard package).

Dockly starts this once per check:  python -I -B dockly_hotkey.py
stdin:   {"v": 1, "source": "hotkey_check", "args": {"shortcut": "Ctrl+Alt+D"}}
stdout:  {"v": 1, "ok": true, "status": "...", "local": "...", "shared": "...", "message": "..."}
    or   {"v": 1, "ok": false, "error": "text for the user"}

Only the local check runs: the shared registry is off by default and no network is used
(File backend off, HTTP backend never created). `hotkey_guard` sits next to this file, copied there
at build time from components/hotkey_guard/hotkey_guard. Dockly validates everything printed here.
"""

import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:  # -I leaves the script folder off the import path
    sys.path.insert(0, HERE)

PROTOCOL = 1
MAX_SHORTCUT = 64
APP_ID = "com.dockly.app"


def fail(text):
    return {"v": PROTOCOL, "ok": False, "error": text}


def describe(result):
    """Plain-English summary; the local verdict and the shared-registry verdict are reported separately."""
    status = result.get("status", "UNKNOWN")
    local = result.get("local_uniqueness", "unverified")
    shared = result.get("shared_uniqueness", "not_checked")
    lines = []
    if status == "AVAILABLE":
        lines.append("Local check: no conflict found on this PC.")
    elif status == "CONFLICT":
        lines.append("Local check: CONFLICT - another program already uses this shortcut.")
    elif status == "SYSTEM_RESERVED":
        lines.append("Local check: reserved by Windows; it cannot be used.")
    elif status == "POTENTIAL_CONFLICT":
        lines.append("Local check: may conflict with a known application shortcut.")
    else:
        lines.append("Local check: could not be verified.")
    for c in result.get("conflicts", [])[:3]:
        detail = str(c.get("detail", "")).strip()
        if detail:
            lines.append("  - " + detail[:160])
    if shared == "not_checked":
        lines.append("Shared registry: not checked (off by default).")
    elif shared == "free":
        lines.append("Shared registry: free.")
    elif shared == "claimed":
        lines.append("Shared registry: claimed by another app.")
    else:
        lines.append("Shared registry: unavailable.")
    return "\n".join(lines), local, shared


def main():
    try:
        request = json.load(sys.stdin)
    except ValueError:
        return fail("The hotkey check got a request it couldn't read.")
    if not isinstance(request, dict) or request.get("v") != PROTOCOL:
        return fail("The hotkey check got a request it couldn't read.")
    args = request.get("args") or {}
    shortcut = args.get("shortcut") if isinstance(args, dict) else None
    if not isinstance(shortcut, str) or not shortcut.strip() or len(shortcut) > MAX_SHORTCUT:
        return fail("No shortcut to check.")

    try:
        import hotkey_guard as hg
    except ImportError:
        return fail("The hotkey checker (hotkey_guard) wasn't found next to Dockly.")

    try:
        # registry_path=None: nothing is stored; shared=None: no shared registry, no network.
        manager = hg.HotkeyManager(app_id=APP_ID, app_version="1", registry_path=None, shared=None)
        result = manager.check_hotkey(shortcut.strip(), with_alternatives=False)
    except Exception:  # the message is shown to the user; the details stay out of it
        return fail("The hotkey check failed on this PC.")

    message, local, shared = describe(result)
    return {
        "v": PROTOCOL,
        "ok": True,
        "status": str(result.get("status", "UNKNOWN"))[:32],
        "local": str(local)[:32],
        "shared": str(shared)[:32],
        "message": message[:600],
    }


if __name__ == "__main__":
    sys.stdout.write(json.dumps(main(), ensure_ascii=True))
