# AGENTS.md — universal, self-updating agent memory

This is the **only** memory file this kit adds. It is the hub: it connects to Markdown files that already exist in the repo instead of duplicating them. Read it first in every AI app, then follow the links you need, then read the real source.

Do **not** edit `.claude/CLAUDE.md` or anything under `.claude/`. Those remain Claude-only.

## Load order

1. This file.
2. The linked Markdown files relevant to the task.
3. Current source/config/tests/runtime. **Source wins over memory.**

## Connected Markdown files (links, not copies)

| File | Use it for | Note |
|---|---|---|
| [README.md](README.md) | Product overview, features, build, data layout | Primary human-facing doc |
| [docs/native-integration-proposal.md](docs/native-integration-proposal.md) | Optional Rust native layer design | Verify against `scripts/Rust/` and CMake |
| [website/README.md](website/README.md) | Website notes | Only if working on the site |
| [.claude/CLAUDE.md](.claude/CLAUDE.md) | Claude-only workflow (build/commit, evaluation policy) | Read-only; never edited from here |
| [.claude/memory/index.md](.claude/memory/index.md) | Claude-only memory map | Read-only inspiration; source wins |
| [.claude/memory/*.md](.claude/memory/) | Claude-only topic notes | Read-only; do not rely without verifying |

If a linked file is missing or stale, say so and rely on source. Do not recreate it here.

## Non-negotiables

- Current code, config, compiler output, tests and runtime behaviour are the truth.
- Never modify `.claude/` from this hub. Read-only inspiration only.
- Do not run `build.bat`, write `commit.txt`, commit, push, or publish unless the user explicitly asks.
- Keep this file at **200 lines or fewer**. Condense instead of adding a second memory file.
- Plain Markdown only. No app-specific frontmatter here; a single hub needs no per-app adapters.
- If any app-specific instruction conflicts with this file, this file wins; report the conflict.
- When switching agents, the next agent reads the Change log below first.

## Quick project map

Dockly: Windows launcher/hub, C++17 + Qt 6 (Qt Quick, GPU rendered). One `Dockly.exe` stub loads `DocklyApp.dll`.

- All source is under `scripts/`: `Cpp/` (`include/`, `src/`, `main/`) → static lib `lhcore`; `Tests/` → QtTest suites; `PowerShell/` → build scripts; `CMake/` → helpers
- `scripts/Qml/` → `DocklyApp.dll`, QML module `DocklyUI`
- Data: `%APPDATA%\Robin Gupta Studios\Dockly\` (`LH_DATA_DIR` overrides)
- `scripts/Connectors/browser/` → Chrome/Edge MV3 extension
- `scripts/Rust/` → optional Rust layer, CMake `DOCKLY_NATIVE` default OFF
- Build/test details: `README.md` and `scripts/PowerShell/build.ps1`; run `ctest` in `out/dist/build` with Qt DLLs on PATH

## Autonomous capability discovery & orchestration

Operate autonomously so the user only needs to state **what** they want:

1. **Analyze the task**: Break the request into subtasks, stack/languages, and required capabilities before editing.
2. **Discover skills progressively**: Check `.claude/.agents/skills.json`, `.agents/skills/`, `.claude/skills/`, `.claude/Skills/`, and platform/global registries. Read names/descriptions first; load full `SKILL.md` instructions only for relevant skills (multiple when needed, never unrelated ones).
3. **Discover & run automations**: Identify applicable scripts/workflows (below) and execute them when permitted. Verify exit codes and outputs; never claim execution from mere inspection.
4. **Discover MCP & tools**: Check available MCP servers (e.g., Code-Lens MCP when present) and built-in tools; select the best fit without duplicate calls, and fall back cleanly if unavailable.
5. **Orchestrate & verify**: Sequence dependent capabilities (inspect → implement → build/test/validate), respect approval gates for destructive/external/irreversible actions, and confirm outputs against requirements.

### Project skills & automations map

| Capability | Location | When to use / trigger |
|---|---|---|
| App-to-Website Replicator | [.claude/Skills/app-to-website-replicator/SKILL.md](.claude/Skills/app-to-website-replicator/SKILL.md) | Building or updating a faithful web companion/preview from the app |
| Code-Lens Dev Workflow | [.claude/Skills/codelens-real-world-development/SKILL.md](.claude/Skills/codelens-real-world-development/SKILL.md) | Substantive coding tasks when Code-Lens MCP tools are available |
| Native Build & Tests | [scripts/PowerShell/build.ps1](scripts/PowerShell/build.ps1) | C++/Qt build and `ctest` verification (`build.bat`/commit only if asked) |
| Website Build & Preview | [website/scripts/build.mjs](website/scripts/build.mjs), [website/scripts/serve.mjs](website/scripts/serve.mjs) | Building, link-checking, and serving `website/` |

### Platform hierarchy (no duplication)

- `.claude/AGENTS.md`: Universal project-wide behavior, links, and orchestration workflow.
- `.claude/.agents/skills.json`: Registers existing project skills for progressive discovery without copying `SKILL.md` files.
- `.claude/`: Claude-specific rules (`CLAUDE.md`), topic memory (`memory/`), and skills (`Skills/`).

## Working style

- Be concise and clear; use file paths when referring to files.
- Confirm understanding before structural changes.
- Inspect before overwriting; treat unfamiliar files as the user's work.
- Verify memory against source before relying on it.

## Evaluation policy (neutral)

When asked to test/review instead of implement:

- Independent tester + real user. No fixes during evaluation without separate authorization.
- Rate what works and what fails, with evidence; never inflate ratings.
- Test incrementally: current capability, related functionality, relevant regressions.
- Report: capability, status, rating /10, verified behaviour, bugs, repro, expected vs actual, severity, evidence, limitations, recommendation.

## Auto-update feature

This file maintains itself. Any agent that makes a meaningful change must update it **in the same turn**, before finishing.

Triggers: module/interface changes, settings or schema changes, build/test workflow changes, decisions, bug fixes that alter behaviour, or a material change in a linked doc.

Steps:

1. Update the **Last auto-update** line with UTC date and a one-line summary.
2. Edit only the affected sections above; keep linked paths valid.
3. Add a row to the Change log below (newest first, max 10 rows; drop the oldest).
4. If an app switch is involved, put the handoff in that row: verified facts, not-yet-verified items, next step.
5. If this file would exceed 200 lines, condense it or point to an existing linked doc. Do not create a new memory file without asking.
6. Updating this file never implies permission to commit, push, build, or edit `.claude/`.

Last auto-update: 2026-12-04 — Moved all application source under `scripts/` (website/ stays at the root).

## Change log (newest first)

| Date | Change | Verified / next |
|---|---|---|
| 2026-12-04 | Source reorganisation: `cpp`, `qml`, `native`, `tests`, `connectors`, `cmake` and the build scripts now live in `scripts/` subfolders; build paths and docs updated. | Build and ctest passed (default and `-Native`). Not verified: `build.bat`, a real `-Deploy`. Not committed. |
| 2026-11-30 | Enhanced `website/src/connectors.html` (with styles in `website/src/assets/css/styles.css`, JS in `website/src/assets/js/main.js`, and samples in `website/src/assets/samples/`): added interactive integration topology hero, 12 codebase-verified connector cards in `.feature-grid`, category/type/sort/search controls, live demos, expandable setup details, and downloadable API/manifest/bookmark/sites/backup samples. | `node website/scripts/build.mjs` passed (4 pages, 23 assets, link/anchor check). Browser verification was canceled by user prior to completion; committed as `15`. |
| 2026-11-30 | Restored `.feature-grid` in `website/src/features.html` and expanded it to 15 codebase-audited capabilities (adding Edge Dock & DockGuard, Running Apps & focus cycling, Auto-Relocate, Hidden Software Catalog, ProcInspect & Startup Manager, PerfMonitor Auto-Lite, and XInput Gamepad) with category filters, keyword search, embedded live demos, and real downloadable samples in `website/src/assets/samples/`. | `node scripts/build.mjs` passed (4 pages, 20 assets); browser verification passed on desktop (1440×900) and mobile (390×844) across all 15 cards, filters, demos, 4 sample downloads (HTTP 200), and `index.html` with 0 console errors. |
| 2026-11-30 | Redesigned `website/src/features.html` (with supporting CSS in `website/src/assets/css/styles.css` and JS in `website/src/assets/js/main.js`): added interactive Hero Spatial & Radial Ring stage, 4-Act Feature Theater (layouts/size, playable `Alt+Space` quick launcher, sequential workspace launcher & smart drop router, Sites & self-healing target check), SQLite Data Inspector, and live Skin/Accent/GPU Studio. | `node scripts/build.mjs` passed (4 pages, 16 assets, link/anchor check); browser verification passed on desktop (1440×900) and mobile (390×844) across `features.html` and `index.html` with 0 console errors. |
| 2026-11-30 | Implemented progressive scroll-based storytelling in `website/src/assets/css/styles.css`, `website/src/assets/js/main.js`, and all 4 HTML pages: masked word-by-word heading reveals, distinct section choreography (`split-left`/`split-right`, `rise-scale`, `wave`, `aperture`, `chapter`), scroll-linked hero depth (`--hero-p`), continuous parallax (`[data-parallax]`), and scroll-linked ambient aurora. | `node scripts/build.mjs` passed (4 pages, 16 assets); browser verification passed across all 4 pages (desktop 1440×900 forward/reverse scroll + mobile 390×844) with 0 console errors. |
| 2026-11-30 | Added GPU-composited motion graphics, scroll progress, sliding nav indicator, 3D tilt/spotlight, hero ambient graphics, and smooth FAQ transitions in `website/src/assets/css/styles.css` and `website/src/assets/js/main.js`; rebuilt `website/dist/`. | `node scripts/build.mjs` passed (4 pages, 16 assets); browser check passed across all 4 pages with 0 console errors. |
| 2026-11-30 | Added autonomous skill/automation/MCP discovery & orchestration to `AGENTS.md` and created `.agents/skills.json` to expose existing `.claude/` skills without duplication. `.claude/` untouched. | Verified line count (<=200), JSON syntax, and skill paths. Next: test in new session. |
