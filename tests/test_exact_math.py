"""The correctly rounded maths functions (src/base/crmath.h, CORE-MATH)
against the true values.

tests/data/exact_math.json holds values and, for each, the true result worked
out to 400 bits and rounded once to the nearest double (written by
tests/reference/gen_exact_math.py). It is not what Python or the system's
maths library gives: for these functions neither is always right in the last
digit, and the file's "hard" values are ones the generating machine's system
library got wrong. vsg-unit runs the native functions on the same values."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "exact_math.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
CASES = LOADED["cases"]


def test_every_result_is_the_nearest_double_to_the_true_value():
    out = subprocess.run([str(VSG_UNIT), "crmath", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    results = out.stdout.split()
    assert len(results) == len(CASES)
    wrong = [f'{c["f"]}({c["x"]}{", " + c["y"] if "y" in c else ""}): ours {mine}, true {c["out"]}'
             for c, mine in zip(CASES, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:12])


def test_the_values_include_ones_a_system_library_gets_wrong():
    per_function = Counter(c["f"] for c in CASES)
    assert set(per_function) == {"sin", "cos", "tan", "exp", "log", "log10", "atan", "hypot", "pow"}
    assert min(per_function.values()) >= 1500
    hard = Counter(c["f"] for c in CASES if c.get("hard"))
    for name in ("sin", "cos", "tan", "exp", "log", "log10", "atan", "pow"):
        assert hard[name] >= 30 and hard[name] == LOADED["hard"][name], name
    assert sum(1 for c in CASES if c["out"] == "nan") >= 10
