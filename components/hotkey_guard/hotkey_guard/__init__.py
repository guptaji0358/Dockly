"""hotkey_guard: reusable global-hotkey discovery, conflict detection and uniqueness checking."""
from .hotkey_manager import (HotkeyManager, Policy, configure, check_hotkey, find_conflicts,
                             register_hotkey, unregister_hotkey, suggest_alternatives,
                             get_registered_hotkeys, validate_hotkey_uniqueness,
                             sync_shared_registry)
from .shared_registry import FileSharedBackend, HttpSharedBackend, SharedRegistryUnavailable
from .local_hotkey_scanner import LocalHotkeyScanner
from .models import Status

__all__ = ["HotkeyManager", "Policy", "configure", "check_hotkey", "find_conflicts",
           "register_hotkey", "unregister_hotkey", "suggest_alternatives",
           "get_registered_hotkeys", "validate_hotkey_uniqueness", "sync_shared_registry",
           "FileSharedBackend", "HttpSharedBackend", "SharedRegistryUnavailable",
           "LocalHotkeyScanner", "Status"]
__version__ = "1.0.0"
