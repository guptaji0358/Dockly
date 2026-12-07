"""Shared helpers for the scenarios: fixtures, expectations and the checks every app launch gets."""
import hashlib
import re
from pathlib import Path

SOFTWARE, DOCUMENT, ENTERTAINMENT, WEB = 0, 1, 2, 3
COPY = 1  # Qt.CopyAction
ERROR_LINE = re.compile(r"TypeError|ReferenceError|SyntaxError|\.qml:\d+|ASSERT|FATAL|Traceback|failed to load", re.I)


def make(path, content=b"dockly test file"):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)
    return path


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def drop(step_id, *paths, **extra):
    return {"id": step_id, "urls": [Path(p).as_uri() for p in paths], **extra}


def same_path(a, b):
    return str(a).replace("/", "\\").casefold() == str(b).replace("/", "\\").casefold()


def refused(step):
    return not step["added"] and any("Couldn't add" in m["text"] or "Nothing usable" in m["text"]
                                     for m in step["messages"])


def health(results, run, label):
    """Process lifecycle and error checks for one app launch."""
    results.runs.append(dict(run.metrics(), scenario=label))
    bad = [line for line in (run.log + "\n" + run.stderr).splitlines() if ERROR_LINE.search(line)]
    results.app_errors += [f"{label}: {line}" for line in bad]
    results.check("app finished by itself", not run.timed_out and run.report["complete"],
                  f"timed out={run.timed_out}, complete={run.report['complete']}, log:\n{run.log[-2000:]}")
    results.check("app exit code 0", run.exit_code == 0, f"exit code {run.exit_code}")
    results.check("no process left behind", not run.leftover, f"pids {run.leftover}")
    results.check("no errors in log", not bad, "\n".join(bad[:10]))
    shown = [s["id"] for s in run.report["steps"] if s.get("mainVisible")]
    results.check("main window never opened (reported by app)",
                  not shown and not run.report.get("mainEverVisible"), f"steps {shown}")
    results.check("main window never visible (asked from Windows)", "Dockly" not in run.window_titles,
                  f"visible windows seen: {sorted(run.window_titles)}")
    results.check("dock window was really on screen", "Dockly dock" in run.window_titles,
                  f"visible windows seen: {sorted(run.window_titles)}")


def imported(results, run, step_id, path, category, name=None, repro=None):
    """One valid file or folder: exactly one pinned card that keeps the full original path."""
    step = run.step(step_id)
    results.imports[1] += 1
    repro = repro or {"dropped": str(path)}
    if step is None:
        return results.check(f"{step_id}: imported", False, "step did not run", repro)
    added = step["added"]
    ok = len(added) == 1 and same_path(added[0]["target"], path)
    results.imports[0] += ok
    if not results.check(f"{step_id}: imported with its original path", ok,
                         f"added={[a['target'] for a in added]} messages={step['messages']}", repro):
        return False
    card = added[0]
    results.check(f"{step_id}: right category", card["category"] == category,
                  f"expected {category}, got {card['category']}", repro)
    results.check(f"{step_id}: pinned to the dock", card["favorite"], "not a favourite", repro)
    if name is not None:
        results.check(f"{step_id}: name", card["name"] == name, f"expected {name!r}, got {card['name']!r}", repro)
    if "dropAccepted" in step:
        results.check(f"{step_id}: answered as copy, never move", step["dropAccepted"] and step["dropAction"] == COPY,
                      f"accepted={step['dropAccepted']} action={step['dropAction']}", repro)
    return True
