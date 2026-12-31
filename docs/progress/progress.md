# Dockly — Progress Checklist (static)

- **Scope:** Verification tasks TASK-001 to TASK-019 from the review rev-20261227-203505.
- **Updated:** 2026-12-31. Status is written by hand; it is not generated.
- **Rule used:** Completed only when there is concrete evidence. Partial when some checks ran. Not started when no check ran. Blocked when it waits on a user approval or action.

## Summary

| Status (schema) | Count | Tasks |
|---|---|---|
| completed | 11 | TASK-001, 002, 005, 007, 008, 011, 012, 013, 015, 017, 019 |
| needs_verification | 5 | TASK-004, 006, 010, 014, 018 |
| remaining | 3 | TASK-003, 009, 016 |

Verified completion: 57.9% (11 of 19). Needs verification: 26.3%. Remaining: 15.8%.

## Completed

- **TASK-011: Browser bookmarks, GitHub and VS Code connectors.** Confirmed by you in Dockly on 2026-12-28: GitHub list (49 repos), VS Code list (after fix commit 1bba6cc), and browser import counts. Open follow-up: drop the drive-root "c:" VS Code entry.

- **TASK-017: Data files and legacy data.json migration.** Empty data folder and legacy migration checked in test folders.
- **TASK-019: Automated test suites pass.** core_test 107 of 107 passing. guard_test, guard3_test and native_test pass. Named tests scanFillsCatalogOnlyOnDemand and catalogRefreshNeverTouchesUserCards pass.

- **TASK-007: Colour themes and skins.** Neon, Playful and Editorial in light and dark, the default and six other colour themes in light, and a custom accent overriding the Ocean theme. (2026-12-31, MSVC build.)
- **TASK-008: Real website favicons with letter-tile fallback.** Real favicons loaded for web cards; an unreachable host showed a letter tile and logged the failed lookups. (2026-12-31, MSVC build.)
- **TASK-012: Smart sites grouping and 5-link suggestion.** 5-link suggestion appeared and 'Make it a site' filed the links; grouping checked for one group, first folder (GitHub) and subdomain (Python docs). (2026-12-31, MSVC build.)
- **TASK-015: GPU effects levels and graphics backends.** OpenGL, Direct3D 11 and Software each started from settings; aurora, stars, glow and moving tiles on the first two, none on Software. Orbit rotation not checked. (2026-12-31, MSVC build.)
- **TASK-013: Pinterest favicon fetch.** in.pinterest.com favicon loaded in the app without the retry branch. The earlier failure did not recur; its cause is still unknown. Not tried with a MinGW build. (2026-12-31, MSVC build.)

- **TASK-001: Layouts (Honeycomb, Orbit, Classic Grid, Radial Ring).** Honeycomb, Orbit, Classic Grid and the radial ring work; drag pans Honeycomb and Orbit; wheel, buttons and Fit work; Ctrl+Space, F2 and middle-click (canvas and margin) open the ring. (2026-12-31, MSVC build.)
- **TASK-002: Instant search and Ctrl+1..8 tab jumps.** Unfocused '/' and Ctrl+F focus the box without inserting text; Ctrl+F replaces existing text; '/' typed into an already focused box is entered as text (minor, confirmed). Ctrl+1..8 passed on 2026-12-28. (2026-12-31, MSVC build.)
- **TASK-005: Quick actions.** Copy Path put C:\WINDOWS\System32\notepad.exe on the clipboard; Run with Arguments opened Notepad with the given file. Run as Administrator was confirmed by the user on 2026-12-28; the Store-app message is kept. (2026-12-31, MSVC build.)

## Needs verification (status: needs_verification)

- **TASK-004: Workspaces launch and Open at startup.** 2026-12-31: 'Open at startup' writes only startupWorkspace to settings.json; the Windows Run entry already exists from 'Start with Windows'. Still to do: Set a collection to Open at startup on the real profile and restart Windows.
- **TASK-006: Drag and drop routing.** 2026-12-31: Not re-run. Still to do: Drag onto the dock, a Dev Tools card, a Paint file and a program; check library.db.
- **TASK-010: Browser extension with pairing and localhost listener.** 2026-12-31: Live on the test copy: listens on 127.0.0.1:47821 only, 401 without or with a wrong token, pairing proof correct, /add saved 9 links. Still to do: Load the unpacked extension, pair, save a page and all tabs with Alt+Shift+D and Alt+Shift+T.
- **TASK-014: Sound cues and accent edge lights.** 2026-12-31: Multimedia plugins are deployed; no 'No QtMultimedia backends' line in the 2026-12-31 test runs. No sound was listened to. Still to do: Settings > Test sound; a missing-file launch for the warning cue and edge light; full-screen silence.

- **TASK-018: Build with build.ps1 and Rust native DLL.** 2026-12-31: MSVC: app DLL, Rust DLL and tests build with /DNOMINMAX; core_test 102 passed, 5 skipped; guard_test 16; guard3_test 29. Dockly.exe stub does not link under MSVC (-static -mwindows), and gamepad.cpp and perfmonitor.cpp need NOMINMAX. build.ps1 was not run: it expects a MinGW kit under D:\Library\Qt6. Still to do: Install the Qt 6.12.1 MinGW kit and compiler, then run build.ps1.

## Remaining (status: remaining)

- **TASK-003: Global quick launcher (Alt+Space).** Not tested. Needs Chrome access and screen access.
- **TASK-009: Tray Quit and dock visibility after quit.** Not tested. Tray menu needs a right-click, which the File Explorer tier does not allow. Needs a test instance you start.
- **TASK-016: Hidden software catalog and Scan this PC.** Not tested. Needs a test instance you start and approve.

## Known issues (from the verification runs)

- `DockWindow.qml:1368`: `ReferenceError: dock is not defined`, and `TypeError: Cannot read property 'autoHide' of undefined`. Logged after most dock launches since 22 Dec. Confirmed in the log; effect on launches not verified.
- Edge detail panel stays open across tab switches (suspected, not reproduced after closing).
- Panel close button and layout/theme dropdowns sometimes need two clicks (suspected focus issue, not retested with focus).
- Sound cues fail in this build ("No QtMultimedia backends found").
- `core_test` link fails while a `core_test.exe` is running.

## Limitations

- Live GUI checks were limited by approvals, the File Explorer click-only tier, and a shared screen.
- Three Dockly processes were running at the last check (13320, 27860, 21748). The owner of 27860 is unknown. PID 17380 was stopped by a session without approval.
- Nothing was committed, pushed or merged by the verification sessions.
