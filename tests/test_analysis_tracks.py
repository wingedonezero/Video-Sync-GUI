"""The logic around a correlation run (src/analysis/tracks.h, global_shift.h)
against the Python app.

tests/data/analysis_tracks.json holds mkvmerge -J answers and what the Python
app makes of them (written by tests/reference/gen_analysis_tracks.py): the
audio track chosen for correlation and how it is described, each track's
container delay relative to the video, the delay chain, the container delay
of the track really used, the global shift and the delays after it, with
every log line. vsg-unit runs the native code on the same answers."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "analysis_tracks.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        if mine != case["out"]:   # whole numbers compare equal to the Python app's whole floats (250 and 250.0)
            what = {k: v for k, v in case.items() if k != "out"}
            wrong.append(f"{what}:\n    ours   {str(mine)[:900]}\n    Python {str(case['out'])[:900]}")
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:8])


def test_every_rule_has_cases():
    assert set(Counter(c["op"] for c in CASES)) == {"lang", "stream", "select", "container", "chain", "actual", "shift"}
    chosen = Counter(c["out"][0][2] if c["out"][0] else "none" for c in CASES if c["op"] == "select")
    assert set(chosen) == {"explicit", "language", "first", "none"} and min(chosen.values()) >= 20
    lines = [line for c in CASES if c["op"] != "lang" and isinstance(c["out"], list) for part in c["out"]
             if isinstance(part, list) for line in part if isinstance(line, str)]
    for start in ("[WARN] No audio tracks found", "[WARN] Invalid track index", "[Container Delay] ",
                  "[Container Delay Override] Using Source 1 audio index", "[Delay Calculation]   + Container delay:",
                  "[Global Shift] Identifying delays", "  - Considering delay from",
                  "  - Considering Source 1 audio container delays", "[Delay] Most negative relevant delay:",
                  "[Delay] Applying lossless global shift:", "[Delay] All relevant delays are non-negative",
                  "[Delay] Adjusted delays after global shift:"):
        assert sum(1 for line in lines if line.startswith(start)) >= 5, start
    # a shift whose most negative delay comes from Source 1's container delays of a file without video (a float there)
    assert any(".0ms (rounded)" in line for line in lines)
    shifts = [c["out"][0] for c in CASES if c["op"] == "shift"]
    assert sum(1 for s in shifts if s[4]) > 30 and sum(1 for s in shifts if not s[4]) > 30
