# Dockly — Progress Checklist

- **Scope:** Features documented in README.md (current checkout Claude/inspiring-murdock-014d4e). Branch inventory recorded only; per-branch inspection not performed.
- **Reviewed at:** 2026-12-27T20:35:05+05:30
- **Review ID:** rev-20261227-203505
- **Dashboard:** `docs/progress/progress.html`

## Summary

| Metric | Value |
|---|---|
| Completed (verified) | 0 |
| Remaining | 1 |
| Needs verification | 18 |
| Total | 19 |
| Verified completion | 0.0% |
| Calculation method | equal |

## Completed

None.

## Remaining Tasks

### Connectors

- [ ] **TASK-013: Favicon fetch for pinterest.com cards** — README promises real favicons, but in.pinterest.com often fails to load inside the app (Windows error 12030); cause unknown.

## Needs Verification

- [ ] **Needs verification: TASK-001: Layouts: Honeycomb, Orbit, Classic Grid, Radial Ring** — Switch each layout, test pan/zoom and the ring shortcuts in the running app.
- [ ] **Needs verification: TASK-002: Instant search and Ctrl+1..8 tab jumps** — Press / and Ctrl+F; press Ctrl+1 to Ctrl+8 and confirm each tab.
- [ ] **Needs verification: TASK-003: Global quick launcher (Alt+Space)** — Press Alt+Space over another window; check ranking, recents and key actions.
- [ ] **Needs verification: TASK-004: Workspaces: launch collection and open at startup** — Launch a multi-item collection; set and clear Open at startup and restart.
- [ ] **Needs verification: TASK-005: Quick actions: Run as Administrator, Run with Arguments, Copy Path** — Trigger each quick action on a sample program and link.
- [ ] **Needs verification: TASK-006: Drag and drop routing** — Drop a program, media file, document, link and item onto a collection and the dock; check destinations and duplicate skipping.
- [ ] **Needs verification: TASK-007: Colour themes and three skins in light and dark** — Cycle every theme and skin in light and dark; confirm the custom accent overrides.
- [ ] **Needs verification: TASK-008: Real website favicons with letter-tile fallback** — Add several web cards; confirm icons load and fall back to letter tiles.
- [ ] **Needs verification: TASK-009: Tray Quit and dock visibility after quit** — Quit via the tray menu and Alt+X; check dock visibility and dockly.log for the DockWindow.qml error.
- [ ] **Needs verification: TASK-010: Browser extension with pairing and localhost-only listener** — Load the unpacked extension; pair; save a page and all tabs; test Alt+Shift+D and Alt+Shift+T.
- [ ] **Needs verification: TASK-011: Browser bookmarks, GitHub and VS Code connectors** — Run import_test.py; import from each browser; pin a public GitHub user's repos; pin a VS Code folder.
- [ ] **Needs verification: TASK-012: Smart sites: grouping rules and 5-link suggestion** — Run core_test; add 5 links on a new host and confirm the suggestion; check each grouping mode.
- [ ] **Needs verification: TASK-014: Sound cues and accent edge lights** — Trigger a success and a warning; confirm silence in full-screen mode.
- [ ] **Needs verification: TASK-015: GPU settings: effects levels and graphics backends** — Switch each effects level and backend, restart, and check the aurora and glow.
- [ ] **Needs verification: TASK-016: Hidden software catalog and Scan this PC** — Run Scan this PC; confirm nothing appears until added; check catalog.db contents.
- [ ] **Needs verification: TASK-017: Data files and legacy data.json migration** — Start with an empty LH_DATA_DIR and with a legacy data.json; confirm files and migration.
- [ ] **Needs verification: TASK-018: Build with build.ps1 and Rust native DLL** — Run build.ps1 without deploy; confirm the build succeeds and dockly_native.dll is produced.
- [ ] **Needs verification: TASK-019: Automated test suites pass** — Run each suite; confirm scanFillsCatalogOnlyOnDemand and catalogRefreshNeverTouchesUserCards pass.

## Branch Breakdown

Not inspected in this review (see limitations in `progress.json`). Current checkout only.

## Limitations

- No build, test or runtime execution was performed in this review; build.bat was not run because it commits and pushes.
- Only the current checkout was inspected in depth, by static reading and grep. Other branches were not inspected (user selected all branches; this was not completed).
- Branch enumeration output was truncated; the full list of local and remote refs is not recorded here.
- Known-issues notes in .claude/memory/known-issues.md were used as context only and were not re-verified.
- Uncommitted source edits exist (appcore.cpp, softwarescanner.cpp/.h, guardstartup_win.cpp) and were not verified; recorded test results apply to commit 1d59754 only.
- Recorded test runs (memory notes, 2026-12-26) were not observed in this review and are cited as evidence only.
