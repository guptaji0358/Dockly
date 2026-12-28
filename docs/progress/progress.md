# Dockly — Progress Checklist (static)

- **Scope:** Verification tasks TASK-001 to TASK-019 from the review rev-20261227-203505.
- **Updated:** 2026-12-28, after the verification sessions. Status is written by hand; it is not generated.
- **Rule used:** Completed only when there is concrete evidence. Partial when some checks ran. Not started when no check ran. Blocked when it waits on a user approval or action.

## Summary

| Status (schema) | Count | Tasks |
|---|---|---|
| completed | 3 | TASK-011, TASK-017, TASK-019 |
| needs_verification | 13 | TASK-001, 002, 004, 005, 006, 007, 008, 010, 012, 013, 014, 015, 018 |
| remaining | 3 | TASK-003, TASK-009, TASK-016 |

Verified completion: 15.8% (3 of 19). Needs verification: 68.4%. Remaining: 15.8%.

## Completed

- **TASK-011: Browser bookmarks, GitHub and VS Code connectors.** Confirmed by you in Dockly on 2026-12-28: GitHub list (49 repos), VS Code list (after fix commit 1bba6cc), and browser import counts. Open follow-up: drop the drive-root "c:" VS Code entry.

- **TASK-017: Data files and legacy data.json migration.** Empty data folder and legacy migration checked in test folders.
- **TASK-019: Automated test suites pass.** core_test 107 of 107 passing. guard_test, guard3_test and native_test pass. Named tests scanFillsCatalogOnlyOnDemand and catalogRefreshNeverTouchesUserCards pass.

## Needs verification (status: needs_verification)

- **TASK-001: Layouts (Honeycomb, Orbit, Classic Grid, Radial Ring).** Honeycomb seen working. Orbit, Classic Grid and Radial Ring switching not checked live. Pan and zoom not checked.
- **TASK-002: Instant search and Ctrl+1..8 tab jumps.** All eight tab jumps pass live. Search: typing `/` into the focused box leaves one literal `/`. The closed-search case and Ctrl+F caret not checked.
- **TASK-004: Workspaces launch and Open at startup.** Code and automated tests pass. Live workspace launch checked in an isolated copy only. Open at startup on the real profile not tested (needs your approval).
- **TASK-005: Quick actions.** Code and automated tests pass. Run with Arguments and Copy Path not clicked live. Run as Administrator not tested (UAC needs your approval). Code re-checked 2026-12-28.
- **TASK-006: Drag and drop routing.** Automated drop tests pass. Live: `drop_fresh.txt` dropped onto the dock in the isolated copy (stored as a file item). Dev Tools drop, Paint drop and program drop not verified. File Explorer's click-only tier may block drags.
- **TASK-007: Colour themes and skins.** All seven colour themes and three skins applied in light mode; Neon in dark mode. Playful and Editorial in dark mode not checked. Custom accent works.
- **TASK-008: Real website favicons with letter-tile fallback.** Code and unit tests pass. Live check with real cards not run (needs your approval for a scratch instance).
- **TASK-010: Browser extension with pairing and localhost listener.** Code review confirms the listener binds 127.0.0.1 and pairing returns 401 without the token. Re-checked 2026-12-28 by code reading. Live extension load, pairing and shortcuts not run (needs your steps in Chrome/Edge).
- **TASK-012: Smart sites grouping and 5-link suggestion.** Suggestion covered by a passing unit test. Live check and path/subdomain grouping modes not verified.
- **TASK-014: Sound cues and accent edge lights.** Sound-cue test fails: log shows "No QtMultimedia backends found". Edge light on a real trigger and full-screen silence not checked.
- **TASK-015: GPU effects levels and graphics backends.** Software backend run without aurora; D3D11 run with visible aurora (earlier session). OpenGL after restart, glow and floating tiles not checked.

- **TASK-013: Pinterest favicon fetch.** Retry added in `scripts/Cpp/src/httpfetch.cpp` for WinHTTP errors 12030 and 12031. Committed on branch `Claude/fix-pinterest-favicon-2fb8b2` (7f8629b, a075d44), not pushed. Not built or tested: no Qt kit on `C:\Qt`. The cause of the aborted connection is not found.

- **TASK-018: Build with build.ps1 and Rust native DLL.** `build.ps1` compiles and links everything except `core_test.exe`. That link fails while a running `core_test.exe` holds the file. `dockly_native.dll` is up to date. A copy built with deploy succeeded (exit 0) in an isolated folder.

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
