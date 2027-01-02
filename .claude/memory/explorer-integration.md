# File Explorer integration and daily group (2027-01-01)

- `shellintegration.cpp`: HKCU `*` and `Directory` verb "Dockly" plus `SendTo\Dockly.lnk`. Setting
  `explorerMenu` (off). Skipped under `LH_DATA_DIR`, like autostart.
- `Dockly.exe <paths...>` adds them. A second launch forwards "add <base64>" lines then "go" over the
  single-instance pipe (`app_main.cpp`); "show" alone reveals the dock.
- `explorertabs.cpp`: tabs via the undocumented Explorer command 0xA21B plus IShellWindows; falls back
  to normal opening. A Windows update may break it. Worked on build 26300.
- `AppCore::openFoldersAsTabs` (setting `folderTabs`, on) applies to every collection launch.
- Daily group: settings `dailyCollection` (collection menu, key G) and `dailyHotkey` (Settings, General).
- Not tried by hand: real context menus, the hotkey press, the menu row.
- Folders tab (2027-01-01): `LH::Folder` (6, key "folder"). Directories added by drop, Explorer or "Add Folder" go
  there; `Database` moves existing non-network folder documents on open. Files stay Documents.
- Folder cards show Dockly's art (`scripts/Cpp/assets/folder.png`, resource `:/lh/folder.png`), inside Dockly only.
  Drive roots and folders with a `desktop.ini` icon keep the Windows icon. Collection cards use the same art.
  The Folders tab and dock icon is the simpler `assets/folder-small.png` (`Icon.qml` shows `qrc:` names untinted).
