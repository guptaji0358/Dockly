# Architecture

## Directory map

```
CMakeLists.txt        root: C/C++/RC project, Qt6 components, adds scripts/Cpp then scripts/Qml
                      (binary dirs stay `cpp` and `qml` in the build tree)
build.bat             wrapper around scripts/PowerShell/build.ps1 + commit/push + launch
scripts/              all application source (reorganised 2026-12-04; website/ stays at the root)
  Cpp/                C++: include/ headers, src/ implementation, main/ app + launcher entry points
    CMakeLists.txt    lhcore static lib, test targets (sources in ../Tests), Dockly launcher stub
  Qml/                Qt Quick frontend, built into DocklyApp.dll as QML module URI `DocklyUI`
    components/ dialogs/ pages/ shaders/aurora.frag
  Rust/               native crate; .cargo/config.toml here only affects cargo run from this folder
  Tests/              QtTest suites and native_badabi.c
  Connectors/         browser/ Chrome/Edge MV3 extension, python/ import helper
                      (copied next to the build output as `connectors/`)
  CMake/              native.cmake, version.rc.in
  PowerShell/         build.ps1 (configure + build + optional deploy), get-python.ps1
out/dist/                 git-ignored: deployed app; out/dist/build/ holds build output; out/third_party/python is the fetched Python; out/cargo is hand-run cargo output (scripts/Rust/.cargo/config.toml); any build-*/ ignored too
```

## CMake targets

| Target | Kind | Notes |
|---|---|---|
| `lhcore` | static lib | All logic: AppCore, Database, Sites, Connectors, DockGuard, scanner, etc. Links Qt Core/Gui/Widgets/Network/Concurrent/Sql/Svg plus Win32 libs (psapi dwmapi pdh version ole32 shell32 uuid gdi32). Defines `LH_VERSION`. |
| `core_test` | exe | QtTest, `scripts/Tests/core_test.cpp`; registered with `add_test` |
| `Dockly` | WIN32 exe | C stub `launcher_main.c`, statically linked, no Qt |
| `DocklyApp` | shared lib (DLL) | `app_main.cpp` + image providers + QML module; exports `dockly_main`; post-build copies `scripts/Connectors/` beside it as `connectors/` |

Rust crate `scripts/Rust/` builds `dockly_native.dll`; the contract is `scripts/Rust/include/dockly_native.h`
(ABI 11). Always built. Replacing C++ with Rust is in progress, module by module: `guard.rs`, `guard_exec.rs`,
`attribute.rs` hold the guard and attribution decisions ([rust-migration.md](rust-migration.md)); `search.rs`, `sites.rs`, `dock.rs`, `naming.rs` hold search, site, dock and scanner decisions, `scan.rs` + `scan_text.rs` (exports `scan_ffi.rs`) the scanner and browser rules; `bridge.rs` the bridge request checks; `flow.rs`, `flow_exec.rs`, `flow_startup.rs` the executor and startup order; `item.rs` holds
card keys and tags, linked from `item.cpp` (path cleaning stays `QDir::cleanPath`). The hardware part
(system info, process memory, device lists/counts) is optional (CMake `DOCKLY_NATIVE`, default
OFF): only `nativebridge.h/.cpp` calls it, loading the DLL at run time. Used by one startup log line and `--native-report <file>`; no UI. Sources:
`scripts/Rust/src/` `lib.rs` (module list, `dn_abi_version`), `ffi.rs` (boundary, shared input readers); each module's exports sit in its own `*_ffi.rs` (for example `guard_ffi.rs`, `item_ffi.rs`, `scan_ffi.rs`); `sysinfo.rs`, `memory.rs`, `devices.rs` +
`devices/os.rs`, `watch.rs`. A layout change touches the header, the Rust asserts, the C++ asserts
and the ABI number. Wiring: `scripts/CMake/native.cmake`. Design: `docs/native-integration-proposal.md`.

Qt policies QTP0001 / QTP0004 are set to NEW in `scripts/Qml/CMakeLists.txt`. Shaders compile to `.qsb`
via `qt_add_shaders` (prefix `/qt/qml/DocklyUI`).

## Packaging (verified in `launcher_main.c`, `build.ps1`)

`out/dist/Dockly.exe` is only a stub. It sets `SetDllDirectoryW(resources\DLLs)`, `QT_PLUGIN_PATH =
resources`, `QML2_IMPORT_PATH = resources\qml`, loads `resources\DLLs\DocklyApp.dll` and calls
`dockly_main(argc, argv)`. All Qt DLLs live in `resources\DLLs`; plugin folders and QML modules are
moved up into `resources\` by `build.ps1` after `windeployqt`.

## Startup sequence (`dockly_main`, `scripts/Cpp/main/app_main.cpp`)

1. Read `graphicsApi` straight from `settings.json` before any window (software / d3d11 / opengl;
   OpenGL adds 4x MSAA). `LH_NO_GL=1` skips this.
2. Create `QApplication`, `QQuickStyle` = Basic, parse CLI flags (data-and-settings.md).
3. **Single instance** per data folder: a `QLocalServer` named `Dockly-<md5 of data dir>`; a second
   launch sends "show" to the first and exits.
4. Open `dockly.log` in the data folder (reset above 512 KB), install a message handler.
5. `AppCore::instance()->init()`: data dir, settings load, open DBs, prune catalog, load Sites,
   start RunningApps/Gamepad/PerfMonitor/Connectors, check items, optional startup workspace.
6. Create `TrayController`, register QML types (`LH` enums, `ItemModel`), image providers
   (`item`, `icon`, `screen`), context properties (`core`, `tray`, `dockGuard`, `workArea`,
   `screenRect`, `startRing`, `startDialog`, `startPage`, `dockAllowed`, `dockPinned`).
7. Load three root objects in order: `Main` (window), `DockWindow`, `QuickLauncher`. Fewer than
   three means a fatal "interface failed to load" dialog.
8. Wire global hotkeys (`GlobalHotkey` ids 0x444B dock, 0x514C launcher), tray signals, memory trim.
9. Decide what to show: dock-only when `dockEnabled`; tray-only when tray active; otherwise bring
   the main window to front (with foreground-stealing workaround `grabForeground`).

## Layering rules

- QML talks only to `AppCore` (`core`) and `ItemModel`; no SQL or filesystem logic in QML.
- Heavy work (scans, validation) runs on worker threads via `QFutureWatcher`.
- Main window and quick launcher set `setPersistentSceneGraph(false)` so GPU resources are freed
  when hidden.

## Memory model

Views keep only lists of row ids; each visible card is fetched from SQLite (`m_cache` row cache,
cleared on every change). Icons: small RAM `QCache` (4 MB) in front of a PNG-per-icon disk cache
under the Qt cache location (`.../pix2`). Idle trim (`memoryIdleTrim` seconds) drops caches and
QML pages, then `engine.trimComponentCache()` + `collectGarbage()`.
