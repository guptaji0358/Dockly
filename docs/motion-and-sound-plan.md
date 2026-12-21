# Motion graphics and sound design: proposed plan

Status: **stages 0 to 2 built** (2026-12-06). Stage 3 partly built: DrainLine (M4), DropBrackets (M5), ScanLine (M6), HexLattice (M9). Not built: M7 (backup/restore light pass), M8 (Guard marks), M10 (title underline). M1-M3 are EdgeSweep and LaunchPulse. Measurements: see docs/motion-measurement.md. Sections 1 to 6 are the
original proposal. Differences in what was built:

- Sounds are on at 35%; Windows reduced motion stops only the new effects.
- Windows Do Not Disturb is **not** detected (`SHQueryUserNotificationState` does not report it). Full
  screen, presentations and a locked session are.
- Loaded sounds are released 5 s after the last cue, not on memory trim.
- Nothing reported during startup makes a sound.
- M4's mark is drawn for information messages too.
- A card or dock effect also plays when a launch comes from the main window or the quick launcher.

## 1. What exists today

- **Theme**: `core.theme` gives colours, radius, `glow`, `hardShadow` for three skins (neon, playful,
  editorial), light and dark, plus palettes. All new effects take colours and shape from it.
- **Animation**: already plenty (hover tilt and scale, entrances, ring opening, page fade, aurora,
  stars, floating tiles, orb pulse). `components/Fx.qml` decides what runs.
- **Feedback**: one text toast in the main window (`core.message(text)`), no severity.
- **Sound**: none.
- **Reduced motion**: the Windows "Animation effects" setting is not read.

### Constraints that shape the design

1. **The default graphics backend is `software`.** Shaders and particles do not draw for a default
   user. The new layer must be built from rectangles, gradients, opacity and transforms, as short
   one-shot effects on small areas.
2. **`Fx.live` follows the main window being active.** The dock never takes focus, so dock and
   launcher effects must be gated on `Fx.animated`, not `Fx.live`.
3. **The dock and launcher hide right after a launch**, so an effect on the tile would not be seen.
4. **`core.message` reaches only the main window.** A "Couldn't open" from the dock or launcher is
   invisible when that window is hidden. Both QML callers handle only `TargetMissing`, not
   `LaunchFailed`.

## 2. Motion graphics

One idea ties it together: **a thin line of accent light that reports an outcome**. It travels for
success, holds in the warning colour for failure, and never bounces or shakes.

| # | Where | What it says | Treatment | Length |
|---|---|---|---|---|
| M1 | Dock edge line, after a launch | "Started" | A light pass runs along the collapsed line | 450 ms |
| M2 | Dock edge line, launch failed | "It did not open" | Line turns warning colour, holds, fades | 1.2 s |
| M3 | Card / tile launched in the main window | Which item started | Outline in the tile's shape (hex or card) expands a few px and fades | 320 ms |
| M4 | Toast | What kind of message, how long it stays | Status mark drawn stroke by stroke; hairline under the text drains over the 5 s | 5 s |
| M5 | Drag and drop on the main window | "Release here", then "N added" | Four corner brackets close inward; on drop they meet around a count | 400 ms |
| M6 | Software scan | Work is in progress, then done | Scanning hairline under the toolbar only while `core.scanning` | while scanning |
| M7 | Backup saved / data restored | A major state change | Save: line fills under the button, then a check. Restore: one soft diagonal light pass over the window | 600 ms |
| M8 | Process Guard results | Per-process outcome | Status marks drawn in, staggered by row | 300 ms |
| M9 | Window background | Depth | Faint static hexagon lattice echoing the tile layout, painted once | static |
| M10 | Page title on tab change | Where you are | Short accent underline draws under the title (text itself does not move) | 220 ms |

Skins: neon uses a soft glow on the line; playful a solid offset shadow; editorial a flat 1 px rule.

Left alone on purpose: hover states, buttons, ring, grid entrances, dialogs, existing page fade.

## 3. Sound design

Five cues, all under 300 ms, soft sine or marimba-like tones in one key, peaks around -12 dBFS.

| Cue | Character | Plays on | Default |
|---|---|---|---|
| `success` | two rising notes | drop or import added items, backup saved, restore done | on |
| `attention` | single mid note, twice | target missing dialog, browser fallback, partly opened collection | on |
| `error` | two falling low notes | launch failed, backup or restore failed | on |
| `done` | one clear note | long work finished (software scan, Guard run) | on |
| `tick` | very short, very quiet | launch from dock or launcher, favorite pinned | **off** ("interaction sounds") |

No sound for hover, ordinary clicks, tab changes, typing, ring or dock opening, copy, or startup.

Rules:
- A collection launched together makes one cue, not one per item. The startup collection is silent.
- At most one cue every 150 ms; the more severe one wins.
- Silent while a full-screen app, presentation or Do Not Disturb is active
  (`SHQueryUserNotificationState`).
- Silent in tests and `--uiscript` runs.
- Lite mode turns motion off but keeps outcome sounds.

## 4. Assets and technology

- **Motion**: plain Qt Quick, no new dependency, no particle system, no Lottie, no new shader.
- **Playback**: `QSoundEffect` (Qt Multimedia, already installed with the Qt 6.12.1 kit). It is part
  of the core Multimedia library, so no media backend is needed. `Qt6Multimedia.dll` is 1.6 MB.
  Deploy with `--no-ffmpeg --skip-plugin-types multimedia`; otherwise about 27 MB of FFmpeg
  libraries and plugins may be shipped for nothing.
  - Alternative: Win32 `PlaySound`, no new DLL, but we would scale volume ourselves and one cue cuts
    off another.
- **Sound files**: five mono 48 kHz WAVs (under 150 KB total) generated by a small script kept in the
  repo, so they are our own work with no licensing question, embedded as Qt resources.

## 5. Architecture

```
include/soundmanager.h, src/soundmanager.cpp   play(Cue), volume, mute rules, rate limit, lazy load
components/Fx.qml                              + motion (settings && !lite && !system reduced motion)
components/fx/                                 EdgeSweep, PulseOutline, StatusMark, DrainLine,
                                               DropBrackets, ScanLine, HexLattice
```

- `message(text)` becomes `message(text, kind)` (info, success, warning, error). The toast and the
  sound manager both read `kind`, so no call site picks a sound file.
- Events with no message (launch succeeded, items dropped) get one `feedback(kind, itemId)` signal.
- New settings: `motionGraphics` (on), `soundEnabled` (see questions), `soundVolume` (35),
  `soundInteractions` (off). A "Sound" card in Settings with a test button.
- Reduced motion: read `SPI_GETCLIENTAREAANIMATION` and update on `WM_SETTINGCHANGE`. It applies to
  the new layer; extending it to existing animations is a separate choice.
- Effects are created when triggered and destroyed afterwards (`Loader`), so idle cost is zero.
  Sound effects are released on `memoryTrimmed`.

## 6. Performance and accessibility

| Concern | Handling and check |
|---|---|
| Software renderer repaint cost | Only M6 repeats, and only during a scan. Measure CPU per effect on `software` and `d3d11` |
| Idle CPU / RAM | Must not change. Measure before and after, with sound on and off |
| Audio device held open | Unverified for `QSoundEffect`; measure, and release when idle if needed |
| Package size | Compare `out\dist` before and after |
| Colour-only meaning | Every status has a shape or text as well as a colour |
| Flashing | No flashes; opacity changes are single and gentle |
| Hearing | No information is given by sound alone |

## 7. Stages (each built, tested and reviewed before the next)

0. Fix the deploy line (see below).
1. Sound manager, settings, five cues, message kinds, unit tests for mute and rate-limit rules.
2. `Fx.motion`, reduced motion, toast (M4), dock edge line (M1, M2), launch pulse (M3).
3. Drop brackets (M5), backup and restore (M7), scan line (M6), Guard marks (M8).
4. Optional depth: lattice (M9) and title underline (M10). Drop them if they read as decoration.

Stages 1 and 2 carry most of the value.

### Deploy fix (stage 0)

`build.ps1` had `--qmldir scripts\Qml--dir` (missing space since the output-folder move); fixed.

