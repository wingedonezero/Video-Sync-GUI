"""OCR results made into a subtitle track (src/ocr/output.h: styles, events,
positioned lines sized to their disc box, repeats merged) and the OCR
records in a track's JSON form (src/subtitles/json_form.h), against the
Python app's output.py, on the cases of tests/data/ocr_output.json (made by
tests/reference/gen_ocr_output.py).

Compared for every case: the track's JSON form as text (every event with
its OCR record, the styles, the track's OCR record with its statistics) and
the ASS file the track is saved as, byte for byte."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT

DATA = Path(__file__).parent / "data" / "ocr_output.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


@pytest.fixture(scope="module")
def native():
    out = subprocess.run([str(VSG_UNIT), "ocr-output", str(DATA)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    return results


def first_difference(ours: str, theirs: str) -> str:
    at = next((i for i, (a, b) in enumerate(zip(ours, theirs)) if a != b), min(len(ours), len(theirs)))
    return f"at {at}: ours ...{ours[max(0, at - 60):at + 60]!r} | Python ...{theirs[max(0, at - 60):at + 60]!r}"


def test_the_reference_is_whole():
    assert len(CASES) == 26 and sum(len(c["results"]) for c in CASES) == 726
    assert sum(c["expected"]["events"] for c in CASES) == 697  # 29 repeats merged away
    assert sum(c["expected"]["json"].count("\\\\fscx") for c in CASES) == 73
    everything = "".join(c["expected"]["json"] for c in CASES)
    for part in ("\\\\an4\\\\pos(", "\\\\1c&H", '"style": "Top"', "paddle_empty_recovered", '"first_seen_index"', '"source_format": "pgs"'):
        assert part in everything, part


@pytest.mark.parametrize("index", range(len(CASES)), ids=[c["name"] for c in CASES])
def test_a_track_is_made_as_the_python_app_makes_it(native, index):
    got, want = native[index], CASES[index]["expected"]
    assert got["events"] == want["events"]
    assert got["json"] == want["json"], first_difference(got["json"], want["json"])
    assert got["ass"] == want["ass"], first_difference(bytes.fromhex(got["ass"] or "").decode("utf-8", "replace"), bytes.fromhex(want["ass"]).decode("utf-8", "replace"))
