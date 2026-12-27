"""Public interface. Everything returns plain dicts (JSON-serializable), never UI text."""
from __future__ import annotations

import os
import sys
import uuid
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional

from . import alternative_generator
from .application_registry import (ApplicationRegistry, RegistryError, now_iso)
from .conflict_detector import ConflictDetector
from .hotkey_validator import validate
from .local_hotkey_scanner import LocalHotkeyScanner
from .models import CheckResult, ShortcutRecord, Status
from .shared_registry import SharedBackend, SharedRegistryUnavailable


@dataclass
class Policy:
    """Which statuses may still be registered. Defaults are conservative."""
    allow: set = field(default_factory=lambda: {Status.AVAILABLE})

    @classmethod
    def strict(cls): return cls({Status.AVAILABLE})
    @classmethod
    def permissive(cls): return cls({Status.AVAILABLE, Status.UNKNOWN, Status.POTENTIAL_CONFLICT})


class HotkeyManager:
    def _refresh_registry(self) -> None:
        """Reload from disk so the check and the save see other processes' records."""
        if self.registry.path and os.path.exists(self.registry.path):
            try:
                self.registry.load()
            except RegistryError:
                pass   # unreadable file: keep the in-memory view; add/save reports the problem

    def __init__(self, app_id: str, app_version: str = "0", registry_path: Optional[str] = None,
                 shared: Optional[SharedBackend] = None, policy: Optional[Policy] = None,
                 scanner: Optional[LocalHotkeyScanner] = None, platform: Optional[str] = None):
        self.app_id = app_id
        self.app_version = app_version
        self.platform = platform or ("windows" if sys.platform == "win32" else sys.platform)
        self.policy = policy or Policy.strict()
        self.registry = ApplicationRegistry(registry_path)
        self.scanner = scanner or LocalHotkeyScanner(platform=self.platform)
        self.shared = shared
        self.detector = ConflictDetector(self.scanner, self.registry, app_id, shared, self.platform)

    # -- checking --------------------------------------------------------------
    def check_hotkey(self, shortcut: str, with_alternatives: bool = True,
                     _ignore_id: Optional[str] = None) -> Dict[str, Any]:
        r = self.detector.check(shortcut, ignore_shortcut_id=_ignore_id)
        if with_alternatives and r.valid and r.status != Status.AVAILABLE:
            r.alternatives = alternative_generator.suggest(
                r.shortcut, lambda c: self.detector.check(c, check_shared=True))
        return r.to_dict()

    def find_conflicts(self, shortcut: str) -> List[Dict[str, Any]]:
        return self.check_hotkey(shortcut, with_alternatives=False)["conflicts"]

    def validate_hotkey_uniqueness(self, shortcut: str) -> Dict[str, Any]:
        r = self.check_hotkey(shortcut, with_alternatives=False)
        return {k: r[k] for k in ("shortcut", "valid", "status", "local_uniqueness",
                                  "shared_uniqueness", "globally_unique", "notes")}

    def suggest_alternatives(self, shortcut: str, limit: int = 3) -> List[str]:
        v = validate(shortcut)
        if not v.valid:
            return []
        return alternative_generator.suggest(v.normalized, self.detector.check, limit)

    # -- registration ----------------------------------------------------------
    def register_hotkey(self, shortcut: str, action: str, metadata: Optional[dict] = None,
                        replace_action: bool = False, use_shared: bool = True) -> Dict[str, Any]:
        """Validate, check, then register. Never replaces anything unless replace_action=True."""
        self._refresh_registry()   # another process may have written the file since we loaded it
        check = self.check_hotkey(shortcut)
        out = {"registered": False, "check": check, "record": None, "shared_claimed": False,
               "reason": None}
        if not check["valid"]:
            out["reason"] = "invalid"
            return out
        status = Status(check["status"])
        if status not in self.policy.allow:
            out["reason"] = "blocked_by_policy"
            return out
        existing = [r for r in self.registry.all() if r.app_id == self.app_id and r.action == action]
        if existing and not replace_action:
            out["reason"] = "action_already_has_shortcut"
            return out
        rec = ShortcutRecord(uuid.uuid4().hex, check["shortcut"], action, self.app_id,
                             self.app_version, now_iso(), self.platform, dict(metadata or {}))
        claimed = False
        if self.shared is not None and use_shared:
            try:
                cr = self.shared.claim(rec)           # atomic: first claimant wins
            except SharedRegistryUnavailable as e:
                check["notes"].append(f"shared claim skipped, service unavailable ({e})")
                cr = None
            else:
                if not cr.ok:
                    out["reason"] = "claimed_in_shared_registry"
                    check["shared_uniqueness"] = "claimed"
                    return out
                claimed = True
        removed = []
        try:
            for old in existing:
                if self.registry.remove(old.shortcut_id) is not None:
                    removed.append(old)
            self.registry.add(rec)
        except RegistryError as e:
            for old in removed:                     # roll back: the old assignment stays intact
                self.registry.add(old)
            if claimed:
                self._release_shared(rec)
            out["reason"] = "duplicate_in_registry"
            check["notes"].append(str(e))
            return out
        out.update(registered=True, record=rec.to_dict(), shared_claimed=claimed)
        return out

    def update_hotkey(self, old_shortcut: str, new_shortcut: str) -> Dict[str, Any]:
        """Change an existing assignment. The old one stays untouched unless the new one passes."""
        v_old = validate(old_shortcut)
        recs = [r for r in self.registry.find(v_old.normalized, self.platform) if r.app_id == self.app_id]
        if not recs:
            return {"registered": False, "reason": "not_registered", "check": None, "record": None,
                    "shared_claimed": False}
        old = recs[0]
        res = self.register_hotkey(new_shortcut, old.action, old.metadata, replace_action=True)
        if res["registered"]:
            self._release_shared(old)
        return res

    def unregister_hotkey(self, shortcut: str) -> Dict[str, Any]:
        v = validate(shortcut)
        recs = [r for r in self.registry.find(v.normalized, self.platform) if r.app_id == self.app_id]
        if not recs:
            return {"unregistered": False, "reason": "not_registered", "shared_released": False}
        self.registry.remove(recs[0].shortcut_id)
        return {"unregistered": True, "reason": None, "shared_released": self._release_shared(recs[0])}

    def _release_shared(self, rec: ShortcutRecord) -> bool:
        if self.shared is None:
            return False
        try:
            return bool(self.shared.release(rec.platform, rec.shortcut, rec.app_id))
        except SharedRegistryUnavailable:
            return False

    def get_registered_hotkeys(self) -> List[Dict[str, Any]]:
        return [r.to_dict() for r in self.registry.all()]

    # -- revalidation / import / sync -------------------------------------------
    def revalidate_all(self) -> List[Dict[str, Any]]:
        """Re-run the full check on every registered shortcut (startup, import, sync, change)."""
        self.scanner.refresh()
        out = []
        for r in self.registry.all():
            c = self.detector.check(r.shortcut, ignore_shortcut_id=r.shortcut_id)
            d = c.to_dict()
            d.update(shortcut_id=r.shortcut_id, action=r.action, app_id=r.app_id,
                     needs_attention=c.status in (Status.CONFLICT, Status.SYSTEM_RESERVED))
            out.append(d)
        return out

    def export_json(self) -> str:
        return self.registry.export_json()

    def import_json(self, text: str, apply: bool = True) -> Dict[str, Any]:
        """Imported data is untrusted: each record is sanitized, de-duplicated and run through
        the normal check. Nothing existing is overwritten; conflicting records are rejected."""
        try:
            records, rejected = ApplicationRegistry.parse_import(text)
        except RegistryError as e:
            return {"imported": [], "rejected": [{"errors": [str(e)]}], "duplicates": []}
        imported, dups, seen = [], [], {}
        for rec in records:
            k = (rec.platform, rec.shortcut)
            if k in seen:
                dups.append({"shortcut": rec.shortcut, "actions": [seen[k].action, rec.action],
                             "reason": "duplicate_inside_import"})
                continue
            seen[k] = rec
            held = self.registry.find(rec.shortcut, rec.platform)
            if held:
                # Any existing holder wins, even one with the same shortcut_id: never overwrite.
                rejected.append({"shortcut": rec.shortcut,
                                 "errors": [f"already assigned to {held[0].app_id}:{held[0].action}"]})
                continue
            res = self.detector.check(rec.shortcut, ignore_shortcut_id=rec.shortcut_id)
            if res.status not in self.policy.allow:
                rejected.append({"shortcut": rec.shortcut, "errors": [f"status {res.status.value}"]})
                continue
            if apply:
                try:
                    self.registry.add(rec)
                except RegistryError as e:
                    rejected.append({"shortcut": rec.shortcut, "errors": [str(e)]})
                    continue
            imported.append(rec.to_dict())
        return {"imported": imported, "rejected": rejected, "duplicates": dups}

    def sync_shared_registry(self) -> Dict[str, Any]:
        """Re-publish our claims that are missing and report claims lost to other applications."""
        if self.shared is None:
            return {"synced": False, "reason": "shared_registry_disabled", "lost": [], "published": []}
        lost, published = [], []
        try:
            for r in self.registry.all():
                if r.app_id != self.app_id:
                    continue
                cr = self.shared.claim(r)
                if not cr.ok:
                    lost.append({"shortcut": r.shortcut, "action": r.action,
                                 "owner": cr.owner.app_id if cr.owner else None})
                elif cr.created:
                    published.append(r.shortcut)
        except SharedRegistryUnavailable as e:
            return {"synced": False, "reason": f"unavailable: {e}", "lost": lost, "published": published}
        return {"synced": True, "reason": None, "lost": lost, "published": published}


# -- module-level convenience API (one default manager per process) -----------------------
_default: Optional[HotkeyManager] = None


def configure(manager: HotkeyManager) -> None:
    global _default
    _default = manager


def _m() -> HotkeyManager:
    if _default is None:
        raise RuntimeError("call hotkey_guard.configure(HotkeyManager(...)) first")
    return _default


def check_hotkey(shortcut): return _m().check_hotkey(shortcut)
def find_conflicts(shortcut): return _m().find_conflicts(shortcut)
def register_hotkey(shortcut, action, **kw): return _m().register_hotkey(shortcut, action, **kw)
def unregister_hotkey(shortcut): return _m().unregister_hotkey(shortcut)
def suggest_alternatives(shortcut): return _m().suggest_alternatives(shortcut)
def get_registered_hotkeys(): return _m().get_registered_hotkeys()
def validate_hotkey_uniqueness(shortcut): return _m().validate_hotkey_uniqueness(shortcut)
def sync_shared_registry(): return _m().sync_shared_registry()
