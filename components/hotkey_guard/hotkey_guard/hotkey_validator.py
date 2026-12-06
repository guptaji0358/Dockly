"""Decides whether a combination is supported as a global hotkey."""
from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import List

from . import hotkey_normalizer as N

_NAMED = {"Enter", "Esc", "Delete", "Insert", "PageUp", "PageDown", "Space", "Tab", "Backspace",
          "Home", "End", "Up", "Down", "Left", "Right", "PrintScreen", "Pause"}
_PUNCT = set(",.;'[]/\\`=-+")


@dataclass
class Validation:
    valid: bool
    normalized: str
    errors: List[str] = field(default_factory=list)


def is_known_key(key: str) -> bool:
    if key in _NAMED or key in _PUNCT:
        return True
    if re.fullmatch(r"[A-Z0-9]", key):
        return True
    m = re.fullmatch(r"F(\d{1,2})", key)
    return bool(m and 1 <= int(m.group(1)) <= 24)


def validate(text: str) -> Validation:
    mods, key, problems = N.parse(text)
    errors = list(problems)
    norm = N.normalize(text)
    if not norm:
        return Validation(False, "", ["empty shortcut"])
    if key is None:
        errors.append("a modifier-only combination cannot be registered")
    elif not is_known_key(key):
        errors.append(f"unsupported key '{key}'")
    elif not mods and not re.fullmatch(r"F\d{1,2}", key):
        errors.append("a global hotkey needs at least one modifier (only F-keys may stand alone)")
    elif mods == ("Shift",) and (len(key) == 1 or key in _PUNCT or key == "Space"):
        errors.append("Shift plus a typing key is ordinary text input, not a usable hotkey")
    return Validation(not errors, norm, errors)
