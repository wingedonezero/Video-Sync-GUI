"""Python's own text and number rules (src/base/pytext.h) against Python.

tests/data/pytext.json holds inputs and what Python itself gave for each
(written by tests/reference/gen_tools.py): round(), str.strip / split /
splitlines, decoding with errors="replace", shlex.quote, int(), pathlib,
int / int, repr() of a str, sum() of floats.
vsg-unit runs the native functions on the same inputs."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "pytext.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def text(hexed):
    return bytes.fromhex(hexed).decode("utf-8", errors="backslashreplace")


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "pytext", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr
    ours = [json.loads(line) for line in out.stdout.splitlines()]
    assert len(ours) == len(CASES)
    wrong = [(c, mine) for c, mine in zip(CASES, ours) if mine != c["out"]]
    shown = [f'{c["op"]}({text(c["in"]) if c["op"] != "round_half_even" and c["op"] != "decode_utf8_replace" else c["in"]!r}'
             f'{", " + repr(text(c["arg"])) if "arg" in c else ""}): ours {mine!r}, Python {c["out"]!r}'
             for c, mine in wrong[:15]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {
        "round_half_even", "is_blank", "strip", "rstrip", "rstrip_newlines", "split", "splitlines_keepends",
        "shell_quote", "universal_newlines", "decode_utf8_replace", "to_int", "capitalize_ascii", "upper_ascii",
        "lower_ascii", "path_str", "path_name", "path_stem", "path_with_suffix", "path_join", "int_true_divide", "repr_str", "repr_float", "round_digits", "sum"}
    assert counts["decode_utf8_replace"] > 1000 and counts["round_half_even"] > 200 and counts["repr_float"] > 300 and counts["round_digits"] > 300
