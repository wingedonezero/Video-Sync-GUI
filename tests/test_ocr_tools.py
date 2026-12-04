"""Two tools of the OCR module against Python's own: the XML reader
(src/base/xml.h, on expat) against xml.etree.ElementTree, and the spell
checker (src/ocr/spell.h, on the host's enchant) against pyenchant. The
reference is tests/data/ocr_tools.json (tests/reference/gen_ocr_tools.py).

XML: every document must read as the same tree (names, attributes in order,
text), or fail with the same words.

Spelling: enchant's answers are the machine's (its checkers and their
dictionaries). The reference records which dictionaries it was made with;
on a machine with others those tests are skipped."""

import hashlib
import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT

DATA = Path(__file__).parent / "data" / "ocr_tools.json"
REFERENCE = json.loads(DATA.read_text(encoding="utf-8"))
XML = REFERENCE["xml"]


@pytest.fixture(scope="module")
def native():
    out = subprocess.run([str(VSG_UNIT), "ocr-tools", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    return json.loads(out.stdout)


def same_dictionaries(made: dict | None = None) -> bool:
    """Whether this machine's enchant has what a reference was made with."""
    made = made or REFERENCE["machine"]
    try:
        listed = subprocess.run(["enchant-lsmod-2", "-list-dicts"], capture_output=True, text=True, timeout=60).stdout
    except OSError:
        return False
    if hashlib.sha256(listed.encode()).hexdigest() != made["dictionaries_sha256"]:
        return False
    for name, digest in made["hunspell_files"].items():
        path = Path("/usr/share/hunspell") / name
        if (hashlib.sha256(path.read_bytes()).hexdigest() if path.exists() else None) != digest:
            return False
    return True


needs_same_dictionaries = pytest.mark.skipif(not same_dictionaries(), reason="this machine's spell-check dictionaries are not the ones the reference was made with")


def test_the_reference_is_whole():
    assert len(XML) == 40 and sum("error" in c["expected"] for c in XML) == 18
    assert sum(len(s["words"]) for s in REFERENCE["spell"]) == 52
    english = REFERENCE["spell"][0]["expected"]
    assert english["opened"] and True in english["before"] and False in english["before"]
    assert english["before"] != english["after"]  # words added for the session became known
    assert any(english["suggest"]) and not REFERENCE["spell"][2]["expected"]["opened"]


@pytest.mark.parametrize("index", range(len(XML)), ids=[c["name"] for c in XML])
def test_an_xml_document_reads_as_in_python(native, index):
    assert native["xml"][index] == XML[index]["expected"]


def test_an_encoding_expat_does_not_know(native):
    # Python lends expat one of its own codecs for windows-1252; here the file is refused
    assert "tree" in REFERENCE["xml_known_differences"][0]["python"]
    assert "error" in native["xml_known_differences"][0]


@needs_same_dictionaries
@pytest.mark.parametrize("index", range(len(REFERENCE["spell"])), ids=[s["language"] for s in REFERENCE["spell"]])
def test_enchant_answers_as_it_does_python(native, index):
    assert native["spell"][index] == REFERENCE["spell"][index]["expected"]


@needs_same_dictionaries
def test_which_languages_there_are(native):
    assert native["exists"] == REFERENCE["exists"]
