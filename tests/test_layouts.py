"""A job's layout and the rules of its set-up (src/jobs/layout.h, setup.h;
src/mux/chapter_source.h) against the Python app's own code, on the cases of
tests/data/layouts.json (made by tests/reference/gen_layouts.py, which runs
the Python app's layout manager and its set-up window itself).

`vsg-unit layouts` runs every case; for each the answer must be Python's:

  * the count of a job's tracks and the structure with its hash (the job's
    id is not the Python app's: it is of the sources' whole paths, so that
    two batches with the same file names do not share their layouts);
  * a set-up: what the window opens with (the rows of a saved layout put
    back, the boxes, the sources that can give the chapters), which steps
    cannot be done, the rows before OK, and the layout file that is saved;
  * a paste: whether the two jobs' tracks are the same, and the file;
  * a file that is no layout: refused with Python's reason;
  * the chapter check: ffprobe's answer read, and the reason of a refusal.

A layout file is compared as what it holds (every name and value, the lists
in order), not byte for byte: the Python app writes a row's names in the
order they came to be, which is not always the same. That the native file is
laid out as Python's json.dump(indent=2, ensure_ascii=False) lays one out is
checked on its own: written again by Python it must be the same text.

Not the Python app's, on purpose (the plan, "Fixed here"): a tick on Default
or Forced gives it to the row that was ticked, a Default can be unticked,
and a row can be moved up and down. The reference's steps leave those out
and "python_defects" shows what Python does with them."""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_UNIT

DATA = Path(__file__).parent / "data" / "layouts.json"
REFERENCE = json.loads(DATA.read_text(encoding="utf-8"))
SETUPS, PASTES = REFERENCE["setups"], REFERENCE["pastes"]

REFUSED, UNREADABLE, INCOMPATIBLE = 571, 570, 573
VIDEO_BLOCKED, NO_SUCH_TRACK, NO_SUCH_ROW, NOT_FOR_TYPE, STEP_UNKNOWN, EMPTY, SETTING_REFUSED, SOURCE_REFUSED, EXTERNAL_REFUSED = 576, 577, 578, 579, 580, 581, 586, 587, 588


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    folder = tmp_path_factory.mktemp("layouts")
    out = subprocess.run([str(VSG_UNIT), "layouts", str(DATA), str(folder)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    assert out.stderr == ""
    return json.loads(out.stdout)


def file_of(saved: dict) -> dict:
    """A saved layout as what it holds, the time of saving set aside; and that its text is laid out as Python lays one out."""
    assert "error" not in saved, saved
    assert saved["exists"] and saved["read_again"]
    held = json.loads(saved["text"])
    assert json.dumps(held, indent=2, ensure_ascii=False) == saved["text"]
    assert held.pop("saved_timestamp") == "2026-12-02T10:00:00.123456"
    return held


def test_the_reference_is_whole():
    assert len(REFERENCE["job_ids"]) == 14 and len(REFERENCE["signatures"]) == 36
    assert len(SETUPS) == 158 and sum(1 for c in SETUPS if c["file"] is not None) == 153
    assert sum(len(c["steps"]) for c in SETUPS) == 1259
    assert sum(1 for c in SETUPS for step in c["steps"] if "options" in step) >= 120
    assert sum(1 for c in SETUPS for step in c["steps"] if "source-settings" in step or "clear-source-settings" in step) >= 80
    assert sum(1 for c in SETUPS for step in c["steps"] if set(step) & {"external", "sync-to", "signs"}) >= 80
    kinds = {}
    for case in SETUPS:
        for step in case["steps"]:
            kinds[next(iter(step))] = kinds.get(next(iter(step)), 0) + 1
    assert set(kinds) == {"add", "default", "forced", "name", "move", "remove", "options", "attachments", "chapters", "source-settings",
                          "clear-source-settings", "external", "sync-to", "signs"}
    assert sum(1 for c in SETUPS if c["saved"] is not None) >= 30
    assert sum(len(c["refused"]) for c in SETUPS) >= 20
    assert len(PASTES) == 51 and sum(1 for p in PASTES if p["compatible"]) == 36
    assert len(REFERENCE["refusals"]) == 33
    assert len(REFERENCE["chapters"]["probes"]) == 35 and len(REFERENCE["chapters"]["checks"]) == 256


def test_a_jobs_id_is_of_its_sources_whole_paths(native):
    """Not the Python app's id, which is of the files' names alone: there two batches whose files have the same names
    (1.mkv, 2.mkv, ... in each) share their layouts. The rest is the Python app's: the sources by name whatever the
    order given, a source without a path left out, 16 hex digits."""
    ids = native["job_ids"]
    sources = [dict(c["sources"]) for c in REFERENCE["job_ids"]]
    assert all(len(i) == 16 and set(i) <= set("0123456789abcdef") for i in ids)
    assert sources[1] == sources[2] and list(sources[1]) != list(sources[2]) and ids[1] == ids[2]  # the order given does not matter
    assert sources[3] == {**sources[0], "Source 2": ""} and ids[3] == ids[0]  # a source without a path is left out
    assert len(set(ids)) == len(ids) - 2
    # the same file names in another folder: another job (the Python app gives the two one id)
    python = [c["id"] for c in REFERENCE["job_ids"]]
    assert sources[1] == {"Source 1": "/a/b/Show - 01.mkv", "Source 2": "/c/Show - 01.mkv"}
    assert sources[13] == {"Source 1": "/x/b/Show - 01.mkv", "Source 2": "/c/Show - 01.mkv"}
    assert python[13] == python[1] and ids[13] != ids[1]


def file_without_id(held: dict) -> dict:
    return {k: v for k, v in held.items() if k != "job_id"}


@pytest.mark.parametrize("index", range(len(REFERENCE["signatures"])))
def test_the_prints_of_a_jobs_tracks_are_the_python_apps(native, index):
    want, got = REFERENCE["signatures"][index], native["signatures"][index]
    assert got["track_signature"] == want["track_signature"]
    assert got["structure_signature"] == want["structure_signature"]
    # the count in the order the tracks are met, as Python's dict has it


def label_of(choice: list) -> str:
    """A chapter choice as the Python window words it."""
    source, usable, why_not, probed = choice
    if source == "Source 1":
        return "Source 1 (default)"
    if source == "None":
        return "None (no chapters)"
    if usable:
        return source
    return f"{source} (incompatible: {why_not})" if probed else f"{source} (probe unavailable)"


@pytest.mark.parametrize("index", range(len(SETUPS)), ids=[c["name"] for c in SETUPS])
def test_a_set_up_is_the_python_windows(native, index):
    want, got = SETUPS[index], native["setups"][index]
    opened = got["opened"]
    assert opened["listed"] == want["opened"]["listed"]
    assert opened["rows"] == want["opened"]["rows"]
    assert opened["attachments"] == want["opened"]["attachments"]
    assert opened["chapter_source"] == want["opened"]["chapter_source"]
    assert [[c[0], c[1], label_of(c)] for c in opened["chapter_choices"]] == want["opened"]["chapter_choices"]
    assert opened["from_saved"] == bool(want["saved"] and want["saved"]["enhanced_layout"])
    assert got["refused"] == want["refused"]
    assert got["before_ok"] == want["before_ok"]
    if want["file"] is None:
        assert got["file"] is None and got["not_saved"] == EMPTY
    else:
        # (the file's every part but the job's id, which is this app's own: see the test of the id)
        assert file_without_id(file_of(got["file"])) == file_without_id(want["file"])


def test_a_step_that_cannot_be_done_says_why(native):
    by_name = {c["name"]: native["setups"][i] for i, c in enumerate(SETUPS)}
    assert by_name["video of another source is not taken"]["refused_codes"] == [VIDEO_BLOCKED]
    assert by_name["a track that is not there"]["refused_codes"] == [NO_SUCH_TRACK, NO_SUCH_TRACK]
    assert by_name["Forced on a row that is no subtitle"]["refused_codes"] == [NOT_FOR_TYPE] * 2  # audio, video
    assert by_name["a row that is not there"]["refused_codes"] == [NO_SUCH_ROW] * 4
    assert by_name["chapters: a DVD cannot give them"]["refused_codes"] == [STEP_UNKNOWN]
    assert by_name["source settings of a source the job has not"]["refused_codes"] == [STEP_UNKNOWN]
    # the track settings: what the window greys out or does not show for the row's kind of track, a language it has not
    assert by_name["track settings: what a kind of track cannot have"]["refused_codes"] == [SETTING_REFUSED] * 18
    assert by_name["track settings on every kind of row, all at once"]["refused_codes"] == [SETTING_REFUSED] * 9
    assert by_name["track settings: what each kind of track can have"]["refused_codes"] == []
    # external subtitles: a file that is none (three), a place in the list that is not there (three); "Sync to" on a row
    # that is no external subtitle (two), to a source the job has not, on a row that is not there
    assert by_name["external subtitles: what cannot be done"]["refused_codes"] == [EXTERNAL_REFUSED] * 3 + [NO_SUCH_TRACK] * 3 + [
        NOT_FOR_TYPE] * 2 + [STEP_UNKNOWN, NO_SUCH_ROW]
    # a signs track is made of a text subtitle track
    assert by_name["signs tracks: what cannot be done"]["refused_codes"] == [NOT_FOR_TYPE] * 4 + [NO_SUCH_TRACK] * 3
    assert by_name["signs tracks"]["refused_codes"] == [] and by_name["external subtitles: files added and taken"]["refused_codes"] == []
    # a source's settings: a track the source has not, what is another kind of source's, nothing to clear, no such source
    assert by_name["source settings: what a source cannot have"]["refused_codes"] == [SOURCE_REFUSED] * 9 + [STEP_UNKNOWN]
    # (cleared a second time, and cleared after Reset had left nothing)
    assert by_name["source settings: Reset, and cleared from the menu"]["refused_codes"] == [SOURCE_REFUSED] * 2


def test_what_the_python_window_does_wrong_is_not_done(native):
    """A tick is the ticked row's, a Default can be unticked, a moved row is still a row."""
    want = {
        "Default ticked below the row that has it": [[0, False], [1, False], [2, True], [3, False], [4, False], [1, False], [2, False], [3, False], [0, False]],
        "the Default unticked": [[0, False], [1, False], [2, False], [3, False], [4, False], [1, False], [2, False], [3, False], [0, False]],
    }
    cases = REFERENCE["python_defects"]
    assert [c["name"] for c in cases] == [*want, "Forced ticked below the subtitle that has it", "Move Up from the menu"]
    for case, got in zip(cases, native["python_defects"], strict=True):
        assert got["every_step_done"] and got["ok"]
        if case["name"] in want:
            assert [[r[0], r[1]] for r in got["rows"]] == want[case["name"]]
            assert [[r[0], r[1]] for r in case["python_rows"]] != want[case["name"]]  # Python: the first Default stays
    forced, moved = native["python_defects"][2], native["python_defects"][3]
    assert [r[2] for r in forced["rows"]] == [False, False, False, False, True, False, False, False, False]
    assert [r[2] for r in cases[2]["python_rows"]] == [False, False, False, True, False, False, False, False, False]
    assert [r[0] for r in moved["rows"]] == [0, 2, 1, 3, 4, 1, 2, 3, 0]
    assert cases[3]["python_rows"][1] is None and cases[3]["python_ok"] is False  # Python: the row is blank and OK fails


@pytest.mark.parametrize("index", range(len(PASTES)), ids=[c["name"] for c in PASTES])
def test_a_paste_is_the_python_queues(native, index):
    want, got = PASTES[index], native["pastes"][index]
    assert "error" not in got, got
    assert got["compatible"] == want["compatible"]
    if want["compatible"]:
        assert file_without_id(file_of(got["file"])) == file_without_id(want["file"])
    else:
        assert got["code"] == INCOMPATIBLE and got["file"] is None
        name = Path(want["target_sources"][0][1]).name
        assert got["why"] == f"Skipped pasting to {name}: Incompatible track structure."


@pytest.mark.parametrize("index", range(len(REFERENCE["refusals"])))
def test_a_file_that_is_no_layout_is_refused_as_python_refuses_it(native, index):
    want, got = REFERENCE["refusals"][index], native["refusals"][index]
    assert got["valid"] == want["valid"]
    if want["valid"]:
        assert got["same_again"]
    elif want["reason"] is None:
        assert got["code"] == UNREADABLE
    else:
        assert got["code"] == REFUSED and got["reason"] == want["reason"]


def test_the_track_settings_offer_what_the_python_window_offers(native):
    want, got = REFERENCE["track_settings"], native["track_settings"]
    assert got["languages"] == want["languages"] and len(got["languages"]) == 27
    assert got["languages"][0] == ["Keep Original", "", False] and [c[1] for c in got["languages"] if c[2]] == ["und", "eng"]
    for case, offer in zip(want["offers"], got["offers"], strict=True):
        assert offer == case["offer"], (case["type"], case["codec_id"])
    by = {(c["type"], c["codec_id"]): c["offer"] for c in want["offers"]}
    assert len(by) == 108 and by["audio", "A_DTS"]["to_flac"] and not by["audio", "A_AC3"]["to_flac"] and not by["audio", "A_FLAC"]["to_flac"]
    assert by["subtitles", "S_HDMV/PGS"]["ocr"] and by["subtitles", "S_TEXT/UTF8"]["to_ass"] and by["subtitles", "S_TEXT/ASS"]["sync_exclusions"]
    assert not any(by["video", "V_MPEG4/ISO/AVC"].values())


def test_a_subtitle_file_is_taken_as_the_python_window_takes_it(native):
    """From ffprobe's own answer for each made file (kept in the reference): the track the window lists, or what it says."""
    want, got = REFERENCE["externals"], native["externals"]
    assert len(want) == 8 and sum(1 for w in want if w["track"]) == 5
    for w, g in zip(want, got, strict=True):
        if w["track"]:
            assert g == {"track": w["track"]}, w["file"]
        else:
            assert g == {"said": w["said"][0], "code": EXTERNAL_REFUSED}, w["file"]
    by = {Path(w["file"]).name: w for w in want}
    assert by["old.ssa"]["track"]["codec_id"] == "S_TEXT/ASS" and by["c.vtt"]["track"]["codec_id"] == "S_WEBVTT"
    assert by["Näme with spaces.srt"]["track"]["name"] == "Näme with spaces"
    assert {w["said"][0].split(" in ")[0] for w in want if not w["track"]} == {"[WARN] ffprobe found no subtitle stream", "[WARN] No subtitle streams found"}


def test_a_sources_settings_offer_what_the_python_window_offers(native):
    want, got = REFERENCE["source_settings"], native["source_settings"]
    assert len(want) == 13
    for w, g in zip(want, got, strict=True):
        assert g == {"choices": w["choices"], "separation": w["separation"], "opened": w["opened"]}, (w["source"], w["current"])
    # a track with nothing said of it is put together from what is known; one the source has not opens as "Auto"
    labels = [c[0] for c in want[10]["choices"]]
    assert labels[1] == 'Track 0 [JPN] "Main" (6ch) - PCM' and labels[2] == "Track 1" and "Track 5 - XY" in labels[6]
    assert want[4]["current"] == {"correlation_ref_track": 2} and want[4]["opened"]["track"] is None
    assert [w["title"] for w in want[:3]] == [f"Source {n} Correlation Settings" for n in (1, 2, 3)]
    # the rule asked directly, as a window's OK asks it (Source 1 has two audio tracks, Source 2 one): kept, or refused
    assert native["source_settings_direct"] == [0, SOURCE_REFUSED, SOURCE_REFUSED, SOURCE_REFUSED, SOURCE_REFUSED, 0, SOURCE_REFUSED, STEP_UNKNOWN, 2]


def test_the_saved_track_names_are_kept_as_python_keeps_them(native):
    want, got = REFERENCE["track_names"], native["track_names"]
    for index, (w, g) in enumerate(zip(want["start"], got["start"], strict=True)):
        assert g == {"done": w["done"], "shown": w["shown"], "file": w["file"]}, (index, w["op"])
    assert sum(1 for w in want["start"] if not w["done"]) >= 14 and len(want["start"]) == 38
    assert [g for g in got["searches"]] == [w["found"] for w in want["searches"]]
    assert sum(1 for w in want["searches"] if w["found"]) >= 14 and any(not w["found"] for w in want["searches"])
    # a file as it may be found: what is no name is left out; one that is not JSON gives no names (and is said)
    for w, g in zip(want["files"], got["files"], strict=True):
        assert g["names"] == w["names"], w["text"]
    assert [g.get("code") for g in got["files"]] == [None, None, None, None, None, 583, 583, None]


def test_ffprobes_answer_is_read_as_python_reads_it(native):
    want = [c["probe"] for c in REFERENCE["chapters"]["probes"]]
    for index, (w, g) in enumerate(zip(want, native["chapters"]["probes"], strict=True)):
        assert g == w, (index, REFERENCE["chapters"]["probes"][index]["output"])


def test_which_source_can_give_the_chapters_is_pythons_answer(native):
    want = [c["reason"] for c in REFERENCE["chapters"]["checks"]]
    assert native["chapters"]["checks"] == want
    assert sum(1 for reason in want if reason is None) >= 4 and len(set(want)) > 30
