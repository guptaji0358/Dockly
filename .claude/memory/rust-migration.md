# C++ to Rust migration: progress

Goal (user, 2026-12-03, revised): not a full rewrite. Use several languages, each where it is
better; move a part to Rust only when it clearly gains accuracy, improvement or speed. The QML UI
stays; the app must keep working after each step.

## Where we are (2026-12-03)

ABI 11, committed on `website-dev` (5123c0e to 7077e38, 9 commits). As of 2026-12-04 these and the
Clippy fix are on `origin/website-dev`, and `dist\` was redeployed and running that day. The dock
hover has not been recorded as tried by hand.
Tasks 1 to 5, 7, 15 and 16 of rust-remaining.md are done. Only the final state was built and tested;
at 5123c0e and 0430d81 just the Rust crate was compile-checked.

## Done

- 2026-12-03, ABI 3: card keys and tags (`Item::normalizedTarget`, `normalizedLaunch`,
  `parseTags`) run in `scripts/Rust/src/item.rs`. All suites passed (4 default, 5 with
  `DOCKLY_NATIVE=ON`); a scratch deploy started and exited cleanly.

- 2026-12-03, ABI 4: the guard dry-run gate decision (`dn_guard_decide`, `scripts/Rust/src/guard.rs`).
  C++ (`scripts/Cpp/src/guardengine.cpp` `dryRun`) still attributes, collects facts and writes every
  sentence; Rust decides Keep / Observe / WouldStop and returns a bitmask of failed gates. Passed:
  `cargo test` (27), `guard_test`, `guard3_test`, `core_test` (built in `build-guard4`, exit 0).
  Differential test `core_test` `rustGuardMatchesQt` (old C++ `dryRun` kept as reference): 50,107
  decisions, 12,492 candidates, all equal.
- 2026-12-03, ABI 5: process-poll diff (`dn_guard_diff`, `guard::diff_polls`) behind
  `Guard::diffSnapshots`. C++ sorts the records by flag. Rust tests 29 pass; `guard_test` covers the
  diff cases (no separate differential test for it). Guard engine now fully ported except the
  Windows collectors and `normPath` (kept in Qt on purpose, see Decisions).
- 2026-12-03, ABI 6: process attribution decisions (`dn_attribute`, `scripts/Rust/src/attribute.rs`).
  `procinspect_attr.cpp` compares paths and names into signal bits and writes every sentence; Rust
  picks parent, owner, class and reason. Old code is the reference in
  `scripts/Cpp/main/attribute_reference.h`; `rustAttributeMatchesQt` compared 159,947 verdicts, all equal.
- Same day: `rustPollDiffMatchesQt` added for `diffSnapshots`; fixed the `rustItemTextMatchesQt`
  alphabet, which had lost its backslash. All 5 suites pass with `DOCKLY_NATIVE=ON`, `native_test`
  included. A scratch deploy ran the process inspector (362 processes, 27 ms).
- 2026-12-03, ABI 7: open-app plan, pre-action identity check and restore verdict
  (`dn_guard_open`, `dn_guard_identity`, `dn_guard_restore`, `scripts/Rust/src/guard_exec.rs`). Old code is
  the reference in `scripts/Cpp/main/guard_reference.h`; `rustOpenPlanMatchesQt` (all 14 answers),
  `rustIdentityMatchesQt` and `rustRestoreMatchesQt` (both exhaustive) match. All 5 suites pass with
  `DOCKLY_NATIVE=ON`. App not launched after this step.

- 2026-12-03, ABI 8: quick-search rank (`search.rs`), site host/group/label rules (`sites.rs`), dock
  open and leave decisions (`dock.rs`), name quality, name choice, install-folder score and the final
  merge (`naming.rs`). Old code: `scripts/Cpp/main/port8_reference.h`; `rustSearchAndSitesMatchQt`,
  `rustDockMatchesCpp`, `rustNamingMatchesQt` match. All 5 suites pass (`build-port8`,
  `DOCKLY_NATIVE=ON`); a scratch deploy started and logged ABI 8. Dock hover not tried by hand.
- 2026-12-03, ABI 9: add-item rules (`add_item.rs`: link completion, web name, dropped-file
  category) and quick-search `#` filters (`filter.rs`). Old code: `scripts/Cpp/main/port9_reference.h`;
  `rustAddAndFilterMatchQt` matches. `cargo test` 47 and all 5 suites pass (`build-port9`,
  `DOCKLY_NATIVE=ON`). App not launched after this step.

- 2026-12-03, ABI 10: scanner text rules (`scan_text.rs`, hand-written, no regex crate), registry
  command, env-reference spans, packaged/AUMID checks, product-folder rule, source priority, first
  grouping pass and browser engines (`scan.rs`); exports in `scan_ffi.rs`. Old code:
  `scripts/Cpp/main/port10_reference.h`; `rustScanMatchesQt` matches. `cargo test` 53 and all 5 suites
  pass (`build-port10`, `DOCKLY_NATIVE=ON`). Real-machine scan counts equal to ABI 9 (167 shell
  entries, 178 apps, same rejection counts). App not launched.
- 2026-12-03, ABI 11: bridge request framing and access checks (`bridge.rs`, `dn_bridge_read`; token
  compared in constant time), guard executor order (`flow_exec.rs`), startup disable / restore /
  recover order, `planStartup` and the startup attribution decision (`flow_startup.rs`). Ordered work
  is a step machine (`flow.rs`, `dn_flow_next`, C++ driver `scripts/Cpp/include/rustflow.h`): C++ performs
  each command, Rust never calls into C++. Old code: `scripts/Cpp/main/port11_reference.h`;
  `rustBridgeMatchesQt`, `rustExecutorMatchesQt`, `rustStartupMatchesQt` match. One difference on
  purpose: a number followed by a NUL byte (`Content-Length`, Host port) is now refused. All 5 suites
  pass (`build-port11`, `DOCKLY_NATIVE=ON`, `core_test` 85). App not launched.
- 2026-12-03, review after ABI 11 (user: the Rust work is complete; enhance only where worth it):
  fixed the 4 Clippy warnings (`guard.rs`, `lib.rs`, `scan.rs`, `scan_text.rs`), no behaviour change.
  `cargo clippy --all-targets -- -D warnings` is clean, 60 Rust tests and all 5 suites pass
  (`build-port11`). `cargo fmt` is deliberately not applied: it differs from the hand-wrapped style.
  Committed as a681231.

- 2026-12-04: removed the six `scripts/Cpp/main/*_reference.h` files and their 12 comparison tests from
  `core_test` (user's choice). Mentions of them above are history. `rustItemTextMatchesQt`,
  `rustGuardMatchesQt` and `rustPollDiffMatchesQt` stay (old code inline). All 5 suites passed with
  `DOCKLY_NATIVE=ON`.

## Next

- Full task list: [rust-remaining.md](rust-remaining.md). Ask the user which to port.
- Left in C++ on purpose: ledger/database, `closedCardsOf`, `StartupManager::rows` and
  `checkConsistency`, Windows adapters; QUrl,
  Unicode-class work (`squash`, `prettifyFileName`, name facts incl. two regexes); env lookup;
  dock idle/peek timing.
- Commit only when the user asks (build.bat commits and pushes by itself).

## Decisions

- `lhcore` links `dockly_native.dll` at build time, so cargo is required for every build.
- `scripts/Cpp/include/rusttext.h` holds the QString helpers for text exports.
- `QDir::cleanPath` stays in Qt: a Rust rewrite differed on paths like `//` and `..//`, and the
  keys are stored in `library.db`.
- Unpaired UTF-16 surrogates: Rust keeps them and still reads tags (the old Qt code did not).

## How to port the next module

- Put a differential test in `core_test` first (see `rustItemTextMatchesQt`: old code as the
  reference, random plus exhaustive short input). It may be removed again once the port is trusted.
- A new export touches the header, `lib.rs`, `ABI_VERSION` and the ABI string in `native_test`.
- Build into a separate `build-*/` folder while Dockly is running.

## Open

- The first launch of the scratch deploy hung over 60 s without a log; later launches worked.
  Cause unknown.
