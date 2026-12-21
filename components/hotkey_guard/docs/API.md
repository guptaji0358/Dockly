# hotkey_guard – public API

Pure Python 3.9+, standard library only, no UI dependency. All functions return JSON-serializable
dicts/lists. Import: `import hotkey_guard as hg`.

## Setup
```python
mgr = hg.HotkeyManager(app_id="com.example.app", app_version="1.0",
                       registry_path="hotkeys.json",            # None = in-memory
                       shared=hg.FileSharedBackend("shared.json"),  # or HttpSharedBackend(url, token), or None
                       policy=hg.Policy.strict())               # default: only AVAILABLE may register
hg.configure(mgr)   # optional: enables the module-level functions below
```
`Policy.permissive()` also allows UNKNOWN and POTENTIAL_CONFLICT. CONFLICT and SYSTEM_RESERVED are never registrable.

## Functions (module level = same names on `HotkeyManager`)
| Function | Returns |
|---|---|
| `check_hotkey(shortcut)` | full result (below), with `alternatives` when not AVAILABLE |
| `find_conflicts(shortcut)` | list of conflict dicts |
| `validate_hotkey_uniqueness(shortcut)` | status plus the separate local/shared verdicts |
| `register_hotkey(shortcut, action, metadata=None, replace_action=False, use_shared=True)` | `{registered, reason, check, record, shared_claimed}` |
| `unregister_hotkey(shortcut)` | `{unregistered, reason, shared_released}` |
| `suggest_alternatives(shortcut, limit=3)` | list of shortcuts, each already validated AVAILABLE |
| `get_registered_hotkeys()` | list of records |
| `sync_shared_registry()` | `{synced, reason, lost, published}` |
| `mgr.update_hotkey(old, new)` | like register; the old assignment is kept unless the new one succeeds |
| `mgr.revalidate_all()` | list of check results, one per registered shortcut, each with `shortcut_id`, `action`, `app_id` and `needs_attention` (true for CONFLICT or SYSTEM_RESERVED); call on startup, after import, after sync, after a change |
| `mgr.export_json()` / `mgr.import_json(text, apply=True)` | with `apply=False` nothing is saved; import returns `{imported, rejected, duplicates}`; records are sanitized and checked, never overwrite |

`register_hotkey` reasons: `invalid`, `blocked_by_policy`, `action_already_has_shortcut` (nothing is
replaced silently), `claimed_in_shared_registry`, `duplicate_in_registry`.

## Check result
```
shortcut, valid, status, errors[], notes[], alternatives[],
local_uniqueness:  available | conflict | reserved | potential | unverified
shared_uniqueness: free | claimed | unavailable | not_checked
globally_unique:   true only if the shared registry said free; false if claimed; else null
conflicts[]: {shortcut, conflict_type, source, confidence, status, component, scope(local|shared), detail}
```
Status: AVAILABLE, CONFLICT, SYSTEM_RESERVED, POTENTIAL_CONFLICT, UNKNOWN (also returned when no live
check is possible and nothing else is known).
conflict_type: exact, system_reserved, known_application, likely_application, internal_duplicate, shared_registry.
source: os_register_probe, shortcut_files, system_table, known_application_table, application_registry, shared_registry.
confidence: confirmed (observed live), high, medium, low.

## What local detection really does (Windows)
1. **RegisterHotKey probe**: registers the combination for an instant and releases it; failure with
   error 1409 = another process owns it (confirmed). No keystrokes are read or logged.
2. **Start Menu / Desktop `.lnk` hotkeys**: read from the shortcut-file header (known).
3. **Built-in table** (`system_shortcuts.py`): OS reservations, well-known and common application shortcuts. Curated, not complete.

Not detectable: in-window shortcuts of other applications, and hotkeys held by other user sessions.
Local "available" never implies global uniqueness.

## Shared registry
Backends implement `claim / release / lookup / list_all`. `claim` must be atomic (first claimant wins;
the same `app_id` may re-claim). `FileSharedBackend` uses a lock file. `HttpSharedBackend` expects:
`GET /hotkeys/{platform}/{shortcut}` (200 record / 404), `PUT` same path with the record
(200/201 ok, 409 + current record if another app owns it), `DELETE ...?app_id=` , `GET /hotkeys`.
HTTPS is required except for localhost. Every record read from a backend is re-sanitized.
Network failure raises `SharedRegistryUnavailable` internally; the manager falls back to local-only and says so in `notes`.

## Adding a platform
Add a table in `system_shortcuts.py`, a probe in `local_hotkey_scanner.py`, and pass `platform=`.
Until then non-Windows checks return UNKNOWN unless a table or shared registry says otherwise.

JSON registry schema: `schema/registry.schema.json`. Tests: `python -m pytest tests` (run from this folder; `python -m unittest` needs the folder on `sys.path`).
