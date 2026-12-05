"""The OCR folder's files read (src/ocr/dictionaries.h: the replacement
rules, the user's word lists; subtitle_edit.h: Subtitle Edit's lists;
word_lists.h: the lists set up, and which words are known, protected, or
good results of a fix) against the Python app's dictionaries.py,
subtitle_edit.py and word_lists.py, on the folders of tests/data/ocr_dicts/
(made by tests/reference/gen_ocr_dicts.py, which also wrote what the Python
code makes of them to tests/data/ocr_dicts.json).

Compared for every folder: the rules; the user's words and names; the files
made when they are missing; Subtitle Edit's files by kind and everything
read from them; the word lists with their settings and words; and for 63
words whether each is known (and by which list), protected, and a good fix
result, with the counts kept for the log.

The answers with the machine's spell checker are compared only where its
dictionaries are the ones the reference was made with."""

import json
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT
from test_ocr_tools import same_dictionaries

FOLDERS = Path(__file__).parent / "data" / "ocr_dicts"
REFERENCE = json.loads((Path(__file__).parent / "data" / "ocr_dicts.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
SAME_DICTIONARIES = same_dictionaries(REFERENCE["machine"])


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    work = tmp_path_factory.mktemp("ocr_dicts")
    folders = []
    for case in CASES:
        shutil.copytree(FOLDERS / case["folder"], work / case["folder"])  # reading a folder makes its missing files
        folders.append({"path": str(work / case["folder"]), "machine": "machine" in case["expected"]})
    (work / "request.json").write_text(json.dumps({"words": REFERENCE["words"], "folders": folders}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "ocr-dicts", str(work / "request.json")], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    return results


def test_the_reference_is_whole():
    assert [c["folder"] for c in CASES] == ["usual", "configured", "broken", "odd_json", "rules_not_a_list", "empty"]
    usual = CASES[0]["expected"]
    assert len(usual["rules"]) == 9 and usual["se"]["replacement_count"] == 18 and len(usual["plain"]["lists"]) == 8
    assert sorted(CASES[5]["expected"]["made"]) == ["names.txt", "replacements.json", "user_dictionary.txt"]
    asked = [a for c in CASES for a in c["expected"]["plain"]["asked"]]
    assert {a[2] for a in asked} >= {None, "User Dictionary", "Names", "SE Names", "Romaji", "Compound"}
    # known but not protected, protected but not known, known but no good fix result: each is met
    assert any(a[1] and not a[4] for a in asked) and any(a[4] and not a[1] for a in asked) and any(a[1] and not a[5] for a in asked)
    # the broken folder's long list keeps exactly what stands before the piece with the bad byte
    romaji = next(l for l in CASES[2]["expected"]["plain"]["lists"] if l[0] == "Romaji")
    assert romaji[8][0] == 16384 // 10


@pytest.mark.parametrize("index", range(len(CASES)), ids=[c["folder"] for c in CASES])
def test_a_folder_is_read_as_the_python_app_reads_it(native, index):
    got, want = native[index], CASES[index]["expected"]
    for key in ("rules", "user_words", "names", "made", "se_files"):
        assert got[key] == want[key], key
    for key in want["se"]:
        assert got["se"][key] == want["se"][key], f"se.{key}"
    for key in ("lists", "summary", "asked", "stats"):
        assert got["plain"][key] == want["plain"][key], f"plain.{key}"


@pytest.mark.skipif(not SAME_DICTIONARIES, reason="this machine's spell-check dictionaries are not the ones the reference was made with")
@pytest.mark.parametrize("index", [i for i, c in enumerate(CASES) if "machine" in c["expected"]], ids=[c["folder"] for c in CASES if "machine" in c["expected"]])
def test_with_the_machines_spell_checker(native, index):
    got, want = native[index]["machine"], CASES[index]["expected"]["machine"]
    for key in ("lists", "summary", "asked", "protection_languages", "stats"):
        assert got[key] == want[key], key
    # the spell checker and the other languages do vouch for words here
    assert {a[2] for a in want["asked"]} >= {"System Dictionary", "Foreign Language"} or index != 0
