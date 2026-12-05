"""The band-pass filter (src/analysis/filtering.h) against exact values.

tests/data/filters.json (written by tests/reference/gen_filters.py) holds,
for many settings, the coefficients scipy's own sequence of steps gives when
every maths function on the way is correctly rounded, the filtered samples
of made-up signals, and what the Python app's apply_bandpass returns and
logs. scipy's own coefficients are not the reference: they depend on the
CPU. vsg-unit runs the native code on the same settings and samples."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "filters.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
CASES = LOADED["cases"]


def test_same_as_the_exact_design():
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        if mine != case["out"]:
            what = {k: v for k, v in case.items() if k != "out"}
            if case["op"] == "butter" and "b" in mine and "b" in case["out"]:
                n = sum(x != y for x, y in zip(mine["b"] + mine["a"], case["out"]["b"] + case["out"]["a"]))
                wrong.append(f"{what}: {n} of {len(mine['b']) + len(mine['a'])} coefficients differ")
            else:
                wrong.append(f"{what}:\n    ours     {str(mine)[:300]}\n    expected {str(case['out'])[:300]}")
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:10])


def test_every_rule_has_cases():
    by_op = Counter(c["op"] for c in CASES)
    assert by_op["butter"] > 400 and by_op["lfilter"] >= 20 and by_op["apply"] >= 12
    assert by_op["firwin"] > 150 and by_op["fir"] >= 7 and by_op["apply_lowpass"] >= 12
    # the filter chosen by settings: each kind, switched off, a name that is none, and a refusal of each filter
    chosen = [c for c in CASES if c["op"] == "apply_filtering"]
    assert len(chosen) == 12 and {c["method"] for c in chosen} >= {"None", "", "Low-Pass Filter", "Dialogue Band-Pass Filter"}
    assert sum(any("FILTER WARNING" in line for line in c["out"][1]) for c in chosen) == 2
    assert sum(c["out"][1] == [] for c in chosen) == 5
    low_refused = {c["out"]["error"] for c in CASES if c["op"] == "firwin" and isinstance(c["out"], dict)}
    assert low_refused == {"Invalid cutoff frequency: frequencies must be greater than 0 and less than fs/2.",
                           "Parameter Nx=0 is not a positive integer", "Parameter Nx=-5 is not a positive integer"}
    low_logged = [line for c in CASES if c["op"] == "apply_lowpass" for line in c["out"][1]]
    for why in ("Parameter Nx=", "v cannot be empty", "float division by zero", "Invalid cutoff frequency"):
        assert any(f"Low-pass filter failed ({why}" in line for line in low_logged), why
    # scipy's own low-pass on the generating machine: nearly always the same taps, and the same 32-bit samples
    taps_same, taps_checked, samples_differ, samples_checked = LOADED["scipy_lowpass"]
    assert 0.9 * taps_checked < taps_same <= taps_checked and samples_differ == 0 and samples_checked > 10000
    refused = {c["out"]["error"] for c in CASES if c["op"] == "butter" and "error" in c["out"]}
    assert refused == {"filter critical frequencies must be greater than 0", "Wn[0] must be less than Wn[1]",
                       "Filter order must be a nonnegative integer", "Digital filter critical frequencies must be 0 < Wn < 1"}
    orders = {c["order"] for c in CASES if c["op"] == "butter" and "b" in c["out"]}
    assert orders >= set(range(0, 13))
    logged = [line for c in CASES if c["op"] == "apply" for line in c["out"][1]]
    assert sum(1 for line in logged if line.startswith("[FILTER WARNING] Band-pass filter failed (")) >= 6
    assert any("float division by zero" in line for line in logged)
    # scipy on the generating machine agreed with the exact design on most settings, and not on all
    same, checked = LOADED["scipy_same"]
    assert 0.5 * checked < same < checked
