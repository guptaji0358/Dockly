"""Dockly importer helper.

Dockly starts this once per import:  python -I -B dockly_import.py
stdin:   {"v": 1, "source": "firefox"}
stdout:  {"v": 1, "ok": true, "entries": [{"name", "target", "sub"}]}
    or   {"v": 1, "ok": false, "error": "text for the user"}

Standard library only. Dockly validates everything printed here.
"""

import configparser
import json
import os
import shutil
import sqlite3
import sys
import tempfile
from pathlib import Path

PROTOCOL = 1
MAX_ENTRIES = 20000
MAX_REPLY = 30 * 1024 * 1024  # bytes; safely below kMaxReply in pyhelper.cpp
TEXT_LIMITS = (300, 200, 120, 60)  # name and folder length, tried in turn; Dockly shows at most 300

# Firefox's fixed folder ids. The titles stored for them are internal names, not the ones it shows.
ROOT_NAMES = {
    "menu________": "Bookmarks menu",
    "toolbar_____": "Bookmarks toolbar",
    "unfiled_____": "Other bookmarks",
    "mobile______": "Mobile bookmarks",
}
ROOT_GUID = "root________"
TAGS_GUID = "tags________"  # tagging a page adds a second "bookmark" under this folder


class ImportFailed(Exception):
    """The message is shown to the user."""


def firefox_profiles():
    """Return [(profile name, places.sqlite path)] for every profile that has bookmarks."""
    appdata = os.environ.get("APPDATA")
    if not appdata:
        return []
    base = Path(appdata) / "Mozilla" / "Firefox"
    ini = configparser.ConfigParser(interpolation=None)
    try:
        ini.read(base / "profiles.ini", encoding="utf-8")
    except (configparser.Error, UnicodeDecodeError):
        raise ImportFailed("Firefox's profile list could not be read.")

    found = []
    for section in ini.sections():
        if not section.startswith("Profile"):
            continue
        path = ini.get(section, "Path", fallback="")
        if not path:
            continue
        relative = ini.get(section, "IsRelative", fallback="1") == "1"
        places = (base / path if relative else Path(path)) / "places.sqlite"
        if places.is_file():
            found.append((ini.get(section, "Name", fallback=section), places))
    return found


def read_places(places):
    """Return [(title, url, folder)] from one profile, in the order Firefox keeps them."""
    # Work on a copy: Firefox may be running and holding the database. The -wal file
    # carries the newest changes, so it is copied with it.
    with tempfile.TemporaryDirectory(prefix="dockly_ff_") as tmp:
        copy = Path(tmp) / "places.sqlite"
        shutil.copyfile(places, copy)
        wal = places.with_name("places.sqlite-wal")
        if wal.is_file():
            shutil.copyfile(wal, copy.with_name("places.sqlite-wal"))
        db = sqlite3.connect(copy)
        try:
            rows = db.execute(
                "SELECT b.id, b.parent, b.type, b.title, b.guid, p.url "
                "FROM moz_bookmarks b LEFT JOIN moz_places p ON p.id = b.fk "
                "ORDER BY b.parent, b.position"
            ).fetchall()
        finally:
            db.close()

    children = {}
    for row in rows:
        children.setdefault(row[1], []).append(row)

    out = []
    seen = set()
    # An explicit stack: folder depth comes from user data. Reversed so the first child is popped first.
    stack = [(row, "") for row in rows if row[4] == ROOT_GUID]
    while stack:
        (ident, _parent, kind, title, guid, url), folder = stack.pop()
        if ident in seen or guid == TAGS_GUID:
            continue
        seen.add(ident)
        if kind == 1:
            if url and url.lower().startswith(("http://", "https://")):
                out.append((title or "", url, folder))
        elif kind == 2:
            if guid != ROOT_GUID:
                name = ROOT_NAMES.get(guid, title or "")
                folder = f"{folder} / {name}" if folder else name
            stack.extend((child, folder) for child in reversed(children.get(ident, [])))
    return out


def import_firefox():
    profiles = firefox_profiles()
    if not profiles:
        raise ImportFailed("No Firefox profile with bookmarks was found.")
    entries = []
    urls = set()
    readable = 0
    for profile, places in profiles:
        try:
            bookmarks = read_places(places)
        except (OSError, sqlite3.Error):
            continue  # one damaged or locked profile must not hide the others
        readable += 1
        for title, url, folder in bookmarks:
            if url in urls or len(entries) >= MAX_ENTRIES:
                continue
            urls.add(url)
            if len(profiles) > 1:
                folder = f"{profile} / {folder}" if folder else profile
            entries.append({"name": title, "target": url, "sub": folder})
    if not readable:
        raise ImportFailed("Firefox bookmarks could not be read. Try again with Firefox closed.")
    return entries


SOURCES = {"firefox": import_firefox}


def answer(raw):
    try:
        request = json.loads(raw.decode("utf-8"))
        if request.get("v") != PROTOCOL:
            raise ImportFailed("The import helper does not match this version of Dockly.")
        source = SOURCES.get(request.get("source"))
        if source is None:
            raise ImportFailed("Unknown import source.")
        return {"v": PROTOCOL, "ok": True, "entries": source()}
    except ImportFailed as error:
        return {"v": PROTOCOL, "ok": False, "error": str(error)}


def encode(reply):
    # "replace": unpaired surrogates in a title cannot break the encoding.
    return json.dumps(reply, ensure_ascii=False, separators=(",", ":")).encode("utf-8", "replace")


def encode_reply(reply):
    """Encode the reply within MAX_REPLY, shortening names and folders but never dropping an entry."""
    if not reply["ok"]:
        return encode(reply)
    for limit in TEXT_LIMITS:
        entries = [{**e, "name": e["name"][:limit], "sub": e["sub"][:limit]} for e in reply["entries"]]
        data = encode({**reply, "entries": entries})
        if len(data) <= MAX_REPLY:
            return data
    error = "These bookmarks are too large to import: their web addresses take up too much space."
    return encode({"v": PROTOCOL, "ok": False, "error": error})


def main():
    sys.stdout.buffer.write(encode_reply(answer(sys.stdin.buffer.read())))


if __name__ == "__main__":
    main()
