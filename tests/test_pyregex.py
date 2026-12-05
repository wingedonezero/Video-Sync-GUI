"""Regular expressions written for Python, run natively (src/ocr/pyregex.h),
against Python's "re" and the package "regex" themselves; and the letters,
capitals and spaces of src/base/pytext.h against str.

tests/data/pyregex.json (made by tests/reference/gen_pyregex.py) holds, for
several hundred patterns in each of the two modules: whether the module takes
the pattern, and on 78 texts every match's place, whether there is a match,
where a match at the start ends, and the text with a replacement put in.
Then, for patterns one character wide, every character there is that they
match (\\w, \\d, \\s, lists, ignored case over ranges, every general
category by \\p), and for every character that has to do with case which
others it matches when case is ignored.

What the test holds the native code to:
  * a pattern Python takes gives the same answers on every text;
  * unless the reference marks it "not carried over": then it is refused
    as that, and as nothing else;
  * a pattern Python refuses is refused (as invalid or as not carried
    over), never run;
  * a pattern refused as invalid is one Python refuses."""

import hashlib
import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT

DATA = Path(__file__).parent / "data" / "pyregex.json"
REFERENCE = json.loads(DATA.read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
TEXTS = REFERENCE["texts"]


def digest(pairs) -> list:
    text = ";".join(f"{a:x}-{b:x}" for a, b in pairs)
    return [len(pairs), hashlib.sha256(text.encode()).hexdigest(), [list(p) for p in pairs[:4]]]


def short_digest(value) -> str:
    return hashlib.sha256(json.dumps(value, ensure_ascii=False, sort_keys=True).encode("utf-8")).hexdigest()[:8]


@pytest.fixture(scope="module")
def native():
    out = subprocess.run([str(VSG_UNIT), "pyregex", str(DATA)], capture_output=True, text=True, timeout=1800)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    return results


def of_kind(native, kind):
    return [(case, got) for case, got in zip(CASES, native) if case["kind"] == kind]


def test_the_reference_is_whole():
    kinds = {k: sum(c["kind"] == k for c in CASES) for k in ("match", "members", "fold", "pytext")}
    assert kinds == {"match": 657, "members": 176, "fold": 2, "pytext": 1}
    status = {s: sum(c["kind"] == "match" and c["expected"]["status"] == s for c in CASES) for s in ("ok", "invalid", "not_carried")}
    assert status == {"ok": 496, "invalid": 103, "not_carried": 58}
    assert {c["dialect"] for c in CASES if c["kind"] == "match"} == {"re", "regex"}
    # the two modules do not agree on what a word's character, a digit and a space are: the reference holds each one's own
    members = {(c["dialect"], c["pattern"]): c["expected"][1] for c in CASES if c["kind"] == "members"}
    for pattern in (r"\w", r"\d", r"\s"):
        assert members[("re", pattern)] != members[("regex", pattern)]
    # nor on which characters are one letter in two cases
    fold = {c["dialect"]: c["expected"] for c in CASES if c["kind"] == "fold"}
    assert fold["re"][0] == 2990 and fold["regex"][0] == 3094


def test_patterns_are_taken_and_refused_as_python_does(native):
    wrong = []
    for case, got in of_kind(native, "match"):
        expected, name = case["expected"]["status"], f"{case['dialect']} {case['pattern']!r}"
        if expected == "invalid":
            if got["status"] not in ("invalid", "not_carried"):
                wrong.append(f"{name}: Python refuses it, native {got['status']}")
        elif got["status"] != expected:
            wrong.append(f"{name}: expected {expected}, native {got['status']} ({got.get('why', '')[-100:]})")
    assert not wrong, f"{len(wrong)} patterns: " + "; ".join(wrong[:8])


def test_matches_and_replacements_equal_pythons(native):
    wrong, compared = [], 0
    for case, got in of_kind(native, "match"):
        if case["expected"]["status"] != "ok" or got["status"] != "ok":
            continue
        name = f"{case['dialect']} {case['pattern']!r} -> {case['replacement']!r}"
        if got["groups"] != case["expected"]["groups"]:
            wrong.append(f"{name}: {got['groups']} groups, Python {case['expected']['groups']}")
        for text, expected, one in zip(TEXTS, case["expected"]["texts"], got["texts"], strict=True):
            compared += 1
            if short_digest(one) != expected:
                wrong.append(f"{name} on {text!r}: native {one}")
    assert compared == 496 * len(TEXTS)
    assert not wrong, f"{len(wrong)} of {compared} differ: " + "; ".join(wrong[:6])


def test_every_character_a_pattern_matches(native):
    wrong = []
    for case, got in of_kind(native, "members"):
        name = f"{case['dialect']} {case['pattern']!r}"
        if got.get("status") != "ok":
            wrong.append(f"{name}: native {got.get('status')} ({got.get('why', '')[-100:]})")
        elif digest(got["ranges"]) != case["expected"]:
            wrong.append(f"{name}: native {len(got['ranges'])} runs of characters, Python {case['expected'][0]}")
    assert not wrong, f"{len(wrong)} patterns: " + "; ".join(wrong[:8])


def test_ignored_case_pairs_the_characters_python_pairs(native):
    for case, got in of_kind(native, "fold"):
        assert got.get("status") == "ok", got
        assert digest(got["pairs"]) == case["expected"], f"{case['dialect']}: native {len(got['pairs'])} pairs, Python {case['expected'][0]}"


def test_letters_capitals_and_spaces(native):
    (case, got), = of_kind(native, "pytext")
    for key in ("alpha", "upper", "not_upper_after_capital", "space"):
        assert digest(got[key]) == case["expected"][key], key
    assert got["texts"] == case["expected"]["texts"]
