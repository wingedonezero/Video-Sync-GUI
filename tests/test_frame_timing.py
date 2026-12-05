"""Frame grids and the rounding that keeps a subtitle time on its frame
(src/subtitles/frame_grid.h, surgical_rounding.h) against the Python app.

tests/data/frame_timing.json is written by tests/reference/gen_frame_timing.py
from the Python app's own FrameClock, FrameTable, FrameShift, frame_at,
check_timeline, surgical rounding and the timeline match of frame_grids.py.
`vsg-unit frame-timing` runs the native code on the same cases."""

import json
import struct
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "frame_timing.json"
FILE = json.loads(DATA.read_text(encoding="utf-8"))
CASES = FILE["cases"]


def same(mine, theirs) -> bool:
    """Equal; a float of the reference against the 8 bytes the native side printed, bit for bit."""
    if isinstance(theirs, float):
        return isinstance(mine, str) and mine == struct.pack(">d", theirs).hex()
    if isinstance(theirs, dict):
        return isinstance(mine, dict) and mine.keys() == theirs.keys() and all(same(mine[k], theirs[k]) for k in theirs)
    if isinstance(theirs, list):
        return isinstance(mine, list) and len(mine) == len(theirs) and all(same(a, b) for a, b in zip(mine, theirs))
    return type(mine) is type(theirs) and mine == theirs


def first_difference(mine, theirs, where="") -> str:
    if isinstance(theirs, dict) and isinstance(mine, dict):
        for key in theirs:
            if key not in mine:
                return f"{where}.{key}: missing"
            if not same(mine[key], theirs[key]):
                return first_difference(mine[key], theirs[key], f"{where}.{key}")
    if isinstance(theirs, list) and isinstance(mine, list) and len(mine) == len(theirs):
        for i, (a, b) in enumerate(zip(mine, theirs)):
            if not same(a, b):
                return first_difference(a, b, f"{where}[{i}]")
    if isinstance(theirs, float) and isinstance(mine, str) and len(mine) == 16:
        mine = struct.unpack(">d", bytes.fromhex(mine))[0]
    return f"{where}: ours {str(mine)[:200]} | Python {str(theirs)[:200]}"


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "frame-timing", str(DATA)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = [f"{c['op']} {c.get('name', '')}{c.get('source', '')}: " + first_difference(mine, c["out"]) for c, mine in zip(CASES, results) if not same(mine, c["out"])]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:15])
