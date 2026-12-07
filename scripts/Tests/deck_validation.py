"""Independent validation of the Deck (the edge dock): file import and the resident process.

    python scripts/Tests/deck_validation.py [--only NAME ...] [--out FOLDER] [--keep]

Needs psutil, a build in out/dist/build and a deployed out/dist (build.bat). It runs a private copy of
the app on temporary data; a dock appears briefly on the left screen edge. Writes report.json and
report.md to out/reports/deck/. Exit code 0 only when nothing failed.
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "deck"))

import harness  # noqa: E402
import scenarios_import as imports  # noqa: E402
import scenarios_safety as safety  # noqa: E402
from report import Results  # noqa: E402

SCENARIOS = {
    "extensions": imports.extensions, "names": imports.names, "long-path": imports.long_path,
    "folders": imports.folders, "multiple": imports.multiple, "dialog": imports.dialog,
    "invalid": safety.invalid, "access": safety.access, "duplicates": safety.duplicates,
    "background": safety.background, "load": safety.load, "source": safety.source,
    "ctest": safety.existing_suites,
}

NOT_COVERED = [
    "A real drag from File Explorer: drags are injected where Qt's Windows plugin hands them over, so the OLE "
    "layer and DockGuard's 'drag rests on the edge, open the collapsed dock' step are not exercised.",
    "Clicking the dock's menu rows and the native file/folder dialogs (only their handler and source wiring).",
    "Network shares, removable drives and cloud placeholder files.",
    "Opening imported items (nothing is launched).",
]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", nargs="+", choices=SCENARIOS, help="run just these scenarios")
    parser.add_argument("--out", default=str(harness.ROOT / "out" / "reports" / "deck"))
    parser.add_argument("--keep", action="store_true", help="keep the temporary folder for inspection")
    args = parser.parse_args()

    results = Results()
    try:
        stage = harness.Stage()
    except Exception as error:
        print(f"cannot set up the test copy: {error}", file=sys.stderr)
        return 2
    try:
        for name in args.only or SCENARIOS:
            results.scenario(name, SCENARIOS[name], stage)
    finally:
        summary = results.write(args.out, {"build": stage.dll_hash, "scenarios": args.only or list(SCENARIOS),
                                           "notCovered": NOT_COVERED})
        if args.keep:
            print(f"kept: {stage.dir}")
        else:
            stage.close()
    print(f"{summary['status']}: {summary['passed']} passed, {summary['failed']} failed, "
          f"{summary['skipped']} skipped in {summary['seconds']} s -> {args.out}")
    return 0 if summary["status"] == "PASSED" else 1


if __name__ == "__main__":
    sys.exit(main())
