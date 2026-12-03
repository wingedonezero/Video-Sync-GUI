"""The style editor's rules without its window (src/subtitles/editor.h: the
editor's document; src/jobs/setup.h: what OK puts on a row, copy and paste
of style edits, the queue's checks of a configured job) against the Python
app's own code, on the cases of tests/data/editor_rules.json (made by
tests/reference/gen_editor_rules.py, which drives the Python editor's state
with its real Styles tab and Filtering tab, the set-up window's own
functions and the queue's own checks).

  * what the Styles tab's controls hold for a style;
  * editor sessions, step by step: the style changes, the font
    replacements, the filter and the lines it keeps after every step;
  * what OK puts on a row; "Copy Style Edits" and "Paste Style Edits";
  * the queue's checks: every issue in Python's words.

Then the same through the commands (`vsg edit-track --steps`,
`vsg edit-row --steps`, the set-up's steps `style-edits`,
`copy-style-edits`, `paste-style-edits`, `vsg layout-states`) on made
files, and the "Configured ⚠️" mark in the window.

Not the Python app's, on purpose (the plan, "Fixed here"): the editor
opened a second time on a row keeps the first visit's style changes. The
Python editor saves over the file it is then given again and takes that as
the file's own: "reopened" shows what it hands back. And a signs track
keeps the styles its source has when its filter is set, so that the queue's
check of it runs: the Python app never writes that list, and never checks
a signs track."""

import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG_GUI, VSG_UNIT, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import edit_media  # noqa: E402

DATA = Path(__file__).parent / "data" / "editor_rules.json"
REFERENCE = json.loads(DATA.read_text(encoding="utf-8"))
FORMS, SESSIONS, REOPENED, ROWS, PASTES, CHECKS, MEDIA_CHECKS = (REFERENCE[k] for k in ("forms", "sessions", "reopened", "rows", "pastes", "checks", "media_checks"))
TABLES = REFERENCE["tables"]
FONTS = REFERENCE["fonts"]
STRIPS = REFERENCE["strips"]
EDITS = REFERENCE["edits"]["sessions"]
USER_FONTS = ROOT / "tests" / "data" / "fonts" / "find"  # a fonts folder of the user's: made fonts, in subfolders too

NO_SUCH_ROW, NOT_FOR_TYPE, STEP_REFUSED, EDITS_REFUSED = 578, 579, 595, 596
# the styles the lines of edit_media's full.ass use, once it is a track of a Matroska file (sorted as Python sorts)
USED_IN_FULL = sorted(["Default", "Signs", "OP Romaji", "Ünïcödé 字幕", "Missing Style"])


@pytest.fixture(scope="module")
def native():
    out = subprocess.run([str(VSG_UNIT), "editor-rules", str(DATA), str(USER_FONTS)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    assert out.stderr == ""
    return json.loads(out.stdout)


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("editor_media")
    edit_media.build(folder, FFMPEG)
    return folder


# ---- the Styles tab's controls ----

def test_the_reference_is_whole():
    assert sum(len(c["forms"]) for c in FORMS) == 15 and len(SESSIONS) == 56 and sum(len(s["steps"]) for s in SESSIONS) == 334
    assert len(ROWS) == 96 and len(PASTES) == 16 and len(CHECKS) == 26 and len(MEDIA_CHECKS) == 5 and len(TABLES) == 32 and len(FONTS) == 15


@pytest.mark.parametrize("index", range(len(FORMS)), ids=lambda i: FORMS[i]["name"])
def test_the_controls_hold_what_the_python_tab_holds(native, index):
    assert native["forms"][index] == FORMS[index]["forms"]


def test_the_forms_cover_what_a_control_cannot_hold():
    forms = {f["style"]: f["form"] for f in FORMS[0]["forms"]}
    assert forms["Small"]["fontsize"] == 1.0 and forms["Huge"]["fontsize"] == 500.0 and forms["Huge"]["outline"] == 20.0
    assert forms["Halves"]["fontsize"] == 52.13 and forms["Halves"]["outline"] == 2.38 and forms["Halves"]["shadow"] == 0.63  # exact halves go up
    assert forms["Halves"]["marginl"] == 0 and forms["Huge"]["marginl"] == 9999
    assert forms["Halves"]["bold"] is True and forms["Halves"]["italic"] is True  # 2 and -2: on
    assert forms["Odd Colour"] is None  # the Python tab stops with an error


# ---- sessions ----

@pytest.mark.parametrize("index", range(len(SESSIONS)), ids=lambda i: SESSIONS[i]["name"].replace(" ", "_"))
def test_an_editor_session_goes_as_in_python(native, index):
    want, got = SESSIONS[index], native["sessions"][index]
    assert "error" not in got
    assert got["opened"] == want["opened"]
    for number, (step, after) in enumerate(zip(want["steps"], got["steps"])):
        refused = after.pop("refused", None)
        assert after == step["after"], f"after step {number + 1}: {step['step']}"
        # a step Python passes over without a word is refused here, and changes nothing either
        if refused is not None:
            assert refused == STEP_REFUSED and "Odd Colour" in json.dumps(step["step"])
    assert len(got["steps"]) == len(want["steps"])


def test_the_sessions_cover_the_rules():
    steps = [s for case in SESSIONS for s in case["steps"]]
    kinds = {next(iter(s["step"])) for s in steps}
    assert kinds == {"style", "reset", "fonts", "filter-mode", "filter-styles", "force-include", "force-exclude", "clear-forced"}
    # one change writes every control's value: a size above what the control holds comes down with it
    one = next(case for case in SESSIONS if case["name"] == "one change writes every control's value")
    assert one["steps"][0]["step"] == {"style": ["Huge", {"italic": False}]} and one["steps"][0]["after"]["style_patch"]["Huge"]["fontsize"] == 500.0
    # a control set to what it holds changes nothing
    same = next(case for case in SESSIONS if case["name"].startswith("a control set to what it holds"))
    assert all(s["after"]["style_patch"] == {} for s in same["steps"])
    # replacements cleared give a typed font name back to the file's
    fonts = next(case for case in SESSIONS if case["name"] == "font replacements")
    assert fonts["steps"][2]["after"]["fontnames"]["Small"] == "Typed Font" and fonts["steps"][3]["after"]["fontnames"]["Small"] == "Arial"


def test_the_editor_opened_again_keeps_the_first_visits_changes(native):
    """Fixed here: the Python editor hands back only what differs from the file it saved over."""
    for want, got in zip(REOPENED, native["reopened"]):
        assert got["after_first"] == want["after_first"] == {"Plain": {"fontsize": 60.0}}
        assert got["after_second"]["Plain"]["fontsize"] == 60.0
        assert "fontsize" not in want["python_after_second"].get("Plain", {})  # what Python does
    assert native["reopened"][0]["after_second"] == {"Plain": {"fontsize": 60.0}} and REOPENED[0]["python_after_second"] == {}
    assert native["reopened"][1]["after_second"] == {"Plain": {"fontsize": 60.0, "bold": -1}}


# ---- what OK puts on a row ----

@pytest.mark.parametrize("index", range(len(ROWS)))
def test_ok_puts_the_records_on_the_row_as_python_does(native, index):
    assert native["rows"][index] == ROWS[index]["after"]


def test_rows_the_records_are_not_for(native):
    assert native["other_rows"] == [NOT_FOR_TYPE, NO_SUCH_ROW, NOT_FOR_TYPE, NOT_FOR_TYPE]
    # a signs track is no longer marked once it has a filter, even an empty one; without one the mark stays
    marked = [(c["filter_config"] != {}, "needs_configuration" in c["after"]) for c in ROWS if c["accepted"] and c["before"].get("needs_configuration")]
    assert set(marked) == {(True, False), (False, True)}


# ---- copy and paste ----

@pytest.mark.parametrize("index", range(len(PASTES)), ids=lambda i: PASTES[i]["name"].replace(" ", "_"))
def test_style_edits_are_copied_and_pasted_as_in_python(native, index):
    want, got = PASTES[index], native["pastes"][index]
    if want["copy_boxes"]:
        assert got["copy_refused"] == {"code": EDITS_REFUSED, "text": want["copy_boxes"][0]["text"]}
    else:
        assert got["copy_said"] == want["copy_said"]
    if want["paste_boxes"]:
        assert got["paste_refused"] == {"code": EDITS_REFUSED, "text": want["paste_boxes"][0]["text"]}
    else:
        assert got["paste_said"] == want["paste_said"] and got["warnings"] == want["after"].get("pasted_warnings", [])
    assert got["after"] == want["after"]
    assert got["source_after"] == {k: v for k, v in want["source"].items() if k in ("style_patch", "font_replacements")}


# ---- the queue's checks ----

@pytest.mark.parametrize("index", range(len(CHECKS)), ids=lambda i: CHECKS[i]["name"].replace(" ", "_"))
def test_a_layout_is_checked_as_the_python_queue_checks_it(native, index):
    want, got = CHECKS[index], native["checks"][index]
    assert got["issues"] == want["issues"]
    assert got["tip"] == want["tip"]
    if want["saved"] is None:
        assert got["saved_lists"] is None
    else:
        assert got["saved_lists"] == [row.get("original_style_list", []) for row in want["saved"]]


def test_a_signs_track_as_the_python_window_makes_it_is_not_checked():
    """What Python does (fixed here): the styles a signs track's source had are never written down, so its check has nothing to compare with."""
    made = next(case for case in CHECKS if case["name"] == "a signs track as the set-up window makes it")
    assert made["layout"]["enhanced_layout"][0]["filter_config"]["filter_styles"] == ["Signs", "Gone"] and made["issues"] == []


# ---- what the lines table works out ----

@pytest.mark.parametrize("index", range(len(TABLES)), ids=lambda i: f"{TABLES[i]['file']}-{i % 4}")
def test_the_lines_table_marks_what_the_python_table_marks(native, index):
    want, got = TABLES[index], native["tables"][index]
    assert got["overlaps"] == want["overlaps"]
    assert got["effects"] == want["effects"]
    assert got["kept"] == want["kept"] and got["flagged"] == want["flagged"]
    assert [f"⚠️ {i + 1}" if i in got["flagged"] else str(i + 1) for i in range(len(want["numbers"]))] == want["numbers"]
    assert got["said"] == want["said"]
    assert (f"({len(got['flagged'])} found)" if got["flagged"] else "") == want["found"]
    assert got["jumps"] == want["jumps"]
    assert got["outside"] == [[], []]


def test_the_tables_cover_the_effect_tags():
    first = TABLES[0]
    texts = [line.split(",,0,0,0,,", 1)[1] for line in first["text"].split("[Events]")[1].strip().split("\n")[1:]]
    marked = dict(zip(texts, first["effects"]))
    assert len(texts) == 40 and sum(first["effects"]) == 25
    # as Python's re compares letters and digits: the Kelvin sign, the long s, the dotless i, an Arabic-Indic digit
    assert marked["{\\\u212a5}a"] and marked["{\\po\u017f(1,2)}a"] and marked["{\\\u0131clip(1,2,3,4)}a"] and marked["{\\k\u0663}a"]
    assert not marked["{\\an0}a"] and not marked["{\\p0}a"] and not marked["{\\pos}a"] and not marked["pos(1,2) with no backslash"]
    assert any(t["flagged"] for t in TABLES) and any(not t["flagged"] for t in TABLES) and any(o for t in TABLES for o in t["overlaps"])


# ---- the Fonts panel ----

def in_ties(choices: list[dict]) -> list:
    """A list's entries in an order that is the same for both apps: fonts of one name are in the order the folder is read in, which is each app's own."""
    return sorted((c["shown"].lower() if c["shown"] != "(none)" else "", c["path"] or "", c["libass_name"] or "") for c in choices)


@pytest.mark.parametrize("index", range(len(FONTS)), ids=lambda i: FONTS[i]["name"].replace(" ", "_"))
def test_the_fonts_panel_offers_and_applies_what_the_python_tab_does(native, index):
    want, got = FONTS[index], native["fonts"][index]
    assert got["rows"] == want["rows"]
    assert list(got["offered"]) == list(want["offered"])
    for style, offered in want["offered"].items():
        mine = got["offered"][style]
        assert mine["current"] == offered["current"], style
        assert [c["shown"] for c in mine["choices"]][0] == "(none)"
        if want.get("missing_folder"):
            assert [c["shown"] for c in mine["choices"]] == [c["shown"] for c in offered["choices"]] == ["(none)"]
            continue
        assert in_ties(mine["choices"]) == in_ties(offered["choices"]), style
        if "folder" in want:
            # (no two fonts of one family's name there: the order is Python's, by the family's name and not by what is shown)
            assert [c["shown"] for c in mine["choices"]] == [c["shown"] for c in offered["choices"]]
            continue
        # by the family's name in small letters, "(none)" first
        names = [c["shown"].lower() for c in mine["choices"][1:len(in_ties(FONTS[0]["offered"]["Plain"]["choices"]))]]
        assert names == sorted(names)
    assert got.get("applied") == want["applied"]


def test_the_fonts_command_lists_a_folder_as_the_python_tab_does(config, tmp_path):
    """vsg fonts: the folder's fonts and the list the panel offers of them (the reference: the Python tab's own lists)."""
    offered = FONTS[0]["offered"]["Plain"]["choices"]
    run = vsg(config, "fonts", str(USER_FONTS))
    assert run.status == "ok"
    event = run.one("fonts")
    assert event["there"] is True and event["folder"] == str(USER_FONTS)
    assert [c["shown"] for c in event["choices"]] == [c["shown"] for c in offered]
    assert [c["libass_name"] for c in event["choices"]] == [c["libass_name"] or "" for c in offered]
    # (fonts of one name: Python lists them in the file system's order, we by their paths)
    assert sorted(c["path"] for c in event["choices"]) == sorted((c["path"] or "").replace("{FONTS}", str(USER_FONTS)) for c in offered)
    assert sorted(f["path"] for f in event["fonts"]) == sorted(c["path"] for c in event["choices"][1:])
    # the folder of the settings when none is named; a folder that is not there has no font
    assert vsg(config, "--set", f"fonts.directory={USER_FONTS}", "fonts").one("fonts")["choices"] == event["choices"]
    missing = vsg(config, "fonts", str(tmp_path / "none")).one("fonts")
    assert missing["there"] is False and missing["fonts"] == [] and [c["shown"] for c in missing["choices"]] == ["(none)"]


def test_the_fonts_cases_cover_the_panel():
    first = FONTS[0]
    assert first["rows"] == [["1", "Plain", "Arial"], ["2", "Signs", "Open Sans"], ["3", "Third", "Find Alpha"]]  # a style that names no font has no row
    shown = [c["shown"] for c in first["offered"]["Plain"]["choices"]]
    assert shown == ["(none)", "broken", "Find Alpha", "Find Beta Medium", "Find Gamma", "Find Twin", "Find Twin"]
    kept = next(c for c in FONTS if c["name"].startswith("... and Apply keeps its name"))
    assert kept["applied"] == {"Signs": {"original_font": "Open Sans", "new_font_name": "Somewhere Else", "font_file_path": None}}
    assert sum(1 for c in FONTS if c["applied"] is not None) >= 7 and FONTS[-1]["missing_folder"] is True
    # a bracket in a name: a font of the folder keeps its whole name (the family's, or the full one), a name that is in no file is cut at it
    by_name = {c["name"]: c for c in FONTS}
    assert by_name["a family named with a bracket"]["applied"]["Plain"]["new_font_name"] == "Panel (Wide)"
    assert by_name["a full name with a bracket"]["applied"]["Signs"]["new_font_name"] == "Panel Bold (Display)"
    assert by_name["a replacement in no file, named with a bracket"]["applied"]["Signs"] == {
        "original_font": "Open Sans", "new_font_name": "Elsewhere", "font_file_path": None}


# ---- through the commands, on made files ----

# ---- Resample, Strip Tags, a line's "Change style...": the script edits ----

def test_strip_tags_takes_out_what_the_python_tab_takes_out(native):
    assert len(STRIPS["before"]) == 53 and sum(1 for b, a in zip(STRIPS["before"], STRIPS["after"]) if a != b) == 39
    for before, want, got in zip(STRIPS["before"], STRIPS["after"], native["strips"]["after"], strict=True):
        assert got == want, before
    by_text = dict(zip(STRIPS["before"], native["strips"]["after"]))
    # a tag the list names goes with what follows it up to the next tag; one it does not name stays
    assert by_text["{\\i1\\k20}gone and kept"] == "{\\k20}gone and kept" and by_text["{\\b1\\alpha&H80&\\fs20\\K10\\pos(1,2)\\1a&H10&}mixed"] == "{\\alpha&H80&\\K10\\1a&H10&}mixed"
    assert by_text["{\\k20\\i1}kept and gone"] == "{\\k20}kept and gone" and by_text["{\\blur2\\be1}soft"] == "soft"
    assert by_text["{\\alpha&H80&\\1a&H40&}alphas"] == "{\\alpha&H80&\\1a&H40&}alphas" and by_text["{\\I1\\B1\\POS(1,2)}capital tags"].startswith("{\\I1")
    # a line without a block is left alone, one with a block is searched whole
    assert by_text["C:\\path\\bin without a block"] == "C:\\path\\bin without a block" and by_text["C:\\path\\bin {\\i1}x"] == "C:}x"


def test_strip_tags_says_what_the_python_tab_says(native):
    assert len(STRIPS["said"]) == 7
    for want, got in zip(STRIPS["said"], native["strips"]["said"], strict=True):
        assert got["said"] == want["said"], want["lines"][:6]
        assert got["texts"] == want["texts"], want["lines"][:6]
        assert got["done"] is want["said"].startswith("✓")
    assert [s["said"] for s in STRIPS["said"]][:4] == ["No lines selected. Select lines in the Events table first.", "No lines with style tags in selection.",
                                                      "No lines with style tags in selection.", "✓ Stripped tags from 1 line(s)."]


@pytest.mark.parametrize("index", range(len(EDITS)), ids=lambda i: EDITS[i]["name"].replace(" ", "_"))
def test_script_edits_make_the_script_the_python_editor_shows(native, index):
    want, got = EDITS[index], native["edits"][index]
    assert "error" not in got and len(got["steps"]) == len(want["steps"])
    assert got["opened"] == want["opened"]
    apart = want["name"].startswith("apart: ")
    for number, (step, mine) in enumerate(zip(want["steps"], got["steps"])):
        where = f"step {number}: {step['step']}"
        assert mine["kept"] == step["kept"] and mine["styles"] == step["styles"], where
        assert "refused" not in mine or list(step["step"]) == ["line-style"], where
        if not (apart and number == len(want["steps"]) - 1):
            assert mine["script"] == step["script"], where  # byte for byte what the Python editor's preview is drawn from
    # what the job is to do: the track made anew of the file and the records alone is the editor's
    assert got["made_anew"] == got["steps"][-1]["script"] and got["made_anew_kept"] == got["steps"][-1]["kept"]


def test_the_edit_sessions_cover_the_rules(native):
    assert len(EDITS) == 17 and sum(len(s["steps"]) for s in EDITS) == 50
    kinds = {next(iter(step["step"])) for s in EDITS for step in s["steps"]}
    assert {"resample", "strip-tags", "line-style", "style", "fonts", "force-include", "filter-styles"} <= kinds
    last = {s["name"]: n["steps"][-1] for s, n in zip(EDITS, native["edits"])}
    # the records: a resample to the script's own size is none; the style changes after a resample are the user's own, scaled along
    assert last["a resample to the size the script has"]["script_edits"] == {} and last["a resample alone"]["script_edits"] == {"resample": [1920, 1080]}
    assert last["a resample alone"]["style_patch"] == {}
    assert last["style changes, then a resample"]["style_patch"] == {"Default": {"fontsize": 90.0, "outline": 3.0, "margin_v": 75}, "Signs": {"bold": -1}}
    assert last["a resample, then style changes"]["style_patch"] == {"Default": {"fontsize": 60.0}, "Song": {"primary_color": "&H00302010"}}
    # lines: a comment can be stripped too; a line given the style it has in the file again is no edit; a line or a style that is not there is refused
    assert last["tags stripped"]["script_edits"] == {"stripped_lines": [1, 2, 3, 4, 6]}
    assert last["lines given another style"]["script_edits"] == {"line_styles": {"2": "Song", "3": "Default", "7": "Song"}}
    refused = [step["step"]["line-style"] for step, mine in zip(EDITS[12]["steps"], native["edits"][12]["steps"]) if mine.get("refused")]
    assert EDITS[12]["name"] == "lines given another style" and refused == [[1, "Ghost"], [99, "Song"]]
    assert all(mine["refused"] == STEP_REFUSED for mine in native["edits"][12]["steps"] if "refused" in mine)
    assert last["everything together"]["script_edits"] == {"resample": [1920, 1080], "stripped_lines": [1, 3, 4], "line_styles": {"1": "Signs", "4": "Song"}}


def test_where_the_native_editor_is_not_the_python_editor(native):
    """The two things kept apart on purpose (the plan, "Differences on purpose")."""
    style_of = lambda script, name: next(line for line in script.split("\r\n") if line.startswith(f"Style: {name},"))  # noqa: E731
    # Reset after a resample: the style as the resampled script has it; the Python tab gives it the file's values
    want, got = next((w, g) for w, g in zip(EDITS, native["edits"]) if w["name"] == "apart: Reset after a resample")
    assert style_of(got["steps"][-1]["script"], "Default") == style_of(got["steps"][0]["script"], "Default") == style_of(want["steps"][0]["script"], "Default")
    assert ",78.75," in style_of(got["steps"][-1]["script"], "Default") and ",52.5," in style_of(want["steps"][-1]["script"], "Default")
    assert got["steps"][-1]["style_patch"] == {}
    # a drawing whose tags are stripped is plain text: its numbers are the file's here (lines first, then the resample), the resampled ones there
    want, got = next((w, g) for w, g in zip(EDITS, native["edits"]) if w["name"] == "apart: a drawing stripped after a resample")
    assert ",,m 0 0 l 100 0 100 50 0 50\r\n" in got["steps"][-1]["script"] and ",,m 0 0 l 150 0 150 75 0 75\r\n" in want["steps"][-1]["script"]
    before = next(g for w, g in zip(EDITS, native["edits"]) if w["name"] == "a drawing stripped, then a resample")
    assert got["steps"][-1]["script"] == before["steps"][-1]["script"]  # the order they were done in makes no difference
    # a resolution that is no whole number: the Python tab stops with an error; here the step is refused, and a row that has a resample for such a file opens without it
    assert REFERENCE["edits"]["no_whole_number"]["python_stops_with"] == "ValueError"
    assert native["no_whole_number"] == {"refused": STEP_REFUSED, "unchanged": True,
                                         "opened_with_a_resample": {"script_edits": {"stripped_lines": [3]}, "line": "A SIGN"}}


def write(path: Path, steps: list) -> Path:
    path.write_text(json.dumps({"steps": steps}), encoding="utf-8")
    return path


def test_steps_done_in_the_editor(tmp_path, config):
    session = next(case for case in SESSIONS if case["name"] == "one control of each kind")
    file = tmp_path / "odd.ass"
    file.write_bytes(session["text"].encode("utf-8"))
    steps = write(tmp_path / "steps.json", [s["step"] for s in session["steps"]])
    run = vsg(config, "--steps", str(steps), "edit-track", str(file))
    assert run.status == "ok", run.events[-3:]
    event, want = run.one("edit_track"), session["steps"][-1]["after"]
    assert event["style_patch"] == want["style_patch"] and event["font_replacements"] is None
    assert event["filter_config"] == want["filter_config"] and event["kept_lines"] == want["kept"] and event["saved"] is False
    plain = next(style for style in event["styles"] if style["name"] == "Plain")
    assert plain["values"]["fontsize"] == 60.0 and plain["values"]["fontname"] == "Noto Sans"  # the view is the changed track's
    assert "Style: Plain,Noto Sans,60," in event["script"]
    # a step that cannot be done: an error, and nothing comes back
    bad = vsg(config, "--steps", str(write(tmp_path / "bad.json", [{"style": ["Nowhere", {"bold": True}]}])), "edit-track", str(file))
    assert bad.status == "failed" and bad.log(STEP_REFUSED) and not bad.of("edit_track")
    for step in ({"dance": 1}, {"style": ["Plain", {"fontsize": "big"}]}, {"style": ["Plain", {"primarycolor": "#GG000000"}]}, {"filter-mode": "sideways"},
                 {"reset": "Odd Colour"}):
        assert vsg(config, "--steps", str(write(tmp_path / "bad.json", [step])), "edit-track", str(file)).log(STEP_REFUSED), step


def test_script_edits_are_kept_on_the_row_and_make_the_same_track_again(media, config, tmp_path):
    """Resample, Strip Tags and a line's style are saved in the layout, and the track the layout makes of the file is the one the editor showed."""
    temp = ["--set", f"paths.temp_root={tmp_path / 'work'}"]
    sources = [str(media / "plain.mkv"), str(media / "subs.mkv")]
    assert vsg(config, *temp, "--steps", str(write(tmp_path / "setup.json", [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}])), "setup", *sources).status == "ok"
    untouched = vsg(config, *temp, "--row", "1", "edit-row", *sources).one("edit_track")
    assert untouched["script_edits"] is None and "PlayResX: 1280" in untouched["script"]
    steps = [{"style": ["Default", {"fontsize": 60}]}, {"resample": [1920, 1080]}, {"strip-tags": [1, 2, 3]}, {"line-style": [1, "Signs"]}, {"style": ["Signs", {"bold": True}]}]
    first = vsg(config, *temp, "--row", "1", "--steps", str(write(tmp_path / "one.json", steps)), "edit-row", *sources)
    assert first.status == "ok", first.events[-3:]
    event = first.one("edit_track")
    edits = {"resample": [1920, 1080], "stripped_lines": [2, 3], "line_styles": {"1": "Signs"}}  # (line 1 has no tag to lose)
    assert event["saved"] is True and event["script_edits"] == edits
    assert event["style_patch"] == {"Default": {"fontsize": 90.0}, "Signs": {"bold": -1}}
    assert "PlayResX: 1920" in event["script"] and [line["style"] for line in event["lines"]][:3] == ["Default", "Signs", "Default"]
    assert (untouched["lines"][2]["text"], event["lines"][2]["text"]) == ("* {\\i1}An overlapping{\\i0} line\\Nin two rows", "An overlapping line\\Nin two rows")  # (the table's star: a line with tags)
    # the layout's file holds them, after the font replacements (a row without any has no such name: the file is then the Python app's)
    row = first.one("layout")["layout"]["enhanced_layout"][1]
    assert row["script_edits"] == edits and "script_edits" not in first.one("layout")["layout"]["enhanced_layout"][0]
    file, = (tmp_path / "work" / "job_layouts").glob("*.json")
    held = file.read_text(encoding="utf-8")
    assert held.count('"script_edits": {') == 1 and held.index('"font_replacements": null') < held.index('"script_edits": {') < held.index('"sync_to"', held.index('"script_edits": {'))
    assert json.loads(held)["enhanced_layout"][1]["script_edits"] == edits
    # opened again: nothing but the file and the layout, and the track is the same, byte for byte
    again = vsg(config, *temp, "--row", "1", "edit-row", *sources).one("edit_track")
    assert again["script"] == event["script"] and again["script_edits"] == edits and again["style_patch"] == event["style_patch"]
    assert again["kept_lines"] == event["kept_lines"] and again["saved"] is False
    # a second resample is from the file again, not from the resampled script; the changed sizes go along
    second = vsg(config, *temp, "--row", "1", "--steps", str(write(tmp_path / "two.json", [{"resample": [1440, 1080]}])), "edit-row", *sources).one("edit_track")
    fresh = vsg(config, *temp, "--steps", str(write(tmp_path / "fresh.json", [{"resample": [1440, 1080]}, {"strip-tags": [2, 3]}, {"line-style": [1, "Signs"]}])),
                "edit-track", str(media / "subs.mkv"), "1").one("edit_track")
    line_of = lambda script, start: [line for line in script.split("\r\n") if line.startswith(start)]  # noqa: E731
    assert second["script_edits"] == {**edits, "resample": [1440, 1080]}
    assert line_of(second["script"], "Dialogue:") == line_of(fresh["script"], "Dialogue:") and line_of(second["script"], "PlayRes") == line_of(fresh["script"], "PlayRes")
    assert line_of(second["script"], "Style: OP Romaji") == line_of(fresh["script"], "Style: OP Romaji")  # (a style nobody changed)
    assert set(second["style_patch"]) == {"Default", "Signs"}
    # back to the file's own size: no resample is left; the tags given back: the line is the file's again
    back = [{"resample": [1280, 720]}, {"restore-tags": [2, 3, 9]}, {"line-style": [1, "Default"]}, {"reset": "Default"}, {"reset": "Signs"}]
    undone = vsg(config, *temp, "--row", "1", "--steps", str(write(tmp_path / "back.json", back)), "edit-row", *sources).one("edit_track")
    assert undone["script_edits"] is None and undone["style_patch"] is None and undone["script"] == untouched["script"]
    assert "script_edits" not in vsg(config, *temp, "layout", *sources).one("layout")["layout"]["enhanced_layout"][1]


def test_script_edit_steps_that_cannot_be_done(media, config, tmp_path):
    file = [str(media / "subs.mkv"), "1"]
    for step in ({"resample": [0, 1080]}, {"resample": [1920, 10000]}, {"resample": [1920]}, {"resample": "1920x1080"}, {"resample": [1920.5, 1080]},
                 {"strip-tags": 3}, {"strip-tags": ["3"]}, {"restore-tags": 3}, {"line-style": [1]}, {"line-style": [1, "Nowhere"]}, {"line-style": [99, "Signs"]},
                 {"line-style": ["1", "Signs"]}):
        run = vsg(config, "--steps", str(write(tmp_path / "bad.json", [step])), "edit-track", *file)
        assert run.status == "failed" and run.log(STEP_REFUSED) and not run.of("edit_track"), step
    # lines that are not there, or have nothing to lose or to get back, are no error
    fine = vsg(config, "--steps", str(write(tmp_path / "fine.json", [{"strip-tags": [0, 1, 99, -1]}, {"restore-tags": [5]}, {"strip-tags": []}])), "edit-track", *file)
    assert fine.status == "ok" and fine.one("edit_track")["script_edits"] is None


def test_a_resample_goes_with_copied_style_edits_and_line_edits_stay_with_their_file(media, config, tmp_path):
    temp = ["--set", f"paths.temp_root={tmp_path / 'work'}"]
    sources = [str(media / "plain.mkv"), str(media / "subs.mkv")]
    edits = {"resample": [1920, 1080], "stripped_lines": [2], "line_styles": {"1": "Signs"}}
    steps = [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]},
             {"style-edits": [1, {"style_patch": {"Default": {"fontsize": 90.0}}, "script_edits": edits}]},
             {"style-edits": [3, {"style_patch": {"Default": {"bold": -1}}, "script_edits": {"stripped_lines": [0]}}]},
             {"copy-style-edits": 1}, {"paste-style-edits": 2}, {"paste-style-edits": 3}]
    done = vsg(config, *temp, "--steps", str(write(tmp_path / "steps.json", steps)), "setup", *sources)
    assert done.status == "ok", done.events[-3:]
    rows = done.one("layout")["layout"]["enhanced_layout"]
    assert rows[1]["script_edits"] == edits
    # "Paste Style Edits": the size the copied sizes were made at goes along; the copied row's line edits do not, and the row keeps its own
    assert rows[2]["style_patch"] == {"Default": {"fontsize": 90.0}} and rows[2]["script_edits"] == {"resample": [1920, 1080]}
    assert rows[3]["style_patch"] == {"Default": {"fontsize": 90.0}} and rows[3]["script_edits"] == {"stripped_lines": [0], "resample": [1920, 1080]}
    # a layout pasted onto another job: its line numbers are that job's file's, so the line edits go; the resample stays with the style changes
    for name in ("BD", "DVD"):
        (tmp_path / name).mkdir()
    for folder, source in (("BD", "plain.mkv"), ("DVD", "subs.mkv")):
        for episode in ("Ep 1.mkv", "Ep 2.mkv"):
            shutil.copy(media / source, tmp_path / folder / episode)
    batch = [str(tmp_path / "BD"), str(tmp_path / "DVD")]
    first = vsg(config, *temp, "--job", "1", "--steps", str(write(tmp_path / "batch.json", steps[:2] + [steps[4]])), "setup", *batch)
    assert first.status == "ok" and first.one("layout")["layout"]["enhanced_layout"][1]["script_edits"] == edits
    pasted = vsg(config, *temp, "--from", "1", "layout-paste", *batch)
    assert pasted.status == "ok", pasted.events[-3:]
    other = vsg(config, *temp, "--job", "2", "layout", *batch).one("layout")["layout"]["enhanced_layout"][1]
    assert other["script_edits"] == {"resample": [1920, 1080]} and other["style_patch"] == {"Default": {"fontsize": 90.0}}
    assert vsg(config, *temp, "--job", "1", "layout", *batch).one("layout")["layout"]["enhanced_layout"][1]["script_edits"] == edits


def test_a_rows_steps_are_saved_and_the_editor_opens_with_them_again(media, config, tmp_path):
    temp = ["--set", f"paths.temp_root={tmp_path / 'work'}"]
    sources = [str(media / "plain.mkv"), str(media / "subs.mkv")]
    made = vsg(config, *temp, "--steps", str(write(tmp_path / "setup.json", [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"signs": ["Source 2", 1]}])),
               "setup", *sources)
    assert made.status == "ok", made.events[-3:]
    first = vsg(config, *temp, "--row", "1", "--steps", str(write(tmp_path / "one.json", [{"style": ["Default", {"fontsize": 60}]}])), "edit-row", *sources)
    assert first.status == "ok", first.events[-3:]
    assert first.one("edit_track")["saved"] is True and first.one("edit_track")["style_patch"] == {"Default": {"fontsize": 60.0}}
    row = first.one("layout")["layout"]["enhanced_layout"][1]
    assert row["style_patch"] == {"Default": {"fontsize": 60.0}} and row["font_replacements"] is None
    assert row["filter_config"] == {"filter_mode": "exclude", "filter_styles": [], "forced_include": [], "forced_exclude": []}
    # a second visit: the first one's change is there, and another is added to it
    again = vsg(config, *temp, "--row", "1", "edit-row", *sources).one("edit_track")
    assert again["style_patch"] == {"Default": {"fontsize": 60.0}} and again["saved"] is False
    assert next(s for s in again["styles"] if s["name"] == "Default")["values"]["fontsize"] == 60.0
    second = vsg(config, *temp, "--row", "1", "--steps", str(write(tmp_path / "two.json", [{"style": ["Default", {"italic": True}]}])), "edit-row", *sources)
    assert second.one("edit_track")["style_patch"] == {"Default": {"fontsize": 60.0, "italic": -1}}
    assert second.one("layout")["layout"]["enhanced_layout"][1]["style_patch"] == {"Default": {"fontsize": 60.0, "italic": -1}}
    # a signs track set up from the command line: its filter, and the mark that it is still to be configured goes
    before = vsg(config, *temp, "layout", *sources).one("layout")["layout"]["enhanced_layout"][2]
    assert before["is_generated"] is True and before["needs_configuration"] is True
    signs = vsg(config, *temp, "--row", "2", "--steps", str(write(tmp_path / "signs.json", [{"filter-mode": "include"}, {"filter-styles": ["Signs", "OP Romaji"]},
                                                                                              {"force-exclude": 0}])), "edit-row", *sources)
    assert signs.status == "ok", signs.events[-3:]
    kept = signs.one("edit_track")["kept_lines"]
    shown = signs.one("edit_track")["lines"]
    assert [shown[i]["style"] for i in kept if not shown[i]["comment"]] == ["Signs", "Signs", "OP Romaji"] and 0 in kept  # (line 0 is a comment: always kept)
    after = signs.one("layout")["layout"]["enhanced_layout"][2]
    assert after["filter_config"] == {"filter_mode": "include", "filter_styles": ["Signs", "OP Romaji"], "forced_include": [], "forced_exclude": [0]}
    assert "needs_configuration" not in after and after["is_generated"] is True
    assert after["original_style_list"] == USED_IN_FULL  # the styles its source's lines use now: what the check compares with later
    assert signs.one("layout")["issues"] == []


def stripped(issue: str) -> str:
    """An issue without the row's name, which is the track's own description on real files."""
    return re.sub(r"'[^']*'", "'…'", issue, count=1)


def test_style_edits_through_the_set_up_steps_and_the_checks(media, config, tmp_path):
    temp = ["--set", f"paths.temp_root={tmp_path / 'work'}"]
    sources = [str(media / "plain.mkv"), str(media / "subs.mkv")]
    patch = lambda *names: {name: {"bold": -1} for name in names}  # noqa: E731
    steps = [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]},
             {"style-edits": [1, {"style_patch": patch("Default", "Signs"), "font_replacements": {"Signs": {"original_font": "Arial", "new_font_name": "Lato",
                                                                                                         "font_file_path": "/f/Lato.ttf"}}}]},
             {"copy-style-edits": 1}, {"paste-style-edits": 2}, {"paste-style-edits": 3}]
    done = vsg(config, *temp, "--steps", str(write(tmp_path / "steps.json", steps)), "setup", *sources)
    assert done.status == "ok", done.events[-3:]
    rows = done.one("layout")["layout"]["enhanced_layout"]
    assert rows[1]["style_patch"] == patch("Default", "Signs") and list(rows[1]["font_replacements"]) == ["Signs"]
    assert rows[2]["style_patch"] == patch("Default") and rows[2]["font_replacements"] is None  # the SSA track has Default and Top
    assert rows[3]["style_patch"] == patch("Default")  # SubRip: one style, Default
    assert done.one("layout")["issues"] == []
    # a paste that fits no style is refused, and so is one with nothing copied
    fresh = lambda: vsg(config, *temp, "layout-remove", *sources)  # noqa: E731 (a set-up opens with the rows of a saved layout)
    fresh()
    none_fit = [{"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"style-edits": [0, {"style_patch": patch("Signs")}]}, {"copy-style-edits": 0}, {"paste-style-edits": 1}]
    assert vsg(config, *temp, "--steps", str(write(tmp_path / "none.json", none_fit)), "setup", *sources).log(EDITS_REFUSED)
    assert vsg(config, *temp, "--steps", str(write(tmp_path / "empty.json", [{"add": ["Source 2", 1]}, {"paste-style-edits": 0}])), "setup", *sources).log(EDITS_REFUSED)
    assert vsg(config, *temp, "--steps", str(write(tmp_path / "bare.json", [{"add": ["Source 2", 1]}, {"copy-style-edits": 0}])), "setup", *sources).log(EDITS_REFUSED)

    # a style the track defines and no line uses: a paste takes it (it goes by the styles the file has), and the check then
    # reports it (it goes by the styles in use: Python behaviour kept)
    fresh()
    unused = [{"add": ["Source 2", 1]}, {"signs": ["Source 2", 1]}, {"style-edits": [0, {"style_patch": patch("Unused")}]}, {"copy-style-edits": 0},
              {"paste-style-edits": 1}]
    pasted = vsg(config, *temp, "--steps", str(write(tmp_path / "unused.json", unused)), "setup", *sources)
    assert pasted.status == "ok", pasted.events[-3:]
    assert pasted.one("layout")["layout"]["enhanced_layout"][1]["style_patch"] == patch("Unused")
    assert len(pasted.one("layout")["issues"]) == 2 and all(i.endswith("Style patch references missing styles: Unused") for i in pasted.one("layout")["issues"])

    # style changes for styles the tracks do not use: said when the layout is saved, and by layout-states
    fresh()
    wrong = [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"style-edits": [1, {"style_patch": patch("Default", "Nope")}]},
             {"style-edits": [2, {"style_patch": patch("Top", "Signs")}]}]
    saved = vsg(config, *temp, "--steps", str(write(tmp_path / "wrong.json", wrong)), "setup", *sources)
    want = next(case for case in MEDIA_CHECKS if case["name"] == "style changes for styles the track has not")
    assert [stripped(i) for i in saved.one("layout")["issues"]] == [stripped(i) for i in want["issues"]]
    states = vsg(config, *temp, "layout-states", *sources).one("layout_states")["jobs"]
    assert len(states) == 1 and states[0]["configured"] is True
    assert [stripped(i) for i in states[0]["issues"]] == [stripped(i) for i in want["issues"]]
    assert states[0]["tip"] == "Layout validation warnings:\n" + "\n".join(states[0]["issues"])
    assert "'ASS (eng)'" in states[0]["issues"][0] or "ASS" in states[0]["issues"][0]

    # a signs track that carries its source's styles: the layout file given the list, as nothing in either app writes it
    fresh()
    signs = [{"add": ["Source 1", 0]}, {"signs": ["Source 2", 1]}, {"style-edits": [1, {"filter_config": {"filter_mode": "include", "filter_styles": ["Signs", "Gone"],
                                                                                                             "forced_include": [], "forced_exclude": []}}]}]
    made = vsg(config, *temp, "--steps", str(write(tmp_path / "signs.json", signs)), "setup", *sources)
    # the filter set on a signs track writes the source's styles down, so the check runs at once: "Gone" is no style of it
    assert [stripped(i) for i in made.one("layout")["issues"]] == ["Generated: '…': Filter styles not found in target file: Gone - Generated track may not filter any events"]
    file = Path(made.one("layout")["file"])
    held = json.loads(file.read_text(encoding="utf-8"))
    assert held["enhanced_layout"][1]["original_style_list"] == USED_IN_FULL
    held["enhanced_layout"][1]["original_style_list"] = ["Default", "Signs"]
    file.write_text(json.dumps(held, indent=2, ensure_ascii=False), encoding="utf-8")
    want = next(case for case in MEDIA_CHECKS if case["name"] == "a signs track whose source has new styles")
    got = vsg(config, *temp, "layout-states", *sources).one("layout_states")["jobs"][0]["issues"]
    assert [stripped(i) for i in got] == [stripped(i) for i in want["issues"]]
    # only fewer styles than the list has: the list is brought up to date in the file, and nothing is said
    held["enhanced_layout"][1]["original_style_list"] = ["Default", "Signs", "OP Romaji", "Ünïcödé 字幕", "Missing Style", "Long Gone"]
    held["enhanced_layout"][1]["filter_config"]["filter_styles"] = ["Signs"]
    file.write_text(json.dumps(held, indent=2, ensure_ascii=False), encoding="utf-8")
    assert vsg(config, *temp, "layout-states", *sources).one("layout_states")["jobs"][0]["issues"] == []
    assert json.loads(file.read_text(encoding="utf-8"))["enhanced_layout"][1]["original_style_list"] == sorted(["Default", "Signs", "OP Romaji", "Ünïcödé 字幕", "Missing Style"])


def test_a_signs_track_is_checked_against_the_track_it_is_made_of(media, config, tmp_path):
    """Fixed here (maintainer, 2026-12-03): a signs track is a mark until the job makes it, so its check is the source
    track's, whether or not that track is itself in the output. Episode 1 is set up with a signs track alone; the layout
    is pasted onto episode 2, whose subtitle track names the style "Sign" and has one more."""
    other = edit_media.FULL_ASS.replace("Signs", "Sign").replace("Style: Unused,", "Style: Episode Title,").replace(
        "Dialogue: 0,0:00:18.00,0:00:19.00,Default,", "Dialogue: 0,0:00:18.00,0:00:19.00,Episode Title,")
    assert "Style: Sign," in other and ",Episode Title,," in other
    parts = media / "parts"
    (tmp_path / "other.ass").write_bytes(other.encode("utf-8"))
    for folder in ("BD", "DVD"):
        (tmp_path / folder).mkdir()
    for episode in ("Ep 1.mkv", "Ep 2.mkv"):
        os.link(media / "plain.mkv", tmp_path / "BD" / episode)
    os.link(media / "subs.mkv", tmp_path / "DVD" / "Ep 1.mkv")
    # episode 2: the same tracks, track for track, with the other script
    made = subprocess.run(["mkvmerge", "-q", "-o", str(tmp_path / "DVD" / "Ep 2.mkv"), str(parts / "video.mkv"), "--language", "0:eng", str(tmp_path / "other.ass"),
                           "--language", "0:ger", str(parts / "old.ssa"), "--language", "0:fre", str(parts / "plain.srt"), "--language", "0:jpn", str(parts / "web.vtt")],
                          capture_output=True, text=True)
    assert made.returncode in (0, 1), made.stdout
    temp = ["--set", f"paths.temp_root={tmp_path / 'work'}"]
    sources = [str(tmp_path / "BD"), str(tmp_path / "DVD")]
    # only the signs track is taken: the track it is made of is not in the output
    first = vsg(config, *temp, "--job", "1", "--steps", str(write(tmp_path / "setup.json", [{"add": ["Source 1", 0]}, {"signs": ["Source 2", 1]}])), "setup", *sources)
    assert first.status == "ok", first.events[-3:]
    assert [(r["source"], r["type"], r.get("is_generated", False)) for r in first.one("layout")["layout"]["enhanced_layout"]] == [("Source 1", "video", False),
                                                                                                                              ("Source 2", "subtitles", True)]
    signs = vsg(config, *temp, "--job", "1", "--row", "1", "--steps", str(write(tmp_path / "signs.json", [{"filter-mode": "include"}, {"filter-styles": ["Signs"]}])),
                "edit-row", *sources)
    assert signs.status == "ok", signs.events[-3:]
    assert signs.one("layout")["issues"] == [] and signs.one("layout")["layout"]["enhanced_layout"][1]["original_style_list"] == USED_IN_FULL
    pasted = vsg(config, *temp, "--from", "1", "layout-paste", *sources)
    assert pasted.status == "ok", pasted.events[-3:]
    want = ["Generated: '…': Filter styles not found in target file: Signs - Generated track may not filter any events",
            "Generated: '…': Style set mismatch (Missing: Signs; Extra: Episode Title, Sign)"]
    assert [stripped(i) for i in pasted.one("layout")["issues"]] == want
    states = vsg(config, *temp, "layout-states", *sources).one("layout_states")["jobs"]
    assert [(job["name"], [stripped(i) for i in job["issues"]]) for job in states] == [("Ep 1.mkv", []), ("Ep 2.mkv", want)]
    # the filter set again on episode 2 itself: its own styles are written down, and it fits
    again = vsg(config, *temp, "--job", "2", "--row", "1", "--steps", str(write(tmp_path / "again.json", [{"filter-styles": ["Sign"]}])), "edit-row", *sources)
    assert again.one("layout")["issues"] == []
    assert again.one("layout")["layout"]["enhanced_layout"][1]["original_style_list"] == sorted(["Default", "Sign", "OP Romaji", "Ünïcödé 字幕", "Missing Style", "Episode Title"])
    assert vsg(config, *temp, "layout-states", *sources).one("layout_states")["jobs"][1]["issues"] == []


def test_the_window_marks_a_job_whose_layout_no_longer_fits(media, tmp_path):
    work = tmp_path
    sources = [str(media / "plain.mkv"), str(media / "subs.mkv")]
    temp = ["--set", f"paths.temp_root={work / 'temp'}", "--set", f"paths.output_folder={work / 'out'}"]
    wrong = [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"style-edits": [1, {"style_patch": {"Nope": {"bold": -1}}}]}]
    assert vsg(work / "vsg.toml", *temp, "--steps", str(write(work / "wrong.json", wrong)), "setup", *sources).status == "ok"
    script = work / "steps.json"
    script.write_text(json.dumps([{"do": "drop", "paths": sources}, {"do": "find"}, {"do": "select", "rows": [[0]]}, {"do": "state", "file": str(work / "state.json")}]),
                      encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), *temp, "--test-script", str(script)], capture_output=True, text=True, timeout=300,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    state = json.loads((work / "state.json").read_text(encoding="utf-8"))
    row = state["tree"][0]
    assert row["cells"][1] == "Configured ⚠️"
    assert row["tip"].startswith("Layout validation warnings:\nStyle Edit: '") and row["tip"].endswith("Style patch references missing styles: Nope")
    assert "The layout no longer fits the files:" in state["details"] and "Style patch references missing styles: Nope" in state["details"]
