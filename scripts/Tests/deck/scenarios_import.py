"""What may be imported: extensions, names, folders, several at once, and the dialog path."""
import os
import subprocess
from pathlib import Path

from common import (DOCUMENT, ENTERTAINMENT, SOFTWARE, WEB, digest, drop, health, imported, make, refused)

TYPES = {
    DOCUMENT: "txt pdf docx xlsx pptx md csv json xml html zip 7z rar iso psd ai blend obj stl py js ts cpp h rs "
              "java ps1 vbs msi dll sys bin dat db sqlite torrent apk ttf url log ini cfg qqqzzz".split(),
    ENTERTAINMENT: "mp4 mkv avi mov webm mp3 wav flac ogg m4a png jpg jpeg gif bmp webp svg".split(),
    SOFTWARE: "exe bat cmd lnk".split(),
}


def real_shortcut(link, target):
    env = dict(os.environ, DECK_LINK=str(link), DECK_TARGET=str(target))
    subprocess.run(["powershell", "-NoProfile", "-Command",
                    "$s = (New-Object -ComObject WScript.Shell).CreateShortcut($env:DECK_LINK); "
                    "$s.TargetPath = $env:DECK_TARGET; $s.Save()"], env=env, check=True, timeout=60)


def extensions(results, stage):
    files = stage.new_folder("types")
    cases = [(make(files / f"sample {ext}.{ext}"), category, f"sample {ext}")
             for category, exts in TYPES.items() for ext in exts if ext != "lnk"]
    # a shortcut has to be a real one: Windows follows it to decide whether it leads anywhere
    shortcut = files / "sample lnk.lnk"
    real_shortcut(shortcut, make(files / "shortcut target.txt"))
    cases.append((shortcut, SOFTWARE, "sample lnk"))
    cases += [
        (make(files / "no_extension"), DOCUMENT, "no_extension"),
        (make(files / "UPPER.PNG"), ENTERTAINMENT, "UPPER"),
        (make(files / "archive.tar.gz"), DOCUMENT, "archive.tar"),
        (make(files / ".gitignore"), DOCUMENT, ".gitignore"),
        (make(files / "empty.txt", b""), DOCUMENT, "empty"),
    ]
    before = {p: digest(p) for p, _, _ in cases}
    run = stage.run([drop(p.name, p, settleMs=60) for p, _, _ in cases], timeout=180)
    health(results, run, "extensions")
    for path, category, name in cases:
        # .exe names come from the program's own version resource, so only the path is checked there
        imported(results, run, path.name, path, category, None if path.suffix == ".exe" else name)
    changed = [p.name for p, h in before.items() if not p.exists() or digest(p) != h]
    results.check("dropped files were not moved or changed", not changed, changed)


def names(results, stage):
    files = stage.new_folder("names")
    odd = ["with space.txt", "hash #1.txt", "percent %20 real.txt", "amp & plus + eq=.txt", "brackets [1] (2).txt",
           "हिन्दी दस्तावेज़.pdf", "日本語.docx", "emoji 🚀.zip", "semi;colon,comma'quote.log",
           "x" * 120 + ".txt"]
    cases = [make(files / n) for n in odd]
    run = stage.run([drop(p.name, p) for p in cases])
    health(results, run, "names")
    for p in cases:
        imported(results, run, p.name, p, DOCUMENT, p.stem)


def long_path(results, stage):
    deep = stage.new_folder("long") / ("a" * 100) / ("b" * 100) / ("c" * 60)
    target = deep / "deep.txt"
    try:
        extended = "\\\\?\\" + str(deep)
        Path(extended).mkdir(parents=True)
        Path(extended, "deep.txt").write_bytes(b"x")
    except OSError as error:
        results.skip("path over 260 characters", f"cannot create it here: {error}")
        return
    run = stage.run([drop("long", target)])
    health(results, run, "long path")
    imported(results, run, "long", target, DOCUMENT, "deep")


def folders(results, stage):
    root = stage.new_folder("folders")
    cases = [(root / name) for name in ("Project", "release v2.0", "songs.mp3", "tool.exe", ".config")]
    for folder in cases:
        make(folder / "inside.txt")
    run = stage.run([drop(f.name, f) for f in cases])
    health(results, run, "folders")
    for folder in cases:  # a folder is never a program or a media file, whatever its name ends in
        imported(results, run, folder.name, folder, DOCUMENT, folder.name)


def multiple(results, stage):
    root = stage.new_folder("multi")
    mixed = [make(root / n) for n in ("a.txt", "b.png", "c.exe", "d.unknown")]
    (root / "e-folder").mkdir()
    mixed.append(root / "e-folder")
    partial = [make(root / "ok.pdf"), root / "gone.pdf"]
    run = stage.run([drop("five", *mixed), drop("partial", *partial),
                     {"id": "link", "urls": ["https://deck-test.example/page"]},
                     {"id": "textlink", "text": "https://deck-text.example/"},
                     {"id": "textpath", "text": str(make(root / "from text.txt"))}])
    health(results, run, "multiple")
    five = run.step("five")
    results.imports[1] += len(mixed)
    results.imports[0] += len(five["added"])
    results.check("five items in one drop", len(five["added"]) == 5, f"{len(five['added'])}: {five['messages']}",
                  {"dropped": [str(p) for p in mixed]})
    results.check("one message for the whole drop", len(five["messages"]) == 1, five["messages"])
    part = run.step("partial")
    results.check("the good file of a mixed drop is imported", len(part["added"]) == 1, part)
    results.check("the bad file of a mixed drop is reported", any("Couldn't add 1" in m["text"]
                  for m in part["messages"]), part["messages"])
    for step_id, category in (("link", WEB), ("textlink", WEB), ("textpath", DOCUMENT)):
        added = run.step(step_id)["added"]
        results.check(f"{step_id} imported", len(added) == 1 and added[0]["category"] == category,
                      run.step(step_id))


def dialog(results, stage):
    root = stage.new_folder("dialog")
    one = make(root / "picked.qqqzzz")
    many = [make(root / "m1.iso"), make(root / "m2.py")]
    folder = root / "picked folder"
    folder.mkdir()
    # Qt's dialogs answer with forward slashes
    run = stage.run([{"id": "one", "picked": [one.as_posix()]}, {"id": "many", "picked": [p.as_posix() for p in many]},
                     {"id": "folder", "picked": [folder.as_posix()]}, {"id": "cancel", "picked": []}])
    health(results, run, "dialog")
    step = run.step("one")
    if not results.check("the dock has a handler for picked files", bool(step and step.get("called")), step):
        return
    imported(results, run, "one", one, DOCUMENT, "picked")
    results.check("several picked files", len(run.step("many")["added"]) == 2, run.step("many"))
    imported(results, run, "folder", folder, DOCUMENT, "picked folder")
    cancel = run.step("cancel")
    results.check("cancelled dialog does nothing and says nothing", not cancel["added"] and not cancel["messages"],
                  cancel)
