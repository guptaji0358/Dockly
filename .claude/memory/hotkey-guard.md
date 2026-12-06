# hotkey_guard component

Standalone reusable Python (stdlib only) package in `components/hotkey_guard/`; not yet wired into
Dockly's C++ app (Dockly's own hotkey code is `scripts/Cpp/src/hotkey.cpp`). Added 2026-12-06.

- Modules: normalizer, validator, system_shortcuts (curated table), local_hotkey_scanner
  (RegisterHotKey probe + `.lnk` hotkey fields), application_registry (JSON, atomic write),
  shared_registry (File and HTTP backends, atomic claim), conflict_detector, alternative_generator,
  hotkey_manager (public API).
- Local and shared uniqueness are reported separately; `globally_unique` is true only when the shared
  registry said free.
- Docs `docs/API.md`, schema `schema/registry.schema.json`, example `examples/example_app.py`,
  tests `python -I -m unittest discover -s tests` (19 pass, run 6 times).
- Not done: Linux/macOS tables and probes; HTTP backend untested against a real server; no server
  implementation of the shared service; the in-window shortcuts of other apps cannot be detected.
