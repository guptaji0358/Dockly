# Python and C inside Dockly: plan and progress

User: integrate Python and C into the app itself (not developer tooling), replacing C++ where that
is best and brings improvements.

## Plan (order changed by the user 2026-12-03: Firefox import first)

| Part | State |
|---|---|
| Helper process (JSON both ways) with Firefox bookmarks | done 2026-12-04 |
| Ship Dockly's own Python | done 2026-12-04. User: independent and project-level, never a global install |
| Move bookmarks, VS Code and GitHub importers from `connectors.cpp` to Python | open, ask first |
| User plugins on the same interface (full user rights: explicit opt-in, last) | open |

- C: nothing worth replacing. Keep it for the launcher and the test stub.
- Keep: QML UI; C++ app core, Qt wiring, Windows adapters, storage; Rust decisions, bridge checks,
  guard order ([rust-migration.md](rust-migration.md)).
- How the helper works: [connectors-and-sites.md](connectors-and-sites.md).

## State (2026-12-03)

- `scripts\PowerShell\build.ps1` build and all 4 ctest suites passed. The Connectors page was checked by
  screenshot from a scratch copy; the Firefox button was not clicked in the running app.
- Not tried against a real Firefox (none installed on this machine).
- 2026-12-04 later: `dist\` was redeployed (18:29, has the helper and Python) and running. The three
  Firefox/Python commits were not yet on `origin/website-dev`.
- The download path of `get-python.ps1` has not been run; `third_party\python` was filled by hand
  with the same file.
- The importer move has no measurable speed gain ([performance-audit.md](performance-audit.md)).
- Seen, not changed: only each Chromium browser's `Default` profile is read; GitHub import stops at
  100 repos (no paging).
- No LIAS commit automation here: ask before using plain git. `build.bat` commits and pushes if
  `commit.txt` exists.
