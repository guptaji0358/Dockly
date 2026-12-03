# Python and C inside Dockly: plan (saved 2026-12-03 for a new session)

User: integrate Python and C into the app itself (not developer tooling), replacing C++ where that
is best and brings improvements. Nothing is implemented yet. The user has not approved a first
step: confirm it before coding. The points below are judgements from the code layout, not
measurements.

## Proposal

| Order | Part | Replaces | Improvement |
|---|---|---|---|
| 1 | Importers: bookmarks, VS Code recent, GitHub | importer code in `connectors.cpp` (task 6) | new source without a C++ rebuild |
| 2 | New importers, e.g. Firefox bookmarks | new feature | only Chrome, Edge, Brave are read now |
| 3 | User plugins on the same interface | new feature | users add sources |

- Python as a separate helper process, JSON both ways, started only when importing.
- Dockly ships its own Python (estimate 15-25 MB extra; `dist\` is 146 MB).
- C++ validates everything returned and adds the cards.
- Plugins run with the user's full rights: explicit opt-in, so they come last.
- C: nothing worth replacing. Keep it for the launcher and the test stub.
- Keep: QML UI; C++ app core, Qt wiring, Windows adapters, storage; Rust decisions, bridge checks,
  guard order ([rust-migration.md](rust-migration.md)).

## State at handover

- Branch `website-dev`, not pushed.
- Committed: the Clippy fixes in `native/src/` (a681231), the one-line fix in `scripts/build.ps1`
  (6e4934a) and the memory notes. Nothing needs committing before Python work.
- No LIAS commit automation here: ask before using plain git.
- `dist\` is not redeployed and the app was not launched on ABI 11.
