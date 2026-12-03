# C++ to Rust migration: progress

Goal (user, 2026-12-03): replace the existing C++ logic with Rust, module by module. The QML UI
stays; the app must keep working after each step.

## Done

- 2026-12-03, ABI 3: card keys and tags (`Item::normalizedTarget`, `normalizedLaunch`,
  `parseTags`) run in `native/src/item.rs`. All suites passed (4 default, 5 with
  `DOCKLY_NATIVE=ON`); a scratch deploy started and exited cleanly.

## Next

- Proposed, not yet approved: the guard decision engine (`scripts/src/guardengine.cpp`, pure
  logic, tested by `guard_test`).
- Everything else in `scripts/` is still C++.

## Decisions

- `lhcore` links `dockly_native.dll` at build time, so cargo is required for every build.
- `QDir::cleanPath` stays in Qt: a Rust rewrite differed on paths like `//` and `..//`, and the
  keys are stored in `library.db`.
- Unpaired UTF-16 surrogates: Rust keeps them and still reads tags (the old Qt code did not).

## How to port the next module

- Put a differential test in `core_test` first (see `rustItemTextMatchesQt`: old code as the
  reference, random plus exhaustive short input).
- A new export touches the header, `lib.rs`, `ABI_VERSION` and the ABI string in `native_test`.
- Build into a separate `build-*/` folder while Dockly is running.

## Open

- The first launch of the scratch deploy hung over 60 s without a log; later launches worked.
  Cause unknown.
- The real `dist\` was not redeployed.
