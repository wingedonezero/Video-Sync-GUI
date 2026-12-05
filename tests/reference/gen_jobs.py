"""Reference for src/jobs/discover (which files make a job, and the order
the queue puts them in): the Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_jobs.py

Writes tests/data/jobs.json: a tree of folders and (empty) files, and cases.
A case is the text of the add-job dialog's fields, Source 1 first. For each
the script does what the dialog and the queue do:

  * vsg_qt/add_job_dialog/ui.py, find_and_accept: every field without the
    space around it, the empty ones left out, and no Source 1 is refused;
  * vsg_core/job_discovery.py, discover_jobs;
  * vsg_qt/job_queue_dialog/logic.py, add_jobs: the new jobs sorted with
    natural_sort_key of the Source 1 file's name.

The script runs inside the tree, so relative paths mean the same to it and
to the test; the tree's own path is written as {ROOT}. A file name that is
no UTF-8 is kept the way Python holds it (its stand-in characters).

`vsg --json jobs <fields>` run inside the same tree must give the same jobs
in the same order, or fail where Python refuses.
"""

import json
import os
import random
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.job_discovery import discover_jobs  # noqa: E402
from vsg_qt.job_queue_dialog.logic import natural_sort_key  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "jobs" / "tree"

# the folder of names that are sorted every which way
ORDER_NAMES = [
    "Ep 2.mkv", "Ep 10.mkv", "ep 02.MKV", "EP 2.Mkv", "Ep 002.mp4", "Ep 2.m4v", "Ep 1.mkv", "Ep 9.mkv", "Ep 11.mkv",
    "2.mkv", "10.mkv", "02.mkv", "1a.mkv", "1A.mkv", "a1.mkv", "A1.mkv", "a01.mkv", "a1b2.mkv", "a1b10.mkv", "a1B3.mkv",
    "Show - 01 [1080p].mkv", "Show - 01 [720p].mkv", "Show - 1 [1080p].mkv", "show - 01v2 [1080p].mkv",
    "x 99999999999999999999999999999 y.mkv", "x 100000000000000000000000000000 y.mkv", "x 000.mkv", "x 0.mkv", "x .mkv",
    "٣.mkv", "١٠.mkv", "3٣.mkv",                 # Arabic-Indic digits: 3, 10, 33
    "Äpfel 1.mkv", "äpfel 1.mkv", "Zebra.mkv", "zebra.mkv", "İstanbul.mkv", "i̇stanbul.mkv",
    "ΟΔΟΣ.mkv", "οδος.mkv",  # a capital sigma at a word's end
    "café.mkv", "café.mkv", "\U0001f3ac 1.mkv", "\U0001f3ac 01.mkv",
    "film.MKV", "film.mKv", "film.MKV", "film.mkK",        # the Kelvin sign lowers to k
    "film.mkv.bak", "film.mkv.", ".mkv", ".hidden.mkv", "film..mkv", "film.avi", "film.MP4", "film.m4V", "film.mkvx", "film",
    "odd\udcff.mkv", "odd\udc80 2.mkv", "odd\udcff 10.mkv", "odd.mk\udcff",  # bytes that are no UTF-8
]

TREE: list[dict] = (
    [{"path": f"order/{name}", "kind": "file"} for name in ORDER_NAMES]
    + [{"path": f"order2/{name}", "kind": "file"} for name in ORDER_NAMES[::3]]
    + [
        {"path": "one/Movie.mkv", "kind": "file"}, {"path": "one/Movie 2.mkv", "kind": "file"}, {"path": "one/notes.txt", "kind": "file"},
        {"path": "two/Movie.mkv", "kind": "file"}, {"path": "two/Other.mkv", "kind": "file"},
        {"path": "three/Movie.mkv", "kind": "dir"},            # a folder with a video's name
        {"path": "three/Movie 2.mkv", "kind": "file"},
        {"path": "empty", "kind": "dir"},
        {"path": "novideo/readme.txt", "kind": "file"}, {"path": "novideo/sub.ass", "kind": "file"},
        {"path": "links/real.mkv", "kind": "file"},
        {"path": "links/linked.mkv", "kind": "link", "to": "real.mkv"},
        {"path": "links/broken.mkv", "kind": "link", "to": "nothing.mkv"},
        {"path": "links/folder.mkv", "kind": "link", "to": "../one"},
        {"path": "linked_folder", "kind": "link", "to": "one"},
        {"path": "linked_file.mkv", "kind": "link", "to": "one/Movie.mkv"},
        {"path": " spaced /Movie.mkv", "kind": "file"},
        {"path": "deep/a/b/Movie.mkv", "kind": "file"},
        {"path": "pipes/pipe", "kind": "fifo"}, {"path": "pipes/pipe.mkv", "kind": "fifo"}, {"path": "pipes/real.mkv", "kind": "file"},
        {"path": "sup/x1²2.mkv", "kind": "file"}, {"path": "sup/x1.mkv", "kind": "file"},  # a superscript two between numbers
    ]
)


def random_names(rng: random.Random, count: int) -> list[str]:
    letters = "aAbBzZ äÄΣσ-_[]"
    digits = "0123456789٠٩"
    names = set()
    while len(names) < count:
        name = "".join(rng.choice(digits if rng.random() < 0.45 else letters) for _ in range(rng.randint(1, 9)))
        name = name.strip() or "x"
        names.add(name + rng.choice([".mkv", ".MKV", ".mp4", ".m4v", ".Mkv"]))
    return sorted(names)


def build(tree: list[dict]) -> None:
    if WORK.exists():
        shutil.rmtree(WORK)
    WORK.mkdir(parents=True)
    for entry in tree:
        path = WORK / entry["path"]
        path.parent.mkdir(parents=True, exist_ok=True)
        if entry["kind"] == "dir":
            path.mkdir()
        elif entry["kind"] == "fifo":
            os.mkfifo(path)
        elif entry["kind"] == "link":
            os.symlink(entry["to"], path)
        else:
            path.touch()


def marked(text: str) -> str:
    return text.replace(str(WORK), "{ROOT}")


def answer(fields: list[str]) -> dict:
    sources = {}
    for i, field in enumerate(fields):
        path = field.replace("{ROOT}", str(WORK)).strip()
        if path:
            sources[f"Source {i + 1}"] = path
    if "Source 1" not in sources:
        return {"refused": "no Source 1"}
    try:
        jobs = discover_jobs(sources)
    except (ValueError, FileNotFoundError) as e:
        return {"refused": type(e).__name__, "message": marked(str(e))}
    found = [[[name, marked(path)] for name, path in job["sources"].items()] for job in jobs]
    try:
        jobs.sort(key=lambda j: natural_sort_key(Path(j["sources"]["Source 1"]).name))
    except ValueError as e:
        # the queue's sort stops on digits int() does not take; the jobs were found
        return {"as_found": found, "queue_refused": str(e)}
    return {"as_found": found, "jobs": [[[name, marked(path)] for name, path in job["sources"].items()] for job in jobs]}


CASES: list[tuple[str, list[str]]] = [
    ("one file", ["one/Movie.mkv"]),
    ("two files", ["one/Movie.mkv", "two/Movie.mkv"]),
    ("three files of any names", ["one/Movie.mkv", "two/Other.mkv", "one/notes.txt"]),
    ("a file that is no video", ["one/notes.txt", "two/Movie.mkv"]),
    ("the second is a folder", ["one/Movie.mkv", "two"]),
    ("the second is not there", ["one/Movie.mkv", "two/Missing.mkv"]),
    ("the second is a folder, the third a file", ["one/Movie.mkv", "two", "two/Movie.mkv"]),
    ("no second, a third", ["one/Movie.mkv", "", "two/Movie.mkv"]),
    ("only spaces for the second", ["one/Movie.mkv", "   ", "two/Movie.mkv"]),
    ("space around the paths", ["  one/Movie.mkv ", "\ttwo/Movie.mkv\n"]),
    ("a folder whose name has spaces around it", ["{ROOT}/ spaced /Movie.mkv"]),
    ("that folder, the space lost", [" spaced /Movie.mkv"]),
    ("no Source 1", ["", "two/Movie.mkv"]),
    ("nothing at all", ["", ""]),
    ("no fields", []),
    ("Source 1 is not there", ["one/Missing.mkv", "two/Movie.mkv"]),
    ("Source 1's folder is not there", ["missing", "two"]),
    ("Source 1 is under a file", ["one/Movie.mkv/x.mkv"]),
    ("the same file twice", ["one/Movie.mkv", "one/Movie.mkv"]),
    ("absolute paths", ["{ROOT}/one/Movie.mkv", "{ROOT}/two/Movie.mkv"]),
    ("a path written the long way", ["./one//./Movie.mkv", "two/../two/Movie.mkv/"]),
    ("a path with a slash at its end", ["one/Movie.mkv/"]),
    ("a link to a file", ["linked_file.mkv", "links/linked.mkv"]),
    ("a broken link", ["links/broken.mkv"]),
    ("a broken link as the second", ["one/Movie.mkv", "links/broken.mkv"]),
    ("a folder", ["one"]),
    ("two folders", ["one", "two"]),
    ("three folders", ["one", "two", "three"]),
    ("a folder and a missing folder", ["one", "missing"]),
    ("a folder and a file", ["one", "two/Movie.mkv"]),
    ("a folder, a folder and a file", ["one", "two", "two/Movie.mkv"]),
    ("a folder, and a link to a file", ["one", "linked_file.mkv"]),
    ("a folder with a slash at its end", ["one/", "two//"]),
    ("the folder the script is in", [".", "one"]),
    ("that folder the long way", ["./", "./one/."]),
    ("an empty folder", ["empty", "one"]),
    ("a folder without videos", ["novideo"]),
    ("a link to a folder", ["linked_folder", "two"]),
    ("a folder of links", ["links", "one"]),
    ("a folder holding a folder named like a video", ["three", "one"]),
    ("files matched in a folder holding such a folder", ["one", "three"]),
    ("a folder found through folders", ["deep/a/b", "one"]),
    ("absolute folders", ["{ROOT}/one", "{ROOT}/two"]),
    ("the names in every order", ["order"]),
    ("the names in every order, matched", ["order", "order2"]),
    ("the names in every order, absolute", ["{ROOT}/order", "", "{ROOT}/order2"]),
    ("random names", ["random", "order"]),
    ("a superscript two between numbers", ["sup"]),
    ("Source 1 is a pipe", ["pipes/pipe"]),
    ("the second is a pipe", ["one/Movie.mkv", "pipes/pipe"]),
    ("a folder holding a pipe named like a video", ["pipes"]),
    ("a folder and a pipe", ["one", "pipes/pipe"]),
]


def main() -> None:
    rng = random.Random(20261201)
    tree = TREE + [{"path": f"random/{name}", "kind": "file"} for name in random_names(rng, 300)]
    build(tree)
    os.chdir(WORK)
    cases = [{"name": name, "fields": fields, "expected": answer(fields)} for name, fields in CASES]
    target = ROOT / "tests" / "data" / "jobs.json"
    target.write_text(json.dumps({"tree": tree, "cases": cases}, indent=1) + "\n", encoding="utf-8")
    refused = sum("refused" in c["expected"] for c in cases)
    jobs = sum(len(c["expected"].get("as_found", [])) for c in cases)
    print(f"{len(cases)} cases ({refused} refused, {jobs} jobs), {len(tree)} tree entries -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
