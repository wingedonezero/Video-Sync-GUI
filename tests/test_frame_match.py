"""The frame matcher of video-verified sync (src/analysis/frame_match.h)
against the Python app's own matcher, on the cases of
tests/data/frame_match.json (made by tests/reference/gen_frame_match.py).

No video and no GPU: a case describes two made-up videos by rule, and both
sides build the same frame descriptors from the same formula. Compared: the
delay found and every number of the result to the last bit, every line of
the log, and the report file byte for byte; then the three small functions
on their own (the timeline check, the scores at every shift, the sharpness
of a peak), the cross-check of two backends, and which sources are matched
at all."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT

DATA = Path(__file__).parent / "data" / "frame_match.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    folder = tmp_path_factory.mktemp("frame_match")  # reports are written under it
    out = subprocess.run([str(VSG_UNIT), "frame-match", str(DATA)], capture_output=True, text=True, timeout=900, cwd=folder)
    assert out.returncode == 0, out.stderr[-3000:]
    return json.loads(out.stdout)


def test_the_reference_is_whole():
    assert {k: len(v) for k, v in CASES.items()} == {"match": 134, "probe": 67, "slide": 62, "gradient": 126, "cross": 20, "skip": 54}
    kinds = {}
    for case in CASES["match"]:
        details = case["expected"]["details"]
        key = details["reason"] + (" " + details["confidence"] if "confidence" in details else "")
        kinds[key] = kinds.get(key, 0) + 1
    assert kinds == {
        "sliding-matched HIGH": 62, "sliding-matched MEDIUM": 23, "sliding-matched LOW": 37, "fallback-no-valid-positions": 6,
        "fallback-cross-fps": 3, "fallback-video-open-failed": 1, "fallback-backend-weights-missing": 1, "fallback-backend-load-failed": 1,
    }
    assert sum(len(c["expected"]["reports"]) for c in CASES["match"]) == 16


@pytest.mark.parametrize("index", range(len(CASES["match"])), ids=[c["name"] for c in CASES["match"]])
def test_a_match_is_the_python_apps(native, index):
    want = CASES["match"][index]["expected"]
    got = native["match"][index]
    assert got["final_offset_ms"] == want["final_offset_ms"]
    assert got["details"] == want["details"]
    assert got["log"] == want["log"]
    assert got["reports"] == want["reports"]


@pytest.mark.parametrize("group", ["probe", "slide", "gradient", "cross", "skip"])
def test_the_parts_are_the_python_apps(native, group):
    wrong = [(i, case.get("name", i)) for i, case in enumerate(CASES[group]) if native[group][i] != case["expected"]]
    assert not wrong, (wrong[:5], native[group][wrong[0][0]], CASES[group][wrong[0][0]]["expected"])
