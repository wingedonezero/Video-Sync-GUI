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
VIDEO_BLOCKED, NO_SUCH_TRACK, NO_SUCH_ROW, NOT_FOR_TYPE, STEP_UNKNOWN, EMPTY = 576, 577, 578, 579, 580, 581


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
    assert len(SETUPS) == 132 and sum(1 for c in SETUPS if c["file"] is not None) == 128
    assert sum(len(c["steps"]) for c in SETUPS) == 1137
    kinds = {}
    for case in SETUPS:
        for step in case["steps"]:
            kinds[next(iter(step))] = kinds.get(next(iter(step)), 0) + 1
    assert set(kinds) == {"add", "default", "forced", "name", "move", "remove", "options", "attachments", "chapters", "source-settings"}
    assert sum(1 for c in SETUPS if c["saved"] is not None) >= 30
    assert sum(len(c["refused"]) for c in SETUPS) >= 20
    assert len(PASTES) == 42 and sum(1 for p in PASTES if p["compatible"]) == 27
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


def test_ffprobes_answer_is_read_as_python_reads_it(native):
    want = [c["probe"] for c in REFERENCE["chapters"]["probes"]]
    for index, (w, g) in enumerate(zip(want, native["chapters"]["probes"], strict=True)):
        assert g == w, (index, REFERENCE["chapters"]["probes"][index]["output"])


def test_which_source_can_give_the_chapters_is_pythons_answer(native):
    want = [c["reason"] for c in REFERENCE["chapters"]["checks"]]
    assert native["chapters"]["checks"] == want
    assert sum(1 for reason in want if reason is None) >= 4 and len(set(want)) > 30
