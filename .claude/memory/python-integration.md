# Python and C inside Dockly: plan and progress

User: integrate Python and C into the app itself (not developer tooling), replacing C++ where that
is best and brings improvements.

## Plan (order changed by the user 2026-12-03: Firefox import first)

| Part | State |
|---|---|
| Helper process (JSON both ways) with Firefox bookmarks | done 2026-12-04 |
| Ship Dockly's own Python | done 2026-12-04. User: independent and project-level, never a global install |
| Move Chromium bookmarks, VS Code and GitHub importers from `connectors.cpp` to Python | open, ask first (still C++ in source, verified 2026-12-21) |
| User plugins on the same interface (full user rights: explicit opt-in, last) | open |

- C: nothing worth replacing. Keep it for the launcher and the test stub.
- Keep: QML UI; C++ app core, Qt wiring, Windows adapters, storage; Rust decisions, bridge checks,
  guard order ([rust-migration.md](rust-migration.md)).
- How the helper works: [connectors-and-sites.md](connectors-and-sites.md).

## State (2026-12-03)

- `scripts\PowerShell\build.ps1` build and all 4 ctest suites passed. The Connectors page was checked by
  screenshot from a scratch copy; the Firefox button was not clicked in the running app.
- Not tried against a real Firefox (the user asked for mock data only; the Start menu listed Firefox on
  2026-12-19).
- 2026-12-19: verified end to end on mock profiles in a scratch copy (button, picker, add, no duplicate
  cards on re-import, empty and damaged messages) with `--page 8 --uiscript`.
- 2026-12-19 later: fixed the three bugs that run found (not committed). Large replies: helper writes
  UTF-8, stays under 30 MB by shortening names/folders (never dropping entries), else returns an error;
  C++ limit is 32 MB. Untitled bookmarks show their address. Import messages count only new cards.
  `core_test` (88 passed) and the other 3 suites passed; checked by screenshot on mock profiles.
  Not tried: actually adding 20000 picked entries. Entries past 20000 are still dropped silently.
- 2026-12-04 later: `dist\` was redeployed (18:29, has the helper and Python) and running. The three
  Firefox/Python commits were not yet on `origin/website-dev`.
- The download path of `get-python.ps1` has not been run; `third_party\python` was filled by hand
  with the same file.
- The importer move has no measurable speed gain ([performance-audit.md](performance-audit.md)).
- Verified 2026-12-21 in source: `dockly_import.py` has only `SOURCES = {"firefox": ...}`. Chromium
  (`connectors.cpp:55-59`) reads only each browser's `Default` profile; GitHub (`connectors.cpp:539`)
  makes one request with `per_page=100` and does not page. Neither reports a skipped count; the helper
  reply carries only `v`, `ok`, `entries`, `error`. Firefox skips unreadable profiles silently and drops
  entries past 20000 silently.
- Second helper: `scripts/Connectors/python/dockly_linkcheck.py` (web link check, run by `WebCleanup`;
  see connectors-and-sites.md).
- Interpreter lookup (`pyhelper.cpp:41-46`): `DOCKLY_PYTHON` env var, then `resources\python\python.exe`,
  then `third_party\python` above the app. No `PATH` lookup.
- No LIAS commit automation here: ask before using plain git. `build.bat` commits and pushes if
  `commit.txt` exists.
