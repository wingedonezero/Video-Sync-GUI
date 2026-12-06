"""The correlation run over a file (src/analysis/dense.h) against the Python
app, and numpy's sums (src/base/npmath.h) against numpy.

tests/data/dense.json (written by tests/reference/gen_dense.py) holds the
Python app's own run with the GPU part replaced by scripted values: the
window schedule, the silence check, rounding, what is accepted, every log
line, for one method and for several. vsg-unit runs the native code on the
same inputs. No GPU is needed."""

import json
import struct
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT, without_timeline

DATA = ROOT / "tests" / "data" / "dense.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]
JOBS = [c for c in CASES if c["op"] == "job"]
LEVELS = [c for c in CASES if c["op"] == "level"]


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    # (the delay timeline of the summary is this app's own: helpers.without_timeline)
    results = [without_timeline(json.loads(line)) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = [f"{ {k: str(v)[:60] for k, v in c.items() if k not in ('out', 'values')} }:\n    ours   {str(mine)[:600]}\n"
             f"    Python {str(c['out'])[:600]}" for c, mine in zip(CASES, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:6])


def test_silence_differs_from_python_only_at_the_threshold():
    """The native rule takes the log exactly; numpy's 32-bit log10 does not.
    The two disagree on 23 windows of the reference, every one of them with
    a level within a millionth of the threshold's."""
    apart = [c for c in LEVELS if c["python"] != c["out"]["silent"]]
    assert len(apart) == 23 and len(LEVELS) == 963
    for c in apart:
        rms = struct.unpack(">f", bytes.fromhex(c["out"]["rms"]))[0]
        assert abs(rms / 10 ** (number(c["threshold"]) / 20) - 1) < 1e-6
    # and both answers occur plentifully away from it
    assert sum(c["out"]["silent"] for c in LEVELS) > 300 and sum(not c["out"]["silent"] for c in LEVELS) > 300


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == {"np": 90, "level": 963, "job": 154}
    # what the Python app did with each run: ran, raised (a name that is no method, a size that is no number),
    # or was not run because the native code refuses it (no samples in a window or a hop, a start before the file)
    assert Counter(c["python"] for c in JOBS) == {"ran": 119, "KeyError": 9, "not run": 21, "ValueError": 3, "OverflowError": 2}
    ran = [c for c in JOBS if c["python"] == "ran"]
    assert sum(len(r) for c in ran for r in c["out"]["results"]) == 6660
    # one method and several; every method chosen by name; the fall back when none is switched on
    assert sum(c["multi"] for c in ran) == 29 and sum(not c["multi"] for c in ran) == 90
    assert {c["out"]["selected"] for c in ran} == {
        "Standard Correlation (SCC)", "Phase Correlation (GCC-PHAT)", "Onset Detection", "GCC-SCOT", "Whitened Cross-Correlation",
        "Spectrogram Correlation"}
    assert max(len(c["out"]["methods"]) for c in ran) == 6
    lines = [line for c in ran for line in c["out"]["log"]]
    assert sum(line == "[MULTI-CORRELATION] No methods enabled, falling back to single method" for line in lines) == 2
    assert sum(line.endswith(": NO ACCEPTED WINDOWS") for line in lines) >= 5
    assert sum(" median | std=" in line for line in lines) > 50
    assert {c["out"].get("scc_peak_fit") for c in ran} == {True, False, None}
    # runs with no window, one window, silence skipped, everything silent
    counts = [(len(c["out"]["results"][0]), c["out"]["log"]) for c in ran]
    assert sum(n == 0 for n, _ in counts) >= 10 and sum(n == 1 for n, _ in counts) >= 3
    assert sum(any(" active + 0 silence" not in line and "  Done: " in line for line in log) for _, log in counts) >= 15
    assert sum(any(line.startswith("  Done: 0 active + 26 silence") for line in log) for _, log in counts) >= 2
    # the progress line, at several places and speeds
    assert sum(c["progress_done"] is not None for c in ran) == 12
    assert {c["progress_done"] for c in ran} == {None, 1, 4, 11, 26}
    # delays on an exact half (rounded to the even number), confidences on the threshold and not a number
    rows = [row for c in ran for r in c["out"]["results"] for row in r]
    halves = [row for row in rows if abs(number(row[1])) % 1 == 0.5]
    assert len(halves) > 500 and all(row[0] % 2 == 0 for row in halves)
    assert sum(number(row[2]) != number(row[2]) and not row[4] for row in rows) > 300
    at_threshold = [(c, row) for c in ran for r in c["out"]["results"] for row in r if number(row[2]) == number(c["min_match"])]
    assert len(at_threshold) > 300 and all(row[4] for _, row in at_threshold)
    # windows and hops whose sample count is an exact half; numbers the log writes in each of Python's forms
    assert any("Window: 2.5s" in line for line in lines) and any("Window: 0.0125s, Hop: 0.0075s" in line for line in lines)
    assert any("Hop: 3.3s" in line for line in lines) and any("Window: 123456789.125s" in line for line in lines)
