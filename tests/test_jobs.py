"""Which files make a job, and the queue's order (src/jobs/discover.h,
`vsg jobs`) against the Python app's job discovery, its add-job dialog and
its job queue, on the tree and the cases of tests/data/jobs.json (made by
tests/reference/gen_jobs.py).

The tree is made again here and `vsg --json jobs <fields>` is run inside it.
For every case the jobs must be Python's, each with its sources in order,
in the order Python's queue puts them in; where Python refuses, so must the
command, with the message number of that refusal.

Two things are not Python's:

  * A file name that is no UTF-8 is compared with the bytes that are no
    text replaced (JSON cannot hold them): the order of such names is still
    checked, the names themselves only up to the replacement.
  * A name with digits that are no decimal digits standing alone between
    numbers (a superscript two) stops Python's queue with an error while it
    sorts. The command gives the jobs, such a piece ordered as text.

A source that is in no job because Source 1 is a file and it is not gets a
warning here; the Python app says nothing."""

import json
import os
import subprocess
from pathlib import Path

import pytest

from helpers import VSG

REFERENCE = json.loads((Path(__file__).parent / "data" / "jobs.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]

SOURCE_1_MISSING, SOURCE_1_NOT_FOUND, NOT_FILE_OR_FOLDER, SOURCES_MIXED, LEFT_OUT = 550, 551, 552, 553, 555


@pytest.fixture(scope="module")
def tree(tmp_path_factory) -> Path:
    root = tmp_path_factory.mktemp("jobs") / "tree"
    root.mkdir()
    for entry in REFERENCE["tree"]:
        path = root / entry["path"]
        path.parent.mkdir(parents=True, exist_ok=True)
        if entry["kind"] == "dir":
            path.mkdir()
        elif entry["kind"] == "fifo":
            os.mkfifo(path)
        elif entry["kind"] == "link":
            os.symlink(entry["to"], path)
        else:
            path.touch()
    return root


def as_json_holds(text: str) -> str:
    """A path as the command's JSON can hold it: a byte that is no UTF-8 replaced."""
    return text.encode("utf-8", "surrogateescape").decode("utf-8", "replace")


def run(tree: Path, fields: list[str]) -> tuple[int, list[dict]]:
    args = [field.replace("{ROOT}", str(tree)) for field in fields]
    done = subprocess.run([str(VSG), "--json", "--config", str(tree.parent / "vsg.toml"), "jobs", *args], capture_output=True, text=True, timeout=120,
                          cwd=tree)
    return done.returncode, [json.loads(line) for line in done.stdout.split("\n") if line.strip()]


def test_the_reference_is_whole():
    expected = [c["expected"] for c in CASES]
    refusals = {e["refused"] for e in expected if "refused" in e}
    assert refusals == {"no Source 1", "FileNotFoundError", "ValueError"}
    messages = " ".join(e.get("message", "") for e in expected)
    assert "must also be folders" in messages and "not a valid file or directory" in messages
    assert sum(len(e.get("as_found", [])) for e in expected) > 500
    assert any(e.get("as_found") == [] for e in expected)                                  # a folder without videos
    assert any(len(job) == 3 for e in expected for job in e.get("jobs", []))               # three sources
    assert any([name for name, _ in job] == ["Source 1", "Source 3"] for e in expected for job in e.get("jobs", []))
    assert sum("queue_refused" in e for e in expected) == 1
    # the queue's order is not the order the jobs are found in, and names the same to the queue keep that order
    assert sum(e.get("jobs") is not None and e["jobs"] != e["as_found"] for e in expected) >= 4
    assert any("\udcff" in path for e in expected for job in e.get("jobs", []) for _, path in job)


@pytest.mark.parametrize("case", [c for c in CASES if "jobs" in c["expected"]], ids=lambda c: c["name"])
def test_the_jobs_are_pythons_in_its_queues_order(tree, case):
    code, events = run(tree, case["fields"])
    assert code == 0, events
    found = [e for e in events if e["event"] == "jobs"]
    assert len(found) == 1 and events[-1] == {"event": "result", "command": "jobs", "status": "ok"}
    expected = [[[name, as_json_holds(path).replace("{ROOT}", str(tree))] for name, path in job] for job in case["expected"]["jobs"]]
    got = [job["sources"] for job in found[0]["jobs"]]
    wrong = next((i for i, (a, b) in enumerate(zip(got, expected)) if a != b), None)
    assert got == expected, f"{len(got)} jobs against Python's {len(expected)}; the first that differs is {wrong}: {got[wrong] if wrong is not None else None}"
    # a batch only when Source 1 is a folder
    first = Path(case["fields"][0].replace("{ROOT}", str(tree)).strip())
    assert found[0]["batch"] == (tree / first).is_dir()
    # every source named and in no job is said so, once (not Python's)
    named = sum(1 for field in case["fields"][1:] if field.strip())
    left_out = [e for e in events if e["event"] == "log" and e["code"] == LEFT_OUT]
    assert len(left_out) == (0 if found[0]["batch"] else named - (len(got[0]) - 1))
    assert all(e["level"] == "warning" for e in left_out)


@pytest.mark.parametrize("case", [c for c in CASES if "refused" in c["expected"]], ids=lambda c: c["name"])
def test_what_python_refuses_is_refused(tree, case):
    code, events = run(tree, case["fields"])
    expected = case["expected"]
    number = (SOURCE_1_MISSING if expected["refused"] == "no Source 1" else SOURCE_1_NOT_FOUND if expected["refused"] == "FileNotFoundError"
              else SOURCES_MIXED if "must also be folders" in expected["message"] else NOT_FILE_OR_FOLDER)
    assert code != 0
    assert not [e for e in events if e["event"] == "jobs"]
    errors = [e for e in events if e["event"] == "log" and e["level"] == "error"]
    assert [e["code"] for e in errors] == [number], errors
    assert events[-1] == {"event": "result", "command": "jobs", "status": "failed"}


def test_digits_that_stop_pythons_queue_are_ordered_as_text(tree):
    case = next(c for c in CASES if "queue_refused" in c["expected"])
    code, events = run(tree, case["fields"])
    assert code == 0
    got = [job["sources"] for job in next(e for e in events if e["event"] == "jobs")["jobs"]]
    found = [[[name, path.replace("{ROOT}", str(tree))] for name, path in job] for job in case["expected"]["as_found"]]
    assert sorted(got) == sorted(found) and len(got) == 2
    assert [Path(job[0][1]).name for job in got] == ["x1.mkv", "x1²2.mkv"]


def test_the_text_form_names_every_job_and_source(tree):
    done = subprocess.run([str(VSG), "--config", str(tree.parent / "vsg.toml"), "jobs", "one", "two"], capture_output=True, text=True, timeout=120, cwd=tree)
    assert done.returncode == 0
    # ("Movie 2" is before "Movie" for the queue: a space is before a dot)
    assert done.stdout.split("\n")[:6] == ["2 job(s), a batch from one:", "  job 1", "    Source 1: one/Movie 2.mkv", "  job 2", "    Source 1: one/Movie.mkv",
                                           "    Source 2: two/Movie.mkv"]
