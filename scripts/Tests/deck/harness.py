"""Runs a staged copy of the real Dockly app against throw-away data and records what happened.

Everything lives in one temporary folder: the app copy, its data folder (LH_DATA_DIR) and the files it
is given. The user's profile and the deployed out/dist are never written to.
"""
import ctypes
import glob
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

import psutil

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "out" / "dist" / "build"
DEPLOY = ROOT / "out" / "dist"

SETTINGS = {
    "dockEnabled": True, "dockHideFullscreen": False, "dockEdge": "left", "dockAutoHide": False,
    "launcherEnabled": False, "dockHotkey": "", "soundEnabled": False, "startWithWindows": False,
    "checkMissingOnStartup": False, "gamepadEnabled": False,
}


def visible_titles(pid):
    """Titles of the visible top-level windows of a process, asked from Windows (not from Dockly)."""
    user32 = ctypes.windll.user32
    titles = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            text = ctypes.create_unicode_buffer(256)
            user32.GetWindowTextW(hwnd, text, 256)
            title = text.value
            # the dock's tooltip window also carries the application name; only the main window is large
            box = wintypes.RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(box))
            if title == "Dockly" and (box.right - box.left < 700 or box.bottom - box.top < 450):
                title = "Dockly (small popup)"
            titles.append(title)
        return True

    user32.EnumWindows(each, 0)
    return titles


class Run:
    """One finished (or killed) app process."""

    def __init__(self):
        self.report = {"steps": [], "items": [], "complete": False}
        self.exit_code = None
        self.timed_out = False
        self.log = ""
        self.stderr = ""
        self.seconds = 0.0
        self.peak_rss = 0
        self.peak_handles = 0
        self.cpu_seconds = 0.0
        self.window_titles = set()
        self.leftover = []

    def step(self, step_id):
        return next((s for s in self.report["steps"] if s["id"] == step_id), None)

    def metrics(self):
        return {
            "seconds": round(self.seconds, 2),
            "peakRssMiB": round(self.peak_rss / 2**20, 1),
            "peakHandles": self.peak_handles,
            "cpuSeconds": round(self.cpu_seconds, 2),
            "cpuPercentOfOneCore": round(100 * self.cpu_seconds / self.seconds, 1) if self.seconds else 0,
            "exitCode": self.exit_code,
            "timedOut": self.timed_out,
        }


class Stage:
    """The temporary folder with a private copy of the app."""

    def __init__(self):
        self.dir = Path(tempfile.mkdtemp(prefix="dockly-deck-"))
        self.app = self.dir / "app"
        for needed in (DEPLOY / "Dockly.exe", DEPLOY / "resources", BUILD / "DocklyApp.dll"):
            if not needed.exists():
                raise FileNotFoundError(f"{needed} is missing: run build.bat once, then this again")
        self.app.mkdir()
        shutil.copy2(DEPLOY / "Dockly.exe", self.app / "Dockly.exe")
        shutil.copytree(DEPLOY / "resources", self.app / "resources")
        for dll in ("DocklyApp.dll", "dockly_native.dll"):  # the build under test, not the deployed one
            shutil.copy2(BUILD / dll, self.app / "resources" / "DLLs" / dll)
        self.dll_hash = hashlib.sha256((BUILD / "DocklyApp.dll").read_bytes()).hexdigest()[:16]
        self.count = 0

    def new_folder(self, name):
        self.count += 1
        folder = self.dir / f"{self.count:02d}-{name}"
        folder.mkdir()
        return folder

    def close(self):
        shutil.rmtree(self.dir, ignore_errors=True)

    def run(self, steps, *, timeout=90, cwd=None, during_wait=None):
        """Starts the app with `steps`. `during_wait(proc, data_dir, run)` is called while the app is
        paused on a {"waitFor": "@flag"} step; the flag is created when it returns."""
        # Dockly is single-instance: a second launch hands off to the running copy and exits 0 with
        # no report, which surfaced as "step returned None". Refuse up front with the reason.
        busy = [p.pid for p in psutil.process_iter(["exe"])
                if p.info["exe"] and Path(p.info["exe"]).name.lower() == "dockly.exe"]
        if busy:
            raise RuntimeError(f"Dockly.exe is already running (pid {busy}); close it before the deck tests")
        home = self.new_folder("profile")
        data = home / "data"
        data.mkdir()
        (data / "settings.json").write_text(json.dumps(SETTINGS), encoding="utf-8")
        flag = home / "continue.flag"
        steps = [dict(s, waitFor=str(flag)) if s.get("waitFor") == "@flag" else s for s in steps]
        script = home / "script.json"
        script.write_text(json.dumps({"steps": steps, "timeoutMs": int(timeout * 1000) - 5000}),
                          encoding="utf-8")
        report = home / "report.json"
        env = dict(os.environ, LH_DATA_DIR=str(data))

        run = Run()
        started = time.monotonic()
        with open(home / "stderr.txt", "wb") as err:
            proc = subprocess.Popen(
                [str(self.app / "Dockly.exe"), "--dropscript", str(script), "--dropreport", str(report)],
                env=env, cwd=str(cwd or home), stdout=err, stderr=err)
            watched = psutil.Process(proc.pid)
            try:
                while proc.poll() is None:
                    self._sample(watched, run)
                    if during_wait and report.exists() and not flag.exists():
                        try:
                            during_wait(proc, data, run)
                        finally:
                            flag.touch()
                    if time.monotonic() - started > timeout:
                        run.timed_out = True
                        break
                    time.sleep(0.05)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(10)
        run.seconds = time.monotonic() - started
        run.exit_code = proc.returncode
        run.leftover = [p.pid for p in psutil.process_iter(["exe"])
                        if p.info["exe"] and Path(p.info["exe"]).parent == self.app]
        if report.exists():
            run.report = json.loads(report.read_text(encoding="utf-8"))
        else:
            stderr_text = (home / "stderr.txt").read_text(encoding="utf-8", errors="replace")[-800:]
            raise RuntimeError(f"Dockly wrote no drop report (exit code {run.exit_code}, "
                               f"timed out: {run.timed_out}). stderr tail: {stderr_text!r}")
        log = data / "dockly.log"
        run.log = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
        run.stderr = (home / "stderr.txt").read_text(encoding="utf-8", errors="replace")
        return run

    @staticmethod
    def _sample(proc, run):
        try:
            with proc.oneshot():
                run.peak_rss = max(run.peak_rss, proc.memory_info().rss)
                run.peak_handles = max(run.peak_handles, proc.num_handles())
                times = proc.cpu_times()
                run.cpu_seconds = max(run.cpu_seconds, times.user + times.system)
            run.window_titles.update(visible_titles(proc.pid))
        except psutil.NoSuchProcess:
            pass


def pipe_name(data_dir):
    return r"\\.\pipe\Dockly-" + hashlib.md5(str(data_dir).encode("utf-8")).hexdigest()[:12]


def ctest(timeout=600):
    """The project's own C++ and Rust suites."""
    tools = Path("C:/Qt/Tools")
    exe = tools / "CMake_64" / "bin" / "ctest.exe"
    qt = sorted(glob.glob("C:/Qt/6.*/mingw_64/bin"))
    mingw = sorted(glob.glob("C:/Qt/Tools/mingw*_64/bin"))
    if not exe.exists() or not qt or not mingw:
        return None
    env = dict(os.environ)
    env["PATH"] = os.pathsep.join([qt[-1], mingw[-1], str(BUILD), env["PATH"]])
    env.pop("LH_DATA_DIR", None)  # the suites set their own temporary one
    return subprocess.run([str(exe), "--test-dir", str(BUILD), "--output-on-failure", "--timeout", "300"],
                          env=env, capture_output=True, text=True, errors="replace", timeout=timeout)
