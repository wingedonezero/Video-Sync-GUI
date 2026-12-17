"""Analyze Only and Stop in the main window (src/gui/MainWindow): the queue
handed to the engine (Engine::analyze), each job's row following its events.

The window is driven as in tests/test_gui_window.py; the files are the ones
of tests/test_gpu_analyze.py. What the rows show must be what `vsg analyze`
reports for the same sources.

These tests need the GPU worker and a usable GPU and are skipped without
them."""

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG_GUI
from test_gpu_correlate import needs_gpu

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import analyze_media  # noqa: E402

NEEDS = "Needs Configuration"


@pytest.fixture(scope="module")
def files(tmp_path_factory) -> Path:
    root = tmp_path_factory.mktemp("gui_analyze")
    analyze_media.build(root / "media", FFMPEG)
    for folder in ("Show BD", "Show DVD"):
        (root / folder).mkdir()
    for name, other in (("Show - 01.mkv", "later.mkv"), ("Show - 02.mkv", "wobbly.mkv"), ("Show - 03.mkv", "stepped.mkv")):
        os.link(root / "media" / "ref.mkv", root / "Show BD" / name)
        os.link(root / "media" / other, root / "Show DVD" / name)
    return root


def window(work: Path, steps: list[dict]) -> list[dict]:
    work.mkdir(parents=True, exist_ok=True)
    states = 0
    for step in steps:
        if step["do"] == "state":
            step["file"] = str(work / f"state{states}.json")
            states += 1
    script = work / "steps.json"
    script.write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), "--set", f"paths.output_folder={work / 'out'}", "--set",
                           f"paths.temp_root={work / 'temp'}", "--test-script", str(script)], capture_output=True, text=True, timeout=600,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen", "HIP_VISIBLE_DEVICES": os.environ.get("HIP_VISIBLE_DEVICES", "0")})
    assert done.returncode == 0, done.stderr[-3000:]
    return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8")) for i in range(states)]


def drop(*paths) -> list[dict]:
    return [{"do": "drop", "paths": [str(p) for p in paths]}, {"do": "find"}]


def jobs(state: dict) -> list:
    """Every job's row as [name, status, delays], top to bottom."""
    out = []
    for row in state["tree"]:
        for job in (row["children"] if "(batch)" in row["cells"][0] else [row]):
            out.append(job["cells"][:3])
    return out


STATE = {"do": "state"}
ANALYZE = {"do": "press", "button": "analyze"}


def test_analyze_needs_a_queue(tmp_path):
    (empty,) = window(tmp_path, [dict(STATE)])
    assert empty["buttons"]["analyze"] is False and empty["buttons"]["stop"] is False and empty["buttons"]["run"] is False


@needs_gpu
def test_the_queue_is_analysed_top_to_bottom_and_each_row_says_what_was_found(files, tmp_path):
    media = files / "media"
    before, after, selected, *more = window(tmp_path, [*drop(files / "Show BD", files / "Show DVD"), *drop(media / "ref.mkv", media / "other.mkv"),
                                                       *drop(media / "ref.mkv"), dict(STATE), dict(ANALYZE), dict(STATE),
                                                       {"do": "select", "rows": [[0, 2]]}, dict(STATE), {"do": "select", "rows": [[0, 1]]}, dict(STATE),
                                                       {"do": "select", "rows": [[1]]}, dict(STATE), {"do": "select", "rows": [[0]]}, dict(STATE)])
    assert jobs(before) == [[f"Show - 0{n}.mkv", NEEDS, ""] for n in (1, 2, 3)] + [["ref.mkv", NEEDS, ""], ["ref.mkv", NEEDS, ""]]
    assert before["buttons"]["analyze"] is True and before["buttons"]["stop"] is False
    # a job that went through says so; one whose result wants a look says that too (the wobbly source, the stepped one)
    assert jobs(after) == [["Show - 01.mkv", "Analyzed", "Source 2: -250 ms"], ["Show - 02.mkv", "Analyzed · 1 note", "Source 2: -250 ms"],
                           ["Show - 03.mkv", "Analyzed · 1 note", "Source 2: -100 ms"], ["ref.mkv", "Failed", ""],
                           ["ref.mkv", "Analyzed", "(only Source 1)"]]
    # the batch's own row sums its jobs up
    assert before["tree"][0]["cells"][1] == "3 job(s)" and after["tree"][0]["cells"][1] == "3 job(s): 3 analyzed, 2 with notes"
    assert after["status"] == "Done: 4 analyzed, 1 failed"
    # the queue can be changed again once the run is over
    assert after["buttons"] == {"add": True, "remove": True, "clear": True, "up": True, "down": False, "settings": True, "analyze": True, "run": True,
                                "stop": False}
    # every job wrote into its place: the batch's into the batch's folder, a job added alone into its own
    out = tmp_path / "out"
    assert sorted(str(p.relative_to(out)) for p in out.rglob("*.log")) == ["Show BD/Show - 01.log", "Show BD/Show - 02.log", "Show BD/Show - 03.log",
                                                                           "ref/ref.log"]
    # the panel holds what a report would: the delays, what to look at, how steady the delays were, where the job wrote
    assert selected["details"].split("\n") == [
        "Job: Show - 03.mkv", "Status: Analyzed · 1 note", "Set-up: Needs Configuration", "Delays: Source 2: -100 ms", "",
        "To look at:", "  Source 2: delays in steps, and stepping correction is off", "",
        "How steady the delays were:", "  Source 2: in 2 steps, steady inside each", "",
        f"Source 1: {files / 'Show BD' / 'Show - 03.mkv'}", f"Source 2: {files / 'Show DVD' / 'Show - 03.mkv'}", "", f"Folder: {out / 'Show BD'}",
        f"Log: {out / 'Show BD' / 'Show - 03.log'}"]
    wobbly, failed, batch = more
    assert wobbly["details"].split("\n")[1:9] == [
        "Status: Analyzed · 1 note", "Set-up: Needs Configuration", "Delays: Source 2: -250 ms", "", "To look at:",
        "  Source 2: the delay varies between windows (by up to 2.500 ms, 6 window(s) stand out)", "", "How steady the delays were:"]
    assert wobbly["details"].split("\n")[9] == "  Source 2: varies by up to 2.500 ms; 6 of 16 windows stand out"
    assert failed["details"].split("\n")[:5] == ["Job: ref.mkv", "Status: Failed", "Set-up: Needs Configuration", "", "Analysis phase failed: Analysis failed for Source 2: Could not determine a reliable delay."]
    assert batch["details"].split("\n")[3:6] == ["  Show - 01.mkv   (Source 1 + Source 2)   Analyzed", "  Show - 02.mkv   (Source 1 + Source 2)   Analyzed · 1 note",
                                                 "  Show - 03.mkv   (Source 1 + Source 2)   Analyzed · 1 note"]
    assert "  - Jobs with notes: 2" in after["log"]
    # the window's log holds the jobs' lines and the summary; the app log only how the run ended, the failure and the jobs' warnings
    assert after["log"].count("=== Job Finished ===") == 5 and "  - Successful jobs: 4" in after["log"] and "  - Failed jobs: 1" in after["log"]
    (app,) = (tmp_path / "logs").glob("vsg-gui_*.log")
    text = app.read_text(encoding="utf-8")
    assert "analyze: failed" in text and "[FATAL ERROR] Job failed: Analysis phase failed" in text and "=== Starting Job" not in text


@needs_gpu
def test_stop_ends_the_running_job_and_starts_no_other(files, tmp_path):
    media = files / "media"
    stopped, again = window(tmp_path, [*drop(files / "Show BD", files / "Show DVD"), *drop(media / "ref.mkv", media / "later.mkv"),
                                       {"do": "stop-at", "job": 2}, dict(ANALYZE), dict(STATE),
                                       # the queue is as it was: it can be run again, to its end
                                       {"do": "stop-at", "job": 0}, dict(ANALYZE), dict(STATE)])
    assert jobs(stopped) == [["Show - 01.mkv", "Analyzed", "Source 2: -250 ms"], ["Show - 02.mkv", "Stopped", ""], ["Show - 03.mkv", "Not run", ""],
                             ["ref.mkv", "Not run", ""]]
    assert stopped["tree"][0]["cells"][1] == "3 job(s): 1 analyzed"
    assert stopped["status"] == "Stopped: 1 analyzed, 0 failed"
    assert stopped["buttons"]["analyze"] is True and stopped["buttons"]["stop"] is False and stopped["buttons"]["add"] is True
    assert "[STOPPED] The job was stopped." in stopped["log"] and "  - Not run (stopped): 3" in stopped["log"]
    assert stopped["log"].count("=== Starting Job: ") == 2  # the third and the fourth were never begun
    assert list((tmp_path / "temp").iterdir()) == []  # the stopped job's work folder is gone too
    # run again, every job is done afresh: nothing of the stopped run is left on a row
    assert [row[1] for row in jobs(again)] == ["Analyzed", "Analyzed · 1 note", "Analyzed · 1 note", "Analyzed"]
    assert again["status"] == "Done: 4 analyzed, 0 failed"


@needs_gpu
def test_closing_the_window_during_a_run_stops_it_and_closes(files, tmp_path):
    # closed as the user closes it (the window's size is kept) as the first job of three begins
    window(tmp_path, [*drop(files / "Show BD", files / "Show DVD"), {"do": "close-at", "job": 1}, dict(ANALYZE)])
    logs = sorted(p.name for p in (tmp_path / "out").rglob("*.log"))
    assert logs == ["Show - 01.log"]  # the running job was stopped and no other begun: the queue was not waited out
