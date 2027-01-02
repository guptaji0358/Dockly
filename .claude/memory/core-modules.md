# Core C++ modules (`scripts/Cpp/include/*.h`, `scripts/Cpp/src/*.cpp`)

All in static lib `lhcore` except the three image providers (in `DocklyApp`). Line counts are
approximate sizes at time of analysis.

| Module | Role |
|---|---|
| `lhtypes.h` | `LH` namespace enums: Category, Status, Mode (Category/Favorites/Recent/Members), LaunchResult; `SiteViewBase = 100` |
| `item.h/.cpp` | `Item` struct, JSON (de)serialisation, `normalizedTarget`, `normalizedLaunch` (target + args = card identity), `parseTags` (lowercase, unique, sorted, max 12) |
| `appsettings` | Flat key/value store; `defaults()` is the authoritative key list; `set()` ignores unknown keys and converts to the default's type; JSON load/save via `QSaveFile` |
| `database` | SQLite access (see data-and-settings.md): items, members, recents, catalog, backup export/import |
| `appcore` (2.4k lines; `appcore_guard.cpp` holds guard glue) | Central façade, singleton `AppCore::instance()`. Owns settings, theme, Database, Connectors, Sites, RunningApps, Gamepad, PerfMonitor. Item CRUD, launching, quick search, drag-drop, collections, catalog scan, validation, backup, icon caches, favicon fetch, memory trim. Most `Q_INVOKABLE`s that QML calls live here |
| `itemmodel` | `QAbstractListModel` over id lists; properties category/mode/search/collectionId/tag; roles include Running and Tags. Registered to QML as `LH.ItemModel` |
| `theme` | Resolves skin (neon/playful/editorial), dark/light, palette, accent and shape tokens into QML-bindable properties; `palettes()`, `categoryColor()`, `cardColor()` |
| `softwarescanner` | Program discovery and naming (software-scanner.md) |
| `relocate` | "Locate Again": finds a moved program, file or folder (pure, runs on a worker) |
| `sites` | User-editable site rules stored in `sites.json`; hides Deck-placed links from site views (`Sites::groups`, sites.cpp:248) (connectors-and-sites.md) |
| `connectors` | Loopback HTTP bridge + Chromium/VS Code/GitHub/Firefox importers (connectors-and-sites.md) |
| `pyhelper` | Runs `connectors/python/dockly_import.py` and the bundled Python (connectors-and-sites.md, python-integration.md) |
| `webcleanup` | Web link check and cleanup; runs `dockly_linkcheck.py` (connectors-and-sites.md) |
| `guard*` (`guardengine`, `guardexec`, `guardledger`, `guardstartup`, `guardstore`, `*_win.cpp`) | Process Guard: dry-run engine, executor, recovery ledger, startup management (guard-dryrun.md, guard-enforcement.md) |
| `procinspect` | Stage 2 read-only process discovery (process-inspection.md) |
| `nativebridge`, `rustflow`, `rusttext` | Loader and wrappers for `dockly_native.dll` (only with `DOCKLY_NATIVE`; `rustflow`/`rusttext` are used by the core) |
| `httpfetch`, `browserdiscovery` | Shared HTTP GET helper; discovery of installed browsers |
| `dockguard` | Edge-dock behaviour engine: fullscreen detection, pointer-intent scoring, click-through, idle hide, "calm apps", lifting the dock above topmost windows. Supports a second window/zones for a bent or split dock |
| `runningapps` | Polls top-level windows (about every 2 s, only when enabled); maps exe path to item ids; `focus(id)` brings a window forward |
| `perfmonitor` | Samples CPU/RAM/GPU (PDH); drives Lite mode (manual or auto with per-resource thresholds, a few seconds hot/cool hysteresis) |
| `gamepad` | XInput loaded at runtime; stick/d-pad/buttons/chord signals; polled only when enabled |
| `hotkey` | `GlobalHotkey`: Windows `RegisterHotKey` + native event filter; `setSequence` returns false on parse failure or conflict |
| `tray` | `TrayController` (`QSystemTrayIcon`); signals to show window, reveal dock, open item, quit |
| `soundmanager` | The only sound source: turns `message(text, kind)`, `launchResult`, `favorited`, `guardActions` into cues; mute rules, 150 ms gap, releases `QSoundEffect`s 5 s after the last cue. Owned by `app_main`, attached just before `app.exec()` so startup is silent; muted for screenshot / uiscript runs |
| `iconpack` | SVG icon set embedded as markup (nav, toolbar, card buttons, logo); recoloured at render time |
| `item/icon/screen imageprovider` | QML `image://item/`, `image://icon/`, `image://screen/` sources |

## AppCore key behaviours (verified in headers; details in `appcore.cpp`)

- `launch(id)` returns an `LH::LaunchResult`; brings an already-open program forward when
  `focusRunning`. `launchNew` always starts a fresh instance. `launchAll(collection)` spaces items
  by `workspaceDelay` and skips missing ones.
- `quickSearch(query, limit)` returns rows `{id, name, subtitle, category, categoryName, iconSource}`;
  `#` queries return filter rows (`filter = true`, `token`).
- Web shortcuts are auto-filed into their Site group unless `setAutoFile(false)` (importers that
  pick their own group switch it off).
- `changed()` clears the row cache and emits `itemsChanged`; saves are debounced via `m_saveTimer`.
- `addDropped` routes by type: programs -> Software, media -> Entertainment, other files ->
  Documents (or the current hub for unknown types), `http(s)` links -> Web; duplicates skipped.
  With `favorite` (dock drops) an item already in the library is pinned too. Returns the new count only;
  its `message` text also reports pinned, already-there and unusable entries.
  Any file type is taken; the path must be absolute, a file or folder, and readable (`canRead`: only
  access denied refuses, a locked file passes). A folder ignores its "extension".
- `addDropped`, `addDroppedTo`, `addFiles` set `m_batching` so `changed()` emits once per drop
  (2026-12-07: 500 files went from ~36 s / 3 GiB to ~2.5 s / 260 MiB).
- Lite mode (`applyLite`) slows Dockly's own background checks and lightens icons.
- Backup/restore: `backupTo`/`restoreFrom` use `Database::exportAll/importAll` (replaces library).

## Locate Again (2027-01-02)

`AppCore::autoRelocate` copies the catalog, then `Relocate::find` runs on a worker: catalog plus
same-named Start menu shortcuts first (programs), else a level-by-level disk search (10 s, local
drives, AppData for programs). A sure match is applied (`relocateTo`, with a toast); otherwise
`relocateFinished(id, false, choices)` and `Main.qml::offerLocation` asks. Installers are never
applied without asking.

## Conventions seen in code

- C++17, Qt idioms (signals/slots, `Q_PROPERTY` for QML binding, `Q_INVOKABLE` for actions).
- Pure helpers in `softwarescanner` are separated from Win32 collectors so tests can feed
  synthetic records (`mergeRecords`, `rankNames`, `looksLikeNoise`).
- Windows-only code is guarded by `#ifdef Q_OS_WIN` with stub fallbacks.
