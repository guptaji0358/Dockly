# Known issues, doc/code conflicts, unverified areas

Status as of 2026-11-19 (initial analysis). Nothing here was fixed; these are observations.

## Documentation vs code conflicts (code wins)

| Where | Doc says | Code says |
|---|---|---|
| `.claude/CLAUDE.md` (resolved 2026-12-21) | Was: `build.bat` does a clean rebuild | Resolved: `build.bat` is incremental (`build.bat:2-5`, `build.ps1:2`); only `build.bat clean` deletes `out\dist` (`build.bat:22-23`). CLAUDE.md now says so |
| `Main.qml` tabs | 9 tabs | `Ctrl+1..N` Repeater has `model: 8`, so Settings has no shortcut |
| README "Flowchart -> code" | Hubs listed, flowchart-based | Heading is historical; do not treat as a spec |

## Native layer and autostart

- Fixed 2026-11-28: a run with `LH_DATA_DIR` set used to rewrite the real autostart entry.
  `applyStartWithWindows()` now returns early for such profiles, so "Start with Windows" does
  nothing in them. Covered by `core_test::separateProfileLeavesAutostartAlone`.
- Static linking of a Rust `staticlib` into the Qt MinGW build segfaulted (cause not confirmed);
  the native layer is a DLL for that reason.
- Native device lists take 2 ms or more and the memory walk about 0.35 ms: not for UI timers.
- Not verified: hot-plug by hand, deploy with `-Native` into the real `dist\`, serial/HID/BLE data
  transfer (not implemented), a machine without MSYS2.

## Site icons: the TLS stall and its fix (2026-12-04)

- Cause (stack trace): Qt 6.12.1's Schannel plugin calls `CertGetCertificateChain` on the shared
  network thread; Windows' connectivity probe blocked about 42 s. curl and WinHTTP are not affected.
- Fix: `httpfetch.cpp` (WinHTTP, worker pool) serves site icons and the GitHub import. Do not use
  `QNetworkAccessManager` for HTTPS in the app.
- `AppCore::prefetchFavicons` asks for every web card at startup; a stored icon evicts only that
  host's cards (clearing the whole cache cost 0.4-0.7 s of UI thread per site).
- `.ico` files: the largest frame is used (`AppCore::largestImage`).
- Open: `in.pinterest.com` often drops the page request from inside the app (Windows error 12030,
  logged to `dockly.log`) but not from a standalone probe. Cause unknown; the retries may catch it.
- Still letter tiles: `http`-only sites and custom ports (lookup is always `https://host`).

## Limits stated by the project

- "Check for Updates" only reports the version; no update server.
- Language option lists English only; strings are not translated.
- Some site icons look blurry because those sites publish only 16-32 px icons.
- Default `graphicsApi` is `software`, so the aurora shader and glow effects are disabled until the
  user picks OpenGL or Direct3D 11 and restarts (verified in `appsettings.cpp`, `Fx.qml`).

## Risks / things to be careful about (observed, not tested)

- Building or deploying while `Dockly.exe` runs fails on file locks (build.bat prints a hint).
- `build.bat` runs `git add -A` before committing: anything untracked (outside .gitignore) is
  included.
- `AppCore` is ~1.7k lines and `softwarescanner.cpp` ~1.1k lines; large single files.
- The Windows-only paths (`DockGuard`, `RunningApps`, `GlobalHotkey`, `PerfMonitor`) have no tests
  in `core_test.cpp` except `runningAppsTracksTheTestProcess`.
- `realMachineCoverageAndNaming` test depends on the machine it runs on.

## Not verified in the initial pass

- Line-by-line behaviour of `appcore.cpp`, `dockguard.cpp`, `perfmonitor.cpp`, `database.cpp` SQL
  beyond table creation, `theme.cpp` token values.
- QML page internals (`CategoryPage`, `SettingsPage`, `HomePage`, dialogs) and dock layout maths.
- Browser extension popup logic (`popup.js`) beyond the API client.
- That the project currently builds and that `core_test` passes (nothing was built or run).

## Housekeeping

- `.claude/codelens-real-world-development/SKILL.md` sits outside `.claude/skills`, so it is not
  registered as a skill.
- Quitting after the dock was shown logged `DockWindow.qml:278 ... dockVisible of null` (seen
  2026-11-27). Fixed in PR #31 (the `visible` binding checks `dockGuard !== null`). On 2026-12-25 an
  in-app quit showed no such line before or after the fix; the tray Quit path and on-screen dock
  visibility were not checked.

## Test flakes: catalog scan timeouts (2026-12-27)

- `scanFillsCatalogOnlyOnDemand` and `catalogRefreshNeverTouchesUserCards` wait 60 s for `catalogChanged`.
  Under 3 suites at once they timed out (228-236 s runs on base `5063117`); not reproduced on `fbee006`
  in 20 parallel rounds. Cause unknown. Details: [[software-scanner]].
