# Build, test, commit workflow

## Toolchain (from `scripts/PowerShell/build.ps1`)

Qt **6.12.1 MinGW 64** at `C:\Qt\6.12.1\mingw_64`, MinGW 15.1 (`C:\Qt\Tools\mingw1510_64`), Ninja,
CMake under `C:\Qt\Tools` (changed 2026-11-28 after Qt 6.12.0 was replaced). `build.ps1` holds the
paths (`$qtRoot`, `$qt`, `$mingw`; on a machine without `C:\Qt`, such as the 2026-12-26 audit PC, which has Qt at `D:\Library\Qt6`, build by hand), recreates a `out/dist/build/` made with another toolkit and re-deploys
when `out\dist\.qt-deployed` names another Qt. Release build in
`.\out\dist\build`. Qt components: Core Gui Widgets Network Concurrent Sql Svg Qml Quick QuickControls2
ShaderTools GuiPrivate Multimedia (+ Test for `core_test`). Multimedia is for `QSoundEffect` only: deploy
skips the media plugins and FFmpeg, and re-runs `windeployqt` when `Qt6Multimedia.dll` is missing.

## Commands

```powershell
.\scripts\PowerShell\build.ps1            # incremental build into .\out\dist\build
.\scripts\PowerShell\build.ps1 -Deploy    # also deploy Qt runtime into .\out\dist
build.bat                      # build + deploy, then commit/push if commit.txt exists, then launch out\dist\Dockly.exe
build.bat nodeploy             # build only, launches out\dist\build\Dockly.exe
build.bat clean                # wipe out\dist (incl. out\dist\build) first (also: clean nodeploy)
```

- Deploy is incremental: `windeployqt` runs only if `out\dist\.qt-deployed` is missing; `Dockly.exe`
  and `DocklyApp.dll` are copied only when their hash changed. Close a running Dockly before
  building or the linker/copy fails.
- Open the top-level `CMakeLists.txt` in Qt Creator for IDE work.

Since 2026-12-03 every build needs cargo (seen with MSYS2 ucrt64 Rust 1.100, whose own gcc must
link it): `lhcore` links `dockly_native.dll`, deploy always copies it, and `ctest` runs
`native_rust`. `-Native` (`DOCKLY_NATIVE`) only adds the hardware bridge and `native_test`.
Migration status: [rust-migration.md](rust-migration.md).

## Tests

Runs with `LH_DATA_DIR` set (tests included) leave the `HKCU\...\Run\Dockly` autostart entry
alone since 2026-11-28; builds older than that rewrite it.

`guard_test` (16) and `guard3_test` (28) are separate executables; `core_test` (QtTest, `scripts/Tests/core_test.cpp`, ~1390 lines, 66 results at the 2026-11-28 audit) is built with the
project and registered via `add_test`. Run `out\dist\build\core_test.exe` (needs the Qt DLLs on PATH) or
`ctest` in `out\dist\build`. Groups: items/dedupe/status/collections, scanner and naming (synthetic and
real-machine), catalog, backup/restore, drag-drop routing, quick search ranking and `#` filters,
running apps, colour themes, icon pack, search escaping, bridge security, bookmarks, sites,
process inspection, Background Process Guard (card switch, master switch persistence, and the
SQLite `guard` column migration from an old-schema `library.db`).
`initTestCase` sets `LH_DATA_DIR` to a temp dir, so tests never touch the real profile.
Verification status: Stage 2 (process inspection, guard UI, guard persistence/migration tests) was
verified and accepted by the user. This memory pass did not re-run the suite; exact pass counts
are not recorded here.

### Branch verification, 2026-12-26 (Qt 6.12.1 MinGW from `D:\Library\Qt6`)

On this machine `C:\Qt` does not exist, so `build.ps1` (hardcoded `C:\Qt`) cannot run here. Builds were
run by hand with `CMAKE_PREFIX_PATH=D:/Library/Qt6/6.12.1/mingw_64`, `DOCKLY_NATIVE=ON`, in a folder in a worktree.

- `split-rust-lib-edbb62` (`fbee006`): build 166/166. `core_test` 100 pass, 0 fail, 5 skip, 3 serial runs.
  `guard_test` 16/16, `guard3_test` 29/29, `cargo test` 63/63.
- `fix-icon-flake-ce5982` (`3ff9996`): full `core_test` 101 pass, 0 fail, 5 skip. Icon tests 8/8 in 5 runs.
  The new test `setItemIconTwiceInQuickSuccession` fails on origin/main.
  `iconEvictionTouchesOnlyTheChangedItem` passes on origin/main, so it is not a guard for `8f246cf`.
- `inspiring-murdock-014d4e` (`1d59754`): `core_test` 93 pass, 0 fail, 3 skip, 3 runs. `import_test.py` 12/12.
  Not checked: `groups()` member order, `placementTab` replacement, full-table reads in `snapshot()`.

Known flake: `scanFillsCatalogOnlyOnDemand` waits 60 s for `catalogChanged`. It passed 3 of 3 serial runs and
failed 3 of 3 when 3 runs overlapped (137–139 s each). Cause not proven: the 60 s timeout looks too short under load.
The earlier 184 s failure is probably the same timeout, though its output was never captured.

## Deck validation (Python, 2026-12-07)

`python scripts\Tests\deck_validation.py` (`--only NAME`, `--keep`; needs psutil, a build and a deployed
`out\dist`). Code in `scripts/Tests/deck/`. Runs a temporary copy of the app with its own `LH_DATA_DIR`
and the freshly built DLLs, driving it with the diagnostic flags `--dropscript` / `--dropreport`
(`scripts/Cpp/main/dropdiag.cpp`). Reports: `out\reports\deck\report.json` and `.md`; also runs ctest.
Last run: 558 passed. Not covered: real Explorer OLE drag, clicking the menu rows and native dialogs.
Checked on screen 2026-12-07: the menu rows and both dialogs, and (by the user) a two-file Explorer drag
onto an open test dock. Not checked: a drag that has to open the collapsed dock.

## Commit routine (project `.claude/CLAUDE.md`)

- Write the commit message to `commit.txt` (git-ignored) before running `build.bat`: subject line,
  blank line, body, then the Co-Authored-By trailer required by CLAUDE.md.
- `build.bat` on success does `git add -A`, `git commit -F commit.txt`, `git push` (skipped when
  nothing is staged or `commit.txt` is missing; build failure commits nothing). It deletes
  `commit.txt` once the commit succeeds (even if the push then fails), so write a new one each time.
- User-level rule (`~/.claude/rules/git-commit-push.md`): when asked to commit/push, use the LIAS
  `git-commit-push` automation if the project has it. This project has no `.claude/lias` folder,
  so say so and ask before using plain git.
- `CLAUDE.md` also defines an independent-tester policy: when evaluating, do not fix bugs; report
  with ratings and evidence; use CodeLens MCP for reading code.

## Git facts

Remote `origin`; branches seen: `main`, `feature/edge-dock`, `fix/catalog-duplicates-stale`,
`fix/tile-icons-and-labels`. About 56 commits. Recent work: scanner rewrite around the shell Apps
folder, scanner tests, dynamic software names.

## Gotchas

- `.claude/CLAUDE.md` says `build.bat` does a clean rebuild; the real `build.bat` is incremental
  and cleans only with the `clean` argument (known-issues.md).
- Any `build-*/` folder is ignored; never commit build output. A `out/dist/build/` configured under another
  path makes CMake refuse to configure; since 2026-11-28 `build.ps1` detects that and recreates
  `out/dist/build/` itself.
- To copy the app to another PC, leave out `out\dist\build\`.
- `out\dist\build\Dockly.exe` is only the loader and needs `resources\` beside it (use `out\dist\` or a copy).

## Kept on purpose although the app does not call them (2026-11-27)

`Guard::diffSnapshots`, `ProcInspect::stillSameProcess` (polling design, tested), settings key
`guardEnforce` (reserved, tested), `DryRunReport::executedAnything`, `Database::itemCount` and
`AppCore::lastScanReport` (test hooks), diagnostic CLI flags, legacy data migration.

## Qt moved; MSVC trial (2026-12-31)

- Qt is at `E:\Tools\Frameworks\Qt` (removable drive). Since 2027-01-01 it has `6.12.1\mingw_64` and `Tools\mingw1510_64`, and `build.ps1` points there, so `build.bat` works again (paths elsewhere in this file are older).
- A scratch MSVC 2022 / Qt 6.12.1 CMake build works for `DocklyApp.dll`, the Rust DLL and the tests with `CMAKE_CXX_FLAGS` including `/DNOMINMAX` (needed by `gamepad.cpp`, `perfmonitor.cpp`).
- The `Dockly.exe` stub does not link under MSVC (`-static -mwindows` in `scripts/Cpp/CMakeLists.txt`); reuse a MinGW-built stub.
- UI checks without screen control: `--uiscript "wait:ms;click:x,y;right:x,y;shot:file;quit"` with `LH_DATA_DIR`; coordinates are screenshot pixels, no keyboard or drag steps.
- `Sync-IfChanged` in `build.ps1` hashes with .NET on purpose: Windows PowerShell 5.1 started from PowerShell 7 cannot load `Get-FileHash`, which made the copy skip silently (fixed 2027-01-01).
