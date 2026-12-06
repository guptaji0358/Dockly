"""Turns user text such as 'control + shift + k' into one canonical form 'Ctrl+Shift+K'."""
from __future__ import annotations

import re
from typing import Optional, Tuple

MODIFIER_ORDER = ("Ctrl", "Alt", "Shift", "Win")

_MOD_ALIASES = {
    "ctrl": "Ctrl", "control": "Ctrl", "ctl": "Ctrl",
    "alt": "Alt", "option": "Alt", "opt": "Alt", "menu": "Alt",
    "shift": "Shift",
    "win": "Win", "windows": "Win", "super": "Win", "meta": "Win", "cmd": "Win", "command": "Win",
}

_KEY_ALIASES = {
    "return": "Enter", "enter": "Enter", "esc": "Esc", "escape": "Esc",
    "del": "Delete", "delete": "Delete", "ins": "Insert", "insert": "Insert",
    "pgup": "PageUp", "pageup": "PageUp", "pgdn": "PageDown", "pagedown": "PageDown",
    "space": "Space", "spacebar": "Space", "tab": "Tab", "backspace": "Backspace", "bksp": "Backspace",
    "home": "Home", "end": "End", "up": "Up", "down": "Down", "left": "Left", "right": "Right",
    "prtsc": "PrintScreen", "printscreen": "PrintScreen", "pause": "Pause",
    "plus": "+", "minus": "-", "comma": ",", "period": ".", "dot": ".",
}


def split_parts(text: str) -> list:
    """Split on '+' while allowing a literal '+' key written as 'Ctrl++' or 'Ctrl+Plus'."""
    s = re.sub(r"\s+", "", text or "")
    if not s:
        return []
    parts = []
    cur = ""
    for i, ch in enumerate(s):
        if ch == "+" and cur != "":
            parts.append(cur)
            cur = ""
        elif ch == "+" and cur == "" and i == len(s) - 1 and parts:
            parts.append("+")
        else:
            cur += ch
    if cur:
        parts.append(cur)
    return parts


def parse(text: str) -> Tuple[Tuple[str, ...], Optional[str], list]:
    """Return (modifiers in canonical order, main key or None, problems).

    Never raises; problems describe what could not be understood.
    """
    problems = []
    mods = set()
    keys = []
    for raw in split_parts(text):
        low = raw.lower()
        if low in _MOD_ALIASES:
            m = _MOD_ALIASES[low]
            if m in mods:
                problems.append(f"modifier '{m}' repeated")
            mods.add(m)
        else:
            keys.append(_canonical_key(raw))
    if len(keys) > 1:
        problems.append("more than one non-modifier key: " + ", ".join(keys))
    key = keys[0] if keys else None
    ordered = tuple(m for m in MODIFIER_ORDER if m in mods)
    return ordered, key, problems


def _canonical_key(raw: str) -> str:
    low = raw.lower()
    if low in _KEY_ALIASES:
        return _KEY_ALIASES[low]
    m = re.fullmatch(r"f(\d{1,2})", low)
    if m:
        return f"F{int(m.group(1))}"
    if len(raw) == 1:
        return raw.upper()
    return raw[:1].upper() + raw[1:]


def normalize(text: str) -> str:
    """Canonical text. Returns '' when nothing parseable was given."""
    mods, key, _ = parse(text)
    parts = list(mods) + ([key] if key else [])
    return "+".join(parts)
