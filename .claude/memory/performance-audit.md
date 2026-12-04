# Performance and language audit, 2026-12-04

From reading code only: nothing built, run or profiled; not every QML or extension file was read.
Nothing here was changed. Ask before fixing.

## Language choice

Under the user's strict filter (list only measurable gains from another language) the answer was:
no cross-language refactoring is worth doing. Importers to Python was dropped: C++ can move them off
the UI thread just as well.

## Open speed fixes, all in the current language (C++), in priority order

| # | What | Where | Cause |
|---|---|---|---|
| 1 | Sites grouping and site-group checks | `sites.cpp` | Query per site per collection, items loaded one by one (dock refresh, Sites page, bridge `/ping`) |
| 2 | Icon loading and cache | `itemimageprovider.cpp`, `appcore.cpp` | Extraction and PNG writes on the UI thread; disk cache wiped at every start and on each favicon |
| 3 | Quick launcher search | `appcore.cpp` `quickSearch` | `SELECT` per match; `isSiteGroup` queries members even for non-collections |
| 4 | Locate Again | `appcore.cpp` `autoRelocate` | Directory walk on the UI thread, 4 s budget |
| 5 | Software scan | `softwarescanner.cpp` | Sequential collectors; same version info read repeatedly |
| 6 | Missing-item check | `appcore.cpp` `checkItems` | Sequential, so one slow share delays all |
| 7 | Running-app poll | `runningapps.cpp` | Every 2 s on the UI thread; window events could replace it |
| 8 | Bookmark and VS Code imports | `connectors.cpp` | Synchronous on the UI thread |
| 9 | Minor | `procinspect_attr.cpp`, `perfmonitor.cpp` | Paths re-normalised in a nested loop; `QString` per GPU counter |
