"""Python's str.lower() (py::lower in src/base/pytext.h) against Python:
every character there is lowered on its own, and texts where a capital
sigma's lower case depends on what stands around it. The reference is
tests/data/pytext_lower.json (tests/reference/gen_pytext_lower.py); the
character tables come from tests/reference/gen_pytables.py."""

import json
import subprocess
from pathlib import Path

from helpers import VSG_UNIT

DATA = Path(__file__).parent / "data" / "pytext_lower.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "pytext", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES) == 633
    wrong = [(c.get("in"), mine, c["out"]) for c, mine in zip(CASES, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} differ: {wrong[:5]}"
    # the reference does hold both forms of the sigma
    lowered = [bytes.fromhex(c["out"]).decode("utf-8") for c in CASES[1:]]
    assert sum("ς" in t for t in lowered) > 50 and sum("σ" in t for t in lowered) > 50
