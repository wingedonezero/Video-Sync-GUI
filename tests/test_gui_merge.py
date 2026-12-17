"""Run Queue in the main window (src/gui/MainWindow): the queue handed to the engine (Engine::merge), each job's row
following its events, a job that was never set up passed over.

The window is driven as in tests/test_gui_window.py; the files are tests/reference/job_media.py's. The jobs here have
one source each, so nothing is measured and no GPU is needed; what a merge leaves is held against the Python app in
tests/test_merge.py.
"""

import json
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT
from test_gpu_gui_analyze import STATE, drop, jobs, window
from test_job import vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import job_media  # noqa: E402

RUN = {"do": "press", "button": "run"}


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("gui_merge") / "media"
    job_media.build(folder, FFMPEG)
    return folder


def test_run_queue_merges_the_jobs_that_are_set_up_and_passes_over_the_rest(media, tmp_path):
    # one job set up (pictures, sound, a subtitle track passed on, its font; no chapters), one never set up
    steps = tmp_path / "steps.json"
    steps.write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"add": ["Source 1", 3]}, {"attachments": ["Source 1"]},
                                           {"chapters": "None"}]}), encoding="utf-8")
    assert vsg(tmp_path, "--steps", str(steps), "setup", str(media / "s1.mkv"))[0] == 0
    before, after, chosen = window(tmp_path, [*drop(media / "s1.mkv"), *drop(media / "s2.mkv"), dict(STATE), dict(RUN), dict(STATE),
                                              {"do": "select", "rows": [[0]]}, dict(STATE), {"do": "snapshot", "file": str(tmp_path / "merged.png")}])
    assert jobs(before) == [["s1.mkv", "Configured", ""], ["s2.mkv", "Needs Configuration", ""]]
    assert before["buttons"]["run"] is True and before["buttons"]["stop"] is False
    # the job that is set up is merged and says what is not built yet; the other is passed over and says why
    assert jobs(after) == [["s1.mkv", "Merged · 2 notes", "(only Source 1)"], ["s2.mkv", "Not run: not set up", ""]]
    assert after["status"] == "Done: 1 merged, 0 failed, 1 not set up (passed over)"
    assert after["buttons"]["run"] is True and after["buttons"]["analyze"] is True and after["buttons"]["stop"] is False
    output = tmp_path / "out" / "s1" / "s1.mkv"
    assert output.is_file() and f"Output: {output}" in chosen["details"] and "final audit, VideoMetadata: Display aspect ratio mismatch!" in chosen["details"]
    assert "Final audit: 2 issue(s), listed below" in chosen["details"]
    assert not (tmp_path / "out" / "s2").exists() and not list((tmp_path / "temp").glob("orch_*"))
    facts = job_media.output_facts(output, tmp_path / "apart")
    assert [t["type"] for t in facts["tracks"]] == ["video", "audio", "subtitles"] and len(facts["attachments"]) == 1
    assert (tmp_path / "merged.png").stat().st_size > 10_000


def test_a_queue_with_no_job_set_up_merges_nothing(media, tmp_path):
    before, after = window(tmp_path, [*drop(media / "s1.mkv"), dict(STATE), dict(RUN), dict(STATE)])
    assert jobs(after) == [["s1.mkv", "Not run: not set up", ""]] and after["status"] == "Done: 0 merged, 0 failed, 1 not set up (passed over)"
    assert not (tmp_path / "out").exists() or not list((tmp_path / "out").rglob("*.mkv"))


def test_a_job_a_rerun_does_not_reach_shows_nothing_of_the_run_before(media, tmp_path):
    steps = tmp_path / "steps.json"
    steps.write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"chapters": "None"}]}), encoding="utf-8")
    other = tmp_path / "files" / "s1b.mkv"
    other.parent.mkdir()
    other.write_bytes((media / "s1.mkv").read_bytes())
    for file in (media / "s1.mkv", other):
        assert vsg(tmp_path, "--steps", str(steps), "setup", str(file))[0] == 0
    first, again = window(tmp_path, [*drop(media / "s1.mkv"), *drop(other), dict(RUN), {"do": "select", "rows": [[1]]}, dict(STATE),
                                     # run again, Stop pressed as the first job begins: the second is not reached
                                     {"do": "stop-at", "job": 1}, dict(RUN), {"do": "select", "rows": [[1]]}, dict(STATE)])
    assert "Final audit:" in first["details"] and "Log:" in first["details"]
    assert jobs(again)[1][1] == "Not run"
    assert "Final audit:" not in again["details"] and str(tmp_path / "out") not in again["details"], again["details"]


def test_a_saved_layout_that_cannot_be_read_says_so_before_and_after_the_run(media, tmp_path):
    steps = tmp_path / "steps.json"
    steps.write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, {"chapters": "None"}]}), encoding="utf-8")
    assert vsg(tmp_path, "--steps", str(steps), "setup", str(media / "s1.mkv"))[0] == 0
    saved, = (tmp_path / "temp" / "job_layouts").glob("*.json")
    saved.write_text("{ not a layout", encoding="utf-8")  # (damaged)
    before, after = window(tmp_path, [*drop(media / "s1.mkv"), dict(STATE), dict(RUN), {"do": "select", "rows": [[0]]}, dict(STATE)])
    row = before["tree"][0]
    assert row["cells"][1] == "Configured ⚠️" and "the saved layout cannot be read" in row["tip"], row
    assert "its saved layout cannot be read" in after["details"], after["details"]
