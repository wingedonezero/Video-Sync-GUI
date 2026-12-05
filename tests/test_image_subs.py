"""Image subtitle tracks read into pictures and times (src/subtitles/vobsub.h
for .idx/.sub, pgs.h for .sup) against the Python app's parsers, on the small
tracks of tests/data/image_subs/ (written by tests/reference/gen_image_subs.py,
which also wrote what the Python parsers make of them to
tests/data/image_subs.json).

Compared for every track: what it is, its warnings and errors, and for every
subtitle its number, times, place, size, whether it is forced, its colours or
objects, and its picture byte for byte (by SHA-256).

That real tracks from discs read the same is recorded in
docs/plans/native-rewrite.md; those scripts are outside the repo."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT

FOLDER = Path(__file__).parent / "data" / "image_subs"
CASES = json.loads((Path(__file__).parent / "data" / "image_subs.json").read_text(encoding="utf-8"))["cases"]


def read(path: Path) -> dict:
    out = subprocess.run([str(VSG_UNIT), "image-subs", str(path)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    found = json.loads(out.stdout)
    found["errors"] = [e.replace(str(path.parent) + "/", "") for e in found["errors"]]
    return found


def test_the_reference_is_whole():
    assert len(CASES) == 56
    assert sum(len(c["expected"]["subtitles"]) for c in CASES) == 159
    assert sum(c["expected"]["format"] == "VobSub" for c in CASES) == 26 and sum(c["expected"]["format"] == "PGS" for c in CASES) == 24
    assert sum(bool(c["expected"]["errors"]) for c in CASES) == 4 and sum(bool(c["expected"]["warnings"]) for c in CASES) == 3
    # subtitles the parsers pass over are part of what is checked
    assert sum(len(c["expected"]["subtitles"]) < c["expected"]["entry_count"] for c in CASES) >= 20


@pytest.mark.parametrize("case", CASES, ids=[c["file"] for c in CASES])
def test_a_track_is_read_as_the_python_app_reads_it(case):
    found = read(FOLDER / case["file"])
    want = case["expected"]
    for key in ("format", "frame_size", "language", "entry_count", "normalize", "errors", "warnings", "success"):
        assert found[key] == want[key], key
    assert len(found["subtitles"]) == len(want["subtitles"])
    for got, expected in zip(found["subtitles"], want["subtitles"]):
        assert got == expected, f"subtitle {expected[0]}"
