"""Suggests alternatives. Every candidate goes through the same detector as a user request."""
from __future__ import annotations

from typing import Callable, List

from . import hotkey_normalizer as N
from .models import CheckResult, Status

_EXTRA_MODS = ["Shift", "Alt", "Ctrl"]   # Win combinations are mostly OS-owned: never suggested
_SWAP_SETS = [("Ctrl", "Shift"), ("Ctrl", "Alt"), ("Alt", "Shift"), ("Ctrl", "Alt", "Shift")]


def candidates(normalized: str) -> List[str]:
    mods, key, _ = N.parse(normalized)
    if key is None:
        return []
    out: List[str] = []
    for m in _EXTRA_MODS:                      # add one modifier first (closest to the request)
        if m not in mods:
            out.append(N.normalize("+".join(list(mods) + [m, key])))
    for s in _SWAP_SETS:                       # then standard multi-modifier sets, same key
        out.append(N.normalize("+".join(list(s) + [key])))
    for s in _SWAP_SETS[:3]:                   # then neighbouring function keys
        for fk in ("F9", "F10", "F11", "F12"):
            out.append(N.normalize("+".join(list(s) + [fk])))
    seen, uniq = {normalized}, []
    for c in out:
        if c not in seen:
            seen.add(c)
            uniq.append(c)
    return uniq


def suggest(normalized: str, check: Callable[[str], CheckResult], limit: int = 3) -> List[str]:
    found: List[str] = []
    for c in candidates(normalized):
        r = check(c)
        if r.valid and r.status == Status.AVAILABLE:   # POTENTIAL/UNKNOWN are never suggested
            found.append(c)
            if len(found) >= limit:
                break
    return found
