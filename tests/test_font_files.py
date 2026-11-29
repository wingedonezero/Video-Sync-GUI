"""A font file's widths and names, and the file of a font by its name
(src/subtitles/font_file.h), against the Python app's readers
(line_fit.load_font_widths, font_manager.FontInfo, line_fit.find_font_file,
which use the fontTools package), on the small fonts of tests/data/fonts/
(made by tests/reference/gen_font_files.py, which also wrote what the
Python readers make of them to tests/data/font_files.json).

Compared for every font: its four names and whether they could be read, and
its widths (every character's, and the height units), or that it cannot be
used for measuring. Three fonts are read differently on purpose; both
answers are checked.

That real font files read the same (2,827 of them) is recorded in
docs/plans/native-rewrite.md; that script is outside the repo."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT

FONTS = Path(__file__).parent / "data" / "fonts"
DATA = json.loads((Path(__file__).parent / "data" / "font_files.json").read_text(encoding="utf-8"))
CASES, KNOWN, FIND = DATA["cases"], DATA["known_differences"], DATA["find"]


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    request = tmp_path_factory.mktemp("font_files") / "request.json"
    files = [c["file"] for c in CASES] + [k["file"] for k in KNOWN]
    request.write_text(json.dumps({"files": [str(FONTS / f) for f in files], "full": True, "find": [[name, str(FONTS / "find")] for name, _ in FIND],
                                   "scan": [str(FONTS / "find"), str(FONTS / "nowhere")]}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "font-files", str(request)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    lines = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(lines) == len(files) + 1
    return dict(zip(files, lines)), lines[-1]


def widths_of(line: dict):
    w = line["widths"]
    return None if w is None else {"height_units": w["height_units"], "advances": w["advances"]}


def test_the_reference_is_whole():
    assert len(CASES) == 74 and len(KNOWN) == 3 and len(FIND) == 9
    usable = [c for c in CASES if c["expected"]["widths"] is not None]
    assert len(usable) == 48 and sum(not c["expected"]["names"][4] for c in CASES) == 9
    assert {w["height_units"] for w in (c["expected"]["widths"] for c in usable)} == {800, 1000, 1200}
    assert any(code > 0xFFFF for c in usable for code, _ in c["expected"]["widths"]["advances"])


@pytest.mark.parametrize("case", CASES, ids=[c["file"] for c in CASES])
def test_a_font_is_read_as_the_python_app_reads_it(native, case):
    fonts, _ = native
    got, want = fonts[case["file"]], case["expected"]
    assert got["names"] == want["names"]
    assert widths_of(got) == want["widths"]


def test_what_is_read_differently_on_purpose(native):
    fonts, _ = native
    python = {k["file"]: k["python"] for k in KNOWN}
    # a WOFF file: fontTools unpacks it; here it is a file that cannot be read
    assert python["basic.woff"]["names"][4] and python["basic.woff"]["widths"] is not None
    assert fonts["basic.woff"]["names"] == ["basic", "", "basic", "", False] and fonts["basic.woff"]["widths"] is None
    # a name in the old Mac Japanese encoding: passed over for the next record
    assert python["names_mac_japanese_first.ttf"]["names"][0] == "日本語"
    assert fonts["names_mac_japanese_first.ttf"]["names"][0] == "Windows Name"
    assert widths_of(fonts["names_mac_japanese_first.ttf"]) == python["names_mac_japanese_first.ttf"]["widths"]
    # a character map of format 2
    assert python["map_format_2.ttf"]["widths"] is not None and fonts["map_format_2.ttf"]["widths"] is None
    assert fonts["map_format_2.ttf"]["names"] == python["map_format_2.ttf"]["names"]


def test_the_name_libass_knows_a_font_by(native):
    fonts, _ = native
    assert fonts["basic.ttf"]["libass_name"] == "Test Sans"            # the full name says no more than the family's
    assert fonts["medium.ttf"]["libass_name"] == "Test Sans Medium"
    assert fonts["full_is_family.ttf"]["libass_name"] == "Test Sans"
    assert fonts["text.ttf"]["libass_name"] == "text"                  # a file that is no font goes by its file name


def test_a_font_is_found_by_its_name(native):
    _, last = native
    folder = str(FONTS / "find") + "/"
    found = [None if path is None else path.removeprefix(folder) for path in last["find"]]
    for (name, python), ours in zip(FIND, found):
        if name == "Find Twin":
            # two files are called that: the Python app takes whichever the file system lists first, here it is the first in path order
            assert python in ("twin_a.ttf", "sub/twin_b.ttf") and ours == "sub/twin_b.ttf"
        else:
            assert ours == python, name
    assert [path.removeprefix(folder) for path in last["scan"][0]] == ["alpha.ttf", "broken.ttf", "sub/beta.TTF", "sub/deeper/gamma.otf", "sub/twin_b.ttf", "twin_a.ttf"]
    assert last["scan"][1] == []  # a folder that is not there
