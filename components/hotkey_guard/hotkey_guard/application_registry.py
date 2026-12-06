"""Persistent registry of the shortcuts one application (or several) has assigned.

JSON file, written atomically (temp file + replace). Schema: ../schema/registry.schema.json
"""
from __future__ import annotations

import json
import os
import re
import tempfile
import threading
import uuid
from datetime import datetime, timezone
from typing import Any, Dict, List, Optional, Tuple

from . import hotkey_normalizer as N
from .hotkey_validator import validate
from .models import ShortcutRecord

SCHEMA_VERSION = 1
_ID_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._\-]{0,127}$")
MAX_META_BYTES = 4096


class RegistryError(Exception):
    pass


def now_iso() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def sanitize_record(raw: Any, default_platform: str = "windows") -> Tuple[Optional[ShortcutRecord], List[str]]:
    """Validate an untrusted record. Never trusts imported data; returns (record, errors)."""
    errs: List[str] = []
    if not isinstance(raw, dict):
        return None, ["record is not an object"]

    def s(key, maxlen=200, required=True):
        v = raw.get(key)
        if v is None or v == "":
            if required:
                errs.append(f"missing '{key}'")
            return ""
        if not isinstance(v, str) or len(v) > maxlen or any(ord(c) < 32 for c in v):
            errs.append(f"invalid '{key}'")
            return ""
        return v

    app_id = s("app_id")
    if app_id and not _ID_RE.match(app_id):
        errs.append("invalid 'app_id' (letters, digits, . _ - only)")
    action = s("action")
    version = s("app_version", 64, required=False)
    platform = s("platform", 32, required=False) or default_platform
    sid = s("shortcut_id", 128, required=False) or uuid.uuid4().hex
    if sid and not _ID_RE.match(sid):
        errs.append("invalid 'shortcut_id'")
    ts = s("registered_at", 40, required=False) or now_iso()
    meta = raw.get("metadata", {})
    if not isinstance(meta, dict) or len(json.dumps(meta, default=str)) > MAX_META_BYTES:
        errs.append("invalid or oversized 'metadata'")
        meta = {}
    v = validate(raw.get("shortcut", "") if isinstance(raw.get("shortcut"), str) else "")
    if not v.valid:
        errs.append("invalid shortcut: " + "; ".join(v.errors))
    if errs:
        return None, errs
    return ShortcutRecord(sid, v.normalized, action, app_id, version, ts, platform.lower(), meta), []


class ApplicationRegistry:
    def __init__(self, path: Optional[str] = None):
        self.path = path
        self._lock = threading.RLock()
        self._records: Dict[str, ShortcutRecord] = {}
        if path and os.path.exists(path):
            self.load()

    # -- persistence -------------------------------------------------------
    def load(self) -> None:
        with self._lock:
            try:
                with open(self.path, "r", encoding="utf-8") as f:
                    data = json.load(f)
            except (OSError, ValueError) as e:
                raise RegistryError(f"cannot read registry: {e}")
            recs, _ = self._parse_document(data)
            self._records = {r.shortcut_id: r for r in recs}

    def save(self) -> None:
        if not self.path:
            return
        with self._lock:
            d = os.path.dirname(os.path.abspath(self.path))
            os.makedirs(d, exist_ok=True)
            fd, tmp = tempfile.mkstemp(dir=d, suffix=".tmp")
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as f:
                    json.dump(self.export_document(), f, indent=2)
                os.replace(tmp, self.path)
            finally:
                if os.path.exists(tmp):
                    os.remove(tmp)

    # -- queries -----------------------------------------------------------
    def all(self) -> List[ShortcutRecord]:
        with self._lock:
            return sorted(self._records.values(), key=lambda r: (r.app_id, r.shortcut))

    def find(self, normalized: str, platform: Optional[str] = None) -> List[ShortcutRecord]:
        with self._lock:
            return [r for r in self._records.values()
                    if r.shortcut == normalized and (platform is None or r.platform == platform)]

    def get(self, shortcut_id: str) -> Optional[ShortcutRecord]:
        return self._records.get(shortcut_id)

    # -- mutation ----------------------------------------------------------
    def add(self, rec: ShortcutRecord) -> None:
        """Exact duplicates (same combination, same platform) are refused for every app."""
        with self._lock:
            dup = [r for r in self.find(rec.shortcut, rec.platform) if r.shortcut_id != rec.shortcut_id]
            if dup:
                raise RegistryError(f"{rec.shortcut} is already assigned to "
                                    f"{dup[0].app_id}:{dup[0].action}")
            self._records[rec.shortcut_id] = rec
            self.save()

    def remove(self, shortcut_id: str) -> Optional[ShortcutRecord]:
        with self._lock:
            rec = self._records.pop(shortcut_id, None)
            if rec:
                self.save()
            return rec

    # -- import / export ---------------------------------------------------
    def export_document(self) -> Dict[str, Any]:
        return {"schema_version": SCHEMA_VERSION, "exported_at": now_iso(),
                "shortcuts": [r.to_dict() for r in self.all()]}

    def export_json(self) -> str:
        return json.dumps(self.export_document(), indent=2)

    @staticmethod
    def _parse_document(data: Any):
        if not isinstance(data, dict) or data.get("schema_version") != SCHEMA_VERSION \
                or not isinstance(data.get("shortcuts"), list):
            raise RegistryError("unsupported registry document")
        good, rejected = [], []
        for i, raw in enumerate(data["shortcuts"]):
            rec, errs = sanitize_record(raw)
            if rec:
                good.append(rec)
            else:
                rejected.append({"index": i, "errors": errs})
        return good, rejected

    @staticmethod
    def parse_import(text: str):
        """Parse and sanitize a JSON document without touching any registry.

        Returns (records, rejected). Duplicates inside the document are reported by the caller
        (the manager) because only it can run the full validation pipeline.
        """
        try:
            data = json.loads(text)
        except ValueError as e:
            raise RegistryError(f"invalid JSON: {e}")
        return ApplicationRegistry._parse_document(data)
