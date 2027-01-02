# QML frontend (`scripts/Qml/`)

One QML module `DocklyUI` (version 1.0, `NO_PLUGIN`) inside `DocklyApp.dll`; every file must be
listed in `scripts/Qml/CMakeLists.txt` `QML_FILES` or it will not be compiled in. `components/Fx.qml` is a
singleton (`QT_QML_SINGLETON_TYPE`). QML imports `LH` for enums and `ItemModel`.

## Root windows (loaded in this order by `app_main.cpp`)

| File | Window | Notes |
|---|---|---|
| `Main.qml` (~1040 lines) | `ApplicationWindow`, frameless, 1240x780, min 900x560 | Tab list, search box with `#tag` filters, `StackLayout` of lazily loaded pages, radial `Ring`, DropArea, dialogs. Exposes `edit(id)` and `launch(id)` invoked from C++ |
| `DockWindow.qml` (~1450 lines) | frameless edge strip | Collapsed = thin accent line; slides open on hover/hotkey. Modes: categories (hover a category for a grid) or favorites strip. Bends into an L in a top corner (second window) or splits left+right. Drag grip to reposition; ghost strips show the snap spot. Exposes `reveal()` and `toggle()` |
| `QuickLauncher.qml` (~440 lines) | type-to-launch box | `toggle()`, `openWith(text)`; uses `core.quickSearch` |

If fewer than three root objects load, startup fails with a message pointing to `dockly.log`.

## Pages (`scripts/Qml/pages/`)

`HomePage` (favorites, recents, global search), `CategoryPage` (Software/Documents/Entertainment/
Web, parameterised by category), `CollectionsPage`, `SitesPage`, `ConnectorsPage`, `DeckTabsPage`, `SettingsPage`.
Root-level `EditWindow.qml` also exists (not listed in the window table above).

## Components (`scripts/Qml/components/`)

- Cards/layout: `Card`, `Tile` (floating glass hexagon, tilts toward pointer), `ItemGrid`,
  `ItemSpace` (honeycomb/orbit pan-zoom map), `DetailPanel`, `ViewToolbar`.
- Navigation/chrome: `Ring` (radial command ring, sections inner / favourites outer), `OrbButton`,
  `Glass`, `HudField`, `AppButton`, `Icon`, `SiteIcon`.
- Background/effects: `Nebula` (gradient / aurora shader / star field by GPU level),
  `Fx` (singleton deciding which effects run), `shaders/aurora.frag` (compiled to `.qsb`).
- Settings widgets: `SettingGroup`, `SettingCheck`, `SettingCombo`, `SettingRow` (label column +
  wrapping controls; stacks below 440 px), `SettingSpin`, `SettingHint`. Put any new labelled control
  in a `SettingRow`, and use `AppButton` for actions.
- `SettingGroup`'s default content slot is the alias `rows`: a card must not declare its own `rows`
  property, or all its children vanish (this blanked Startup management until 2026-12-04).
- Settings icons: `SettingGroup`/`SettingRow`/`SettingCheck`/`SettingHint` take `iconName`, combo
  options an optional `icon`, `host.ask` a 6th `icons` array; glyphs live in `iconpack.cpp`.
- `Icon` inside a Qt `*Layout` needs `Layout.preferredWidth/Height`, or it draws at twice `size`.
- `SettingsPage` sizes its `StackLayout` to the current section only and caps card width at 820.
- Button and field tints derive from `th.text` (white alpha was invisible on light themes).
- `--uiscript` click coordinates are screenshot pixels (logical x display scale), and a real mouse
  over the test window can disturb a run.

## Dialogs (`scripts/Qml/dialogs/`)

`ItemDialog`, `AppDialog`, `PickDialog`, `PickSoftwareDialog` (searchable catalog picker),
`ChoiceDialog`, `ArgsDialog` (run with arguments), `SiteDialog`, `SiteIconPromptDialog`,
`ConnectorPicker`, `DeckPickDialog`, `DeckTabDialog`, `InspectDialog`, `WebCleanupDialog`.

## Effects and Lite mode (`Fx.qml`)

- `low`: flat gradient, no motion. `balanced`: aurora at 30 fps (interval 33 ms), tilt, floating
  tiles. `high`: aurora ~60 fps (16 ms), stars, parallax, halo glow.
- `Fx.lite` mirrors `core.perf.lite`; aurora/glow/stars are off in Lite mode and with the Software
  renderer (`softwareRenderer` is set by `Nebula` from `GraphicsInfo.api`).
- Effects run only while the window is active unless `pauseWhenInactive` is false.
- Note the default `graphicsApi` is `software`, so by default the aurora shader is disabled.

## Outcome effects (2026-12-06; plan in `docs/motion-and-sound-plan.md`, stages 0-2 built)

- Files: `components/EdgeSweep.qml`, `components/LaunchPulse.qml`, `components/StatusMark.qml` (there is no
  `components/fx/` folder). Used by: `DockWindow.qml`, `Main.qml`, `Card.qml`, `Tile.qml`.
- `StatusMark` (a check, cross or exclamation drawn stroke by stroke, beside status messages), `EdgeSweep` (a light runs along the dock edge on a launch; warning colour on failure), `LaunchPulse` (an outline in the card's shape opens and fades on launch). Plain rectangles / Shapes, so they
  Plain rectangles / Shapes, so they draw with the software renderer. Gate on `Fx.effects` (setting) and `Fx.motion` (movement), never `Fx.live`.
- `Item.left` and friends are FINAL: a property of that name fails the whole window at load. Unit tests do not
  load QML, so run the app after QML edits.

## Dropping files on the dock (2026-12-07)

- The collapsed dock is click-through and `wantsOpen` ignores held buttons, so `DockGuard::trackDrag` opens it for
  a drag: press began away from the edge, not a window move, rests on the edge 250 ms (700 calm). It exposes
  `dragActive`, used to fill the see-through margin so the drag does not fall off the open dock.
- `DockWindow.takeDrop` -> `core.addDropped(items, -1, true)`; result label (tip window), highlighted icon or
  category for 2.5 s, hover tips and flyouts held back meanwhile. The main window is never opened.
- The dock menu also has "Add files..." (Alt+I) / "Add folder..." (Alt+N) -> `takePicked` -> `takeDrop`.
- The user calls the dock the "Deck".
- Answer file drops with `Qt.CopyAction`: "move" can make Explorer delete the source. `Main.qml` and `Card.qml`
  still call plain `drop.accept()` (not checked).
- Live check: computer use grants Explorer click-only, so drag selected path text from Notepad (maximised,
  so it is under the click-through line) onto a renamed test copy with its own `LH_DATA_DIR`.

## Context menus

- Dock (`DockWindow.qml`): `tileMenu`/`dockMenu` are `Popup.Window` menus. Open them only through
  `openTileMenu` / `openDockMenu`: `menuSpot` places them beside the dock leg or flyout (never at the
  pointer), clamped to the work area. A `Slot` without `ownMenu: true` opens the dock menu.
- Main window (`Main.qml`): one `ctxMenu` drawn inside the window (`Entry`/`Sep`/`Styled`).
- Alt+key shortcuts (2026-12-05): a row takes part with `key: "X"`; `components/MenuList.qml` (the menus'
  `contentItem`) handles it only while that menu is open and focused. Same action = same key everywhere:
  O open, E edit, C copy, A admin, F favorite/unpin, D delete (tray: Show dock), X quit, Q launcher.
  Dock menus take the keyboard while open (`DockGuard::takeKeyboard`/`releaseKeyboard`); an action that opens
  a window must set `dock.menuKeepsFocus`. Record the previous owner (`rememberKeyboardOwner`) before
  `menu.open()`: a Popup.Window activates itself, so asking in `onOpened` returns the menu. Tray keys: `TrayController::eventFilter`, letter in `QAction::data`.
- Alt+G is owned system-wide by another program on the dev PC, so Process Guard uses Alt+B.
- Submenu rows come from the menu's `delegate`; without it they get the unstyled default.
- `--uiscript` only drives the main window; dock menus must be checked on screen (a test copy with
  its own `LH_DATA_DIR`, placed on an edge the running dock does not use).

## Patterns

- Theme tokens: `readonly property var th: core.theme`, then `th.bg`, `th.accent`, etc.
- Page unloading: `Main.qml` keeps `visited`; `core.memoryTrimmed` resets it to the current tab.
- Search box supports `#software`, `#docs`/`#documents`, `#media`/`#entertainment`, `#links`/`#web`,
  `#workspaces`/`#collections`, plus user tags (`userTags` from `core.tagList(-1)`).
- Keyboard: `Ctrl+Space`/`F2` ring, `/` or `Ctrl+F` search, `Ctrl+1..8` tabs (9 tabs; Settings has no shortcut), `F2` edit card
  (README), `Enter`/double-click opens an item.

## Ring (2027-01-02 layout)

- `Ring.qml` is laid out for 760 px of height and scales as a whole below that (`fit`). `Main.qml` stacks it
  above the search bar (`z: 48`) and below the title bar (`topMargin`).

## Unverified

Per-page internals (`CategoryPage`, `SettingsPage`, dialogs) and the full dock layout maths were
not read in detail in the initial pass.

## Style rule: no borders

The user wants no outlines on buttons, chips, fields, menus, tiles or cards; separate them by fill.
Exceptions: checkboxes/radios, selected colour swatch, drag-and-drop targets, orbit guide circles.
