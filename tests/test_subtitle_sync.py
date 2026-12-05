"""Moving a track's lines (one delay, or whole frames exactly), time-based
sync, saving with a frame grid, and lines that end after the video
(src/subtitles/sync.h, duration_audit.h, files.h) against the Python app.

tests/data/subtitle_sync.json is written by tests/reference/gen_subtitle_sync.py
from the Python app's sync_utils, its time-based sync mode, its ASS and SRT
writers with a frame grid, and duration_audit. `vsg-unit subtitle-sync` runs
the native code on the same cases."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT
from test_frame_timing import first_difference, same

DATA = ROOT / "tests" / "data" / "subtitle_sync.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "subtitle-sync", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = [f"{c['op']} {i}: " + first_difference(mine, c["out"]) for i, (c, mine) in enumerate(zip(CASES, results)) if not same(mine, c["out"])]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:15])
