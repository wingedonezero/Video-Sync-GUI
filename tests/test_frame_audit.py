"""The frame audit (src/subtitles/frame_audit.h: would centisecond rounding
put a line on another frame?) against the Python app's frame_audit.py, on the
cases of tests/data/frame_audit.json (made by tests/reference/gen_frame_audit.py).

Compared for every case: every count, every issue with its floats bit for
bit, the log, the report's file name and text, the summary lines the sync
step logs, and the report after the save's correction figures were applied.
Also Python's str.isalnum() for every character there is, which the report's
file name is built with."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT
from test_frame_timing import first_difference, same

DATA = Path(__file__).parent / "data" / "frame_audit.json"
REFERENCE = json.loads(DATA.read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    folder = tmp_path_factory.mktemp("frame_audit")  # the reports are written under it
    out = subprocess.run([str(VSG_UNIT), "frame-audit", str(DATA)], capture_output=True, text=True, timeout=600, cwd=folder)
    assert out.returncode == 0, out.stderr[-3000:]
    return json.loads(out.stdout)


def test_the_reference_is_whole():
    assert len(CASES) == 38
    assert sum(len(c["lines"]) for c in CASES) == 1326
    kinds = {}
    for case in CASES:
        for issue in case["expected"]["issues"]:
            kinds[issue[-1]] = kinds.get(issue[-1], 0) + 1
    assert kinds == {"END_EARLY": 52, "START_EARLY": 128, "BOTH_DRIFT": 201, "START_LATE": 91, "END_LATE": 116}
    assert any("coordinated" in c["expected"]["report"] for c in CASES)
    assert any("NO ISSUES DETECTED" in c["expected"]["report"] for c in CASES)


@pytest.mark.parametrize("index", range(len(CASES)), ids=[c["name"] for c in CASES])
def test_an_audit_is_the_python_apps(native, index):
    want = CASES[index]["expected"]
    got = native["cases"][index]
    for key in ("fps", "frame_duration_ms", "grid_label", "counts", "issues", "log", "report_name", "summary"):
        assert same(got[key], want[key]), first_difference(got[key], want[key], key)
    assert got["report"] == want["report"]
    assert got["report_after_save"] == want["report_after_save"]


def test_letters_and_numbers_are_pythons(native):
    assert native["alnum_each"] == REFERENCE["alnum_each"]
