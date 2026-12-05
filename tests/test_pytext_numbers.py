"""Python's number and text rules as the subtitle reader needs them (the
additions to src/base/pytext.h: float(), int() with digits of any script,
str.isdigit(), str.splitlines(), str.lower() compared with ASCII text),
against Python itself.

tests/data/pytext_numbers.json is written by
tests/reference/gen_pytext_numbers.py. Which characters are digits comes
from tables made from Python (tests/reference/gen_pytables.py writes
src/base/pytables.inc); the "digits_each" case checks every character there
is."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "pytext_numbers.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "pytext", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)

    def shown(c):
        text = bytes.fromhex(c["in"]) if "in" in c else b""
        return f'{c["op"]}({text!r}, {c.get("arg")!r})'

    wrong = [f"{shown(c)}: ours {mine!r}, Python {c['out']!r}" for c, mine in zip(CASES, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:12])


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == {"to_float": 394, "to_int": 28, "is_digit": 28, "digits_each": 1, "lower_equals": 556,
                                               "lower_startswith": 556, "splitlines": 22}
    floats = [c for c in CASES if c["op"] == "to_float"]
    assert sum(c["out"] is None for c in floats) > 100 and sum(c["out"] is not None for c in floats) > 100
    lowers = [c for c in CASES if c["op"] == "lower_equals"]
    # the Kelvin sign is the one character outside ASCII whose lower case is an ASCII letter
    kelvin = [c for c in lowers if "K" in bytes.fromhex(c["in"]).decode()]
    assert kelvin and any(c["out"] for c in kelvin) and any(c["out"] for c in lowers) and not all(c["out"] for c in lowers)
