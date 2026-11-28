"""An image subtitle track moved by a delay (src/subtitles/bitmap_audit.h,
vobsub_timing.h, pgs_timing.h) against the Python app's bitmap_audit.py,
vobsub_timing.py and pgs_timing.py, on the cases of
tests/data/bitmap_timing.json (made by tests/reference/gen_bitmap_timing.py).

Compared for every case: the new .idx byte for byte or the new .sup by
SHA-256, every count, the whole-millisecond delay chosen and why, where every
start and end lands (floats bit for bit), the log, and what the code reads of
the track before it moves it (index entries, ends, segments, display events)."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT
from test_frame_timing import first_difference, same

DATA = Path(__file__).parent / "data" / "bitmap_timing.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]
KINDS = ("tier1", "choose", "window", "vobsub", "pgs")


@pytest.fixture(scope="module")
def native():
    out = subprocess.run([str(VSG_UNIT), "bitmap-timing", str(DATA)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    return results


def label(case: dict) -> str:
    name = case.get("name") or case.get("idx") or case.get("sup") or ""
    return f"{case['op']} {name} delay {case.get('delay')} mapping {json.dumps(case.get('mapping'))[:120]}"


def test_the_reference_is_whole():
    kinds = {}
    for case in CASES:
        kinds[case["op"]] = kinds.get(case["op"], 0) + 1
    assert kinds == {"tier1": 30, "choose": 221, "window": 7, "vobsub": 519, "pgs": 340}
    moved = [c["expected"] for c in CASES if c["op"] in ("vobsub", "pgs") and not c["expected"].get("raises")]
    assert sum(len(e["tier2"]["endpoints"]) for e in moved if e["tier2"]) == 4469
    assert sum(1 for c in CASES if c["op"] == "pgs" and c["expected"].get("raises")) == 2
    # both ways of rounding are chosen, and some starts and ends do land on another frame
    methods = {e["choice"][3] for e in moved if e["choice"]}
    assert methods == {"exact", "floor", "ceil"}
    assert any(e["choice"][7] for e in moved if e["choice"])
    assert any(not p[7] for e in moved if e["tier2"] for p in e["tier2"]["endpoints"])
    assert any(e["result"][2] > 0 for e in moved)  # entries or segments dropped


@pytest.mark.parametrize("kind", KINDS)
def test_same_as_python(native, kind):
    wrong = [f"{label(c)}: " + first_difference(mine, c["expected"]) for c, mine in zip(CASES, native) if c["op"] == kind and not same(mine, c["expected"])]
    total = sum(c["op"] == kind for c in CASES)
    assert not wrong, f"{len(wrong)} of {total} differ:\n" + "\n".join(wrong[:15])
