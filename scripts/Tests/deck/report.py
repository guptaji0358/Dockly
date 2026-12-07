"""Collects results and writes report.json and report.md."""
import json
import platform
import time
import traceback
from pathlib import Path


class Skip(Exception):
    pass


class Results:
    def __init__(self):
        self.cases = []
        self.runs = []          # per app launch: metrics
        self.imports = [0, 0]   # succeeded, attempted (valid inputs only)
        self.benchmarks = {}
        self.exceptions = []    # from the harness itself
        self.app_errors = []    # lines from dockly.log / stderr
        self.group = ""
        self.started = time.monotonic()

    def check(self, name, ok, detail="", repro=None):
        self.cases.append({"group": self.group, "name": name, "status": "passed" if ok else "failed",
                           "detail": "" if ok else str(detail), "repro": None if ok else repro})
        return ok

    def skip(self, name, why):
        self.cases.append({"group": self.group, "name": name, "status": "skipped", "detail": why, "repro": None})

    def scenario(self, name, function, *args):
        """One scenario failing (or crashing) never stops the others, and is never counted as a pass."""
        self.group = name
        print(f"[{name}] running", flush=True)
        before = len(self.cases)
        try:
            function(self, *args)
        except Skip as why:
            self.skip(name, str(why))
        except Exception as error:  # reported as a failure with its traceback
            text = traceback.format_exc()
            self.exceptions.append({"group": name, "type": type(error).__name__, "traceback": text})
            self.cases.append({"group": name, "name": "scenario crashed (test infrastructure)", "status": "failed",
                               "detail": text, "repro": None})
        new = self.cases[before:]
        print(f"[{name}] " + ", ".join(f"{sum(c['status'] == s for c in new)} {s}"
                                       for s in ("passed", "failed", "skipped")), flush=True)

    def summary(self):
        count = {s: sum(c["status"] == s for c in self.cases) for s in ("passed", "failed", "skipped")}
        ran = count["passed"] + count["failed"]
        done, tried = self.imports
        return {
            "status": "PASSED" if ran and not count["failed"] else "FAILED",
            "total": len(self.cases), "executed": ran, **count,
            "seconds": round(time.monotonic() - self.started, 1),
            "importSuccess": {"succeeded": done, "attempted": tried,
                              "percent": round(100 * done / tried, 1) if tried else None},
            "peakRssMiB": max((r["peakRssMiB"] for r in self.runs), default=None),
            "peakHandles": max((r["peakHandles"] for r in self.runs), default=None),
            "cpuSeconds": round(sum(r["cpuSeconds"] for r in self.runs), 2),
            "appLaunches": len(self.runs),
        }

    def write(self, folder, meta):
        folder = Path(folder)
        folder.mkdir(parents=True, exist_ok=True)
        summary = self.summary()
        data = {"generated": time.strftime("%Y-%m-%d %H:%M:%S"), "machine": platform.platform(), **meta,
                "summary": summary, "benchmarks": self.benchmarks, "runs": self.runs,
                "exceptions": self.exceptions, "appErrors": self.app_errors, "cases": self.cases}
        (folder / "report.json").write_text(json.dumps(data, indent=2, ensure_ascii=False), encoding="utf-8")

        imports = summary["importSuccess"]
        md = [f"# Deck validation: {summary['status']}", "",
              f"{data['generated']} on {data['machine']}; build `{meta.get('build')}`", "",
              "| Measure | Value |", "|---|---|",
              f"| Tests executed | {summary['executed']} |", f"| Passed | {summary['passed']} |",
              f"| Failed | {summary['failed']} |", f"| Skipped | {summary['skipped']} |",
              f"| Execution time | {summary['seconds']} s |",
              f"| Peak memory (working set) | {summary['peakRssMiB']} MiB |",
              f"| Peak handles | {summary['peakHandles']} |",
              f"| CPU time, all app launches | {summary['cpuSeconds']} s over {summary['appLaunches']} launches |",
              f"| Import success (valid inputs) | {imports['succeeded']}/{imports['attempted']} ({imports['percent']} %) |",
              f"| Harness exceptions | {len(self.exceptions)} |", f"| Application error lines | {len(self.app_errors)} |",
              "", "## Benchmarks", "", "| Benchmark | Value |", "|---|---|"]
        md += [f"| {k} | {v} |" for k, v in self.benchmarks.items()]
        md += ["", "## Groups", "", "| Group | Passed | Failed | Skipped |", "|---|---|---|---|"]
        for group in dict.fromkeys(c["group"] for c in self.cases):
            mine = [c for c in self.cases if c["group"] == group]
            md.append("| " + group + " | " + " | ".join(
                str(sum(c["status"] == s for c in mine)) for s in ("passed", "failed", "skipped")) + " |")
        for title, status in (("Failures", "failed"), ("Skipped", "skipped")):
            md += ["", f"## {title}", ""]
            chosen = [c for c in self.cases if c["status"] == status]
            if not chosen:
                md.append("None.")
            for c in chosen:
                md.append(f"- **{c['group']}: {c['name']}**")
                md += ["", "  ```", *("  " + line for line in c["detail"].strip().splitlines()[:30]), "  ```"]
                if c["repro"]:
                    md.append(f"  - Reproduce with: `{json.dumps(c['repro'], ensure_ascii=False)}`")
        md += ["", "## Application errors", ""] + ([f"- `{line}`" for line in self.app_errors] or ["None."])
        md += ["", "## Not covered", ""] + [f"- {line}" for line in meta.get("notCovered", [])]
        (folder / "report.md").write_text("\n".join(md) + "\n", encoding="utf-8")
        return summary
