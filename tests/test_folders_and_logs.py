"""Where the app keeps things (src/base/folders.h, `vsg folders`) and its
own log (src/base/log.h): the app log apart from what a command does, one
file for the command line and one for every start of the window, and what
is written straight to the terminal caught.

To see what a program does with the folders next to it, a second name for
the built program is made in a folder of the test's (a hard link, as
tests/test_commands.py does): the program looks beside the name it was
started by."""

import json
import os
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import MODE, VSG, VSG_GUI, VSG_UNIT, vsg

OFFSCREEN = {**os.environ, "QT_QPA_PLATFORM": "offscreen"}
MADE_AT_START = ["config", "logs", "output", "temp", "ocr", "fonts"]
LEFT_OUT, NOT_MADE = 555, 123


def beside(folder: Path, program: Path) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    try:
        os.link(program, folder / program.name)
    except OSError:
        shutil.copy2(program, folder / program.name)
    return folder / program.name


def gui(program: Path, *args: str, steps: list | None = None, work: Path) -> subprocess.CompletedProcess:
    script = work / "steps.json"
    script.write_text(json.dumps(steps or []), encoding="utf-8")
    return subprocess.run([str(program), *args, "--test-script", str(script)], capture_output=True, text=True, timeout=300, env=OFFSCREEN)


def lines(path: Path) -> list[str]:
    """A log's lines without their date and time."""
    out = []
    for line in path.read_text(encoding="utf-8").split("\n"):
        if line:
            assert line[4] == "-" and line[13] == ":" and line[19] == " ", line
            out.append(line[20:])
    return out


def clocked(path: Path) -> list[str]:
    """A job's log: its lines without the time of day in front (a line that goes on over several has it once)."""
    out = []
    for line in path.read_text(encoding="utf-8").split("\n")[:-1]:
        if line[:1] == "[" and line[3] == ":" and line[6] == ":" and line[9:11] == "] ":
            line = line[11:]
        out.append(line)
    return out


# ---------------------------------------------------------------- folders

def test_the_folders_are_next_to_the_programs(tmp_path):
    program = beside(tmp_path / "app", VSG)
    done = subprocess.run([str(program), "--json", "folders"], capture_output=True, text=True, timeout=60)
    assert done.returncode == 0, done.stderr
    event = next(e for e in map(json.loads, done.stdout.splitlines()) if e["event"] == "folders")
    app = tmp_path / "app"
    assert event["settings_file"] == str(app / ".config" / "vsg.toml") and (app / ".config" / "vsg.toml").is_file()
    assert {f["name"]: f["path"] for f in event["folders"]} == {
        "programs": str(app), "config": str(app / ".config"), "logs": str(app / ".config" / "logs"), "output": str(app / "sync_output"),
        "temp": str(app / "temp_work"), "ocr": str(app / ".config" / "ocr"), "fonts": str(app / ".config" / "fonts"),
        "ocr_model": str(app / ".config" / "models" / "ocr" / "PaddleOCR-VL-1.5-transformers"),
        "separation_models": str(app / ".config" / "models" / "separation"), "frame_models": str(app / ".config" / "models" / "sscd"),
        "speech_model": str(app / ".config" / "models" / "silero_vad")}
    assert [f["name"] for f in event["folders"] if f["made_at_start"]] == MADE_AT_START
    # the command line makes only what it needs to run: the settings and its log
    assert {f["name"] for f in event["folders"] if f["exists"]} == {"programs", "config", "logs"}
    assert sorted(p.name for p in app.iterdir()) == [".config", "vsg"] and (app / ".config" / "logs" / "vsg.log").is_file()
    assert all(f["use"] for f in event["folders"])

    # asked to, it makes the folders the window makes when it opens, and no others
    made = subprocess.run([str(program), "--json", "folders", "make"], capture_output=True, text=True, timeout=60)
    event = next(e for e in map(json.loads, made.stdout.splitlines()) if e["event"] == "folders")
    assert [f["name"] for f in event["folders"] if f["exists"]] == ["programs", *MADE_AT_START]
    assert (app / "sync_output").is_dir() and (app / "temp_work").is_dir() and not (app / ".config" / "models").exists()


def test_a_setting_moves_a_folder(config, tmp_path):
    fonts = tmp_path / "my fonts"
    fonts.mkdir()
    sets = {"paths.output_folder": tmp_path / "out", "paths.temp_root": tmp_path / "work", "ocr.config_dir": tmp_path / "lists", "fonts.directory": fonts,
            "ocr.model_dir": tmp_path / "m1", "analysis.source_separation_model_dir": tmp_path / "m2", "video_verified.model_dir": tmp_path / "m3"}
    args = [a for name, value in sets.items() for a in ("--set", f"{name}={value}")]
    folders = {f["name"]: f for f in vsg(config, *args, "folders").one("folders")["folders"]}
    assert {name: folders[name]["path"] for name in ("output", "temp", "ocr", "fonts", "ocr_model", "separation_models", "frame_models")} == {
        "output": str(tmp_path / "out"), "temp": str(tmp_path / "work"), "ocr": str(tmp_path / "lists"), "fonts": str(fonts), "ocr_model": str(tmp_path / "m1"),
        "separation_models": str(tmp_path / "m2"), "frame_models": str(tmp_path / "m3")}
    assert folders["fonts"]["exists"] and not folders["output"]["exists"]
    # the logs are beside the settings file in use, wherever the programs are
    assert folders["logs"]["path"] == str(config.parent / "logs") and folders["config"]["path"] == str(VSG.parent / ".config")
    # a fonts folder that is named and not there counts as not named
    gone = {f["name"]: f for f in vsg(config, "--set", f"fonts.directory={tmp_path / 'nowhere'}", "folders").one("folders")["folders"]}
    assert gone["fonts"]["path"] == str(VSG.parent / ".config" / "fonts")
    assert vsg(config, "folders", "everything").code == 2


def test_a_folder_that_cannot_be_made_is_said(config, tmp_path):
    (tmp_path / "a file").write_text("in the way")
    run = vsg(config, "--set", f"paths.output_folder={tmp_path / 'a file' / 'out'}", "--set", f"paths.temp_root={tmp_path / 'work'}", "folders", "make")
    assert run.status == "failed" and [e["level"] for e in run.log(NOT_MADE)] == ["warning"]
    assert (tmp_path / "work").is_dir()  # the others are made all the same


def test_a_settings_file_from_before_the_config_folder_is_taken_along(tmp_path):
    program = beside(tmp_path / "app", VSG)
    app = tmp_path / "app"
    (app / "vsg.toml").write_text('[tools]\nmkvmerge = "/somewhere/else"\n')
    done = subprocess.run([str(program), "--json", "settings"], capture_output=True, text=True, timeout=60)
    values = {e["name"]: e["value"] for e in map(json.loads, done.stdout.splitlines()) if e["event"] == "setting"}
    assert values["tools.mkvmerge"] == "/somewhere/else"
    assert not (app / "vsg.toml").exists() and (app / ".config" / "vsg.toml").is_file()
    assert any(line == f"settings file: {app / '.config' / 'vsg.toml'} (moved here from beside the programs)" for line in lines(app / ".config" / "logs" / "vsg.log"))
    # once: a file put there again is left alone, the one in .config counts
    (app / "vsg.toml").write_text('[tools]\nmkvmerge = "/another"\n')
    again = subprocess.run([str(program), "--json", "settings"], capture_output=True, text=True, timeout=60)
    assert {e["name"]: e["value"] for e in map(json.loads, again.stdout.splitlines()) if e["event"] == "setting"}["tools.mkvmerge"] == "/somewhere/else"
    assert (app / "vsg.toml").exists()


def test_the_window_makes_its_folders_when_it_opens(tmp_path):
    program = beside(tmp_path / "app", VSG_GUI)
    app = tmp_path / "app"
    done = gui(program, work=tmp_path)
    assert done.returncode == 0, done.stderr[-2000:]
    assert sorted(p.name for p in app.iterdir()) == [".config", "sync_output", "temp_work", "vsg-gui"]
    assert sorted(p.name for p in (app / ".config").iterdir()) == ["fonts", "logs", "ocr", "vsg.toml"]


# -------------------------------------------------------------- the app log

def test_which_line_goes_into_which_file(tmp_path):
    """Lines of every kind through the log itself (vsg-unit app-log)."""
    (tmp_path / "starts").mkdir()
    done = subprocess.run([str(VSG_UNIT), "app-log", str(tmp_path)], capture_output=True, text=True, timeout=60)
    assert done.returncode == 0, done.stderr
    # the app log: its first line, then what came before the file was open; of a command only the
    # warnings, the errors, a library's lines and the lines written for the app log
    assert lines(tmp_path / "app.log") == [
        "the first line", "WARNING: a warning before the file is open", "an info line before the file is open", "an info line outside a command",
        "WARNING: a command's warning (#120)", "ERROR: a command's error (#121)", "[Lib] a library's info line", "an app line inside a command",
        "WARNING: a warning while a job is open", "an app line while a job is open", "an info line after the command"]
    # a job's log: everything from when it was opened, but the detail lines and the app log's own
    assert clocked(tmp_path / "job.log") == ["an info line while a job is open", "WARNING: a warning while a job is open", "a result"]
    assert clocked(tmp_path / "debug.log") == ["an info line while a job is open", "a detail line while a job is open",
                                               "WARNING: a warning while a job is open", "a result"]
    # a window's log: a file of its own for every start (starts within one second are numbered), the newest three kept
    given = [Path(line).name for line in done.stdout.split("\n") if line]
    stem = given[0][:-len(".log")]
    assert stem.startswith("window_20") and len(stem) == len("window_2026-12-02_00-00-00")
    assert given == [f"{stem}.log", *[f"{stem}_{n}.log" for n in (2, 3, 4, 5)]]
    assert sorted(p.name for p in (tmp_path / "starts").iterdir()) == given[2:]
    assert [lines(tmp_path / "starts" / name) for name in given[2:]] == [["start 3"], ["start 4"], ["start 5"]]


def test_the_command_lines_app_log_holds_the_run_not_what_it_did(config, sample_mkv, tmp_path):
    (tmp_path / "folder").mkdir()
    listed = vsg(config, "tracks", str(sample_mkv))
    assert any(e["level"] == "info" and e["text"].startswith("$ mkvmerge -J") for e in listed.of("log"))  # a line of the command's own
    vsg(config, "jobs", str(sample_mkv), str(tmp_path / "folder"))
    vsg(config, "jobs", str(tmp_path / "missing.mkv"))
    log = lines(config.parent / "logs" / "vsg.log")
    start = "=== vsg 0.1.0 started: vsg --json --config " + str(config)
    assert log == [f"{start} tracks {sample_mkv} ===", "tracks: ok",
                   f"{start} jobs {sample_mkv} {tmp_path / 'folder'} ===",
                   f"WARNING: Source 2 is left out: Source 1 is a file and {tmp_path / 'folder'} is not a file (#{LEFT_OUT})", "jobs: ok",
                   f"{start} jobs {tmp_path / 'missing.mkv'} ===", f"ERROR: Source 1 does not exist: {tmp_path / 'missing.mkv'} (#551)", "jobs: failed"]
    assert sorted(p.name for p in (config.parent / "logs").iterdir()) == ["vsg.log"]


def test_the_command_line_is_written_as_it_could_be_typed_again(config, tmp_path):
    odd = tmp_path / "it's a file.mkv"
    vsg(config, "jobs", str(odd))
    quoted = "'" + str(odd).replace("'", "'\"'\"'") + "'"  # as a shell takes it: the quote closed, a quote in double quotes, opened again
    assert lines(config.parent / "logs" / "vsg.log")[0].endswith(f" jobs {quoted} ===")


def test_the_command_lines_app_log_is_put_aside_when_it_is_large(config):
    logs = config.parent / "logs"
    logs.mkdir()
    (logs / "vsg.log").write_bytes(b"x" * (2 * 1024 * 1024 + 1))
    for n, text in ((1, "one"), (2, "two"), (3, "three")):
        (logs / f"vsg.log.{n}").write_text(text)
    vsg(config, "version")
    vsg(config, "settings")
    assert sorted(p.name for p in logs.iterdir()) == ["vsg.log", "vsg.log.1", "vsg.log.2", "vsg.log.3"]
    assert (logs / "vsg.log.1").stat().st_size == 2 * 1024 * 1024 + 1  # what was the log
    assert ((logs / "vsg.log.2").read_text(), (logs / "vsg.log.3").read_text()) == ("one", "two")  # "three", the oldest, is gone
    assert lines(logs / "vsg.log")[-1] == "settings: ok"
    # a log that is not past the limit is added to
    size = (logs / "vsg.log").stat().st_size
    vsg(config, "settings")
    assert (logs / "vsg.log").stat().st_size > size and (logs / "vsg.log.1").stat().st_size == 2 * 1024 * 1024 + 1


def test_a_log_file_of_the_run_holds_its_lines_and_its_results(config, sample_mkv, tmp_path):
    out = tmp_path / "run.log"
    run = vsg(config, "--log", str(out), "tracks", str(sample_mkv))
    assert run.status == "ok"
    text = out.read_text(encoding="utf-8")
    assert clocked(out)[0] == f"$ mkvmerge -J {sample_mkv}" and "\n  #1 audio      A_AC3 [eng] delay +0 ms default\n" in text
    # added to, not written over
    vsg(config, "--log", str(out), "jobs", str(sample_mkv))
    assert out.read_text(encoding="utf-8").startswith(text) and out.read_text(encoding="utf-8").endswith(f" 1 job(s):\n  job 1\n    Source 1: {sample_mkv}\n")
    assert vsg(config, "--log", str(tmp_path / "no folder" / "run.log"), "settings").code != 0  # a log that cannot be opened stops the run


def test_every_start_of_the_window_has_a_log_of_its_own_and_ten_are_kept(config, sample_mkv, tmp_path):
    logs = config.parent / "logs"
    logs.mkdir()
    old = [f"vsg-gui_2020-01-{day:02d}_10-00-00.log" for day in range(1, 13)]
    for name in old:
        (logs / name).write_text("an old start\n")
    (logs / "vsg.log").write_text("the command line's\n")
    (logs / "notes.txt").write_text("not a log of the window\n")
    done = gui(VSG_GUI, "--config", str(config), work=tmp_path, steps=[{"do": "drop", "paths": [str(sample_mkv)]}, {"do": "find"},
                                                                         {"do": "drop", "paths": [str(tmp_path / "missing.mkv")]}, {"do": "find"}, {"do": "cancel"}])
    assert done.returncode == 0, done.stderr[-2000:]
    names = sorted(p.name for p in logs.iterdir())
    new = [n for n in names if n.startswith("vsg-gui_") and n not in old]
    assert len(new) == 1 and names == sorted(["notes.txt", "vsg.log", *old[3:], *new])  # the three oldest went
    # (what Qt says of the display it was given while the window opens is in the log too, wherever it falls)
    log = [line for line in lines(logs / new[0]) if not line.startswith("WARNING: [Qt] This plugin")]
    assert log[0] == f"=== vsg-gui 0.1.0 started: --config {config} --test-script {tmp_path / 'steps.json'} ==="
    assert log[1] == f"settings file: {config}"
    assert [line.split(":")[0] for line in log[2:13]] == [f"folder {name}" for name in ("programs", *MADE_AT_START, "ocr_model", "separation_models",
                                                                                           "frame_models", "speech_model")]
    # (a job that is added is asked whether it has a layout: a command of its own)
    assert log[-5:] == ["jobs: ok", "layout-states: ok", f"ERROR: Source 1 does not exist: {tmp_path / 'missing.mkv'} (#551)", "jobs: failed",
                        "=== vsg-gui ended ==="]
    # a second start: a second file
    assert gui(VSG_GUI, "--config", str(config), work=tmp_path).returncode == 0
    assert len([p for p in logs.iterdir() if p.name.startswith("vsg-gui_") and p.name not in old]) == 2
    assert len([p for p in logs.iterdir() if p.name.startswith("vsg-gui_")]) == 10


def test_what_is_written_straight_to_the_terminal_is_a_log_line_too(config, tmp_path):
    state = tmp_path / "state.json"
    done = gui(VSG_GUI, "--config", str(config), work=tmp_path, steps=[{"do": "stderr", "text": "libsomething: cannot find its font 4712"},
                                                                         {"do": "state", "file": str(state)}])
    assert done.returncode == 0
    assert "libsomething: cannot find its font 4712\n" in done.stderr  # the terminal still gets it, as written
    assert "WARNING: [stderr] libsomething: cannot find its font 4712" in json.loads(state.read_text())["log"]
    (log_file,) = (config.parent / "logs").glob("vsg-gui_*.log")
    assert "WARNING: [stderr] libsomething: cannot find its font 4712" in lines(log_file)


def test_a_window_step_that_cannot_be_done_still_reaches_the_terminal(config, tmp_path):
    done = gui(VSG_GUI, "--config", str(config), work=tmp_path, steps=[{"do": "find"}])
    assert done.returncode == 3 and "step 1 cannot be done" in done.stderr
    (log_file,) = (config.parent / "logs").glob("vsg-gui_*.log")
    assert any("[stderr] vsg-gui: step 1 cannot be done" in line for line in lines(log_file))


@pytest.mark.skipif(MODE != "release", reason="the debug build keeps the sanitizer's own crash report")
def test_a_crash_of_the_window_leaves_the_last_words_and_the_call_stack(config, tmp_path):
    """What was written to the terminal just before a fatal signal has not been
    read by anyone yet: it must still reach the terminal and the app log, and
    the crash's own record after it."""
    done = gui(VSG_GUI, "--config", str(config), work=tmp_path, steps=[{"do": "crash", "text": "libsomething: giving up 4713"}])
    assert done.returncode == -11
    (log_file,) = (config.parent / "logs").glob("vsg-gui_*.log")
    for text in (done.stderr, log_file.read_text(encoding="utf-8")):
        assert "libsomething: giving up 4713" in text and "vsg crashed: signal 11" in text and "call stack:" in text
        assert text.index("libsomething: giving up 4713") < text.index("vsg crashed: signal 11")
    assert "=== vsg-gui ended ===" not in log_file.read_text(encoding="utf-8")  # an orderly end has this line; a crash has not
