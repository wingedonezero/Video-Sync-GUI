"""The fix-ups (src/ocr/postprocess.h and se_corrector.h: what is done to a
line after the OCR model has read it) against the Python app's
postprocess.py and subtitle_edit.py, on the folders of
tests/data/ocr_fixups/ (made by tests/reference/gen_ocr_fixups.py, which
also wrote what the Python code makes of each line to
tests/data/ocr_fixups.json).

Compared for every line of every run: the text it becomes, the fixes counted
(by name, in the order they were first made), the unknown words (as a set:
Python's order is that of a set), whether the line counts as changed, and
that a line on which the Python code raises fails natively too. Per run:
whether there is a spell checker and a Subtitle Edit corrector, the words
the word lists counted as unknown and how many they vouched for, and the
files made in the folder.

The runs with the machine's spell checker are compared only where its
dictionaries are the ones the reference was made with."""

import json
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT
from test_ocr_tools import same_dictionaries

FOLDERS = Path(__file__).parent / "data" / "ocr_fixups"
REFERENCE = json.loads((Path(__file__).parent / "data" / "ocr_fixups.json").read_text(encoding="utf-8"))
RUNS = REFERENCE["runs"]
SAME_DICTIONARIES = same_dictionaries(REFERENCE["machine"])
INVALID, NOT_CARRIED = 853, 854  # src/base/msg.h: OcrPatternInvalid, OcrPatternNotCarried


def name_of(run) -> str:
    return f"{run['folder']} {'machine' if run['machine'] else 'plain'} {json.dumps(run['config'])}"


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    work = tmp_path_factory.mktemp("ocr_fixups")
    request, compared = [], []
    for number, run in enumerate(RUNS):
        if run["machine"] and not SAME_DICTIONARIES:
            continue
        folder = work / f"{number}_{run['folder']}"
        shutil.copytree(FOLDERS / run["folder"], folder)  # reading a folder makes its missing files
        request.append({"path": str(folder), "config": run["config"], "machine": run["machine"], "lines": run["lines"]})
        compared.append((run, folder))
    (work / "request.json").write_text(json.dumps({"runs": request}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "ocr-fixups", str(work / "request.json")], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(compared)
    return [(run, folder, got) for (run, folder), got in zip(compared, results)]


def test_the_reference_is_whole():
    assert len(RUNS) == 18 and [r["folder"] for r in RUNS].count("rules") == 14 and sum(r["machine"] for r in RUNS) == 6
    plain, machine = RUNS[0]["expected"]["lines"], RUNS[1]["expected"]["lines"]
    assert len(plain) == 91 and not RUNS[0]["expected"]["spell_checker"] and RUNS[1]["expected"]["spell_checker"]
    names = {name for line in plain + machine for name, _ in line["fixes"]}
    # every step leaves its mark somewhere: garbage, each kind of the user's rules, each kind of Subtitle Edit's
    for wanted in ("garbage line removed", "garbage prefix removed", "|'ve→I've", "vou→you", "teh→THE", "lf→If (word start)", "inq→ing (word end)", "in'→ing (word end)",
                   "regex:(?<!\\.)\\.\\.(?!\\.)", "rn→m (low conf)", "l→I (low conf)", "1→l (low conf)", "SE:whole_line: H ey. -> Hey.", "SE:begin_line: lt  -> It ",
                   "SE:end_line: ., -> .", "SE:partial_always: ,, -> ,", "SE:partial_word_always: ¸ -> ,", "SE:regex: ([a-z])\\.([A-Z])",
                   "SE:whole_word: tbe -> thee", "SE:partial_word: IVI -> M", "SE:word_split"):
        assert wanted in names, wanted
    # ... and the rules the Python app never applies are not among them
    assert not any(n.startswith("0→o") or n == "teh→the" or "partial_line:" in n or n.startswith(("x→y", "z+")) for n in names)
    # word by word fixing and splitting need the spell checker
    assert not any(n.startswith(("SE:whole_word", "SE:partial_word:", "SE:word_split")) for line in plain for n, _ in line["fixes"])
    no_se = next(r for r in RUNS if r["folder"] == "no_se")["expected"]
    assert [("error" in line) for line in no_se["lines"]] == [True, True, False, False, True, False, True, False, False, True]
    assert no_se["made"] == ["names.txt", "subtitleedit", "user_dictionary.txt"] and not no_se["se_corrector"]


def test_every_line_is_fixed_as_python_fixes_it(native):
    wrong, lines = [], 0
    for run, _, got in native:
        assert len(got["lines"]) == len(run["lines"])
        for (text, confidence), expected, one in zip(run["lines"], run["expected"]["lines"], got["lines"]):
            lines += 1
            where = f"{name_of(run)}: {text!r} at {confidence}"
            if "error" in expected or "error" in one:
                if ("error" in expected) != ("error" in one):
                    wrong.append(f"{where}: Python {expected}, native {one}")
                continue
            one = dict(one, unknown=sorted(one["unknown"]))
            if one != expected:
                wrong.append(f"{where}: Python {expected}, native {one}")
    assert lines == sum(len(run["lines"]) for run, _, _ in native)
    assert not wrong, f"{len(wrong)} of {lines} lines: " + "; ".join(wrong[:5])


def test_what_each_run_set_up(native):
    for run, folder, got in native:
        expected = run["expected"]
        assert got["spell_checker"] == expected["spell_checker"] and got["se_corrector"] == expected["se_corrector"], name_of(run)
        assert sorted(got["unknown_seen"]) == expected["unknown_seen"] and got["validated"] == expected["validated"], name_of(run)
        made = sorted(p.name for p in folder.iterdir() if not (FOLDERS / run["folder"] / p.name).exists())
        assert made == expected["made"], name_of(run)


def test_rules_that_cannot_be_used_are_left_out_with_their_number(native):
    for run, _, got in native:
        if run["folder"] != "rules":
            assert got["left_out"] == [], name_of(run)
        elif run["config"].get("enable_subtitle_edit", True):
            # the user's "(" and "\p{L}+qzqz" (not for Python's re) and "(?a)..." (not carried over), then Subtitle Edit's "(" and "\p{Latin}..."
            assert got["left_out"] == [INVALID, INVALID, NOT_CARRIED, INVALID, NOT_CARRIED], name_of(run)
        else:
            assert got["left_out"] == [INVALID, INVALID, NOT_CARRIED], name_of(run)
