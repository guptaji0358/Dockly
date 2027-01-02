"""Dockly importer helper.

Dockly starts this once per import:  python -I -B dockly_import.py
stdin:   {"v": 1, "source": "firefox"}
stdout:  {"v": 1, "ok": true, "entries": [{"name", "target", "sub"}]}
    or   {"v": 1, "ok": false, "error": "text for the user"}
User plugins: source "plugin", args {"enabled": true, "dir": "<data>/plugins", "name": "demo"} runs
<dir>/demo.py (only with enabled true). See load_plugin / import_plugin below.

Standard library only. Dockly validates everything printed here.
"""

import configparser
import importlib.util
import io
import json
import os
import re
import shutil
import sqlite3
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

PROTOCOL = 1
MAX_ENTRIES = 20000
GITHUB_API = "https://api.github.com"
GITHUB_PAGE = 100            # repositories per page (GitHub's maximum)
GITHUB_MAX_PAGES = 100       # at most 10000 repositories
GITHUB_BUDGET_S = 20         # stop paging after this many seconds (the helper is killed at 30)
GITHUB_USER = re.compile(r"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})$")
# Chromium-based browsers: their User Data folder, relative to %LOCALAPPDATA%
CHROMIUM = {
    "chrome": "Google/Chrome/User Data",
    "edge": "Microsoft/Edge/User Data",
    "brave": "BraveSoftware/Brave-Browser/User Data",
}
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


class Collector:
    """Collects unique http(s) entries up to MAX_ENTRIES and counts what was left out."""

    def __init__(self):
        self.entries = []
        self.urls = set()
        self.skipped = 0

    def add(self, name, url, sub):
        if url in self.urls:
            return
        self.urls.add(url)
        if len(self.entries) >= MAX_ENTRIES:
            self.skipped += 1
            return
        self.entries.append({"name": name or "", "target": url, "sub": sub or ""})


def import_firefox(_args):
    profiles = firefox_profiles()
    if not profiles:
        raise ImportFailed("No Firefox profile with bookmarks was found.")
    out = Collector()
    readable = 0
    for profile, places in profiles:
        try:
            bookmarks = read_places(places)
        except (OSError, sqlite3.Error):
            continue  # one damaged or locked profile must not hide the others
        readable += 1
        for title, url, folder in bookmarks:
            if len(profiles) > 1:
                folder = f"{profile} / {folder}" if folder else profile
            out.add(title, url, folder)
    if not readable:
        raise ImportFailed("Firefox bookmarks could not be read. Try again with Firefox closed.")
    return out


def chromium_profiles(browser):
    """Return [(profile name, Bookmarks path)] for every profile of a Chromium browser."""
    local = os.environ.get("LOCALAPPDATA")
    if not local:
        return []
    data = Path(local) / CHROMIUM[browser]
    if not data.is_dir():
        return []
    names = {}
    try:
        state = json.loads((data / "Local State").read_text(encoding="utf-8"))
        names = {k: v.get("name", "") for k, v in state.get("profile", {}).get("info_cache", {}).items()
                 if isinstance(v, dict)}
    except (OSError, ValueError, AttributeError):
        pass  # no readable Local State: folders are named after their folder
    found = []
    for folder in sorted(data.iterdir()):
        if not folder.is_dir() or not (folder.name == "Default" or folder.name.startswith("Profile ")):
            continue
        bookmarks = folder / "Bookmarks"
        if bookmarks.is_file():
            found.append((names.get(folder.name) or folder.name, bookmarks))
    return found


def read_chromium(path):
    """Return [(title, url, folder)] from one Chromium Bookmarks file, in the order the browser keeps them."""
    roots = json.loads(path.read_bytes().decode("utf-8")).get("roots", {})
    out = []
    # explicit stack: folder depth comes from user data
    stack = [(roots[key], "") for key in ("bookmark_bar", "other", "synced") if isinstance(roots.get(key), dict)]
    stack.reverse()
    while stack:
        node, folder = stack.pop()
        if node.get("type") == "url":
            url = node.get("url", "")
            if is_http(url):
                out.append((node.get("name", ""), url, folder))
            continue
        name = node.get("name", "")
        here = f"{folder} / {name}" if folder else name
        children = node.get("children", [])
        if isinstance(children, list):
            stack.extend((c, here) for c in reversed(children) if isinstance(c, dict))
    return out


def import_chromium(browser):
    def run(_args):
        profiles = chromium_profiles(browser)
        if not profiles:
            raise ImportFailed(f"No {browser.capitalize()} bookmarks were found.")
        out = Collector()
        readable = 0
        for profile, path in profiles:
            try:
                bookmarks = read_chromium(path)
            except (OSError, ValueError, AttributeError, TypeError):
                continue  # one damaged profile (bad JSON or wrong shape) must not hide the others
            readable += 1
            for title, url, folder in bookmarks:
                if len(profiles) > 1:
                    folder = f"{profile} / {folder}" if folder else profile
                out.add(title, url, folder)
        if not readable:
            raise ImportFailed(f"{browser.capitalize()} bookmarks could not be read. Try again with it closed.")
        return out
    return run


def is_http(url):
    parts = urllib.parse.urlsplit(url)
    return parts.scheme.lower() in ("http", "https") and bool(parts.hostname)


def local_path_from_uri(uri):
    """'file:///c%3A/Users/me/proj' -> 'c:/Users/me/proj' (empty when not a file address)."""
    parts = urllib.parse.urlsplit(uri)
    if parts.scheme.lower() != "file":
        return ""
    path = urllib.parse.unquote(parts.path)
    if re.match(r"^/[A-Za-z]:", path):
        path = path[1:]  # drop the slash before the drive letter
    return path


def read_vscode_recent_list(db):
    """Older VS Code builds: the recent list stored under this key in state.vscdb."""
    # work on a copy: VS Code may be running and holding the file
    with tempfile.TemporaryDirectory(prefix="dockly_vscode_") as tmp:
        copy = Path(tmp) / "state.vscdb"
        shutil.copyfile(db, copy)
        conn = sqlite3.connect(copy)
        try:
            row = conn.execute("SELECT value FROM ItemTable WHERE key='history.recentlyOpenedPathsList'").fetchone()
        except sqlite3.Error:
            row = None
        finally:
            conn.close()
    try:
        data = json.loads(row[0]) if row and row[0] else {}
    except (TypeError, ValueError):
        data = {}
    return data.get("entries", []) if isinstance(data, dict) else []


def read_vscode_opened_uris(storage):
    """Current VS Code builds: state.vscdb has no recent list; storage.json keeps the opened
    folders and workspaces as keys of profileAssociations.workspaces (file:/// addresses)."""
    with tempfile.TemporaryDirectory(prefix="dockly_vscode_") as tmp:
        copy = Path(tmp) / "storage.json"
        shutil.copyfile(storage, copy)
        try:
            data = json.loads(copy.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return []
    assoc = data.get("profileAssociations") if isinstance(data, dict) else None
    workspaces = assoc.get("workspaces") if isinstance(assoc, dict) else None
    if not isinstance(workspaces, dict):
        return []
    return [{"folderUri": uri} for uri in workspaces]


def import_vscode(_args):
    appdata = os.environ.get("APPDATA")
    if not appdata:
        raise ImportFailed("No recent VS Code projects were found.")
    base = Path(appdata) / "Code" / "User" / "globalStorage"
    entries = []
    if (base / "state.vscdb").is_file():
        entries += read_vscode_recent_list(base / "state.vscdb")
    if (base / "storage.json").is_file():
        entries += read_vscode_opened_uris(base / "storage.json")
    out = Collector()
    for e in entries:
        if not isinstance(e, dict):
            continue
        path = local_path_from_uri(str(e.get("folderUri", "")))
        if not path:
            ws = e.get("workspace") if isinstance(e.get("workspace"), dict) else {}
            path = local_path_from_uri(str(ws.get("configPath", "")))
        if not path or re.match(r"^[A-Za-z]:/?$", path):
            continue  # a whole drive is not a project
        leaf = path.rstrip("/").rsplit("/", 1)[-1]
        name = leaf.rsplit(".code-workspace", 1)[0] if path.endswith(".code-workspace") else (leaf or path)
        native = path.replace("/", "\\") if os.name == "nt" else path
        # vscode://file/<path> opens the folder or workspace in VS Code itself
        out.add(name, "vscode://file/" + path, native)
    if not out.entries:
        raise ImportFailed("No recent VS Code projects were found.")
    return out


def github_get(url):
    """One GitHub API call: (parsed JSON, next-page flag). Raises ImportFailed with the message to show."""
    request = urllib.request.Request(url, headers={
        "Accept": "application/vnd.github+json",
        "User-Agent": "Dockly-import",
    })
    try:
        with urllib.request.urlopen(request, timeout=10) as reply:
            return json.loads(reply.read(4 * 1024 * 1024).decode("utf-8"))
    except urllib.error.HTTPError as error:
        if error.code == 404:
            raise ImportFailed("No GitHub user called that.")
        if error.code == 403:
            raise ImportFailed("GitHub rate limit reached - try again later.")
        raise ImportFailed("Couldn't reach GitHub.")
    except (urllib.error.URLError, OSError, ValueError):
        raise ImportFailed("Couldn't reach GitHub.")


def import_github(args):
    user = str(args.get("user", "")).strip()
    if not GITHUB_USER.match(user):
        raise ImportFailed("That doesn't look like a GitHub username.")
    out = Collector()
    started = time.monotonic()
    for page in range(1, GITHUB_MAX_PAGES + 1):
        url = (f"{GITHUB_API}/users/{urllib.parse.quote(user)}/repos"
               f"?per_page={GITHUB_PAGE}&sort=updated&page={page}")
        repos = github_get(url)
        if not isinstance(repos, list):
            raise ImportFailed("Couldn't reach GitHub.")
        for repo in repos:
            if not isinstance(repo, dict):
                continue
            html = str(repo.get("html_url", ""))
            name = str(repo.get("name", ""))
            if not is_http(html):
                continue
            desc = str(repo.get("description") or "")
            out.add(name, html, desc or f"{user} / {name}")
        if len(repos) < GITHUB_PAGE or time.monotonic() - started > GITHUB_BUDGET_S:
            break
    if not out.entries and not out.skipped:
        raise ImportFailed(f'"{user}" has no public repositories.')
    return out


# --- user plugins ------------------------------------------------------------
# A plugin is one file, <plugins folder>/<name>.py, that defines
#     def entries():  ->  list of {"name": str, "target": "http(s) URL", "sub": str}
# It runs with this helper's full user rights (plain Python, no sandbox), so Dockly only runs it
# when the user has turned on "pluginsEnabled" and the request says so. The folder comes from Dockly
# (<data folder>/plugins), never from the working directory: the helper runs with -I.
PLUGIN_BUDGET_S = 10  # one call gets this long; Dockly kills the helper after 30 s in any case
PLUGIN_NAME = re.compile(r"^[a-z0-9][a-z0-9_-]{0,39}$")


def load_plugin(folder, name):
    """Return the entries() function of <folder>/<name>.py. Only that exact file is read."""
    if not isinstance(name, str) or not PLUGIN_NAME.match(name):
        raise ImportFailed("That plugin name isn't valid. Use lower-case letters, digits, - and _.")
    if not isinstance(folder, str) or not os.path.isabs(folder):
        raise ImportFailed("The plugins folder is not set.")
    base = Path(folder).resolve()
    if not base.is_dir():
        raise ImportFailed("The plugins folder was not found.")
    try:
        path = (base / (name + ".py")).resolve(strict=True)
    except OSError:
        raise ImportFailed(f"Plugin '{name}' was not found in the plugins folder.")
    # A link inside the folder that points elsewhere is refused: the file must really sit in it.
    if path.parent != base or not path.is_file():
        raise ImportFailed(f"Plugin '{name}' is outside the plugins folder and was not loaded.")
    try:
        spec = importlib.util.spec_from_file_location("dockly_plugin_" + name, path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    except BaseException as error:  # a plugin may raise anything, including SystemExit
        raise ImportFailed(plugin_error(name, error))
    entries_fn = getattr(module, "entries", None)
    if not callable(entries_fn):
        raise ImportFailed(f"Plugin '{name}' has no entries() function.")
    return entries_fn


def plugin_error(name, error):
    text = f"Plugin '{name}' failed: {type(error).__name__}: {error}"
    return text.replace("\r", " ").replace("\n", " ")[:300]


def call_plugin(name, entries_fn):
    """Call entries() in a thread so a hung plugin cannot hold the helper past PLUGIN_BUDGET_S."""
    box = {}

    def target():
        try:
            box["value"] = entries_fn()
        except BaseException as error:
            box["error"] = error

    worker = threading.Thread(target=target, daemon=True)  # a stuck daemon thread does not block exit
    worker.start()
    worker.join(PLUGIN_BUDGET_S)
    if worker.is_alive():
        raise ImportFailed(f"Plugin '{name}' took too long (over {PLUGIN_BUDGET_S} s) and was stopped.")
    if "error" in box:
        raise ImportFailed(plugin_error(name, box["error"]))
    return box.get("value")


def import_plugin(args):
    # Gate 1 (Dockly): the setting is on. Gate 2 (here): the request says so. Both are needed.
    if args.get("enabled") is not True:
        raise ImportFailed("User plugins are turned off. Turn them on in Dockly's settings first.")
    name = args.get("name")
    entries_fn = load_plugin(args.get("dir"), name)
    result = call_plugin(name, entries_fn)
    if not isinstance(result, list):
        raise ImportFailed(f"Plugin '{name}' must return a list of entries.")
    out = Collector()
    for item in result:
        if not isinstance(item, dict):
            continue
        target = item.get("target")
        if not isinstance(target, str) or not is_http(target):
            continue  # only web addresses are imported, as for the built-in importers
        out.add(str(item.get("name", "")), target, str(item.get("sub", "")))
    if not out.entries and not out.skipped:
        raise ImportFailed(f"Plugin '{name}' returned no web addresses.")
    return out


SOURCES = {
    "firefox": import_firefox,
    "vscode": import_vscode,
    "github": import_github,
    "plugin": import_plugin,
}
for _browser in CHROMIUM:
    SOURCES[_browser] = import_chromium(_browser)


def answer(raw):
    try:
        request = json.loads(raw.decode("utf-8"))
        if request.get("v") != PROTOCOL:
            raise ImportFailed("The import helper does not match this version of Dockly.")
        source = SOURCES.get(request.get("source"))
        if source is None:
            raise ImportFailed("Unknown import source.")
        args = request.get("args")
        collected = source(args if isinstance(args, dict) else {})
        return {"v": PROTOCOL, "ok": True, "entries": collected.entries, "skipped": collected.skipped}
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
    reply_stream = sys.stdout.buffer
    # A plugin's print() must not end up in the reply: Python-level output goes to nothing.
    sys.stdout = io.TextIOWrapper(io.BytesIO(), encoding="utf-8")
    reply = encode_reply(answer(sys.stdin.buffer.read()))
    reply_stream.write(reply)
    reply_stream.flush()


if __name__ == "__main__":
    main()
