# Software scanner (`scripts/Cpp/include/softwarescanner.h`, `scripts/Cpp/src/softwarescanner.cpp`, ~1100 lines)

Purpose: find installed programs on demand and store them in the hidden `catalog.db`; the user
chooses which become cards. Nothing is scanned at startup. Triggered by `AppCore::refreshSoftware()`
(worker thread, `m_scanWatcher`), from the Software tab or Add Software dialog.

## Pipeline (`scanInstalledSoftwareReport()`)

1. **Providers** each append `RawRecord`s (source enum `AppSource`: StartMenu, Uninstall, AppPaths,
   Packaged, AppsFolder). Order matters, first record for a program wins:
   `collectAppsFolder` (shell Apps folder = primary source and coverage ground truth) ->
   `collectStartMenu` -> `collectUninstall` -> `collectAppPaths`.
2. `mergeRecords(records, fillFromExe=true, &rejected)`: drops noise, keeps first record per launch
   path (case-insensitive), later records only fill empty fields and add their source bit to
   `ScannedApp::sources`; resolves display names; fills publisher/version/installDir from exe info.
3. `ScanReport` records apps, rejections (stable reason codes such as `noise-name`, `noise-target`,
   `installer-target`, `unresolved-name`), per-source counts, shell-entry coverage, elapsed ms.
   `ScanReport::toText()` renders it; `AppCore::lastScanReport()` exposes it.
4. `Database::replaceCatalog` swaps the catalog; `pruneCatalog` drops rows whose program vanished
   at startup (packaged targets are kept; only a scan revalidates them).

## Key helpers (pure, unit-tested)

Since ABI 10 the decisions are in Rust (`scripts/Rust/src/scan.rs`, `scan_text.rs`, `naming.rs`); the C++
functions keep their names and do the Qt part (files, environment, `QDir`, Unicode classes).
Browser engines: `scan.rs` `BROWSERS`.

- `looksLikeNoise(name, target)` (whole-word matching), `looksLikeInstallerExe`.
- `findMainExeInDir` - file names and version info only, **never file size**.
- `exeFromRegistryValue` (+ args overload), `expandEnvironment` (undefined variable => unusable).
- `resolveShortcut(.lnk)` -> {target, args, workDir}; args are preserved on cards.
- Naming: `NameCandidate` + `rankNames` choose by generic quality signals (`nameQuality`), not
  per-product rules; `stripVersionDecoration`; `resolveFriendlyName`, `executableDisplayName`,
  `looksLikeExecutableName`. Recent commit: names resolved dynamically instead of exe names.
- `isLaunchableTarget` (.bat, .cmd, .msc, .lnk, .url besides .exe).

## Packaged (Store/MSIX/UWP) apps

Target form `shell:AppsFolder\<AUMID>`. API: `isPackagedTarget`, `packagedAppId`,
`packagedAppExists`, `launchPackagedApp`, `packagedAppIcon`. AUMID comparison is case- and
separator-stable (`normalizeAumid`). Non-Windows builds get empty stubs.

## Tests (`core_test.cpp`)

Synthetic-fixture tests: registryValueParsing, noiseRules, mergeKeepsFirstRecordPerExe,
mergeFillsMissingMetadataFromLaterSources, nameRankingIsGeneric, mainExeNeverChosenBySizeAlone,
mergeReportsRejectionReasons, argumentsAndNonExeTargetsSurvive, aumidIdentityIsCaseAndSeparatorStable,
crossSourceDuplicatesMerge, catalogRefreshReflectsCurrentState, scanFillsCatalogOnlyOnDemand,
catalogRefreshNeverTouchesUserCards, catalogIsHiddenUntilPicked. `realMachineCoverageAndNaming`
runs against the real machine, so its result depends on the installed software.

## Gotchas

- Same exe with different shortcut arguments stays as separate catalog/card entries.
- Deleting a card never removes the catalog entry.

## Test timing (flake, 2026-12-27)

- `scanFillsCatalogOnlyOnDemand` and `catalogRefreshNeverTouchesUserCards` (core_test) wait 60 s for `catalogChanged`
  after `refreshSoftware()`. Real-machine scans take about 6–8 s, also with 3 suites running at once.
- Base `5063117` timed out in one round of 3 parallel runs (228–236 s, `catalogRefreshNeverTouchesUserCards`).
  `fbee006` did not time out in 20 parallel rounds. Other failures under load were clipboard, icon and running-app
  tests, on both builds.
- Cause unknown. The scan-duration hypothesis was refuted in one overlapping run. Settling it needs a loaded run that
  fails, with timestamps for the refresh call and for `catalogChanged`.
