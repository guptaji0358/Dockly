# Connectors and Sites

Sources: `scripts/Cpp/include/connectors.h`, `sites.h`, `scripts/Cpp/src/connectors.cpp`,
`scripts/Connectors/browser/*`, `README.md`.

## Browser bridge (`Connectors`)

- Loopback-only `QTcpServer` on `127.0.0.1`, default port 47821 (`bridgePort`), enabled by
  `bridgeEnabled` (default false). Properties for QML: `bridgeRunning`, `bridgePort`,
  `pairingCode`, `received`, `busy`.
- **Pairing code** = `<port>.<token>`; the token is stored in `bridge.token` (random hex, regenerate
  with `regenerateToken()`).
- Every request needs header `Authorization: Bearer <token>`. CORS answers are only for browser
  extension origins; only `http(s)` links are accepted (README claim, covered by test
  `bridgeOnlyAcceptsPairedHttpLinks`).
- Request framing and the Host, nonce, token and route checks run in `scripts/Rust/src/bridge.rs`
  (`dn_bridge_read`); `connectors.cpp` keeps the socket limits, the HMAC proof and the JSON.
- Endpoints (`connectors.cpp::handle`): `GET /ping`, `POST /match` (is a URL saved, which site
  would take it), `POST /site` (create a site from a host), `POST /add` (items with url, title,
  collection, icon, optional `group`, `noAuto`).
- `addFromJson` adds web shortcuts via AppCore; `addEntries` / `addEntriesToNewCollection` are the
  importer entry points ({name, target} entries).

## Importers (all return plain `{name, target, sub}` entries; UI lets the user choose)

- Chromium bookmarks (C++, `connectors.cpp`): `installedBrowsers()` ("chrome", "edge", "brave"; line 437),
  `browserBookmarks(browser)`, `bookmarksFromFile(path)` (Chrome-format JSON). Only each browser's
  `Default` profile is read (`bookmarksFile`, lines 55-59). Not Python yet.
- VS Code (C++): `vscodeRecent()` (line 466) - folders/workspaces opened via `vscode://`.
- VS Code cards (`vscode://file/...`, category Web) open through `openVsCodeProject` in `appcore.cpp`: the registered Code.exe gets the path; only http/https go to `defaultBrowser`. Drive roots are skipped by the importer. Since 2027-01-02 they are their own category `LH::VSCode` (7) with a VS Code tab (page 7); old Web rows move when the library opens.
- GitHub (C++): `fetchGithub(user)` (line 528) -> `githubReady(entries, error)`; public repos, no sign-in.
  One request with `per_page=100` (line 539); no paging, so at most 100 repos.
- None of these report a skipped count. Only Firefox has a Python helper (below).

## Python import helper (added 2026-12-03)

- Firefox bookmarks: `firefoxInstalled()` (line 508), `fetchFirefox()` (line 514) async -> `firefoxReady(entries, error)`,
  `firefoxBusy`. Only `%APPDATA%\Mozilla\Firefox` is read (not the Microsoft Store Firefox);
  all profiles. Unreadable profiles are skipped silently; entries past 20000 are dropped silently.
- `PyHelper` (`pyhelper.h/.cpp`) runs `scripts/Connectors/python/dockly_import.py` (stdlib only) with
  `-I -B`: JSON `{v, source}` in, `{v, ok, entries|error}` out, 30 s and 32 MB limits (the helper keeps replies under 30 MB).
  `PyHelper::parse` keeps only http(s), unique, length-limited entries.
- Interpreter order: `DOCKLY_PYTHON`, `resources\python` or `python` beside the app,
  `out\third_party\python` above it. Installed Python (`PATH`) is deliberately not used.
- Runtime: embeddable 3.13.15 amd64 in `out\third_party\python` (git-ignored, 20 MB), fetched and
  hash-checked by `scripts\PowerShell\get-python.ps1`; `build.ps1 -Deploy` copies it to `out\dist\resources\python`.
- New source: add a function to `SOURCES` in the script, plus a call and a button.
- The script is copied to `out\dist\build\connectors` only when `DocklyApp` relinks (as the extension is).
- Tests: `helperRepliesAreValidated`, `firefoxBookmarksComeThroughThePythonHelper` (synthetic
  profile; skips without Python).

## Browser extension (`scripts/Connectors/browser`, MV3, v1.3.0)

Files: `manifest.json`, `background.js` (69 lines), `dockly.js` (API client: `ping`, `match`,
`addSite`, `add`), `popup.html/.css/.js` (258 lines). Permissions: activeTab, contextMenus, storage,
tabs; host permission `http://127.0.0.1/*`. Shortcuts `Alt+Shift+D` (add page) and `Alt+Shift+T`
(add all tabs). Pairing is stored in `chrome.storage.local` as `pair`. The extension is copied
next to the build (`DocklyApp` post-build step) and into `out\dist\resources\connectors` on deploy;
users load it unpacked via `chrome://extensions`, or in Firefox as a temporary add-on via
`about:debugging` (unsigned, so gone after a restart). Firefox has no MV3 service workers (fixed
2027-01-02): the manifest lists `background.scripts` beside `service_worker` and sets the gecko id
`connector@dockly`; `background.js` calls `importScripts` only where it exists. Firefox 162 reaches
`http://127.0.0.1` with the default CSP (checked headless).
Placement values sent to `/add`: `""` follow site rules, `"__none__"` leave loose, else a group name.

## Sites (`Sites`, `sites.json`)

- A Site = {id, name, hosts[], groupBy (one group | first folder | subdomain), autoFile, icon,
  color, optional own image}. Presets are seeded on first run (GitHub is one; README also names
  ChatGPT, Claude, YouTube).
- Site flag `placeLinks` (default off, sites.json key `placeLinks`): when on, its group links are placeable
  in custom Deck tabs (`Database::setSiteRules` -> `Sites::ruleFor`). The picker groups site links under one header per site.
- New web shortcuts matching a site are filed into a **group** (an ordinary collection, see
  `isSiteGroup`) by `autoFile(itemId)`. Disable per site (`autoFile`) or globally via
  `AppCore::setAutoFile(false)`.
- Deck-placed links: `Sites::groups(siteIndex)` (`sites.cpp:248`) skips any link whose
  `AppCore::placementTab(id)` is non-empty (`sites.cpp:268-269`), so it shows only in its Deck tab. A group
  left with no links is dropped from the site (`sites.cpp:277-278`). Placing or unplacing a link does not
  change the link itself.
- Views: `viewIds(siteIndex, search)` lists links of all groups for a site (category value
  `LH::SiteViewBase + n`); `dockEntries()` gives sites that have groups, each shown as a dock icon.
- Housekeeping: `looseCount()` / `organizeAll()` file loose links; `suggestions()` offers to create a
  site for hosts with 5+ loose links; `dismissSuggestion` remembers refusals; they are saved in
  `sites.json` under `dismissed`.
- Rules are edited in `SitesPage.qml` / `SiteDialog.qml`.

## Tests covering this area (`core_test.cpp`)

`bridgeOnlyAcceptsPairedHttpLinks`, `bookmarksAreParsedFromChromeFormat`,
`sitesFileLinksAutomatically`, `importerPickedGroupIsNotOverridden`,
`sitesCanBeDefinedByTheUser`, `importersAreSafeToCall`.

## Changes of 2026-11-28

- Extension 1.3.0 first calls `GET /hello?nonce=<hex>`; the bridge answers with
  HMAC-SHA256(token, "nonce:port"). Only then are the token and URLs sent.
- Bridge limits: 32 clients, 10 s per request, exact loopback Host; `/site` takes name, hosts, groupBy.
- A collection with `items.own = 1` (made by the user) is never treated as a site group;
  Sites creates its groups with `AppCore::createSiteGroup`.

## Web link check and cleanup (added 2026-12-11)

- Engine: `scripts/Connectors/python/dockly_linkcheck.py` (stdlib, run with `-I -B` like the import
  helper). States: ok, not_found (404/410, confirmed by GET), invalid, restricted (401/403/429),
  server_error, unreachable, skipped (local/private, or time limit). Only not_found and invalid are
  cleanable. Cross-scan cache in `linkcheck-cache.json` (24 h for definitive answers).
- Tests: `scripts/Tests/linkcheck_test.py` (local HTTP server; `python -I -B scripts/Tests/linkcheck_test.py`).
- C++: `WebCleanup` (`webcleanup.h/.cpp`), owned by AppCore as `core.webCleanup`. `scan()` runs in the
  background; `cleanup(ids)` accepts only ids from the last report, takes a backup first, removes the
  web cards, verifies each removal and appends `web-cleanup.log` in the data folder.
- UI: `dialogs/WebCleanupDialog.qml` ("Web Cleanup Recommendations"), opened from Main.qml after a scan
  that found cleanable links. A scan runs 20 s after start, then every 6 h.
- Not built on the dev machine yet when this was written; verify with the normal build.
