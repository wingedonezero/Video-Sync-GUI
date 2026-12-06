"""The delay selection (src/analysis/delay_selection.h) against the Python app.

tests/data/delay_selection.json holds made-up correlation runs and what the
Python app chooses from each in every mode (written by
tests/reference/gen_delay_selection.py): the rounded delay, the raw delay to
the last bit, the method's name, the counts, and every log line. vsg-unit
runs the native code on the same runs. What is chosen is the Python app's;
the lines that say how are this app's own (helpers.is_selection_line): they
are set aside on both sides, and checked for what they count."""

import json
import subprocess
from collections import Counter

import re

from helpers import ROOT, VSG_UNIT, without_own_lines

DATA = ROOT / "tests" / "data" / "delay_selection.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]

ERROR, WARNING, INFO = 0, 1, 3  # LogLevel in src/base/log.h
TOO_FEW_WINDOWS, SELECTION_FALLBACK = 700, 701


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        marks = mine.pop() if case["op"] == "calculate" else None
        own = [line for line in mine[-1] if line not in without_own_lines(mine[-1])]
        for line in own:
            # a group's make-up adds up to the group
            said = re.search(r"Result: (\d+) (?:of \d+ accepted )?windows within 1 ms of [^(]*\(((?:\d+ at [-+]\d+ms(?:, )?)+)\)", line)
            if said:
                assert sum(int(n) for n in re.findall(r"(\d+) at ", said.group(2))) == int(said.group(1)), line
        # each of them once
        assert len(own) == len(set(own)), own
        if without_own_lines(mine) != without_own_lines(case["out"]):
            what = {k: v for k, v in case.items() if k != "out"}
            wrong.append(f"{what}:\n    ours   {str(mine)[:700]}\n    Python {str(case['out'])[:700]}")
        elif marks is not None:
            # a line's level and number go by what the line is
            for text, (level, code) in zip(mine[1], marks):
                want = (ERROR, TOO_FEW_WINDOWS) if text.startswith("[ERROR]") else \
                    (WARNING, SELECTION_FALLBACK) if text.startswith("[WARNING]") else (INFO, 0)
                assert (level, code) == want, text
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:8])


def test_every_rule_has_cases():
    chosen = Counter(c["out"][0][2] if c["out"][0] else "none" for c in CASES if c["op"] == "calculate")
    assert set(chosen) == {"none", "mode", "mode (clustered)", "early cluster", "first stable", "average",
                           "mode clustered (first stable fallback)", "mode clustered (early cluster fallback)"}
    assert min(chosen.values()) >= 10
    lines = [line for c in CASES for line in c["out"][-1]]
    for start in ("[ERROR] Analysis failed: Only", "[First Stable] No dominant delay", "[First Stable] Dominant delay",
                  "[Early Cluster] Found", "[Early Cluster] No cluster met minimum presence",
                  "[WARNING] No stable early region found", "[WARNING] No qualifying early cluster found",
                  "[Delay Selection] Average of", "[Delay Selection] Mode (Clustered): most common",
                  "[Delay Selection] Mode (Most Common):"):
        assert sum(1 for line in lines if line.startswith(start)) >= 10, start
    # a raw delay that rounds to a different whole millisecond than the most common rounded one
    assert sum(1 for c in CASES if c["op"] == "first_stable" and c["out"][1] is not None) > 100
    assert sum(1 for c in CASES if c["op"] == "first_stable" and c["out"][1] is None) > 100
