"""Optional community registry of claimed shortcuts.

This is NOT an authoritative list of installed applications; it only knows what users
chose to publish. All records read from a backend are untrusted and sanitized again.

Backends:
  FileSharedBackend  - JSON file on a shared folder (also used by the tests).
  HttpSharedBackend  - small REST protocol (documented in docs/API.md).
Any object with the SharedBackend methods works, so a real service can be plugged in.
The claim operation must be atomic on the server: first claimant wins.
"""
from __future__ import annotations

import abc
import json
import os
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass
from typing import Any, Dict, List, Optional
from urllib.parse import urlparse

from .application_registry import sanitize_record, now_iso
from .models import ShortcutRecord


class SharedRegistryUnavailable(Exception):
    """Network/service failure. Callers fall back to local-only operation."""


@dataclass
class ClaimResult:
    ok: bool
    owner: Optional[ShortcutRecord] = None   # current holder when ok is False
    created: bool = False


def key_of(platform: str, shortcut: str) -> str:
    return f"{platform}:{shortcut}"


def _clean(raw: Any) -> Optional[ShortcutRecord]:
    rec, _ = sanitize_record(raw)
    return rec


class SharedBackend(abc.ABC):
    @abc.abstractmethod
    def claim(self, rec: ShortcutRecord) -> ClaimResult: ...
    @abc.abstractmethod
    def release(self, platform: str, shortcut: str, app_id: str) -> bool: ...
    @abc.abstractmethod
    def lookup(self, platform: str, shortcut: str) -> Optional[ShortcutRecord]: ...
    @abc.abstractmethod
    def list_all(self) -> List[ShortcutRecord]: ...


class FileSharedBackend(SharedBackend):
    def __init__(self, path: str, lock_timeout: float = 5.0):
        self.path = path
        self.lock_path = path + ".lock"
        self.lock_timeout = lock_timeout

    class _Lock:
        def __init__(self, outer):
            self.o = outer

        def __enter__(self):
            end = time.time() + self.o.lock_timeout
            while True:
                try:
                    fd = os.open(self.o.lock_path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                    os.close(fd)
                    return
                except (FileExistsError, PermissionError):   # Windows reports a pending delete as PermissionError
                    try:   # break a lock left behind by a crashed process
                        if time.time() - os.path.getmtime(self.o.lock_path) > 30:
                            os.remove(self.o.lock_path)
                            continue
                    except OSError:
                        pass
                    if time.time() > end:
                        raise SharedRegistryUnavailable("shared registry is locked")
                    time.sleep(0.02)
                except OSError as e:
                    raise SharedRegistryUnavailable(str(e))

        def __exit__(self, *a):
            try:
                os.remove(self.o.lock_path)
            except OSError:
                pass

    def _read(self) -> Dict[str, Any]:
        try:
            with open(self.path, "r", encoding="utf-8") as f:
                data = json.load(f)
            return data if isinstance(data, dict) else {}
        except FileNotFoundError:
            return {}
        except (OSError, ValueError) as e:
            raise SharedRegistryUnavailable(f"cannot read shared registry: {e}")

    def _write(self, data: Dict[str, Any]) -> None:
        tmp = self.path + ".tmp"
        try:
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump(data, f, indent=2)
            os.replace(tmp, self.path)
        except OSError as e:
            raise SharedRegistryUnavailable(str(e))

    def claim(self, rec):
        k = key_of(rec.platform, rec.shortcut)
        with self._Lock(self):
            data = self._read()
            cur = _clean(data.get(k))
            if cur and cur.app_id != rec.app_id:
                return ClaimResult(False, cur)
            data[k] = rec.to_dict()
            self._write(data)
            return ClaimResult(True, cur, created=cur is None)

    def release(self, platform, shortcut, app_id):
        k = key_of(platform, shortcut)
        with self._Lock(self):
            data = self._read()
            cur = _clean(data.get(k))
            if cur is None or cur.app_id != app_id:
                return False
            del data[k]
            self._write(data)
            return True

    def lookup(self, platform, shortcut):
        return _clean(self._read().get(key_of(platform, shortcut)))

    def list_all(self):
        return [r for r in (_clean(v) for v in self._read().values()) if r]


class HttpSharedBackend(SharedBackend):
    """REST: GET/PUT/DELETE {base}/hotkeys/{platform}/{shortcut}; PUT is create-if-absent
    for a different app (409 + current record when taken). HTTPS required except localhost."""

    def __init__(self, base_url: str, api_token: Optional[str] = None, timeout: float = 5.0):
        u = urlparse(base_url)
        if u.scheme != "https" and u.hostname not in ("localhost", "127.0.0.1", "::1"):
            raise ValueError("shared registry URL must use https")
        self.base = base_url.rstrip("/")
        self.token = api_token
        self.timeout = timeout

    def _call(self, method: str, path: str, body: Optional[dict] = None):
        data = json.dumps(body).encode() if body is not None else None
        req = urllib.request.Request(self.base + path, data=data, method=method)
        req.add_header("Content-Type", "application/json")
        req.add_header("User-Agent", "hotkey-guard")
        if self.token:
            req.add_header("Authorization", "Bearer " + self.token)
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as r:
                raw = r.read(1_000_000)
                return r.status, (json.loads(raw) if raw else None)
        except urllib.error.HTTPError as e:
            try:
                payload = json.loads(e.read(1_000_000) or b"null")
            except ValueError:
                payload = None
            if e.code in (404, 409):
                return e.code, payload
            raise SharedRegistryUnavailable(f"HTTP {e.code}")
        except (urllib.error.URLError, OSError, ValueError) as e:
            raise SharedRegistryUnavailable(str(e))

    @staticmethod
    def _path(platform, shortcut):
        q = urllib.parse.quote
        return f"/hotkeys/{q(platform, safe='')}/{q(shortcut, safe='')}"

    def claim(self, rec):
        st, body = self._call("PUT", self._path(rec.platform, rec.shortcut), rec.to_dict())
        if st == 409:
            return ClaimResult(False, _clean(body))
        return ClaimResult(True, None, created=(st == 201))

    def release(self, platform, shortcut, app_id):
        st, _ = self._call("DELETE", self._path(platform, shortcut) + "?app_id=" + urllib.parse.quote(app_id))
        return st != 404 and st != 409

    def lookup(self, platform, shortcut):
        st, body = self._call("GET", self._path(platform, shortcut))
        return None if st == 404 else _clean(body)

    def list_all(self):
        st, body = self._call("GET", "/hotkeys")
        items = body.get("shortcuts", []) if isinstance(body, dict) else []
        return [r for r in (_clean(i) for i in items) if r]
