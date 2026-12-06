"""Built-in knowledge about Windows. This is a curated table, NOT a complete list."""
from __future__ import annotations

from typing import Dict, NamedTuple, Optional

from .models import Confidence, ConflictType, Source, Status


class Entry(NamedTuple):
    component: str
    conflict_type: ConflictType
    status: Status
    source: Source
    confidence: Confidence


def _r(c):  # OS reserves it: cannot be registered or must not be taken
    return Entry(c, ConflictType.SYSTEM_RESERVED, Status.SYSTEM_RESERVED, Source.SYSTEM_TABLE, Confidence.HIGH)


def _k(c):  # well known application/shell binding
    return Entry(c, ConflictType.KNOWN_APPLICATION, Status.CONFLICT, Source.KNOWN_TABLE, Confidence.MEDIUM)


def _p(c):  # extremely common in apps, cannot be verified
    return Entry(c, ConflictType.LIKELY_APPLICATION, Status.POTENTIAL_CONFLICT, Source.KNOWN_TABLE, Confidence.LOW)


_WINDOWS: Dict[str, Entry] = {
    "Ctrl+Alt+Delete": _r("Windows secure attention sequence"),
    "Alt+F4": _r("Windows (close window)"),
    "Alt+Tab": _r("Windows task switcher"),
    "Ctrl+Shift+Esc": _r("Windows Task Manager"),
    "Ctrl+Esc": _r("Windows Start menu"),
    "Alt+Esc": _r("Windows window cycling"),
    "Alt+Space": _r("Windows system menu"),
    "Win+L": _r("Windows lock"),
    "Win+D": _r("Windows show desktop"),
    "Win+E": _r("Windows Explorer"),
    "Win+R": _r("Windows Run"),
    "Win+Tab": _r("Windows Task View"),
    "Win+I": _r("Windows Settings"),
    "Win+A": _r("Windows Quick Settings"),
    "Win+V": _r("Windows clipboard history"),
    "Win+X": _r("Windows power user menu"),
    "Win+P": _r("Windows projection"),
    "Win+Space": _r("Windows input language"),
    "Win+Shift+S": _r("Windows Snipping Tool"),
    "Alt+Enter": _k("Windows Explorer / games (Properties, fullscreen)"),
    "Alt+Shift+Tab": _r("Windows task switcher"),
    "Ctrl+C": _k("Copy (almost every application)"),
    "Ctrl+V": _k("Paste (almost every application)"),
    "Ctrl+X": _k("Cut (almost every application)"),
    "Ctrl+Z": _k("Undo (almost every application)"),
    "Ctrl+Y": _k("Redo (almost every application)"),
    "Ctrl+A": _k("Select all (almost every application)"),
    "Ctrl+S": _k("Save (almost every application)"),
    "Ctrl+P": _k("Print (almost every application)"),
    "Ctrl+F": _k("Find (almost every application)"),
    "Ctrl+W": _k("Close tab/document (browsers, editors)"),
    "Ctrl+T": _k("New tab (browsers)"),
    "Ctrl+N": _k("New window/document"),
    "Ctrl+O": _k("Open (most applications)"),
    "F1": _k("Help (most applications)"),
    "F5": _k("Refresh (most applications)"),
    "F11": _k("Fullscreen (browsers)"),
    "Ctrl+Shift+S": _p("Save As (many applications)"),
    "Ctrl+Shift+N": _p("New incognito/folder (browsers, Explorer)"),
    "Ctrl+Shift+T": _p("Reopen tab (browsers)"),
    "Ctrl+Shift+P": _p("Command palette (editors)"),
    "Ctrl+Shift+A": _p("Various applications"),
    "Ctrl+Shift+K": _p("Editors and browsers (delete line / console)"),
    "Ctrl+Alt+S": _p("Settings or save-all (IDEs)"),
}


def lookup(normalized: str, platform: str = "windows") -> Optional[Entry]:
    if platform != "windows":
        return None  # tables for Linux/macOS are added here later
    return _WINDOWS.get(normalized)


def all_entries(platform: str = "windows") -> Dict[str, Entry]:
    return dict(_WINDOWS) if platform == "windows" else {}
