"""What must be refused, duplicates, background-process behaviour, load, and source checks."""
import ctypes
import os
import re
import statistics
import subprocess
import time
from ctypes import wintypes
from pathlib import Path

from common import DOCUMENT, drop, health, make, refused
from harness import ROOT, ctest, pipe_name, visible_titles


def invalid(results, stage):
    root = stage.new_folder("invalid")
    cwd = stage.new_folder("cwd")
    make(cwd / "relative.txt")  # exists in the app's working folder: a bare name must still not reach it
    steps = [
        drop("missing", root / "nope.txt"),
        {"id": "relative", "text": "relative.txt"},
        {"id": "words", "text": "just some words"},
        {"id": "emptytext", "text": "   "},
        {"id": "ftp", "urls": ["ftp://example.invalid/file.txt"]},
        {"id": "javascript", "text": "javascript:alert(1)"},
        {"id": "device", "text": "\\\\.\\NUL"},
        drop("brokenshortcut", make(root / "broken.lnk", b"not really a shortcut")),
        {"id": "nodata", "mime": "application/x-unknown"},
    ]
    run = stage.run(steps, cwd=cwd)
    health(results, run, "invalid")
    for step in steps[:-1]:
        got = run.step(step["id"])
        results.check(f"{step['id']}: refused with a message", bool(got) and refused(got),
                      got and {"added": [a["target"] for a in got["added"]], "messages": got["messages"]}, step)
    other = run.step("nodata")
    results.check("a drag with no file, link or text is not accepted", other and not other["dragAccepted"], other)


def _deny(path, allow_again=False):
    user = os.environ["USERNAME"]
    args = ["/remove:d", user] if allow_again else ["/deny", f"{user}:(RD)"]
    subprocess.run(["icacls", str(path), *args], check=True, capture_output=True, timeout=30)


def access(results, stage):
    root = stage.new_folder("access")
    secret = make(root / "secret.txt")
    closed = root / "closed folder"
    closed.mkdir()
    busy = make(root / "busy.txt")
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateFileW.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    denied = []
    handle = None
    try:
        for target in (secret, closed):
            _deny(target)
            denied.append(target)
        try:
            secret.read_bytes()
            results.skip("access denied", "this account can still read a file it was denied")
            return
        except PermissionError:
            pass
        # share mode 0: someone else holds the file exclusively (an open Office document, a running download)
        handle = kernel.CreateFileW(str(busy), 0x80000000, 0, None, 3, 0, None)
        results.check("test could lock the busy file", handle not in (None, wintypes.HANDLE(-1).value), handle)
        run = stage.run([drop("file", secret), drop("folder", closed), drop("busy", busy)])
        health(results, run, "access")
        for step_id, target in (("file", secret), ("folder", closed)):
            got = run.step(step_id)
            results.check(f"unreadable {step_id} is refused", refused(got),
                          {"added": [a["target"] for a in got["added"]], "messages": got["messages"]},
                          {"icacls_deny_RD_then_drop": str(target)})
        results.check("a file locked by another program is still imported", len(run.step("busy")["added"]) == 1,
                      run.step("busy"), {"locked": str(busy)})
    finally:
        if handle:
            kernel.CloseHandle(handle)
        for target in denied:
            _deny(target, allow_again=True)


def duplicates(results, stage):
    root = stage.new_folder("dupes")
    one = make(root / "Report.PDF")
    two = make(root / "twice.txt")
    other = make(root / "sub" / "Report.PDF")
    run = stage.run([drop("first", one), drop("again", one),
                     {"id": "othercase", "urls": [Path(str(one).upper()).as_uri()]},
                     drop("sameinone", two, two), drop("samename", other)])
    health(results, run, "duplicates")
    results.check("first drop adds", len(run.step("first")["added"]) == 1, run.step("first"))
    for step_id in ("again", "othercase"):
        results.check(f"{step_id}: no second card", not run.step(step_id)["added"], run.step(step_id)["added"])
    results.check("again: says it is already there",
                  any("Already on the dock" in m["text"] for m in run.step("again")["messages"]),
                  run.step("again")["messages"])
    results.check("same file twice in one drop gives one card", len(run.step("sameinone")["added"]) == 1,
                  run.step("sameinone")["added"])
    results.check("same name in another folder is a different card", len(run.step("samename")["added"]) == 1,
                  run.step("samename")["added"])
    results.check("library holds exactly three cards", len(run.report["items"]) == 3,
                  [i["target"] for i in run.report["items"]])


def background(results, stage):
    """The resident process: its pipe, a second launch, idle cost, and still working afterwards."""
    root = stage.new_folder("background")
    after = make(root / "after.txt")
    seen = {}

    def while_resident(proc, data, run):
        time.sleep(1.0)
        try:
            with open(pipe_name(data), "r+b", buffering=0) as pipe:
                seen["pipe"] = pipe.read(3)
        except OSError as error:
            seen["pipe"] = repr(error)
        started = time.monotonic()
        try:
            second = subprocess.run([str(stage.app / "Dockly.exe")], env=dict(os.environ, LH_DATA_DIR=str(data)),
                                    timeout=20)
            seen["second"] = second.returncode
        except subprocess.TimeoutExpired:
            seen["second"] = "timed out"
        seen["secondMs"] = round((time.monotonic() - started) * 1000)
        time.sleep(0.8)
        seen["titles"] = visible_titles(proc.pid)
        import psutil
        resident = psutil.Process(proc.pid)
        time.sleep(2.0)  # let the second launch's reveal finish before measuring idle
        resident.cpu_percent()
        time.sleep(4.0)
        seen["idleCpu"] = resident.cpu_percent()
        seen["idleRss"] = resident.memory_info().rss

    run = stage.run([{"waitFor": "@flag"}, drop("after", after)], during_wait=while_resident)
    health(results, run, "background")
    results.check("instance pipe answers ok", seen.get("pipe") == b"ok\n", seen.get("pipe"))
    results.check("second launch hands over and exits 0", seen.get("second") == 0, seen.get("second"))
    results.check("second launch does not open the main window",
                  "titles" in seen and "Dockly" not in seen["titles"], seen.get("titles"))
    step = run.step("after")
    results.check("still imports after the second launch", bool(step) and len(step["added"]) == 1, step)
    if "idleCpu" in seen:
        results.benchmarks["second launch hand-over (ms)"] = seen.get("secondMs")
        results.benchmarks["resident idle CPU (% of one core, 4 s)"] = seen["idleCpu"]
        results.benchmarks["resident idle memory (MiB)"] = round(seen["idleRss"] / 2**20, 1)


def load(results, stage):
    root = stage.new_folder("load")
    singles = [make(root / "singles" / f"s{i:02d}.dat") for i in range(30)]
    bulk = [make(root / "bulk" / f"b{i:04d}.dat") for i in range(500)]
    run = stage.run([drop(p.name, p, settleMs=60) for p in singles] + [drop("bulk", *bulk)], timeout=240)
    health(results, run, "load")
    times = sorted(run.step(p.name)["ms"] for p in singles if run.step(p.name))
    got = run.step("bulk")
    count = len(got["added"]) if got else 0
    results.imports[1] += len(singles) + len(bulk)
    results.imports[0] += sum(bool(run.step(p.name) and run.step(p.name)["added"]) for p in singles) + count
    results.check("30 single drops all ran", len(times) == 30, len(times))
    results.check("500 files in one drop are all imported", count == 500, count)
    if times:
        results.benchmarks["single drop, median (ms)"] = round(statistics.median(times), 1)
        results.benchmarks["single drop, 95th percentile (ms)"] = round(times[int(0.95 * (len(times) - 1))], 1)
    if count:
        results.benchmarks["500-file drop (ms, interface blocked meanwhile)"] = round(got["ms"])
        results.benchmarks["500-file drop (files per second)"] = round(count / (got["ms"] / 1000))
    peak = run.metrics()["peakRssMiB"]
    results.benchmarks["load run peak memory (MiB)"] = peak
    # generous limits: they catch a frozen dock or runaway memory, not small differences between machines
    if got:
        results.check("a 500-file drop blocks the interface for under 15 s", got["ms"] < 15000,
                      f"{got['ms'] / 1000:.1f} s", {"dropped": "500 small files at once"})
    results.check("importing 530 files stays under 600 MiB", peak < 600, f"{peak} MiB",
                  {"dropped": "500 small files at once"})


def source(results, stage):
    """Static inspection, for the parts a script cannot click (the native dialog and its menu rows)."""
    dock = (ROOT / "scripts/Qml/DockWindow.qml").read_text(encoding="utf-8-sig")
    core = (ROOT / "scripts/Cpp/src/appcore.cpp").read_text(encoding="utf-8-sig")
    results.check("dock menu offers adding files", re.search(r"core\.pickFiles\(", dock) is not None,
                  "DockWindow.qml never calls core.pickFiles")
    results.check("dock menu offers adding a folder", re.search(r"core\.pickFolder\(", dock) is not None,
                  "DockWindow.qml never calls core.pickFolder")
    for name in ("takeDrop", "takePicked"):
        body = re.search(r"function " + name + r"\(.*?\n    }\n", dock, re.S)
        results.check(f"{name} exists and never opens the main window",
                      bool(body) and "openMain" not in body.group(0) and "editInMain" not in body.group(0),
                      "function missing or opens the window")
    document = re.search(r"case LH::Document:\s*(?://[^\n]*\n\s*)*return QStringLiteral\(\"([^\"]*)\"", core)
    results.check("the Add Document dialog shows all files by default",
                  bool(document) and document.group(1).startswith("All files"), document and document.group(1))


def existing_suites(results, stage):
    done = ctest()
    if done is None:
        results.skip("ctest", "Qt tools not found")
        return
    names = re.findall(r"Test\s+#\d+:\s+(\S+)\s+\.+\**\s*(Passed|Failed|Not Run|Exception|Timeout)", done.stdout)
    for name, status in names:
        results.check(f"ctest {name}", status == "Passed", done.stdout[-3000:], {"run": f"ctest -R {name}"})
    results.check("ctest ran at least one suite and exited 0", bool(names) and done.returncode == 0,
                  (done.stdout + done.stderr)[-3000:])
