"""A job's analysis (`vsg analyze`, src/engine/analyze.cpp) against the
Python app's own job run to analyse only, on the cases of
tests/data/analyze.json (made by tests/reference/gen_analyze.py).

The files are made again here (tests/reference/analyze_media.py): short
Matroska files whose audio is noise moved by known amounts. For every case
the native run must log the lines the Python job logged, in the same order,
and give the same result: the status, every source's delay, the sources with
steps, the reason of a failure.

What is set aside in the comparison:

  * the lines that run a program ("$ ..."), and the two "[Tools]" lines:
    each app has its own paths and its own number of mkvmerge runs;
  * the time of day the Python app puts in front of most lines (the native
    job log has it on every line; the events carry none);
  * how long the windows took;
  * "[Audit]" and "[Cleanup]" lines (the audit trail is not built);
  * one line of the native run: it always measures in a process of its own
    and says so, as the Python app does by default. The reference is made
    with that switched off, to hold the GPU memory of the script itself.

These tests need the GPU worker and a usable GPU and are skipped without
them. The values depend on the card (tests/test_gpu_correlate.py)."""

import json
import os
import re
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG, is_own_line
from test_gpu_correlate import needs_gpu

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import analyze_media  # noqa: E402

REFERENCE = json.loads((ROOT / "tests" / "data" / "analyze.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
# Where the native app does not follow the Python app (the plan, "Fixed here"): the case, and the case whose answer is
# the right one. A language in two letters ("en") finds the same track everywhere, as the same language in three ("eng").
FIXED = {"a language in two letters": "tracks by language"}
OWN_PROCESS = "[Correlation] Running dense correlation in subprocess (GPU isolation)..."
JOB_FAILED, STEPPED_OFF = 562, 564


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("analyze") / "media"
    analyze_media.build(folder, FFMPEG)
    return folder


def run(work: Path, sources: list, settings: dict | None = None, *more: str) -> tuple[int, list[dict]]:
    sets = [a for name, value in (settings or {}).items() for a in ("--set", f"{name}={value}")]
    done = subprocess.run([str(VSG), "--json", "--config", str(work / "vsg.toml"), "--set", f"paths.output_folder={work / 'out'}",
                           "--set", f"paths.temp_root={work / 'temp'}", *sets, *more, "analyze", *[str(s) for s in sources]],
                          capture_output=True, text=True, timeout=600, env={**os.environ, "HIP_VISIBLE_DEVICES": os.environ.get("HIP_VISIBLE_DEVICES", "0")})
    return done.returncode, [json.loads(line) for line in done.stdout.split("\n") if line.strip()]


def lines_of(messages: list[str]) -> list[str]:
    """Log messages as the lines that are compared."""
    out = []
    for message in messages:
        for line in message.split("\n"):
            line = re.sub(r"^\[\d\d:\d\d:\d\d\] ?", "", line).rstrip()
            if not line or line.startswith(("$ ", "[Audit] ", "[Cleanup] ", "[Tools] ")) or line == OWN_PROCESS:
                continue
            if is_own_line(line):  # (the summary's delay timeline, how the delay was chosen: this app's own)
                continue
            out.append(re.sub(r"windows in [0-9.]+s \([0-9.,]+ windows/s\)", "windows in Ns", line))
    return out


def test_the_reference_is_whole():
    by_name = {c["name"]: c for c in CASES}
    assert len(CASES) == 28 and [c["name"] for c in CASES] == [name for name, _, _ in analyze_media.CASES]
    statuses = [c["result"]["status"] for c in CASES]
    assert statuses.count("Analyzed") == 23 and statuses.count("Failed") == 5
    # how steady the delays were: a steady source, one that wobbles by 2.5 ms, a stepped one, and the check switched off
    steady = {c["name"]: [(s["source"], s["variance_detected"], s.get("is_stepping")) for s in c["result"]["sync_stability"]] for c in CASES}
    assert steady["one source later"] == [("Source 2", False, False)]
    assert steady["a delay that varies"] == [("Source 2", True, False), ("Source 3", False, False)]
    assert steady["any variance at all is reported"] == [("Source 2", True, False), ("Source 3", False, True)]
    assert steady["stability is not looked at"] == [] and steady["nothing in common"] == []
    assert by_name["a delay that varies"]["result"]["sync_stability"][0]["max_variance_ms"] == 2.5
    assert by_name["one source later"]["result"]["delays"] == {"Source 2": -250, "Source 1": 0}
    assert by_name["three sources"]["result"]["delays"] == {"Source 2": -250, "Source 3": 80, "Source 1": 0}
    assert by_name["Source 1's audio has a container delay"]["result"]["delays"]["Source 2"] == -130   # -250 and the 120 of the track
    assert by_name["tracks by language"]["result"]["delays"]["Source 2"] == -260                        # -300 and the 40 of that track
    assert by_name["a source without audio"]["result"]["delays"] == {"Source 3": -250, "Source 1": 0}
    assert by_name["by the pictures"]["result"]["delays"]["Source 2"] == 500
    assert by_name["delays in steps, correction off"]["result"]["stepping_detected_disabled"] == ["Source 2"]
    assert by_name["delays in steps, correction on"]["result"]["stepping_sources"] == ["Source 2"]
    assert by_name["Source 1 only"]["result"]["delays"] == {}
    # with what a job's set-up says of its sources: the second tracks (300 ms apart, and the 40 of Source 1's), a track
    # that is not there
    chosen = by_name["a reference track and the sources' tracks chosen for the job"]
    assert chosen["result"]["delays"] == {"Source 2": -260, "Source 3": 40, "Source 1": 0} and len(chosen["source_settings"]) == 3
    assert by_name["a source's track chosen that it has not"]["result"]["delays"]["Source 2"] == -100  # its first track, then
    assert by_name["a reference track chosen that Source 1 has not"]["result"]["status"] == "Failed"
    assert sum(1 for c in CASES if c["source_settings"]) == 5 and NOT_OFFERED <= set(by_name)
    # the Python app's own answer to a language in two letters is a failed job
    assert by_name["a language in two letters"]["result"]["status"] == "Failed" and set(FIXED) | set(FIXED.values()) <= set(by_name)
    text = "\n".join(line for c in CASES for line in c["log"])
    for said in ("[SYNC MODE] Negative delays are ALLOWED", "[Container Delay] Audio track", "[WARN] No audio tracks found in Source 2. Skipping.",
                 "Could not determine a reliable delay", "[VideoDiff] Confidence:",
                 "[Stepping Disabled] Stepping correction is disabled", "[Stepping] No audio tracks from this source are being merged",
                 "Could not locate required audio streams for correlation.", "--- Analysis Phase: Skipped (Remux-only mode"):
        assert said in text, said


# The cases whose source settings name a track the source has not: a set-up cannot be given those (the window offers
# only the tracks there are), but a layout file may hold them; they are written into the file.
NOT_OFFERED = {"a source's track chosen that it has not", "a reference track chosen that Source 1 has not"}


def set_up(work: Path, sources: list, source_settings: dict, by_steps: bool) -> None:
    """The job's set-up saved with what it says of its sources, as a job that is run has it."""
    steps = [{"add": ["Source 1", 0]}]
    if by_steps:
        steps += [{"source-settings": {"source": source, **settings}} for source, settings in source_settings.items()]
    (work / "steps.json").write_text(json.dumps({"steps": steps}), encoding="utf-8")
    done = subprocess.run([str(VSG), "--json", "--config", str(work / "vsg.toml"), "--set", f"paths.temp_root={work / 'temp'}", "--steps",
                           str(work / "steps.json"), "setup", *[str(s) for s in sources]], capture_output=True, text=True, timeout=120)
    assert done.returncode == 0, done.stdout[-2000:]
    (saved,) = [json.loads(line) for line in done.stdout.split("\n") if line.strip() and json.loads(line)["event"] == "layout"]
    file = Path(saved["file"])
    held = json.loads(file.read_text(encoding="utf-8"))
    if by_steps:
        assert held["source_settings"] == source_settings
    else:
        held["source_settings"] = source_settings
        file.write_text(json.dumps(held, indent=2, ensure_ascii=False), encoding="utf-8")


@needs_gpu
@pytest.mark.parametrize("case", CASES, ids=lambda c: c["name"])
def test_the_job_logs_and_finds_what_the_python_job_does(media, tmp_path, case):
    if case.get("source_settings"):
        set_up(tmp_path, [media / file for file in case["files"]], case["source_settings"], case["name"] not in NOT_OFFERED)
    code, events = run(tmp_path, [media / file for file in case["files"]], case["settings"])
    answer = next(c for c in CASES if c["name"] == FIXED.get(case["name"], case["name"]))
    want = answer["result"]
    (finished,) = [e for e in events if e["event"] == "job_finished"]
    assert finished["status"] == want["status"] and finished["name"] == want["name"]
    assert {d["source"]: d["delay_ms"] for d in finished["delays"]} == (want["delays"] or {})
    assert finished["error"] == (want["error"] or "")
    for field in ("stepping_sources", "stepping_detected_disabled", "stepping_detected_separated", "sync_stability"):
        assert finished[field] == want[field], field
    # what wants a look: every source with steps, every source whose delay varies; nothing else
    noted = [(note.split(":")[0], "steps" if "delays in steps" in note else "varies") for note in finished["notes"]]
    assert noted == ([(s, "steps") for field in ("stepping_sources", "stepping_detected_disabled", "stepping_detected_separated") for s in want[field]]
                     + [(s["source"], "varies") for s in want["sync_stability"] if s["variance_detected"]])
    assert (code == 0) == (want["status"] == "Analyzed") and events[-1] == {"event": "result", "command": "analyze",
                                                                            "status": "ok" if want["status"] == "Analyzed" else "failed"}

    texts = [e["text"].replace(str(media), "{MEDIA}") for e in events if e["event"] == "log"]
    job_lines = texts[:texts.index("=== Job Finished ===") + 1]
    native, python = lines_of(job_lines), lines_of(answer["log"])
    wrong = next((i for i, (a, b) in enumerate(zip(native, python)) if a != b), min(len(native), len(python)))
    assert native == python, f"line {wrong}: {native[wrong:wrong + 2]} against Python's {python[wrong:wrong + 2]}"
    # the native run says once for every source it measures by the audio that the measuring has a process of its own
    measured = sum(1 for line in job_lines if line.startswith("[Dense Correlation] "))
    assert job_lines.count(OWN_PROCESS) == measured
    # after the job: its summary and the queue's
    assert texts[texts.index("=== Job Finished ===") + 1:] == [
        f"--- Job Summary for {want['name']}: {want['status'].upper()} ---", "", "--- Batch Summary ---",
        f"  - Successful jobs: {int(want['status'] == 'Analyzed')}", f"  - Jobs with notes: {int(bool(finished['notes']))}",
        f"  - Failed jobs: {int(want['status'] == 'Failed')}"]
    # a failure is an error line with a number; a source set aside is a warning
    errors = [e for e in events if e["event"] == "log" and e["level"] == "error"]
    # (the last two: the step's failure, then the job's; a measurement may have said its own before)
    assert (len(errors) >= 2 and errors[-1]["code"] == JOB_FAILED) if want["status"] == "Failed" else not errors


@needs_gpu
def test_a_job_added_alone_has_a_folder_and_a_log_of_its_own(media, tmp_path):
    code, events = run(tmp_path, [media / "ref.mkv", media / "later.mkv"])
    assert code == 0
    (started,) = [e for e in events if e["event"] == "job_started"]
    (finished,) = [e for e in events if e["event"] == "job_finished"]
    folder = tmp_path / "out" / "ref"
    assert started == {"event": "job_started", "entry": 0, "job": 0, "number": 1, "total": 1, "name": "ref.mkv", "folder": str(folder),
                       "log_file": str(folder / "ref.log")}
    assert (finished["folder"], finished["log_file"]) == (str(folder), str(folder / "ref.log"))
    assert sorted(p.name for p in (tmp_path / "out").iterdir()) == ["ref"] and sorted(p.name for p in folder.iterdir()) == ["ref.log"]
    # the job's log: every line of the job with the time of day in front, from its first line to its last
    log = (folder / "ref.log").read_text(encoding="utf-8").split("\n")
    assert log[-1] == "" and all(re.match(r"\[\d\d:\d\d:\d\d\] ", line) or not line or line[0] in " ─" for line in log[:-1])
    texts = [e["text"] for e in events if e["event"] == "log"]
    # (in the file a warning is marked as one and carries its number, as on the terminal)
    plain = [re.sub(r" \(#\d+\)$", "", re.sub(r"^(\[\d\d:\d\d:\d\d\] )(WARNING|ERROR): ", r"\1", line)) for line in log]
    assert lines_of(plain) == lines_of(texts[:texts.index("=== Job Finished ===") + 2])
    assert sum(line.startswith("WARNING: ", 11) for line in log) == sum(e["level"] == "warning" for e in events if e["event"] == "log")
    # (the file ends with how the job ended, after its last step)
    assert log[0].endswith("=== Starting Job: ref.mkv ===") and log[-3].endswith("=== Job Finished ===")
    assert log[-2].endswith("--- Job Summary for ref.mkv: ANALYZED ---")
    # which ffmpeg and ffprobe the job runs, each with its build alone, as the Python app writes it
    assert [re.fullmatch(r"\[\d\d:\d\d:\d\d\] \[Tools\] (ffmpeg|ffprobe): (\S.*)/\1 \((\S+)\)", line) is not None for line in log[1:3]] == [True, True]
    assert "version" not in log[1] and "Copyright" not in log[1]
    assert any(line.endswith("$ mkvmerge -J " + str(media / "ref.mkv")) for line in log)  # a program run is in the job's log
    # the job's work folder is gone when the job ends
    assert list((tmp_path / "temp").iterdir()) == []
    # the app log: that the command ran and how it ended, and of the job's lines only its warnings (here one:
    # the second file's audio starts with silence, which the decode remarks on)
    app = [line[20:] for line in (tmp_path / "logs" / "vsg.log").read_text().split("\n") if line]
    assert len(app) == 3 and app[0].startswith("=== vsg ") and app[1].startswith("WARNING: [DECODE RAW] WARNING: ") and app[2] == "analyze: ok"

    # run again: the log is this run's alone
    size = (folder / "ref.log").stat().st_size
    run(tmp_path, [media / "ref.mkv", media / "earlier.mkv"])
    again = (folder / "ref.log").read_text(encoding="utf-8")
    assert again.count("=== Starting Job: ref.mkv ===") == 1 and "earlier.mkv" in again and "later.mkv" not in again and size > 0


@needs_gpu
def test_a_folders_jobs_share_the_batchs_folder(media, tmp_path):
    first, second = tmp_path / "Show BD", tmp_path / "Show DVD"
    first.mkdir()
    second.mkdir()
    for name, ref, other in (("Show - 02.mkv", "ref.mkv", "later.mkv"), ("Show - 10.mkv", "ref.mkv", "earlier.mkv"), ("Show - 11.mkv", "ref.mkv", None)):
        os.link(media / ref, first / name)
        if other:
            os.link(media / other, second / name)
    code, events = run(tmp_path, [first, second])
    assert code == 0
    started = [e for e in events if e["event"] == "job_started"]
    finished = [e for e in events if e["event"] == "job_finished"]
    folder = tmp_path / "out" / "Show BD"
    assert [(e["entry"], e["job"], e["number"], e["total"], e["name"], e["folder"]) for e in started] == [
        (0, 0, 1, 3, "Show - 02.mkv", str(folder)), (0, 1, 2, 3, "Show - 10.mkv", str(folder)), (0, 2, 3, 3, "Show - 11.mkv", str(folder))]
    assert [{d["source"]: d["delay_ms"] for d in e["delays"]} for e in finished] == [{"Source 1": 0, "Source 2": -250}, {"Source 1": 0, "Source 2": 80}, {}]
    assert sorted(p.name for p in folder.iterdir()) == ["Show - 02.log", "Show - 10.log", "Show - 11.log"]
    assert "later" not in (folder / "Show - 10.log").read_text() and "-250ms" in (folder / "Show - 02.log").read_text()
    texts = [e["text"] for e in events if e["event"] == "log"]
    assert texts[-4:] == ["--- Batch Summary ---", "  - Successful jobs: 3", "  - Jobs with notes: 0", "  - Failed jobs: 0"]
    assert [t for t in texts if t.startswith("--- Job Summary")] == [f"--- Job Summary for Show - {n}.mkv: ANALYZED ---" for n in ("02", "10", "11")]


@needs_gpu
def test_a_job_that_fails_does_not_stop_the_next(media, tmp_path):
    first, second = tmp_path / "A", tmp_path / "B"
    first.mkdir()
    second.mkdir()
    for name, other in (("1.mkv", "other.mkv"), ("2.mkv", "later.mkv")):
        os.link(media / "ref.mkv", first / name)
        os.link(media / other, second / name)
    code, events = run(tmp_path, [first, second])
    assert code != 0 and events[-1]["status"] == "failed"
    assert [e["status"] for e in events if e["event"] == "job_finished"] == ["Failed", "Analyzed"]
    texts = [e["text"] for e in events if e["event"] == "log"]
    assert texts[-3:] == ["  - Successful jobs: 1", "  - Jobs with notes: 0", "  - Failed jobs: 1"]
    # the failure is in the app log too, the job that went well is not
    app = (tmp_path / "logs" / "vsg.log").read_text()
    assert app.count("[FATAL ERROR] Job failed: Analysis phase failed: Analysis failed for Source 2") == 1 and "analyze: failed" in app


def test_sources_that_give_no_job_are_refused(tmp_path):
    code, events = run(tmp_path, [tmp_path / "missing.mkv"])
    assert code != 0 and [e["code"] for e in events if e["event"] == "log" and e["level"] == "error"] == [551]
    empty = tmp_path / "empty"
    empty.mkdir()
    code, events = run(tmp_path, [empty])
    assert code != 0 and not [e for e in events if e["event"] == "job_started"]
    assert not (tmp_path / "out").exists()


@needs_gpu
def test_a_log_file_of_the_users_choosing_takes_the_jobs_place(media, tmp_path):
    code, events = run(tmp_path, [media / "ref.mkv", media / "later.mkv"], None, "--log", str(tmp_path / "all.log"))
    assert code == 0
    text = (tmp_path / "all.log").read_text(encoding="utf-8")
    assert "=== Starting Job: ref.mkv ===" in text and "--- Batch Summary ---" in text and "ref.mkv: Analyzed" in text
    assert list((tmp_path / "out" / "ref").iterdir()) == []


def test_the_correlate_command_refuses_the_method_of_pictures(tmp_path):
    done = subprocess.run([str(VSG), "--json", "--config", str(tmp_path / "vsg.toml"), "--set", "analysis.correlation_method=VideoDiff", "correlate",
                           "a.mkv", "b.mkv"], capture_output=True, text=True, timeout=60)
    events = [json.loads(line) for line in done.stdout.split("\n") if line.strip()]
    assert done.returncode != 0 and events[-1] == {"event": "result", "command": "correlate", "status": "failed"}
    assert "videodiff command" in events[-2]["text"]


@needs_gpu
def test_a_source_whose_settings_ask_for_separation_is_measured_that_way(media, tmp_path):
    """With a separation mode set, the source whose own settings ask for it is measured with the method and the delay
    mode for separated sources, and the others as usual. (No model is given here: the separation says so and the audio
    is used as it is; that the separation itself is the Python app's is tests/test_gpu_separate.py.)"""
    sources = [media / "ref.mkv", media / "later.mkv", media / "earlier.mkv"]
    set_up(tmp_path, sources, {"Source 2": {"correlation_source_track": None, "use_source_separation": True}}, True)
    code, events = run(tmp_path, sources, {"analysis.source_separation_mode": "instrumental",
                                           "analysis.source_separation_model_dir": str(tmp_path / "no models"),
                                           "analysis.delay_selection_mode_source_separated": "Average"})
    texts = [e["text"] for e in events if e["event"] == "log"]
    second, third = texts.index("[Analyzing Source 2]"), texts.index("[Analyzing Source 3]")
    assert texts[second + 1:second + 4] == ["[Analysis Config] Source separation enabled - using:",
                                            "  Correlation: " + next(e for e in run_settings(tmp_path) if e["name"] == "analysis.correlation_method_source_separated")["value"],
                                            "  Delay Mode: Average"]
    assert "[SOURCE SEPARATION] Applying to Source 1 vs Source 2 comparison" in texts[second:third]
    assert any("separation failed, using original audio for both" in t for t in texts[second:third])
    assert texts[third + 1] == "[Analysis Config] Standard mode - using:" and not any("[SOURCE SEPARATION]" in t for t in texts[third:])
    (finished,) = [e for e in events if e["event"] == "job_finished"]
    assert code == 0 and {d["source"]: d["delay_ms"] for d in finished["delays"]} == {"Source 2": -250, "Source 3": 80, "Source 1": 0}


def run_settings(work: Path) -> list[dict]:
    done = subprocess.run([str(VSG), "--json", "--config", str(work / "vsg.toml"), "settings"], capture_output=True, text=True, timeout=60)
    return [json.loads(line) for line in done.stdout.split("\n") if line.strip() and json.loads(line)["event"] == "setting"]
