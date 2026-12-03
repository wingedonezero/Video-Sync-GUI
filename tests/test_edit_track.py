"""The style editor's first step, a subtitle row's track made ready
(src/jobs/setup.h: edit_request; src/subtitles/editor.h; the engine's
edit_track, edit_row), against the Python app's own code, on the cases of
tests/data/edit_track.json (made by tests/reference/gen_edit_track.py, which
runs the set-up window's "Style Editor..." and the editor's own state, table
and tabs).

  * what the button does with a row: the track that is taken out and the
    video the preview plays, OCR first, or what the window says instead;
  * what the editor shows of a file: every cell of the lines table, the
    colour and the tip of the CPS cell, the styles with their line counts,
    values and colours, and the script the preview is drawn from;
  * the same on real (made) files through `vsg edit-track`: the file
    mkvextract gives, the fonts that are taken out, what is shown.

Not the Python app's, on purpose (the plan, "Differences on purpose"):
nothing is written but what is taken out of a file. A SubRip track is made
into ASS in memory (the Python app writes the .ass file), and a subtitle
file that is in no source is read where it is (the Python app copies it).
A WebVTT file that is in no source has a script for the preview (the Python
editor opens on it and then cannot write one)."""

import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG_UNIT, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import edit_media  # noqa: E402

DATA = Path(__file__).parent / "data" / "edit_track.json"
REFERENCE = json.loads(DATA.read_text(encoding="utf-8"))
REQUESTS, READY, VIEWS = REFERENCE["requests"], REFERENCE["ready"], REFERENCE["views"]

NO_SUCH_ROW, NOT_FOR_TYPE, FAILED, REFUSED = 578, 579, 592, 594


@pytest.fixture(scope="module")
def native():
    out = subprocess.run([str(VSG_UNIT), "edit", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    assert out.stderr == ""
    return json.loads(out.stdout)


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("edit_media")
    edit_media.build(folder, FFMPEG)
    return folder


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def same_view(got_rows: list, got_styles: list, want: dict) -> None:
    """The lines and the styles as the Python editor shows them."""
    assert [row["cells"] for row in got_rows] == [row["cells"] for row in want["rows"]]
    assert got_rows == want["rows"]
    assert [style["name"] for style in got_styles] == [style["name"] for style in want["styles"]]
    for got, python in zip(got_styles, want["styles"]):
        assert f"{got['name']} ({got['lines']} lines)" == python["label"]
        assert got["values"] == python["values"]
        assert got["qt"] == python["qt"]


# ---- what the button does with a row ----

def test_the_reference_has_every_kind_of_row():
    outcomes = {case["outcome"] for case in REQUESTS}
    assert outcomes == {"editor", "ocr", "message"}
    assert {case["row"]["source"] for case in REQUESTS} == {"Source 1", "Source 2", "Source 3", "External"}
    assert any(case["row"].get("is_generated") for case in REQUESTS)
    assert len(REQUESTS) == 100 and len(READY) == 14 and len(VIEWS) == 81


@pytest.mark.parametrize("index", range(len(REQUESTS)), ids=lambda i: f"{REQUESTS[i]['row']['source']}-{REQUESTS[i]['row']['codec_id'] or 'none'}-{i}")
def test_a_row_is_opened_as_the_python_window_opens_it(native, index):
    want, got = REQUESTS[index], native["requests"][index]
    assert got["outcome"] == want["outcome"]
    if want["outcome"] == "editor":
        assert (got["file"], got["track"], got["video"]) == (want["file"], want["track"], want["video"])
    elif want["outcome"] == "ocr":
        assert got["file"] == want["row"]["original_path"]
        assert got["track"] == (None if want["row"]["source"] == "External" else want["row"]["id"])
    else:
        assert got["code"] == REFUSED and got["said"] == want["message"]["text"]


def test_a_file_in_no_source_is_shown_on_source_1(native):
    seen = 0
    for want, got in zip(REQUESTS, native["requests"]):
        if want["row"]["source"] == "External" and want["outcome"] == "editor":
            assert got["video"] == want["sources"]["Source 1"] and got["track"] is None and got["file"] == want["row"]["original_path"]
            seen += 1
        elif want["outcome"] == "editor":
            assert got["video"] == want["sources"][want["row"]["source"]]
    assert seen > 5


def test_rows_the_editor_is_not_for(native):
    # a video row, an audio row, a row that is not there, a subtitle row whose source has no file
    assert native["other_rows"] == [NOT_FOR_TYPE, NOT_FOR_TYPE, NO_SUCH_ROW, REFUSED]


# ---- what the editor shows of a file ----

@pytest.mark.parametrize("index", range(len(VIEWS)), ids=lambda i: VIEWS[i]["name"])
def test_a_file_is_shown_as_the_python_editor_shows_it(native, index):
    want, got = VIEWS[index]["view"], native["views"][index]
    assert got["loaded"] == want["loaded"]
    if not want["loaded"]:
        return
    same_view(got["rows"], got["styles"], want)
    assert got["script"] == want["script"]
    assert got["converted"] == VIEWS[index]["name"].endswith(".srt")


def test_the_views_cover_the_edges():
    rows = [row for case in VIEWS if case["view"]["loaded"] for row in case["view"]["rows"]]
    tips = {row["cps_tip"].split(" - ")[-1] for row in rows}
    assert tips == {"", "Comfortable reading speed", "Normal reading speed", "Fast reading speed", "Too fast to read comfortably"}
    assert any(row["cells"][4] == "-" for row in rows) and any(row["grey"] for row in rows)
    assert any(row["cells"][7].startswith("* ") for row in rows)
    assert sum(1 for case in VIEWS if not case["view"]["loaded"]) >= 1
    assert any(style["label"].endswith("(0 lines)") for case in VIEWS if case["view"]["loaded"] for style in case["view"]["styles"])
    # an exact half of a character per second goes to the even number, as Python's format does it
    cps = next(case for case in VIEWS if case["name"] == "cps.ass")["view"]["rows"]
    assert [row["cells"][4] for row in cps[:6]] == ["0", "2", "2", "4", "14", "16"]


# ---- on real files ----

def shown_of(event: dict) -> tuple[list, list]:
    """vsg's edit_track event as the reference lays a view out."""
    rows = [{"cells": [str(l["number"]), str(l["layer"]), l["start"], l["end"], l["cps"], l["style"], l["actor"], l["text"]],
             "cps_color": l["cps_color"], "cps_tip": l["cps_tip"], "grey": l["comment"], "start_ms": l["start_ms"], "end_ms": l["end_ms"]}
            for l in event["lines"]]
    return rows, event["styles"]


@pytest.mark.parametrize("index", range(len(READY)), ids=lambda i: READY[i]["name"].replace(" ", "_"))
def test_a_track_is_made_ready_as_the_python_window_makes_it(media, config, tmp_path, index):
    want = READY[index]
    file = want["file"].replace("{MEDIA}", str(media))
    folder = tmp_path / "taken out"
    args = [file] + ([str(want["track"])] if want["track"] is not None else [])
    run = vsg(config, "--folder", str(folder), "edit-track", *args)
    if not want["view"]["loaded"]:
        # (a WebVTT track of a Matroska file: mkvextract's file is one neither app reads)
        assert run.status == "failed" and run.log(FAILED)
        return
    assert run.status == "ok", run.events[-3:]
    event = run.one("edit_track")
    assert event["file"] == file and event["track"] == want["track"] and event["video"] == "" and event["kept"] is True
    edit_file = Path(event["edit_file"])
    was_srt = edit_file.suffix.lower() == ".srt"
    assert event["converted"] is was_srt
    if want["track"] is None:
        assert edit_file == Path(file)  # read where it is
    else:
        assert folder in edit_file.parents
        assert edit_file.stem == Path(want["edit_name"]).stem
    if not was_srt:
        assert edit_file.name == want["edit_name"] and digest(edit_file) == want["edit_sha256"]
    fonts_folder = Path(event["fonts_folder"])
    assert folder in fonts_folder.parents and fonts_folder.is_dir()
    assert [{"name": name, "sha256": digest(fonts_folder / name)} for name in event["fonts"]] == want["fonts"]
    assert sorted(path.name for path in fonts_folder.iterdir()) == event["fonts"]
    assert [line["text"] for line in run.of("log") if "font(s) for preview" in line["text"]] == [line.removeprefix("[INFO] ") for line in want["log"]]
    rows, styles = shown_of(event)
    same_view(rows, styles, want["view"])
    if want["view"]["script"] is not None:
        assert event["script"] == want["view"]["script"]
    else:
        assert event["script"].startswith("﻿[Script Info]") or event["script"].startswith("[Script Info]")
    # nothing is written but what is taken out: no converted file, no copy of a file that is in no source
    written = sorted(path.name for path in folder.rglob("*") if path.is_file())
    assert written == sorted(event["fonts"] + ([edit_file.name] if want["track"] is not None else []))


def test_the_made_files_are_what_the_reference_was_made_of(media):
    assert {case["file"] for case in READY} == {"{MEDIA}/" + name for name in ["subs.mkv", "plain.mkv", "subs_only.mks"] + [e[0] for e in edit_media.EXTERNAL]}
    fonts = next(case for case in READY if case["name"].startswith("subs.mkv track 1"))["fonts"]
    assert [font["name"] for font in fonts] == ["font_att_1_Alpha Sans.ttf", "font_att_2_BETA.OTF", "font_att_4_gamma.ttf", "font_att_6_delta.bin"]
    # mkvmerge leaves a line out that has no length: the track in the file is not the file it was made of
    inside = next(case for case in READY if case["name"].startswith("subs.mkv track 1"))["view"]["rows"]
    outside = next(case for case in READY if case["name"] == "outside.ass")["view"]["rows"]
    assert len(inside) == 17 and len(outside) == 18


def test_without_a_folder_nothing_is_left(media, config, tmp_path):
    work = tmp_path / "work"
    run = vsg(config, "--set", f"paths.temp_root={work}", "edit-track", str(media / "subs.mkv"), "1")
    assert run.status == "ok"
    event = run.one("edit_track")
    assert event["kept"] is False and len(event["lines"]) == 17 and len(event["fonts"]) == 4
    assert Path(event["folder"]).parent == work / "style_editor"
    assert not Path(event["folder"]).exists() and not Path(event["edit_file"]).exists()
    assert [path for path in work.rglob("*") if path.is_file()] == []


def test_a_sources_fonts_are_taken_out_once(media, config, tmp_path):
    folder = tmp_path / "session"
    first = vsg(config, "--folder", str(folder), "edit-track", str(media / "subs.mkv"), "1")
    second = vsg(config, "--folder", str(folder), "edit-track", str(media / "subs.mkv"), "2")
    assert first.status == second.status == "ok"
    took_fonts = lambda run: [line["text"] for line in run.of("log") if "font(s) for preview" in line["text"]]  # noqa: E731
    assert took_fonts(first) == ["Extracted 4 font(s) for preview."] and took_fonts(second) == []
    a, b = first.one("edit_track"), second.one("edit_track")
    assert a["fonts_folder"] == b["fonts_folder"] and a["fonts"] == b["fonts"] and len(b["fonts"]) == 4
    assert Path(a["edit_file"]).parent == Path(b["edit_file"]).parent and a["edit_file"] != b["edit_file"]
    assert [style["name"] for style in b["styles"]] == ["Default", "Top"]


def test_two_files_of_one_name_are_kept_apart(media, config, tmp_path):
    other = tmp_path / "other source"
    other.mkdir()
    shutil.copy(media / "plain.mkv", other / "subs.mkv")  # the same name, another file: one SubRip track, no fonts
    folder = tmp_path / "session"
    first = vsg(config, "--folder", str(folder), "edit-track", str(media / "subs.mkv"), "1").one("edit_track")
    second = vsg(config, "--folder", str(folder), "edit-track", str(other / "subs.mkv"), "1").one("edit_track")
    assert Path(first["edit_file"]).parent != Path(second["edit_file"]).parent
    assert len(first["fonts"]) == 4 and second["fonts"] == [] and second["converted"] is True
    assert Path(first["edit_file"]).exists() and Path(second["edit_file"]).exists()


def test_a_track_that_is_not_there(media, config, tmp_path):
    run = vsg(config, "--folder", str(tmp_path / "f"), "edit-track", str(media / "subs.mkv"), "9")
    assert run.status == "failed" and run.log(FAILED)
    run = vsg(config, "edit-track", str(tmp_path / "no such file.ass"))
    assert run.status == "failed" and run.log(FAILED)
    run = vsg(config, "--folder", str(tmp_path / "g"), "edit-track", str(media / "subs.mkv"), "0")  # the video track
    assert run.status == "failed" and run.log(FAILED)


# ---- a row of a job's saved set-up ----

def test_a_row_of_a_saved_set_up(media, config, tmp_path):
    work = tmp_path / "work"
    sources = [str(media / "plain.mkv"), str(media / "subs.mkv")]
    steps = tmp_path / "steps.json"
    steps.write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}, {"signs": ["Source 2", 1]}]}),
                     encoding="utf-8")
    temp = ["--set", f"paths.temp_root={work}"]
    saved = vsg(config, *temp, "--steps", str(steps), "setup", *sources)
    assert saved.status == "ok", saved.events[-3:]
    rows = saved.one("setup")["rows"]
    assert [(row["source"], row["type"]) for row in rows] == [("Source 1", "video"), ("Source 2", "subtitles"), ("Source 2", "subtitles"), ("Source 2", "subtitles")]
    folder = tmp_path / "session"

    def row(number: int):
        return vsg(config, *temp, "--row", str(number), "--folder", str(folder), "edit-row", *sources)

    assert row(0).log(NOT_FOR_TYPE) and row(0).status == "failed"
    assert row(4).log(NO_SUCH_ROW)
    ass = row(1).one("edit_track")
    assert ass["file"] == sources[1] and ass["track"] == 1 and ass["video"] == sources[1] and len(ass["lines"]) == 17
    srt = row(2).one("edit_track")
    assert srt["track"] == 3 and srt["converted"] is True and srt["video"] == sources[1]
    # (a subtitle file that is in no source is not in a set-up that is opened again, as in the Python app: its rule is the unit cases')
    signs = row(3).one("edit_track")  # a signs track is opened on the track it is made of
    assert (signs["file"], signs["track"], signs["lines"], signs["styles"]) == (ass["file"], ass["track"], ass["lines"], ass["styles"])
    without = vsg(config, *temp, "edit-row", *sources)
    assert without.code == 2  # --row is asked for
