"""The main window (src/gui): the queue, the add pop-up, the details panel.

vsg-gui is given a list of steps (--test-script) that do what a user would:
drop paths on the window, fill the pop-up and press its button, select rows,
press the window's buttons. The step "state" writes what the window shows
(the queue's rows, the details panel, which buttons are on, the pop-up, the
log) as JSON, and that is what is checked here. No display is needed.

What the window shows has to be the engine's answer: the same jobs in the
same order as `vsg jobs`, the same tracks as `vsg track-list`."""

import json
import os
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import VSG, VSG_GUI, vsg

NEEDS = "Needs Configuration"


@pytest.fixture(scope="module")
def files(tmp_path_factory, sample_mkv) -> Path:
    root = tmp_path_factory.mktemp("gui")
    for folder, names in {"Show BD": ["Show - 01", "Show - 02", "Show - 10", "show - 3"], "Show DVD": ["Show - 01", "Show - 10"], "Movie": ["Movie BD", "Movie DVD"],
                          "No videos": []}.items():
        (root / folder).mkdir()
        for name in names:
            shutil.copy(sample_mkv, root / folder / f"{name}.mkv")
    (root / "No videos" / "notes.txt").write_text("nothing here")
    return root


def window(work: Path, steps: list[dict]) -> list[dict]:
    """Runs the steps; the states asked for, in order."""
    work.mkdir(parents=True, exist_ok=True)
    states = 0
    for step in steps:
        if step["do"] == "state":
            step["file"] = str(work / f"state{states}.json")
            states += 1
    script = work / "steps.json"
    script.write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), "--test-script", str(script)], capture_output=True, text=True, timeout=300,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8")) for i in range(states)]


def rows(state: dict) -> list:
    """The queue as nested lists of the rows' cells."""
    def of(row):
        return [row["cells"], [of(child) for child in row["children"]]] if row["children"] else [row["cells"]]
    return [of(row) for row in state["tree"]]


def names(state: dict) -> list:
    """The queue as the first cell of the rows at the top and, for a batch, of its jobs."""
    return [[row["cells"][0], [child["cells"][0] for child in row["children"]]] if "(batch)" in row["cells"][0] else row["cells"][0] for row in state["tree"]]


def drop(*paths) -> list[dict]:
    return [{"do": "drop", "paths": [str(p) for p in paths]}, {"do": "find"}]


STATE = {"do": "state"}


def test_a_folder_becomes_a_batch_and_a_file_a_job_of_its_own(files, tmp_path):
    empty, batch, both = window(tmp_path, [dict(STATE), *drop(files / "Show BD", files / "Show DVD"), dict(STATE),
                                           *drop(files / "Movie" / "Movie BD.mkv", files / "Movie" / "Movie DVD.mkv"), dict(STATE)])
    assert empty["tree"] == [] and empty["queue_label"].startswith("Queue: empty") and empty["dialog"] is None
    assert empty["buttons"] == {"add": True, "remove": False, "clear": False, "up": False, "down": False, "settings": True, "analyze": False, "run": False,
                                "stop": False}

    # the batch: one row that opens into its jobs, in the order the engine gives (`vsg jobs`)
    engine = vsg(tmp_path / "cli.toml", "jobs", str(files / "Show BD"), str(files / "Show DVD")).one("jobs")
    assert [Path(job["sources"][0][1]).name for job in engine["jobs"]] == ["Show - 01.mkv", "Show - 02.mkv", "show - 3.mkv", "Show - 10.mkv"]
    assert len(batch["tree"]) == 1 and batch["dialog"] is None
    top = batch["tree"][0]
    assert top["cells"] == ["Show BD  (batch)", "4 job(s)", "", str(files / "Show BD")] and top["open"] and top["selected"]
    assert [job["cells"] for job in top["children"]] == [[Path(job["sources"][0][1]).name, NEEDS, "", " + ".join(name for name, _ in job["sources"])]
                                                         for job in engine["jobs"]]
    assert [job["cells"][3] for job in top["children"]] == ["Source 1 + Source 2", "Source 1", "Source 1", "Source 1 + Source 2"]
    # under a job, its sources with their paths
    assert [[source["cells"] for source in job["children"]] for job in top["children"]] == [[[name, "", "", path] for name, path in job["sources"]]
                                                                                           for job in engine["jobs"]]
    assert not any(job["open"] for job in top["children"])
    assert batch["queue_label"] == "Queue: 4 job(s), 1 batch(es)"
    assert "4 job(s) found, a batch from " + str(files / "Show BD") in batch["log"]

    # then the file: a row of its own after the batch, and the one selected now
    assert names(both) == [["Show BD  (batch)", ["Show - 01.mkv", "Show - 02.mkv", "show - 3.mkv", "Show - 10.mkv"]], "Movie BD.mkv"]
    single = both["tree"][1]
    assert single["cells"] == ["Movie BD.mkv", NEEDS, "", "Source 1 + Source 2"] and single["selected"] and not both["tree"][0]["selected"]
    assert [source["cells"] for source in single["children"]] == [["Source 1", "", "", str(files / "Movie" / "Movie BD.mkv")],
                                                                 ["Source 2", "", "", str(files / "Movie" / "Movie DVD.mkv")]]
    assert both["queue_label"] == "Queue: 5 job(s), 1 batch(es)"
    assert both["buttons"] == {"add": True, "remove": True, "clear": True, "up": True, "down": False, "settings": True, "analyze": True, "run": False,
                               "stop": False}


def test_the_pop_up_says_why_nothing_was_added_and_stays_open(files, tmp_path):
    steps = []
    for paths in (["", str(files / "Movie" / "Movie BD.mkv")], [str(files / "Show BD"), str(files / "Movie" / "Movie BD.mkv")], [str(files / "missing.mkv")],
                  [str(files / "No videos"), str(files / "Show DVD")]):
        steps += [{"do": "drop", "paths": paths}, {"do": "find"}, dict(STATE), {"do": "cancel"}]
    steps += [dict(STATE)]
    no_first, mixed, missing, no_videos, after = window(tmp_path, steps)
    for state in (no_first, mixed, missing, no_videos):
        assert state["tree"] == [] and state["dialog"]["busy"] is False
    assert no_first["dialog"]["problem"] == "Source 1 (the reference) is not given"
    assert no_first["dialog"]["fields"] == ["", str(files / "Movie" / "Movie BD.mkv")]
    assert mixed["dialog"]["problem"].startswith("Source 1 is a folder, so every other source must be a folder too: Source 2 is a file")
    assert missing["dialog"]["problem"] == f"Source 1 does not exist: {files / 'missing.mkv'}"
    assert missing["dialog"]["fields"] == [str(files / "missing.mkv"), ""]  # never fewer than two fields
    assert no_videos["dialog"]["problem"] == "No matching jobs could be discovered from the provided paths."
    assert after["dialog"] is None and after["tree"] == []
    # the refusals are in the log too, as the engine's own lines
    assert "(#550)" in after["log"] and "(#553)" in after["log"] and "(#551)" in after["log"]


def test_a_source_left_out_is_a_warning_in_the_log(files, tmp_path):
    (state,) = window(tmp_path, [*drop(files / "Movie" / "Movie BD.mkv", files / "Show DVD"), dict(STATE)])
    assert rows(state) == [[["Movie BD.mkv", NEEDS, "", "Source 1"], [[["Source 1", "", "", str(files / "Movie" / "Movie BD.mkv")]]]]]
    assert "WARNING: Source 2 is left out" in state["log"] and "(#555)" in state["log"]


def test_removing_clearing_and_moving(files, tmp_path):
    movie = lambda name: files / "Movie" / f"{name}.mkv"  # noqa: E731
    steps = [*drop(movie("Movie BD")), *drop(files / "Show BD"), *drop(movie("Movie DVD")), dict(STATE),
             # the batch as a whole, up and up again (the second does nothing: it is at the top)
             {"do": "select", "rows": [[1]]}, {"do": "press", "button": "up"}, dict(STATE), {"do": "press", "button": "up"}, dict(STATE),
             # a job of the batch, down inside it
             {"do": "select", "rows": [[0, 0]]}, {"do": "press", "button": "down"}, dict(STATE),
             # the last job of the batch cannot go further down
             {"do": "select", "rows": [[0, 3]]}, dict(STATE), {"do": "press", "button": "down"},
             # a source's row stands for its job: the single job at the bottom goes up
             {"do": "expand", "rows": [[2]]}, {"do": "select", "rows": [[2, 0, 0]]}, {"do": "press", "button": "up"}, dict(STATE),
             # two rows selected: nothing moves; removing takes both jobs
             {"do": "select", "rows": [[0, 1], [2]]}, dict(STATE), {"do": "press", "button": "up"}, {"do": "press", "button": "remove"}, dict(STATE),
             # the batch's own row takes all of it
             {"do": "select", "rows": [[0]]}, {"do": "press", "button": "remove"}, dict(STATE),
             {"do": "press", "button": "clear"}, dict(STATE)]
    start, up, up_again, inside, last, single_up, two, removed, batch_gone, cleared = window(tmp_path, steps)
    show = ["Show - 01.mkv", "Show - 02.mkv", "show - 3.mkv", "Show - 10.mkv"]
    assert names(start) == ["Movie BD.mkv", ["Show BD  (batch)", show], "Movie DVD.mkv"]
    assert names(up) == [["Show BD  (batch)", show], "Movie BD.mkv", "Movie DVD.mkv"] and up["tree"][0]["selected"]
    assert (up["buttons"]["up"], up["buttons"]["down"]) == (False, True)
    assert names(up_again) == names(up)
    moved = ["Show - 02.mkv", "Show - 01.mkv", "show - 3.mkv", "Show - 10.mkv"]
    assert names(inside) == [["Show BD  (batch)", moved], "Movie BD.mkv", "Movie DVD.mkv"]
    assert [job["selected"] for job in inside["tree"][0]["children"]] == [False, True, False, False]
    assert (last["buttons"]["up"], last["buttons"]["down"]) == (True, False)
    assert names(single_up) == [["Show BD  (batch)", moved], "Movie DVD.mkv", "Movie BD.mkv"]
    assert single_up["tree"][1]["selected"] and single_up["tree"][1]["open"]  # it stays open where it goes
    assert (two["buttons"]["up"], two["buttons"]["down"], two["buttons"]["remove"]) == (False, False, True)
    assert names(removed) == [["Show BD  (batch)", ["Show - 02.mkv", "show - 3.mkv", "Show - 10.mkv"]], "Movie DVD.mkv"]
    assert removed["queue_label"] == "Queue: 4 job(s), 1 batch(es)" and removed["buttons"]["remove"] is False
    assert names(batch_gone) == ["Movie DVD.mkv"] and batch_gone["queue_label"] == "Queue: 1 job(s)"
    assert cleared["tree"] == [] and cleared["buttons"]["clear"] is False and cleared["details"] == ""


def test_a_batch_whose_last_job_is_removed_is_gone(files, tmp_path):
    one = files / "No videos" / "only.mkv"
    shutil.copy(files / "Movie" / "Movie BD.mkv", one)
    try:
        before, after = window(tmp_path, [*drop(files / "No videos"), dict(STATE), {"do": "select", "rows": [[0, 0]]}, {"do": "press", "button": "remove"},
                                          dict(STATE)])
    finally:
        one.unlink()
    assert names(before) == [["No videos  (batch)", ["only.mkv"]]]  # a folder with one video is still a batch
    assert after["tree"] == []


def test_the_details_panel_shows_what_is_selected(files, tmp_path):
    first, second = files / "Movie" / "Movie BD.mkv", files / "Movie" / "Movie DVD.mkv"
    steps = [*drop(files / "Show BD", files / "Show DVD"), dict(STATE), *drop(first, second), dict(STATE), {"do": "select", "rows": [[1, 0, 1]]}, dict(STATE),
             {"do": "select", "rows": [[1, 0, 0]]}, {"do": "select", "rows": [[1, 0, 1]]}, dict(STATE), {"do": "double-click", "rows": [[1]]}, dict(STATE)]
    batch, job, source, again, clicked = window(tmp_path, steps)
    assert batch["details"].split("\n") == [f"Batch: {files / 'Show BD'}", "4 job(s), run in this order:", "", "  Show - 01.mkv   (Source 1 + Source 2)",
                                            "  Show - 02.mkv   (Source 1)", "  show - 3.mkv   (Source 1)", "  Show - 10.mkv   (Source 1 + Source 2)"]
    assert job["details"].split("\n") == ["Job: Movie BD.mkv", f"Status: {NEEDS}", "", f"Source 1: {first}", f"Source 2: {second}"]
    # a source: the tracks the engine lists for the file (`vsg track-list`)
    listed = vsg(tmp_path / "cli.toml", "--role", "Source 2", "track-list", str(second)).one("track_list")["tracks"]
    assert len(listed) == 3
    assert source["details"].split("\n") == ["Source 2", str(second), "", "3 track(s):",
                                             *[f"  #{t['id']}  {t['type']:<9}  {t['description']}" for t in listed]]
    assert source["status"] == "Ready"
    # a file's tracks are read once
    assert again["details"] == source["details"]
    assert again["log"].count(f"mkvmerge -J '{second}'") == 1 and again["log"].count(f"mkvmerge -J '{first}'") == 1
    # a double click on a job opens its set-up (tests/test_gui_setup.py)
    assert again["setup"] is None and clicked["setup"]["title"] == "Manual Track Selection"
    assert [s["title"] for s in clicked["setup"]["sources"]] == ["Source 1 (Reference) Tracks ('Movie BD.mkv')", "Source 2 Tracks ('Movie DVD.mkv')"]


def test_what_qt_itself_says_goes_to_the_log_and_the_app_log(files, tmp_path):
    (state,) = window(tmp_path, [{"do": "qt-warning", "text": "a widget is unhappy 4711"}, *drop(files / "Movie" / "Movie BD.mkv"), dict(STATE)])
    assert "WARNING: [Qt] a widget is unhappy 4711" in state["log"]
    (log_file,) = (tmp_path / "logs").glob("vsg-gui_*.log")
    assert "WARNING: [Qt] a widget is unhappy 4711" in log_file.read_text(encoding="utf-8")


def test_a_step_that_cannot_be_done_ends_the_run(tmp_path):
    script = tmp_path / "steps.json"
    script.write_text(json.dumps([{"do": "find"}]), encoding="utf-8")  # no pop-up is open
    done = subprocess.run([str(VSG_GUI), "--config", str(tmp_path / "vsg.toml"), "--test-script", str(script)], capture_output=True, text=True, timeout=120,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 3 and "step 1 cannot be done" in done.stderr
    assert VSG.exists()


def test_the_log_follows_its_newest_line_unless_told_not_to(tmp_path):
    """The setting log.autoscroll, read when the window opens and again when it is changed in the settings window."""
    listing = {"do": "menu", "text": "List the Settings"}  # a hundred lines and more: the log has to scroll
    follows, stays = window(tmp_path / "a", [dict(listing), dict(STATE),
                                             {"do": "press", "button": "settings"}, {"do": "set-value", "name": "log.autoscroll", "value": "false"},
                                             {"do": "save-settings"}, dict(listing), dict(STATE)])
    assert follows["log_can_scroll"] and follows["log_at_end"] is True
    assert stays["log_at_end"] is False and stays["log"].count("log.autoscroll = ") == 3  # listed twice, and said once as it was stored
    # the stored setting counts at the next start
    (off,) = window(tmp_path / "a", [dict(listing), dict(STATE)])
    assert off["log_can_scroll"] and off["log_at_end"] is False
    assert "log.autoscroll = false   (changed)" in off["log"]
