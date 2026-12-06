"""Plain data types shared by every module. No UI, no I/O."""
from __future__ import annotations

from dataclasses import dataclass, field, asdict
from enum import Enum
from typing import Any, Dict, List, Optional


class Status(str, Enum):
    AVAILABLE = "AVAILABLE"
    CONFLICT = "CONFLICT"
    SYSTEM_RESERVED = "SYSTEM_RESERVED"
    POTENTIAL_CONFLICT = "POTENTIAL_CONFLICT"
    UNKNOWN = "UNKNOWN"


# Higher number wins when several findings are combined.
STATUS_SEVERITY = {
    Status.AVAILABLE: 0,
    Status.UNKNOWN: 1,
    Status.POTENTIAL_CONFLICT: 2,
    Status.CONFLICT: 3,
    Status.SYSTEM_RESERVED: 4,
}


class ConflictType(str, Enum):
    EXACT = "exact"                    # same normalized combination
    SYSTEM_RESERVED = "system_reserved"
    KNOWN_APPLICATION = "known_application"
    LIKELY_APPLICATION = "likely_application"   # common shortcut, unverified
    INTERNAL_DUPLICATE = "internal_duplicate"    # inside our own registry
    SHARED_REGISTRY = "shared_registry"


class Source(str, Enum):
    OS_REGISTER_PROBE = "os_register_probe"      # RegisterHotKey probe (confirmed)
    SHORTCUT_FILES = "shortcut_files"            # .lnk hotkeys (known)
    SYSTEM_TABLE = "system_table"                # built-in OS reservations
    KNOWN_TABLE = "known_application_table"      # built-in list, not exhaustive
    APPLICATION_REGISTRY = "application_registry"
    SHARED_REGISTRY = "shared_registry"          # community data, not authoritative


class Confidence(str, Enum):
    CONFIRMED = "confirmed"   # observed on this machine right now
    HIGH = "high"
    MEDIUM = "medium"
    LOW = "low"


@dataclass
class Conflict:
    shortcut: str
    conflict_type: ConflictType
    source: Source
    confidence: Confidence
    status: Status
    component: Optional[str] = None      # application or system component, if known
    scope: str = "local"                 # "local" or "shared"
    detail: str = ""

    def to_dict(self) -> Dict[str, Any]:
        d = asdict(self)
        for k in ("conflict_type", "source", "confidence", "status"):
            d[k] = d[k].value if isinstance(d[k], Enum) else d[k]
        return d


@dataclass
class CheckResult:
    shortcut: str                         # normalized, or the raw input if invalid
    valid: bool
    status: Status
    errors: List[str] = field(default_factory=list)
    conflicts: List[Conflict] = field(default_factory=list)
    alternatives: List[str] = field(default_factory=list)
    # Two separate uniqueness verdicts, never merged:
    local_uniqueness: str = "unverified"   # available|conflict|reserved|potential|unverified
    shared_uniqueness: str = "not_checked"  # free|claimed|unavailable|not_checked
    globally_unique: Optional[bool] = None  # True only when the shared registry said free
    notes: List[str] = field(default_factory=list)

    def to_dict(self) -> Dict[str, Any]:
        return {
            "shortcut": self.shortcut,
            "valid": self.valid,
            "status": self.status.value,
            "errors": list(self.errors),
            "conflicts": [c.to_dict() for c in self.conflicts],
            "alternatives": list(self.alternatives),
            "local_uniqueness": self.local_uniqueness,
            "shared_uniqueness": self.shared_uniqueness,
            "globally_unique": self.globally_unique,
            "notes": list(self.notes),
        }


@dataclass
class ShortcutRecord:
    shortcut_id: str
    shortcut: str
    action: str
    app_id: str
    app_version: str
    registered_at: str
    platform: str
    metadata: Dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> Dict[str, Any]:
        return asdict(self)
