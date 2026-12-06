"""Combines every discovery source into one CheckResult.

Local uniqueness and shared uniqueness are reported separately and never merged:
a clean local scan says nothing about other computers.
"""
from __future__ import annotations

from typing import Optional

from . import hotkey_normalizer as N
from . import system_shortcuts
from .application_registry import ApplicationRegistry
from .hotkey_validator import validate
from .local_hotkey_scanner import LocalHotkeyScanner
from .models import (CheckResult, Confidence, Conflict, ConflictType, Source, Status,
                     STATUS_SEVERITY)
from .shared_registry import SharedBackend, SharedRegistryUnavailable


class ConflictDetector:
    def __init__(self, scanner: LocalHotkeyScanner, registry: ApplicationRegistry,
                 app_id: str, shared: Optional[SharedBackend] = None, platform: str = "windows"):
        self.scanner = scanner
        self.registry = registry
        self.app_id = app_id
        self.shared = shared
        self.platform = platform

    def check(self, text: str, ignore_shortcut_id: Optional[str] = None,
              check_shared: bool = True) -> CheckResult:
        v = validate(text)
        if not v.valid:
            return CheckResult(v.normalized or text, False, Status.UNKNOWN, errors=v.errors,
                               notes=["not evaluated: the combination is not supported"])
        sc = v.normalized
        res = CheckResult(sc, True, Status.AVAILABLE)
        self._local(sc, res)
        self._internal(sc, res, ignore_shortcut_id)
        if check_shared:
            self._shared(sc, res)
        self._finish(res)
        return res

    # -- sources -----------------------------------------------------------
    def _local(self, sc, res):
        entry = system_shortcuts.lookup(sc, self.platform)
        if entry:
            res.conflicts.append(Conflict(sc, entry.conflict_type, entry.source, entry.confidence,
                                          entry.status, component=entry.component))
        res.conflicts.extend(self.scanner.scan(sc))
        probe = self.scanner.probe_result(sc)
        if probe is None:
            res.notes.append("live OS check unavailable; other applications' in-window "
                             "shortcuts cannot be enumerated")

    def _internal(self, sc, res, ignore_id):
        for r in self.registry.find(sc, self.platform):
            if r.shortcut_id == ignore_id:
                continue
            same_app = r.app_id == self.app_id
            res.conflicts.append(Conflict(
                sc, ConflictType.INTERNAL_DUPLICATE if same_app else ConflictType.EXACT,
                Source.APPLICATION_REGISTRY, Confidence.CONFIRMED, Status.CONFLICT,
                component=f"{r.app_id}:{r.action}",
                detail="already assigned in this application" if same_app
                else "already assigned to another application in the local registry"))

    def _shared(self, sc, res):
        if self.shared is None:
            return
        try:
            rec = self.shared.lookup(self.platform, sc)
        except SharedRegistryUnavailable as e:
            res.shared_uniqueness = "unavailable"
            res.notes.append(f"shared registry unavailable ({e}); result is local-only")
            return
        if rec is None:
            res.shared_uniqueness = "free"
        elif rec.app_id == self.app_id:
            res.shared_uniqueness = "free"      # our own claim
            res.notes.append("shortcut is claimed in the shared registry by this application")
        else:
            res.shared_uniqueness = "claimed"
            res.conflicts.append(Conflict(
                sc, ConflictType.SHARED_REGISTRY, Source.SHARED_REGISTRY, Confidence.MEDIUM,
                Status.CONFLICT, component=rec.app_id, scope="shared",
                detail="claimed by another application in the community registry"))

    # -- verdict -------------------------------------------------------------
    def _finish(self, res: CheckResult) -> None:
        local = [c for c in res.conflicts if c.scope == "local"]
        if any(c.status == Status.SYSTEM_RESERVED for c in local):
            res.local_uniqueness = "reserved"
        elif any(c.status == Status.CONFLICT for c in local):
            res.local_uniqueness = "conflict"
        elif local:
            res.local_uniqueness = "potential"
        elif self.scanner.can_verify:
            res.local_uniqueness = "available"
        else:
            res.local_uniqueness = "unverified"

        worst = Status.AVAILABLE
        for c in res.conflicts:
            if STATUS_SEVERITY[c.status] > STATUS_SEVERITY[worst]:
                worst = c.status
        if worst == Status.AVAILABLE and res.local_uniqueness == "unverified" \
                and res.shared_uniqueness != "free":
            worst = Status.UNKNOWN          # nothing verified at all
        res.status = worst
        res.globally_unique = True if (res.shared_uniqueness == "free" and worst == Status.AVAILABLE) \
            else (False if res.shared_uniqueness == "claimed" else None)
        if res.globally_unique is None and worst == Status.AVAILABLE:
            res.notes.append("not proven globally unique")
