"""A subtitle picture read (src/ocr/spotting.h and reading.h: the model's
answer into lines, the pixel check, the boxes shrunk to the pixels, the
grouping, the colours, one result per group) against the Python app's
pipeline, on the tracks of tests/data/ocr_reading.json (made by
tests/reference/gen_ocr_reading.py: pictures of rectangles, the model's
answers written out, the fix-ups a stand-in of three rules).

Compared for every subtitle: what the pixel check called it and the count it
went by, every line with its shrunk box, every group with its zone, box,
confidence (bit for bit) and reasons, a Blu-ray subtitle's objects with
their zones; for every track: every result with all its fields, the counts
of checks and of groups, and every call of the fix-ups."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT
from test_frame_timing import first_difference, same

DATA = Path(__file__).parent / "data" / "ocr_reading.json"
TRACKS = json.loads(DATA.read_text(encoding="utf-8"))["tracks"]


@pytest.fixture(scope="module")
def native():
    out = subprocess.run([str(VSG_UNIT), "ocr-reading", str(DATA)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(TRACKS)
    return results


def test_the_reference_is_whole():
    assert len(TRACKS) == 8 and sum(len(t["subs"]) for t in TRACKS) == 256
    assert sum(len(t["expected"]["results"]) for t in TRACKS) == 414
    checks, zones = {}, {}
    for track in TRACKS:
        for key, count in track["expected"]["verification_counts"].items():
            checks[key] = checks.get(key, 0) + count
        for key, count in track["expected"]["grouping_counts"].items():
            zones[key] = zones.get(key, 0) + count
    assert checks == {"clean": 85, "empty": 29, "paddle_empty": 22, "outside": 54, "bleed": 75, "paddle_empty_recovered": 9}
    assert zones == {"bot": 93, "top": 58, "pos": 263}
    results = [r for t in TRACKS for r in t["expected"]["results"]]
    assert any(len(r[3].split("\n")) >= 3 for r in results)  # a group of three lines
    assert any(r[6] for r in results) and any(r[7] for r in results)  # fixes and unknown words
    assert any(r[16] for r in results) and any(0 < r[4] < 90 for r in results)  # a kept colour, a group that fits less than perfectly
    reasons = " ".join(reason for t in TRACKS for s in t["expected"]["subs"] for g in (s["grouping"] or []) for reason in g[5])
    for word in ("overlap=", "gap=", "h_diff=", "cx_diff=", "off-center", "<mid", ">mid", "single", "ungrouped", "pgs-bot", "pgs-top", "pgs-pos", "add:"):
        assert word in reasons, word


@pytest.mark.parametrize("index", range(len(TRACKS)), ids=[t["name"] for t in TRACKS])
def test_a_track_is_read_as_the_python_pipeline_reads_it(native, index):
    track, got = TRACKS[index], native[index]
    want = track["expected"]
    assert "failed" not in got, got
    wrong = [f"{sub['name']}: " + first_difference(mine, theirs) for sub, mine, theirs in zip(track["subs"], got["subs"], want["subs"]) if not same(mine, theirs)]
    assert not wrong, f"{len(wrong)} of {len(track['subs'])} subtitles differ:\n" + "\n".join(wrong[:10])
    for key in ("results", "verification_counts", "grouping_counts", "fixup_calls"):
        assert same(got[key], want[key]), first_difference(got[key], want[key], key)
