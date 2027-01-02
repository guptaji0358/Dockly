<div align="center">

<img src="docs/assets/hero.svg" alt="Dockly — GPU-rendered launcher, hub, and shortcut plate for Windows" width="100%"/>

<br/><br/>

[![Platform](https://img.shields.io/badge/Platform-Windows_64--bit-0078D4?style=for-the-badge&logo=windows&logoColor=white)](https://github.com/guptaji0358/Dockly)
[![C++17](https://img.shields.io/badge/Core-C%2B%2B17-00599C?style=for-the-badge&logo=cplusplus&logoColor=white)](scripts/Cpp)
[![Qt 6.12](https://img.shields.io/badge/UI-Qt_6.12_Quick-41CD52?style=for-the-badge&logo=qt&logoColor=white)](scripts/Qml)
[![Rust](https://img.shields.io/badge/Native-Rust-CE422B?style=for-the-badge&logo=rust&logoColor=white)](scripts/Rust)
[![SQLite](https://img.shields.io/badge/Storage-SQLite-003B57?style=for-the-badge&logo=sqlite&logoColor=white)](#data--storage)
[![GPU Rendered](https://img.shields.io/badge/Renderer-OpenGL_%7C_D3D11-8B5CF6?style=for-the-badge&logo=opengl&logoColor=white)](#gpu-settings)

<br/>

[![Stars](https://img.shields.io/github/stars/guptaji0358/Dockly?style=flat-square&color=38bdf8&labelColor=0d1325)](https://github.com/guptaji0358/Dockly/stargazers)
[![Issues](https://img.shields.io/github/issues/guptaji0358/Dockly?style=flat-square&color=5eead4&labelColor=0d1325)](https://github.com/guptaji0358/Dockly/issues)
[![Last Commit](https://img.shields.io/github/last-commit/guptaji0358/Dockly?style=flat-square&color=818cf8&labelColor=0d1325)](https://github.com/guptaji0358/Dockly/commits)

<br/>

**A fast, local-first launcher, hub, and shortcut plate for Windows.**<br/>
One core library · One GPU-rendered frontend (`Dockly.exe`) · Built with C++17, Qt 6, and Rust.

<br/>

[✨ Interface](#-interface) · [🔌 Connectors](#-connectors) · [🎨 Look & Feel](#-look--feel) · [⚡ Performance](#-gpu-settings) · [🏗️ Architecture](#️-architecture) · [🔨 Build](#-build)

</div>

<br/>

<img src="docs/assets/divider.svg" alt="" width="100%"/>

## ✨ Interface

<div align="center">
  <img src="docs/assets/layouts-demo.svg" alt="Dockly layouts: Honeycomb, Orbit, Classic Grid, and Radial Ring" width="100%"/>
</div>

<br/>

| Feature | Description |
| :--- | :--- |
| ⬡ **Honeycomb / Orbit / Classic Grid** | Switch layouts from the top bar. **Honeycomb** and **Orbit** are pan (drag) and zoom (wheel) maps of floating glass hexagons that tilt toward the pointer. |
| 🌀 **Radial Ring** | Click the glowing orb — or press <kbd>Ctrl</kbd>+<kbd>Space</kbd>, <kbd>F2</kbd>, or middle-click — to open a dual ring: sections on the inner ring, favourites on the outer one. |
| 🔍 **Instant Search & Navigation** | Press <kbd>/</kbd> or <kbd>Ctrl</kbd>+<kbd>F</kbd> to search; <kbd>Ctrl</kbd>+<kbd>1</kbd>..`8` jump straight to the first eight tabs. |
| 🚀 **Global Quick Launcher** | <kbd>Alt</kbd>+<kbd>Space</kbd> (system-wide, changeable in *Settings → General*) opens a type-to-launch box over any window. Best matches first, favourites win ties; empty box shows recents and favourites. <kbd>Enter</kbd> opens, <kbd>Ctrl</kbd>+<kbd>Enter</kbd> shows in folder, <kbd>Esc</kbd> closes. |
| 🗂️ **Workspaces** | Launch an entire collection sequentially (spacing configurable in *Settings → Items*). Right-click a collection → *Open at startup* to launch it automatically with Dockly. |
| ⚡ **Quick Actions** | Right-click any program for *Run as Administrator* or *Run with Arguments…*; any item for *Copy Path / Link*. |
| 🧲 **Drag & Drop** | Drop files, folders, or links anywhere on the window to add them; onto a collection card to add them into it; or onto the dock to pin them. Drag any card onto the dock to pin it. |
| 🎨 **Colour Themes** | *Settings → Appearance*: **Ocean**, **Forest**, **Sunset**, **Rose**, **Violet**, and **Graphite** re-tint the active skin; a custom accent always wins. |

<details>
<summary><b>⌨️ Menu Keyboard Shortcuts (click to expand)</b></summary>

<br/>

While a right-click or tray menu is open, hold <kbd>Alt</kbd> + the letter shown beside a row to run it (the keys do nothing otherwise). Every action keeps a consistent key:

| Shortcut | Action |
| :---: | :--- |
| <kbd>Alt</kbd>+<kbd>O</kbd> | Open item |
| <kbd>Alt</kbd>+<kbd>E</kbd> | Edit item |
| <kbd>Alt</kbd>+<kbd>C</kbd> | Copy path / link |
| <kbd>Alt</kbd>+<kbd>F</kbd> | Toggle favourite |
| <kbd>Alt</kbd>+<kbd>A</kbd> | Run as Administrator |
| <kbd>Alt</kbd>+<kbd>X</kbd> | Quit Dockly |
| <kbd>Alt</kbd>+<kbd>1</kbd>..`9` | Pick a collection in *Add to Collection* |

</details>

<br/>

<img src="docs/assets/divider.svg" alt="" width="100%"/>

## 🔌 Connectors

The **Connectors** tab links Dockly with your browser and developer tools:

| Connector | What it does |
| :--- | :--- |
| 🌐 **Chrome / Edge / Brave / Firefox** | Browser extension (`scripts/Connectors/browser`) to save the current page, a link, or all tabs as web shortcuts. Dockly listens on `127.0.0.1` **only**, requires a pairing code (secret token), accepts `http(s)` links only, and answers CORS only for browser extensions. Load via `chrome://extensions` → *Developer mode* → *Load unpacked*; in Firefox (121+) via `about:debugging#/runtime/this-firefox` → *Load Temporary Add-on* → `manifest.json` (needed again after each Firefox restart). The popup shows the site a page files under (and *"Already in Dockly"*), lets you pick the group, create a site from the current host, pick individual tabs, and browse sites. Toolbar badge shows ✓ for saved pages and `+` for pages covered by a site. Shortcuts: <kbd>Alt</kbd>+<kbd>Shift</kbd>+<kbd>D</kbd> (add page), <kbd>Alt</kbd>+<kbd>Shift</kbd>+<kbd>T</kbd> (add all tabs). |
| 🔖 **Browser Bookmarks** | Pick bookmarks from Chrome, Edge, Brave, or Firefox and pin them. Firefox import runs on Dockly's own bundled Python — nothing needs to be installed on your PC. *(When building from source, run `scripts\PowerShell\get-python.ps1` once first.)* |
| 🐙 **GitHub** | Pin any user's public repositories — no sign-in required. |
| 💻 **Visual Studio Code** | Pin recent folders and workspaces; they open directly in VS Code (`vscode://`). |

### 🌍 Smart Sites

The **Sites** tab keeps links to the websites you use most (*GitHub*, *ChatGPT*, *Claude*, *YouTube*, or any custom site). Each site is a lightweight rule defining:
- **Name** and covered **hosts**
- **Grouping mode** — one group, by first folder (e.g. GitHub owner), or by subdomain

Any web shortcut you add (via extension, import, drag-and-drop, or manually) is filed automatically, and each site with links gets its own dock icon.

> [!TIP]
> Whenever you accumulate **5 or more** loose links on a host that isn't a site yet, Dockly offers to turn it into one. Rules are stored in `sites.json` inside your data folder.

<br/>

<img src="docs/assets/divider.svg" alt="" width="100%"/>

## 🎨 Look & Feel

<div align="center">
  <img src="docs/assets/skins-palette.svg" alt="Dockly 3 skins (Neon, Playful, Editorial) and 6 colour themes" width="100%"/>
</div>

<br/>

- **Three skins** (*Settings → Appearance*): **Neon** (glow), **Playful** (tinted rounded tiles), and **Editorial** (thick outlines, hard shadows, serif headings) — each in **light** or **dark** mode.
- **View toolbar** next to the search box on every page: switch between **Grid / List / Compact** and resize cards live with the slider.
- **Custom SVG icon pack**: every icon (navigation, toolbar, card buttons, warnings, rocket logo / app icon) is rendered from SVG markup embedded in [`scripts/Cpp/src/iconpack.cpp`](scripts/Cpp/src/iconpack.cpp) and tinted dynamically to follow your active skin.
- **Real website favicons**: fetches `<link rel="icon">` / `apple-touch-icon`, then `/favicon.ico`, cached locally. Until loaded (or if none exists), cards show a coloured letter tile — never a generic globe.
- **Crisp, roomy cards**: icons render at native device resolution.
- **Fluid animations**: hover lift + glow cross-fade, staggered entrance, animated reordering, page fades, slide-in detail panel, and pressed-button feedback — all toggleable with *Animations*.
- **OpenGL default**: renders with 4× multisampling. Pick another backend in Settings, or set `LH_NO_GL=1` to use Qt's default.

### ✏️ Editing Cards

- **Hover** a card → **edit**, **favourite**, and **delete** SVG buttons appear.
- **Click** a card → opens the **detail panel** (name, path/URL, browse, save, open, favourite, locate again, delete).
- **Double-click** launches the item; **right-click** opens quick actions.

<br/>

<img src="docs/assets/divider.svg" alt="" width="100%"/>

## ⚡ GPU Settings

Configurable under **Settings → Performance**:

| Setting | Effect |
| :--- | :--- |
| **Effects level: Low** | Flat gradient background, no motion effects |
| **Effects level: Balanced** | Animated aurora shader at **30 fps**, tilt & floating tiles |
| **Effects level: High** | Aurora at full refresh rate, star field, parallax, and glow halos |
| **Graphics backend** | **OpenGL**, **Direct3D 11**, or **Software** (no GPU); applies after restart. Software mode disables continuous effects (pulse, floating, orbit rotation) to save CPU. |
| **Pause in background** | Suspends all animated effects while the window is not active |

### 🔊 Sound & Motion

Configurable under **Settings → Sound & motion**:

- Short sound cues report results and warnings (on by default, `35%` volume). Optional quiet tick on open/pin (off by default). Automatically silent at startup, in full-screen apps, and during presentations.
- Accent edge lights show launch outcomes along the dock edge (held warning colour on failure), card outline glow, and status marks.
- Respects Windows' **Animation effects** switch, Lite mode, and Dockly's own *Animations* toggle.
- Audio assets are generated by `scripts/Sounds/make_sounds.py`.

<br/>

<img src="docs/assets/divider.svg" alt="" width="100%"/>

## 🏗️ Architecture

<div align="center">
  <img src="docs/assets/architecture.svg" alt="Dockly architecture: Qt Quick frontend, C++17 lhcore library, SQLite databases, Browser Extension, and Rust native DLL" width="100%"/>
</div>

<br/>

<details>
<summary><b>📁 Repository Layout (click to expand)</b></summary>

<br/>

```text
scripts/              All application source and build scripts
├── Cpp/              include/ (headers), src/ (.cpp), main/ (entry points)
│                     Core logic (SQLite, settings, launching, tray, theme…) -> static lib `lhcore`
├── Qml/              Qt Quick frontend (DocklyApp.dll): honeycomb / orbit / grid, radial ring, GLSL aurora
├── Rust/             Rust native layer (dockly_native.dll)
├── Tests/            QtTest suites and test-only DLL
├── Connectors/       Browser extension and Python import helper
├── CMake/            CMake helpers and templates
└── PowerShell/       build.ps1, get-python.ps1

website/              Companion website (standalone project)
docs/                 Design documents & README assets
build.bat             Build, deploy, commit, and launch
out/dist/             Generated (git-ignored): runnable app (Dockly.exe, resources/) & build/
                      Also out/third_party/ (fetched Python) and out/cargo/ (cargo output)
```

</details>

<details>
<summary><b>🔄 Flowchart → Code (click to expand)</b></summary>

<br/>

- **Initialization**: `AppCore::init()` loads settings and opens the SQLite databases (creating them on first run).
- **Hubs**: Home (favourites, recents, global search), Software, Documents, Entertainment, Web Shortcuts, Collections, Settings.
- **Item validation**: Every launch re-validates targets. Missing files or invalid URLs show a warning badge with *Locate Again*, *Edit Path / URL*, or *Delete*.
- **Background checks**: Missing files / invalid URLs are re-checked on startup and every 5 minutes on a worker thread; card status updates live.
- **Settings**: On-demand scanning only (auto-refresh was removed).

</details>

<br/>

<img src="docs/assets/divider.svg" alt="" width="100%"/>

## 💾 Data & Storage

Stored in `%APPDATA%\Robin Gupta Studios\Dockly\` *(override with the `LH_DATA_DIR` environment variable)*:

| File / Folder | Purpose |
| :--- | :--- |
| `library.db` | Your cards, collections (membership + order), and recents |
| `catalog.db` | The *hidden* catalog of detected programs |
| `settings.json` | Application preferences |
| `sites.json` | Smart site grouping rules |
| `icons\` · `backups\` | Cached favicons / thumbnails and exported backups |

> [!NOTE]
> **Low memory by design:** Views hold only a list of row IDs; visible cards are fetched from SQLite on demand with a small invalidated-on-change row cache. The software catalog is queried with search + `LIMIT` and never loaded wholesale.
>
> Legacy `data.json` files migrate automatically on first launch (auto-detected apps go into `catalog.db`, and the old file is renamed to `data.json.migrated`).

### 🧩 Hidden Software Catalog

- Nothing is scanned at startup, and detected programs are **never shown automatically**.
- **Scan this PC** (*Software* tab or *Add Software* dialog) reads the Windows Apps folder, Start Menu shortcuts, and Uninstall / App Paths registry keys (it never walks entire drives) and stores results in `catalog.db`.
- **Add Software** presents a searchable catalog picker — tick only the apps you want, or browse for any `.exe`.
- Deleting a card removes only the card; the program remains in `catalog.db`.

### 🖱️ Drag & Drop Routing

| Target | Result |
| :--- | :--- |
| **Window (programs)** | Added to **Software** |
| **Window (media)** | Added to **Entertainment** |
| **Window (other files)** | Added to **Documents** *(or active tab for unknown types)* |
| **Window (`http(s)` links)** | Added to **Web Shortcuts** *(duplicates skipped)* |
| **Onto a collection** | Added directly to that collection |
| **Reorder inside a collection** | Order is persisted immediately in `library.db` |

<br/>

<img src="docs/assets/divider.svg" alt="" width="100%"/>

## 🔨 Build

```powershell
.\scripts\PowerShell\build.ps1            # Build into .\out\dist\build
.\scripts\PowerShell\build.ps1 -Deploy    # Build + copy Qt runtime into .\out\dist (portable app)
```

> [!IMPORTANT]
> **Prerequisites:** **Qt 6.12 (MinGW 64)**, **CMake**, **Ninja**, and **Rust** (`cargo` on `PATH`). Adjust `$qtRoot` in [`scripts/PowerShell/build.ps1`](scripts/PowerShell/build.ps1) if Qt is installed elsewhere. You can also open the top-level [`CMakeLists.txt`](CMakeLists.txt) directly in Qt Creator.

### 🖥️ Command-line Flags

| Flag | Description |
| :--- | :--- |
| `--minimized` | Start in the system tray (when tray is enabled) |
| `--screenshot=file.png` | Diagnostics: capture a screenshot to file |
| `--page=N` | Diagnostics: open a specific tab index |

<br/>

<details>
<summary><b>⚠️ Notes & Known Limits (click to expand)</b></summary>

<br/>

- *Check for Updates* currently reports the version only — no update server is configured yet.
- *Language* lists English only (placeholder until translations are added).
- Website icons are fetched from `<link rel="icon">` / `apple-touch-icon`, then `/apple-touch-icon.png` and `/favicon.ico`, and cached locally.
- Some icons (e.g., Google, Spotify, Hugging Face) may appear blurry because those sites only publish 16–32 px source icons, which get scaled up to fill a tile. Sites publishing larger icons render sharply.

</details>

<br/>

<img src="docs/assets/footer.svg" alt="Dockly — Robin Gupta Studios" width="100%"/>
