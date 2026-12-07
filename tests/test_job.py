"""A whole job's steps (`vsg merge`, src/engine/analyze.cpp, merge.cpp and audio_step.cpp) against the Python app's own
job, on the cases of tests/data/job.json (made by tests/reference/gen_job.py).

The files are made again here (tests/reference/job_media.py): the sources of one programme with pictures, sound in
every codec the audio step tells apart, text and image subtitles, fonts and chapters. For every case the job is set up with the case's steps
(`vsg --steps <file> setup`; the reference did the same steps in the Python app's own set-up window) and run as far as
the reference ran it (`vsg merge --stop-after <step>`). The native run must

  * log the lines the Python job logged, in the same order;
  * leave the same plan: every track with its file and what is to be done with it, the delays;
  * give every audio track the same outcome (its way, its delay, what was cut or added, to the sample), and the same
    lists of what was made FLAC, not made FLAC, failed, not cut;
  * leave the same files in the job's work folder, byte for byte (the FLACs and the cut files among them);
  * or end with the same error.

What is set aside in the comparison (as for the analysis, tests/test_gpu_analyze.py): the lines that run a program,
the "[Tools]", "[Audit]" and "[Cleanup]" lines, the time of day, how long the windows and the frame matcher took, the line saying the
correlation runs in a process of its own; what an OCR run says as it goes and of the lists it loaded (without_ocr_notes);
a signs track's copy, which the Python job names with an object's
address and the native job with a count; a video's frame index (its name holds the file's time); and the serial
number of an Ogg file, which mkvextract draws anew at every run (job_media.file_sum).

The jobs with more than one source need the GPU worker and a usable GPU (the analysis measures their sound) and are
skipped without them.
"""

import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG, is_own_line
from test_gpu_correlate import needs_gpu

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import job_media  # noqa: E402

REFERENCE = json.loads((ROOT / "tests" / "data" / "job.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
# the last step the reference ran, by the step it was stopped before (a job with a row the native subtitle step cannot
# do yet is stopped a step earlier than the rest)
STEPS = {"AudioProcessingStep": "extract", "SubtitlesStep": "audio", "ChaptersStep": "subtitles", "AttachmentsStep": "chapters"}
# (a stepped source's jobs are in tests/test_gpu_job_stepping.py)
STEP = STEPS[REFERENCE["stop_before"]]
# (the Python job says the next one before it starts it)
NEXT_PHASE = {"extract": "--- Audio Processing Phase ---", "audio": "--- Subtitle Processing Phase ---", "subtitles": "--- Chapters Phase ---",
              "chapters": "--- Attachments Phase ---"}
OWN_PROCESS = "[Correlation] Running dense correlation in subprocess (GPU isolation)..."
# the Python names of the settings the cases change
SETTINGS = {"sync_mode": "analysis.sync_mode", "apply_dialog_norm_gain": "mux.apply_dialog_norm_gain",
            "trim_audio_to_video_duration": "mux.trim_audio_to_video_duration", "log_show_options_json": "log.show_options_json",
            "log_show_options_pretty": "log.show_options_pretty", "time_based_use_raw_values": "subtitle.time_based_use_raw_values",
            "subtitle_rounding": "subtitle.rounding", "subtitle_clamp_to_video_end": "subtitle.clamp_to_video_end",
            "subtitle_sync_mode": "subtitle.sync_mode", "video_verified_backend": "video_verified.backend",
            # (the pictures are always described by the GPU worker here: there is nothing to set)
            "video_verified_run_in_subprocess": None, "ocr_font_name": "ocr.font_name", "ocr_debug_output": "ocr.debug_output",
            "verify_passthrough_frames": "mux.verify_passthrough_frames", "video_verified_frame_audit": "video_verified.frame_audit",
            "video_verified_debug_report": "video_verified.debug_report", "bitmap_timing_debug_report": "subtitle.bitmap_timing_debug_report", "snap_chapters": "chapters.snap_chapters", "snap_mode": "chapters.snap_mode", "snap_threshold_ms": "chapters.snap_threshold_ms",
            "snap_starts_only": "chapters.snap_starts_only", "rename_chapters": "chapters.rename_chapters",
            # a stepped source's jobs (tests/test_gpu_job_stepping.py)
            "stepping_enabled": "analysis.stepping_enabled", "dense_window_s": "analysis.dense_window_s", "dense_hop_s": "analysis.dense_hop_s",
            "stepping_quality_mode": "analysis.stepping_quality_mode", "stepping_min_cluster_duration_s": "analysis.stepping_min_cluster_duration_s",
            # (the pictures of frame refinement are always described by the GPU worker here)
            "stepping_frame_refinement_run_in_subprocess": None,
            **{name: f"analysis.{name}" for name in (
                "stepping_silero_vad_enabled", "stepping_scene_detection_enabled", "stepping_noise_recovery_enabled", "stepping_transient_detection_enabled",
                "stepping_frame_refinement_enabled", "stepping_snap_to_video_frames", "stepping_video_snap_max_offset_s", "stepping_silence_threshold_db",
                "stepping_silence_min_duration_ms", "stepping_silence_search_window_s", "stepping_corrected_track_label", "stepping_preserved_track_label",
                "stepping_qa_threshold", "stepping_qa_min_accepted_pct", "stepping_adjust_subtitles", "stepping_adjust_subtitles_no_audio",
                "stepping_boundary_mode")},
            "analysis_lang_source1": "analysis.lang_source1", "analysis_lang_others": "analysis.lang_others"}
OCR_FOLDER, FONTS = ROOT / "tests" / "data" / "ocr_fixups" / "rules", ROOT / "tests" / "data" / "fonts" / "find"
NO_LAYOUT, STEP_FAILED, ROW_LEFT_OUT = 565, 566, 568
FLAC_KEPT, CUT_KEPT, ROUTE_CAVEAT = 607, 608, 609
ROW_FIELDS = ("source", "id", "type", "is_default", "is_forced_display", "apply_track_name", "perform_ocr", "convert_to_ass", "convert_to_flac", "rescale",
              "size_multiplier", "custom_lang", "custom_name", "is_generated", "source_track_id", "sync_to")


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("job") / "media"
    job_media.build(folder, FFMPEG)
    return folder


def vsg(work: Path, *args: str, settings: dict | None = None, program: Path | None = None) -> tuple[int, list[dict]]:
    """program: a copy of vsg in a folder of its own (a test that gives the app a model folder of its own)."""
    sets = [a for name, value in (settings or {}).items() if SETTINGS[name]
            for a in ("--set", f"{SETTINGS[name]}={str(value).lower() if isinstance(value, bool) else value}")]
    # OCR as the reference ran it: its rules and word lists (a copy: a run may add to them), no spell checker (the
    # same on every machine), the fonts folder the default OCR font is looked for in
    rules = work / "ocr_rules"
    if not rules.exists():
        shutil.copytree(OCR_FOLDER, rules)
    ocr = ["--set", f"ocr.config_dir={rules}", "--set", "ocr.spell_checker=false", "--set", f"fonts.directory={FONTS}",
           "--set", "fonts.add_from_jobs=false",  # (the fonts folder is the repo's: a job is to add nothing to it)
           # (a stepped source's cuts found the Python app's way: the seam's way is this app's own)
           "--set", "analysis.stepping_seam_placement=false",
           # (the tracks' content held against what went in: this app's own check, its lines not the Python job's)
           "--set", "mux.verify_track_content=false"]
    done = subprocess.run([str(program or VSG), "--json", "--config", str(work / "vsg.toml"), "--set", f"paths.output_folder={work / 'out'}",
                           "--set", f"paths.temp_root={work / 'temp'}", *ocr, *sets, *args], capture_output=True, text=True, timeout=900,
                          env={**os.environ, "HIP_VISIBLE_DEVICES": os.environ.get("HIP_VISIBLE_DEVICES", "0")})
    return done.returncode, [json.loads(line) for line in done.stdout.split("\n") if line.strip()]


def neutral(text: str, media: Path, temp: str | None) -> str:
    if temp:
        text = text.replace(temp, "{TEMP}")
    text = re.sub(r"0x[0-9a-f]{6,}", "0xN", re.sub(r"_generated_\w+\.", "_generated_N.", text.replace(str(media), "{MEDIA}")))
    # (an OCR report and an OCR debug folder carry the time of day in their names, and lie in the logs folder: the
    # reference's and this run's)
    text = re.sub(r"(_ocr_(?:report|debug)_)\d{8}_\d{6}", r"\1STAMP", text)
    # (a job's debug folder lies in its own folder; a frame audit's report carries the time of day in its name)
    text = re.sub(r"(?:\{WORK\}/out|/\S*/out/[^/\s]+)/debug/", "{OUT}/debug/", re.sub(r"_\d{8}_\d{6}_frame_audit", "_STAMP_frame_audit", text))
    return re.sub(r"(?:\{WORK\}/logs|/\S*/logs)(/\S*_ocr_debug_STAMP)", r"{LOGS}\1", text)


def lines_of(messages: list[str]) -> list[str]:
    """Log messages as the lines that are compared."""
    out = []
    for message in messages:
        for line in message.split("\n"):
            line = re.sub(r"^\[\d\d:\d\d:\d\d\] ?", "", line).rstrip()
            if not line or line.startswith(("$ ", "[Audit] ", "[Cleanup] ", "[Tools] ", "[Stopped after ")) or line == OWN_PROCESS:
                continue
            if is_own_line(line):  # (the summary's delay timeline, how the delay was chosen: this app's own)
                continue
            line = re.sub(r"windows in [0-9.]+s \([0-9.,]+ windows/s\)", "windows in Ns", line)
            # (how long the frame matcher's passes took)
            if line.startswith("[SlidingVerified]"):
                line = re.sub(r"(load time: |Total time: |\()[0-9]+\.[0-9]+s( \([0-9.]+s/position\))?", r"\1Ns", line)
            # (how long an OCR run took; and what the run says as it goes, "... (18%)": the model's own business,
            # which a run from kept answers has none of)
            if line.startswith("[OCR] "):
                if re.search(r"\(\d+%\)$", line):
                    continue
                line = re.sub(r"subtitles in [0-9.]+s$", "subtitles in Ns", line)
            out.append(line)
    return out


def set_up(case: dict, media: Path, work: Path) -> list[str]:
    """The job set up as the reference set it up, and its sources."""
    work.mkdir(parents=True, exist_ok=True)
    sources = [str(media / file) for file in case["files"]]
    if not case["has_layout"]:
        return sources
    steps = work / "steps.json"
    steps.write_text(json.dumps({"steps": case["steps"]}).replace("{MEDIA}", str(media)), encoding="utf-8")
    code, events = vsg(work, "--steps", str(steps), "setup", *sources)
    assert code == 0, events[-3:]
    rows = next(e for e in events if e["event"] == "layout")["layout"]["enhanced_layout"]
    rows.sort(key=lambda row: row["user_order_index"])
    # the same blueprint on both sides: the rows the Python window made are the rows this set-up made
    want = [row for row in case["manual_layout"] if row not in case["by_hand"]]
    assert [[row.get(f) for f in ROW_FIELDS] for row in rows] == [[row.get(f) for f in ROW_FIELDS] for row in want]
    by_hand_chapters = case["has_layout"] and case["saved_layout"].get("chapter_source", "Source 1") != case["chapter_source"]
    if case["by_hand"] or case.get("row_edits") or by_hand_chapters:
        # rows no set-up window makes, and the style editor's records of a row, written into the layout's file
        file, = (work / "temp" / "job_layouts").glob("*.json")
        held = json.loads(file.read_text(encoding="utf-8"))
        for row in case["by_hand"]:
            held["enhanced_layout"].append({**held["enhanced_layout"][-1], **row, "original_path": sources[int(row["source"][-1]) - 1],
                                            "user_order_index": len(held["enhanced_layout"]), "is_default": False})
        for at, fields in case.get("row_edits", {}).items():
            row = next(r for r in held["enhanced_layout"] if r["user_order_index"] == int(at))
            row.update(json.loads(json.dumps(fields).replace("{MEDIA}", str(media))))
        # (whose chapters, where the reference asked for a source the set-up window does not offer)
        held["chapter_source"] = case["chapter_source"]
        file.write_text(json.dumps(held, ensure_ascii=False, indent=2), encoding="utf-8")
    return sources


def without_ocr_notes(lines: list[str]) -> list[str]:
    """The native job's lines without what its OCR run says of its own doings: that it reads from kept answers, the
    word lists and rules it loaded and which of them it left out, a font it did not find. (The Python app writes
    those to its application log, not into the job's.)"""
    out, reading = [], False
    for line in lines:
        if line.startswith("[OCR] Language: "):
            reading = True
        elif reading and line.startswith(("[OCR] Successfully processed", "[OCR] ERROR")):
            reading = False
        elif reading:
            continue
        out.append(line)
    return out


def answers_of(case: dict, work: Path) -> list[str]:
    """What the reference's OCR stand-in answered for each image track, as files a merge reads in the model's place."""
    if not case.get("ocr_answers"):
        return []
    folder = work / "answers"
    folder.mkdir(exist_ok=True)
    for track, answers in case["ocr_answers"].items():
        (folder / f"{track}.answers.json").write_text(json.dumps({"answers": answers}), encoding="utf-8")
    return ["--answers", str(folder)]


def gpu_if_needed(case: dict):
    return pytest.param(case, id=case["name"].replace(" ", "_"), marks=[needs_gpu] if len(case["files"]) > 1 and case["has_layout"] else [])


def test_the_reference_is_whole():
    assert len(CASES) == 61 and REFERENCE["stop_before"] == "AttachmentsStep"
    assert all(c["stop_before"] == "AttachmentsStep" for c in CASES)
    # chapters: Source 1's own (snapped, renamed, moved), another source's (by the sound, by its pictures, refused,
    # without any), none
    outcomes = [c["chapter_source_outcome"] for c in CASES if c.get("chapter_source_outcome")]
    assert {(o["requested"], o["actual"]) for o in outcomes} == {("None", "None"), ("Source 2", "Source 2"), ("Source 2", "Source 1"), ("Source 9", "Source 1")}
    for part in ("via audio correlation", "via video-verified (cached)", "via video-verified (chapter donor)", "is incompatible: donor is MPEG-2/DVD",
                 "has no chapters. Falling back", "not present in this job's sources", "- Snapped 'Part A'", "- Renamed chapter 3", "No chapters found in source file",
                 "[Chapters] Shifting all timestamps by +250ms.", "[Chapters] Pinning first-in-order chapter from 00:00:00.250.000.000"):
        assert any(part in line for c in CASES for line in c["log"]), part
    ended = {c["name"]: c["error"] for c in CASES if c["error"]}
    assert ended == {"a track its file has not": "Extraction incomplete: Expected 3 tracks, got 2. Some tracks may have failed to extract.",
                     "no layout": "Manual layout required for merge.",
                     "a source without sound to measure": "Analysis incomplete: No delay calculated for Source 2. Audio correlation may have failed."}
    # Source 1's sound is given from where its pictures start
    late = next(c for c in CASES if c["name"] == "Source 1's pictures start late")
    assert late["container_delays"] == {"Source 1": {"0": 40, "1": 80}} and [i["container_delay_ms"] for i in late["items"]] == [40, 80]
    kinds = {(item["type"], item["codec_id"]) for c in CASES for item in c.get("items", [])}
    assert {("video", "V_MPEG2"), ("audio", "A_PCM/INT/LIT"), ("audio", "A_AC3"), ("audio", "A_FLAC"), ("subtitles", "S_TEXT/ASS"), ("subtitles", "S_TEXT/UTF8"),
            ("subtitles", "S_HDMV/PGS"), ("subtitles", "S_VOBSUB")} <= kinds
    assert any(item["is_generated"] for c in CASES for item in c.get("items", [])) and any(item["source"] == "External" for c in CASES for item in c.get("items", []))
    assert any(item["container_delay_ms"] for c in CASES for item in c.get("items", [])) and any(c.get("delays", {}).get("global_shift_ms") for c in CASES)
    # the audio step: every way a track goes, every kind of cut, both ends, every list
    results = [r for c in CASES for r in c.get("audio", {}).get("results", [])]
    assert len(results) == 108
    # image subtitle tracks: read by OCR (the original kept beside the text, the user's font put in, a font no one
    # has), and moved in the app (by the sound's delay, by whole frames, on Source 1's own frames)
    items = [item for c in CASES for item in c.get("items", [])]
    assert sum(1 for item in items if item["is_preserved"]) >= 5 and all(item["name"] == "Original" for item in items if item["is_preserved"])
    assert any(item["font_replacements"] and item["perform_ocr"] for item in items)
    for part in ("[OCR] Default font 'Find Alpha' -> Default, Top (attaching alpha.ttf)", "[OCR] WARNING: Default OCR font 'Nobody' not found",
                 "(vv-frame), frame_audit = True", "(correlation), frame_audit = False", "(zero), frame_audit = True",
                 "(vv-correlation-fallback)", "[PGSTiming] frame audit", "[VobSubTiming] frame audit"):
        assert any(part in line for c in CASES for line in c["log"]), part
    # video-verified sync: pictures matched (to the frame, and a frame off the sound), and pictures left alone
    said = [line for c in CASES for line in c["log"]]
    for part in ("[VideoVerified] ✓ Source 2 → Source 1: -291.667ms (audio: -250.000ms, delta: -41.667ms)", "skipping frame matching, using audio correlation",
                 "Exact frame snap: Source 2 frame k -> Source 1 frame k-6", "[FrameAudit] Corrected: ", "[Sync] Source 1 is reference",
                 "[FrameAudit] Skipped: no frame grid for target", "No subtitle tracks from other sources, skipping"):
        assert any(part in line for line in said), part
    assert {(r["route"], r["ok"]) for r in results} == {("flac", True), ("flac", False), ("passthrough", True), ("passthrough", False), ("untouched", True)}
    cuts = [r["cut"] for r in results if r["cut"]]
    assert {c["kind"] for c in cuts} == {"ac3", "truehd", "dts", "aac", "mpa", "pcm", "opus"}
    for field in ("dropped_start", "dropped_end", "dialnorm_frames", "end_overrun_ns"):
        assert any(c[field] for c in cuts), field
    assert any(c["output"] is None for c in cuts) and any(c["sync_ms"] for c in cuts)
    for field in ("silence_samples_added", "samples_trimmed_start", "samples_trimmed_end"):
        assert any(r[field] for r in results if r["route"] == "flac"), field
    for name in ("flac_conversions", "flac_conversion_skips", "flac_conversion_failures", "passthrough_cut_failures", "passthrough_warnings"):
        assert any(c.get("audio", {}).get(name) for c in CASES), name
    assert {r["detail"] for r in results if r["route"] == "untouched"} >= {"already FLAC, nothing to change"}
    assert any(item["keep_dialnorm"] is False and item["dialnorm_removed"] for c in CASES for item in c.get("items", []))


@pytest.mark.parametrize("case", [gpu_if_needed(c) for c in CASES])
def test_the_job_goes_as_the_python_job_goes(case, media, tmp_path):
    the_job_goes_as_the_python_job_goes(case, media, tmp_path)


def the_job_goes_as_the_python_job_goes(case: dict, media: Path, tmp_path: Path, set_aside: tuple = (), program: Path | None = None) -> list[dict]:
    """The comparison itself (also for the jobs of another reference file: tests/test_gpu_job_stepping.py). set_aside:
    the message numbers of lines that are this app's own and not compared. program: see vsg(). Gives the run's events
    back."""
    sources = set_up(case, media, tmp_path)
    step = STEPS[case["stop_before"]]
    code, events = vsg(tmp_path, *answers_of(case, tmp_path), "--stop-after", step, "merge", *sources, settings=case["settings"], program=program)
    done = next(e for e in events if e["event"] == "job_finished")
    plans = [e for e in events if e["event"] == "job_plan"]
    temp = plans[0]["work_folder"] if plans else None
    # the lines: the Python job's, to where the reference stopped it
    want = lines_of([neutral(line, media, None) for line in case["log"]])
    if want and want[-1] == NEXT_PHASE[step]:
        want.pop()
    got = without_ocr_notes(lines_of([neutral(e["text"], media, temp) for e in events if e["event"] == "log" and e["code"] not in set_aside]))
    # (the job's own first and last lines, and the queue's summary around them, are the queue's and not the steps')
    first = got.index("--- Analysis Phase ---") if "--- Analysis Phase ---" in got else 0
    last = got.index("=== Job Finished ===") if "=== Job Finished ===" in got else len(got)
    if case["error_kind"] == "refused":
        assert [line for line in got if line.startswith("[ERROR]")] == want
    else:
        # (an error of several lines is several lines of the log)
        assert got[first:last] == [line for line in want if not line.startswith("[FATAL ERROR] Job failed")] + \
            (lines_of([f"[FATAL ERROR] Job failed: {case['error']}"]) if case["error"] else [])

    if case["error"]:
        assert code == 1 and done["status"] == "Failed" and done["error"] == case["error"] and not plans
        # (nothing is left of a job that failed)
        assert not list((tmp_path / "temp").glob("orch_*"))
        return events
    assert code == 0 and done["status"] == "Partial" and done["reached"] == step and len(plans) == 1
    plan = plans[0]
    assert plan["step"] == step and plan["delays"] == case["delays"]["source_delays_ms"] and plan["global_shift_ms"] == case["delays"]["global_shift_ms"]
    assert plan["container_delays"] == case["container_delays"]
    # the plan: every track with its file and what is to be done with it
    mine = json.loads(neutral(json.dumps(plan["items"]), media, temp))
    for item in mine:
        assert item.pop("script_edits") is None  # (not the Python app's: no case has any)
    # (the style editor's records are held as the layout's file has them: a path in them is the test's own)
    assert mine == json.loads(json.dumps(case["items"]).replace(str(ROOT / "build" / "reference-work" / "job" / "media"), "{MEDIA}"))
    # the chapters: the file made for mkvmerge (held with the work folder's files below), whose were asked for and
    # whose are used
    assert (neutral(plan["chapters_xml"], media, temp) if plan["chapters_xml"] else None) == case["chapters_xml"]
    asked = case["chapter_source_outcome"]
    if asked:
        assert (plan["chapter_source"]["requested"], plan["chapter_source"]["used"], plan["chapter_source"]["reason"]) == \
            (asked["requested"], asked["actual"], asked["reason"])
    else:
        assert plan["chapter_source"]["requested"] == plan["chapter_source"]["used"] == "Source 1"
    # every audio track's outcome, and the step's lists
    want_audio = case["audio"]
    assert json.loads(neutral(json.dumps(plan["audio_results"]), media, temp)) == want_audio["results"]
    for name in ("flac_conversions", "flac_conversion_skips", "flac_conversion_failures", "passthrough_cut_failures", "passthrough_warnings"):
        assert [neutral(entry, media, temp) for entry in plan[name]] == want_audio[name], name
    codes = [e["code"] for e in events if e["event"] == "log"]
    assert codes.count(FLAC_KEPT) == len(want_audio["flac_conversion_failures"]) and codes.count(CUT_KEPT) == len(want_audio["passthrough_cut_failures"])
    assert codes.count(ROUTE_CAVEAT) == len(want_audio["passthrough_warnings"])
    # the files the steps left, byte for byte
    left = {}
    for path in sorted(Path(temp).rglob("*")):
        if path.is_file() and path.parent.name != "ffindex":
            left[neutral(str(path.relative_to(temp)), media, None)] = job_media.file_sum(path)
    want_left = dict(case["files_left"])
    if any("font_replacements" in fields for fields in case.get("row_edits", {}).values()) or case.get("ocr_answers"):
        # (set aside: the dump of everything a track holds, where a row has font replacements. The Python job hands
        # that operation the row's whole record, the font file's path in it, and so writes it into the dump; here
        # the operation is handed what it works on, a font name for each style. The plan, "Python behaviour kept".
        # And the dump of a track read by OCR: the Python app lists a line's unknown words in the order of a set,
        # which is another at every run. What such a dump holds is held against Python by tests/test_ocr_command.py.)
        left = {name: held for name, held in left.items() if not name.startswith("subtitle_data_track_")}
        want_left = {name: held for name, held in want_left.items() if not name.startswith("subtitle_data_track_")}
    assert left == want_left
    # what the job left in its debug folder (an OCR debug folder, when that setting is on)
    assert job_media.debug_facts(Path(done["folder"]) / "debug") == case["debug"]
    # an OCR run's report lies in the logs folder under the name the Python app gives it
    if case.get("ocr_answers"):
        logs = Path(next(e for e in events if e["event"] == "job_plan")["work_folder"]).parents[1] / "logs"
        mine = sorted(re.sub(r"\d{8}_\d{6}", "STAMP", p.name) for p in logs.iterdir() if "_ocr_" in p.name)
        want_logs = sorted({re.sub(r"\d{8}_\d{6}", "STAMP", name) for name in case["logs_folder"] if re.search(r"_ocr_(report|debug)_\d", name)})
        assert mine == want_logs
    return events


def test_a_job_can_end_after_a_step_there_is(media, tmp_path):
    """--stop-after <step>: the job ends there and its work folder stays. (A job that is not stopped is merged:
    tests/test_merge.py.)"""
    case = next(c for c in CASES if c["name"] == "pictures alone")
    sources = set_up(case, media, tmp_path)
    for step in ("extract", "audio", "attachments", "plan"):
        code, events = vsg(tmp_path, "--stop-after", step, "merge", *sources)
        done = next(e for e in events if e["event"] == "job_finished")
        plan, = [e for e in events if e["event"] == "job_plan"]
        assert code == 0 and done["status"] == "Partial" and done["reached"] == step and plan["step"] == step and Path(plan["work_folder"]).is_dir()
    assert next(e for e in events if e["event"] == "result") == {"event": "result", "command": "merge", "status": "ok"}
