# Remaining C++ that could be refactored or rewritten in Rust

Inventory of 2026-12-03 (after ABI 8), from function lists and spot checks, not a line-by-line read.
Nothing here is scheduled: ask the user before starting one. Method:
[rust-migration.md](rust-migration.md). Files are in `scripts/src/`.

## A. Decision logic, portable the same way as before

| # | Task | Where |
|---|---|---|
| 1 | Add-item rules: URL completion, automatic name, dropped-item category | `appcore.cpp` (`normalizeUrl`, `autoName`, `addDroppedItem`) |
| 2 | Quick search `#` filter parsing and matching | `appcore.cpp` `quickSearch` |
| 3 | Scanner text rules: noise, installer and exe-name checks, version stripping, friendly name, registry value parsing, env expansion, AUMID checks | `softwarescanner.cpp` (most use Qt regex) |
| 4 | Scanner first grouping pass and source priority | `softwarescanner.cpp` `mergeRecords` |
| 5 | Browser engine classification | `browserdiscovery.cpp` |
| 6 | Bookmark tree walk and local-URI parsing | `connectors.cpp` |
| 7 | Bridge request parsing and access checks (security-sensitive) | `connectors.cpp` |
| 8 | Site suggestion counting and group ordering | `sites.cpp` |
| 9 | Setting range validation and defaults | `appsettings.cpp` |
| 10 | Dock idle/peek timing, speed tracking, wall and full-screen decisions | `dockguard.cpp` |
| 11 | Lite-mode threshold decision | `perfmonitor.cpp` |
| 12 | Gamepad button/stick handling, hotkey key mapping | `gamepad.cpp`, `hotkey.cpp` |
| 13 | Running-app window matching | `runningapps.cpp` |
| 14 | Process path rules: shared location, package family, card reference | `procinspect.cpp`, `procinspect_attr.cpp` |

## B. Left in C++ on purpose earlier; porting reverses that decision

| # | Task | Where |
|---|---|---|
| 15 | Guard executor sequence (`enforceClosed`, `applyOpen`, callbacks into `ProcessOps`) | `guardexec.cpp` |
| 16 | Startup manager, startup attribution, `planStartup`, recovery | `guardstartup.cpp`, `guardledger.cpp` |
| 17 | `closedCardsOf`, guard sentences, policy building | `guardexec.cpp`, `guardengine.cpp`, `appcore_guard.cpp` |

## C. Windows adapters (Rust needs hand-written Win32 FFI, as in `devices/os.rs`)

| # | Task | Where |
|---|---|---|
| 18 | Process collection and guard facts | `procinspect_win.cpp`, `guardengine_win.cpp` |
| 19 | Process actions (close, terminate, priority) | `guardexec_win.cpp` |
| 20 | Startup entries backend | `guardstartup_win.cpp` |
| 21 | Scanner collectors: Start menu, registry, Apps folder, shortcuts, version info | `softwarescanner.cpp` |
| 22 | CPU, GPU, RAM readers | `perfmonitor.cpp` |

## D. Needs a design decision first

| # | Task | Why |
|---|---|---|
| 23 | Storage: `database.cpp`, `guardstore.cpp` (SQLite, DPAPI) | needs a SQLite crate; `native/` has no third-party crates |
| 24 | JSON files and backup/restore (`sites.json`, settings, export/import) | needs a JSON crate or staying in Qt |
| 25 | Favicon fetching and the update check | needs an HTTP stack |

## Stays C++ while the UI is Qt/QML

`appcore.cpp` as the QML facade (icons, dialogs, launching, clipboard), `itemmodel.cpp`, image
providers, `theme.cpp`, `tray.cpp`, `iconpack.cpp`, `app_main.cpp`, `launcher_main.c`,
`nativebridge.cpp`, Qt signal and timer wiring in every class.

## Cleanup inside the Rust layer and follow-ups

- Split the exports in `native/src/lib.rs` (about 500 lines) into one FFI file per module.
- Silence the `TRI_YES is never used` warning in `guard.rs`.
- The reference headers in `scripts/main/` (`*_reference.h`) can go once the ports are trusted.
- Redeploy `dist\`, push `website-dev`, try the dock hover by hand.
- Unexplained: one first launch of a scratch deploy hung over 60 s.
