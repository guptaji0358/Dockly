"""Local discovery. Two real sources on Windows, nothing keyboard-intercepting:

1. Probe: try RegisterHotKey for the combination and release it at once. If Windows
   answers ERROR_HOT_KEY_ALREADY_REGISTERED another process owns it (CONFIRMED conflict).
   Success proves only that nobody holds it right now, not that no application uses it
   in-window. The probe never reads keystrokes.
2. Shortcut files: Start Menu / Desktop .lnk files can carry a 'Shortcut key'. Those are
   read from the file header (KNOWN conflict, names the shortcut file).

Other applications' in-window shortcuts are not exposed by Windows and are not scanned.
"""
from __future__ import annotations

import os
import struct
import sys
from typing import Callable, Dict, List, Optional

from . import hotkey_normalizer as N
from .models import Confidence, Conflict, ConflictType, Source, Status

ERROR_HOT_KEY_ALREADY_REGISTERED = 1409
_MOD = {"Alt": 0x1, "Ctrl": 0x2, "Shift": 0x4, "Win": 0x8}
_NOREPEAT = 0x4000
_NAMED_VK = {"Enter": 0x0D, "Esc": 0x1B, "Delete": 0x2E, "Insert": 0x2D, "PageUp": 0x21,
             "PageDown": 0x22, "Space": 0x20, "Tab": 0x09, "Backspace": 0x08, "Home": 0x24,
             "End": 0x23, "Up": 0x26, "Down": 0x28, "Left": 0x25, "Right": 0x27,
             "PrintScreen": 0x2C, "Pause": 0x13,
             ",": 0xBC, ".": 0xBE, ";": 0xBA, "'": 0xDE, "[": 0xDB, "]": 0xDD, "/": 0xBF,
             "\\": 0xDC, "`": 0xC0, "=": 0xBB, "-": 0xBD, "+": 0xBB}


def to_win32(normalized: str):
    """('Ctrl+Shift+K') -> (modifier_mask, virtual_key) or None."""
    mods, key, _ = N.parse(normalized)
    if key is None:
        return None
    mask = 0
    for m in mods:
        mask |= _MOD[m]
    if key in _NAMED_VK:
        vk = _NAMED_VK[key]
    elif len(key) == 1 and key.isalnum():
        vk = ord(key)
    elif key.startswith("F") and key[1:].isdigit():
        vk = 0x70 + int(key[1:]) - 1
    else:
        return None
    return mask, vk


# A probe returns True (free now), False (taken by another process) or None (could not tell).
Probe = Callable[[int, int], Optional[bool]]


def windows_register_probe(mask: int, vk: int) -> Optional[bool]:
    if sys.platform != "win32":
        return None
    import ctypes
    from ctypes import wintypes
    u32 = ctypes.WinDLL("user32", use_last_error=True)
    u32.RegisterHotKey.argtypes = [wintypes.HWND, ctypes.c_int, wintypes.UINT, wintypes.UINT]
    u32.UnregisterHotKey.argtypes = [wintypes.HWND, ctypes.c_int]
    probe_id = 0x5A5A
    if u32.RegisterHotKey(None, probe_id, mask | _NOREPEAT, vk):
        u32.UnregisterHotKey(None, probe_id)
        return True
    err = ctypes.get_last_error()
    return False if err == ERROR_HOT_KEY_ALREADY_REGISTERED else None


def parse_lnk_hotkey(path: str) -> Optional[str]:
    """Read the HotKey field (offset 0x40) of a .lnk header. None when absent/invalid."""
    try:
        with open(path, "rb") as f:
            head = f.read(0x4C)
    except OSError:
        return None
    if len(head) < 0x4C or struct.unpack_from("<I", head, 0)[0] != 0x4C:
        return None
    vk, flags = head[0x40], head[0x41]
    if vk == 0:
        return None
    parts = []
    if flags & 0x2:
        parts.append("Ctrl")
    if flags & 0x4:
        parts.append("Alt")
    if flags & 0x1:
        parts.append("Shift")
    if 0x30 <= vk <= 0x5A:
        key = chr(vk)
    elif 0x70 <= vk <= 0x87:
        key = f"F{vk - 0x6F}"
    else:
        key = next((n for n, v in _NAMED_VK.items() if v == vk), None)
    return N.normalize("+".join(parts + [key])) if key else None


def default_shortcut_dirs() -> List[str]:
    dirs = []
    for env, sub in (("APPDATA", r"Microsoft\Windows\Start Menu\Programs"),
                     ("PROGRAMDATA", r"Microsoft\Windows\Start Menu\Programs"),
                     ("USERPROFILE", "Desktop"), ("PUBLIC", "Desktop")):
        base = os.environ.get(env)
        if base:
            dirs.append(os.path.join(base, sub))
    return dirs


def scan_shortcut_files(dirs: List[str]) -> Dict[str, str]:
    """Return {normalized hotkey: shortcut file name} for .lnk files that define one."""
    found: Dict[str, str] = {}
    for d in dirs:
        for root, _, files in os.walk(d):
            for name in files:
                if name.lower().endswith(".lnk"):
                    hk = parse_lnk_hotkey(os.path.join(root, name))
                    if hk:
                        found.setdefault(hk, name[:-4])
    return found


class LocalHotkeyScanner:
    def __init__(self, platform: Optional[str] = None, probe: Optional[Probe] = None,
                 shortcut_dirs: Optional[List[str]] = None, enable_probe: bool = True):
        self.platform = platform or ("windows" if sys.platform == "win32" else sys.platform)
        self._probe = probe if probe is not None else windows_register_probe
        self._dirs = shortcut_dirs if shortcut_dirs is not None else (
            default_shortcut_dirs() if self.platform == "windows" else [])
        self.enable_probe = enable_probe
        self._lnk_cache: Optional[Dict[str, str]] = None

    @property
    def can_verify(self) -> bool:
        """True when a live OS check is possible on this machine."""
        return self.enable_probe and self.platform == "windows"

    def refresh(self) -> None:
        self._lnk_cache = None

    def scan(self, normalized: str) -> List[Conflict]:
        out: List[Conflict] = []
        if self._lnk_cache is None:
            self._lnk_cache = scan_shortcut_files(self._dirs)
        owner = self._lnk_cache.get(normalized)
        if owner:
            out.append(Conflict(normalized, ConflictType.KNOWN_APPLICATION, Source.SHORTCUT_FILES,
                                Confidence.HIGH, Status.CONFLICT, component=owner,
                                detail="Shortcut key set on a Windows shortcut file"))
        if self.can_verify:
            w = to_win32(normalized)
            if w is not None and self._probe(*w) is False:
                out.append(Conflict(normalized, ConflictType.EXACT, Source.OS_REGISTER_PROBE,
                                    Confidence.CONFIRMED, Status.CONFLICT, component=None,
                                    detail="Already registered as a global hotkey by another process"))
        return out

    def probe_result(self, normalized: str) -> Optional[bool]:
        """True free / False taken / None undetermined (also when probing is unavailable)."""
        if not self.can_verify:
            return None
        w = to_win32(normalized)
        return None if w is None else self._probe(*w)
