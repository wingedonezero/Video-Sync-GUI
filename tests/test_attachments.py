"""Which font files a job attaches to its output, and under which names
(src/mux/attachments.h). The rules are the app's own (the Python job
attaches every file as it was taken out, under its work-folder name, and
the same font twice when two places have it), by the maintainer's word of
2026-12-04:

  1. a font is attached under the name it had where it came from;
  2. a file that is byte for byte one already taken is left out;
  3. two files of one name that differ are both kept, the later one with
     where it came from in its name;
  4. two files that differ and say they are the same font are both kept
     too, and the pair is handed on (the final audit warns of it).

Here the rules on plain data. A whole job with such fonts, and what the
final audit says of it, is in tests/test_merge.py.
"""

import json
import subprocess

import pytest

from helpers import VSG_UNIT


def font(name, source="Source 1", sha="", size=1000, faces=(), shown=""):
    return {"name": name, "source": source, "sha256": sha, "bytes": size, "faces": list(faces), "font": shown}


A, B, C = "a" * 64, "b" * 64, "c" * 64
ARIAL, ARIAL_BOLD = "arial|regular", "arial|bold"

CASES = {
    "nothing to attach": ([], {"attached": [], "same_font": [], "log": []}),
    "three fonts: each under its own name, in their order": (
        [font("One.ttf", sha=A), font("Two.otf", "Source 2", B), font("three.TTC", "the replacement fonts", C)],
        {"attached": [[0, "One.ttf"], [1, "Two.otf"], [2, "three.TTC"]], "same_font": [], "log": []}),
    "the same file from two sources, under one name and under another: once": (
        [font("Arial.ttf", sha=A), font("Arial.ttf", "Source 2", A), font("Renamed.ttf", "Source 3", A), font("Other.ttf", "Source 2", B)],
        {"attached": [[0, "Arial.ttf"], [3, "Other.ttf"]], "same_font": [],
         "log": ["[Attachments] 'Arial.ttf' of Source 2 is the same file as 'Arial.ttf' of Source 1: attached once.",
                 "[Attachments] 'Renamed.ttf' of Source 3 is the same file as 'Arial.ttf' of Source 1: attached once."]}),
    "one name, files that differ: both, the later with its source in its name": (
        [font("Arial.ttf", sha=A), font("Arial.ttf", "Source 2", B), font("arial.TTF", "Source 2", C), font("Arial.ttf", "Source 2", "d" * 64)],
        {"attached": [[0, "Arial.ttf"], [1, "Arial (Source 2).ttf"], [2, "arial (Source 2, 2).TTF"], [3, "Arial (Source 2, 3).ttf"]], "same_font": [],
         "log": ["[Attachments] Another file is called 'Arial.ttf' too: the one of Source 2 is attached as 'Arial (Source 2).ttf'.",
                 "[Attachments] Another file is called 'arial.TTF' too: the one of Source 2 is attached as 'arial (Source 2, 2).TTF'.",
                 "[Attachments] Another file is called 'Arial.ttf' too: the one of Source 2 is attached as 'Arial (Source 2, 3).ttf'."]}),
    "a name without an ending, and one that is only an ending": (
        [font("FONT", sha=A), font("FONT", "Source 2", B), font(".ttf", sha=C), font(".ttf", "Source 2", "d" * 64)],
        {"attached": [[0, "FONT"], [1, "FONT (Source 2)"], [2, ".ttf"], [3, ".ttf (Source 2)"]], "same_font": [],
         "log": ["[Attachments] Another file is called 'FONT' too: the one of Source 2 is attached as 'FONT (Source 2)'.",
                 "[Attachments] Another file is called '.ttf' too: the one of Source 2 is attached as '.ttf (Source 2)'."]}),
    "the same font in files that differ: both kept, and the pair handed on": (
        [font("Arial.ttf", sha=A, size=34000, faces=[ARIAL], shown="Arial Regular"), font("ArialBd.ttf", sha=B, faces=[ARIAL_BOLD], shown="Arial Bold"),
         font("arial_subset.ttf", "Source 2", C, 12000, [ARIAL], "Arial Regular")],
        {"attached": [[0, "Arial.ttf"], [1, "ArialBd.ttf"], [2, "arial_subset.ttf"]],
         "same_font": [["Arial Regular", "Arial.ttf", "Source 1", 34000, "arial_subset.ttf", "Source 2", 12000]],
         "log": ["[Attachments] WARNING: 'Arial.ttf' of Source 1 and 'arial_subset.ttf' of Source 2 are both the font 'Arial Regular', in files that "
                 "differ (34000 and 12000 bytes). Both are attached."]}),
    "the same font under the same name: the later one renamed, and the pair names it so": (
        [font("Arial.ttf", sha=A, size=34000, faces=[ARIAL], shown="Arial Regular"), font("Arial.ttf", "Source 2", B, 34100, [ARIAL], "Arial Regular")],
        {"attached": [[0, "Arial.ttf"], [1, "Arial (Source 2).ttf"]],
         "same_font": [["Arial Regular", "Arial.ttf", "Source 1", 34000, "Arial (Source 2).ttf", "Source 2", 34100]],
         "log": ["[Attachments] Another file is called 'Arial.ttf' too: the one of Source 2 is attached as 'Arial (Source 2).ttf'.",
                 "[Attachments] WARNING: 'Arial.ttf' of Source 1 and 'Arial (Source 2).ttf' of Source 2 are both the font 'Arial Regular', in files "
                 "that differ (34000 and 34100 bytes). Both are attached."]}),
    "three files of one font: every pair": (
        [font("a.ttf", sha=A, faces=[ARIAL], shown="Arial Regular"), font("b.ttf", sha=B, faces=[ARIAL], shown="Arial Regular"),
         font("c.ttf", sha=C, faces=[ARIAL], shown="Arial Regular")],
        {"attached": [[0, "a.ttf"], [1, "b.ttf"], [2, "c.ttf"]],
         "same_font": [["Arial Regular", "a.ttf", "Source 1", 1000, "b.ttf", "Source 1", 1000], ["Arial Regular", "a.ttf", "Source 1", 1000, "c.ttf", "Source 1", 1000],
                       ["Arial Regular", "b.ttf", "Source 1", 1000, "c.ttf", "Source 1", 1000]], "log": 3}),
    "a collection that holds a font another file has too": (
        [font("fonts.ttc", sha=A, faces=[ARIAL, ARIAL_BOLD], shown="Arial Regular"), font("bold.ttf", "Source 2", B, faces=[ARIAL_BOLD], shown="Arial Bold")],
        {"attached": [[0, "fonts.ttc"], [1, "bold.ttf"]], "same_font": [["Arial Regular", "fonts.ttc", "Source 1", 1000, "bold.ttf", "Source 2", 1000]], "log": 1}),
    "the same file is left out before its font is looked at: no pair with itself": (
        [font("Arial.ttf", sha=A, faces=[ARIAL], shown="Arial Regular"), font("Copy.ttf", "Source 2", A, faces=[ARIAL], shown="Arial Regular")],
        {"attached": [[0, "Arial.ttf"]], "same_font": [], "log": 1}),
    "files that could not be read: never the same file as another, never the same font": (
        [font("a.ttf"), font("b.ttf"), font("a.ttf", "Source 2")],
        {"attached": [[0, "a.ttf"], [1, "b.ttf"], [2, "a (Source 2).ttf"]], "same_font": [], "log": 1}),
}


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    request = tmp_path_factory.mktemp("attachments") / "cases.json"
    request.write_text(json.dumps({"cases": [given for given, _ in CASES.values()]}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "attachment-plan", str(request)], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr[-3000:]
    return dict(zip(CASES, (json.loads(line) for line in out.stdout.split("\n") if line), strict=True))


@pytest.mark.parametrize("name", list(CASES))
def test_which_fonts_are_attached_and_under_which_names(native, name):
    want, got = CASES[name][1], native[name]
    assert got["attached"] == want["attached"] and got["same_font"] == want["same_font"]
    assert got["log"] == want["log"] if isinstance(want["log"], list) else len(got["log"]) == want["log"]
