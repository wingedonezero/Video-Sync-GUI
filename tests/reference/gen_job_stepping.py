"""Reference for a job with a stepped source (stepping correction in the job: src/engine): the Python app's own job,
run on made files, gives the answers.

    cd python && HIP_VISIBLE_DEVICES=0 QT_QPA_PLATFORM=offscreen <python with the app's packages> ../tests/reference/gen_job_stepping.py

Writes tests/data/job_stepping.json. With words after it, only the cases whose names hold one of them are run, what
each logged is printed, and nothing is written. The files are stepping_job_media's (a Source 1 and sources whose
delay against it changes where the programme is silent, in build/reference-work/job_stepping).

Everything is done as gen_job.py does it (the job set up in the Python app's own set-up window, the Python job run
as its worker runs it, stopped before the step named in STOP_BEFORE; the same things written down of it), and of a
stepped source besides: what the analysis noted of it for the correction.

Nothing is fetched: the speech model the correction asks for (Silero VAD) is the copy this machine has (the one
tests/data/stepping_speech.json names, found as tests/test_stepping_speech.py finds it: VSG_SPEECH_MODEL, the
programs' own .config, the installed Python app), handed to the Python app in place of its own look-up, which would
fetch a model it does not find.

The correlation needs the GPU. It is run inside this process, held to 12 GiB, as gen_job.py does.
"""

import hashlib
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fixed_here  # noqa: E402
import gen_job  # noqa: E402  (sets the environment up, holds the GPU's memory)
import stepping_job_media  # noqa: E402
import torch  # noqa: E402
import vsg_core.correction.stepping.silero_vad as silero  # noqa: E402
import vsg_core.orchestrator.pipeline as orchestrator  # noqa: E402

ROOT = gen_job.ROOT
WORK = ROOT / "build" / "reference-work" / "job_stepping"
gen_job.WORK, gen_job.MEDIA = WORK, WORK / "media"
# The step the reference stops before: it moves on as the native steps are built.
STOP_BEFORE = "AttachmentsStep"

S1, STEPPED, THREE, PLAIN, S1_LATE = "step1.mkv", "step2.mkv", "step2_three.mkv", "step2_plain.mkv", "step1_late.mkv"
# Stepping correction on, and what lets files of forty seconds be told apart into parts: windows of two seconds, and a
# part's shortest length the user's own (the usual limit is twenty seconds)
FINE = {"dense_window_s": 2.0, "dense_hop_s": 0.5, "stepping_quality_mode": "custom", "stepping_min_cluster_duration_s": 5.0}
# (the pictures of frame refinement are described in this process, as the correlation is run in it)
# The subtitles' move is on in the Python app unless set off, and off here unless set on: the cases say it.
ON = {"stepping_enabled": True, "stepping_frame_refinement_run_in_subprocess": False, "stepping_adjust_subtitles": True,
      "stepping_adjust_subtitles_no_audio": True, **FINE}
VIDEO, OWN_SOUND = {"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}
EARLIER = {**ON, "sync_mode": "allow_negative"}
SOUND_AND_LINES = [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]
# name, the files of Source 1 and 2, settings that differ from the defaults (by the Python names), the set-up's steps
CASES = [
    ("a stepped source's sound and subtitles", [S1, STEPPED], ON,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("a stepped source's sound and subtitles, negative delays allowed", [S1, STEPPED], {**ON, "sync_mode": "allow_negative"},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("three parts, only the sound edited", [S1, THREE], {**ON, "sync_mode": "allow_negative"}, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("a stepped source's subtitles alone", [S1, STEPPED], ON, [VIDEO, OWN_SOUND, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("a stepped source nothing is taken from", [S1, STEPPED], ON, [VIDEO, OWN_SOUND]),
    ("stepping correction switched off", [S1, STEPPED], {**ON, "stepping_enabled": False}, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]),
    ("parts too short for the usual limits", [S1, STEPPED], {**ON, "stepping_quality_mode": "normal", "stepping_min_cluster_duration_s": 20.0},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]),
    ("a source without steps", [S1, PLAIN], ON, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    # ---- the correction's own settings ----
    ("the speech model is not asked", [S1, STEPPED], {**EARLIER, "stepping_silero_vad_enabled": False}, SOUND_AND_LINES),
    ("the other looks switched off", [S1, STEPPED],
     {**EARLIER, "stepping_scene_detection_enabled": False, "stepping_noise_recovery_enabled": False, "stepping_transient_detection_enabled": False,
      "stepping_frame_refinement_enabled": False}, SOUND_AND_LINES),
    ("the keyframe snap on, the cut on a keyframe already", [S1, STEPPED],
     {**EARLIER, "stepping_snap_to_video_frames": True, "stepping_video_snap_max_offset_s": 1.0, "stepping_frame_refinement_enabled": False}, SOUND_AND_LINES),
    ("no silence where the delay changes", [S1, STEPPED], {**EARLIER, "stepping_silence_threshold_db": -120.0}, SOUND_AND_LINES),
    ("the pictures are H.264: a scene change inside the silence", ["step1_h264.mkv", "step2_h264.mkv"], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("the pictures are H.264, frame refinement off: the cut stays at the scene change", ["step1_h264.mkv", "step2_h264.mkv"],
     {**EARLIER, "stepping_frame_refinement_enabled": False}, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    # ---- the tracks ----
    ("names for the corrected track and the kept original", [S1, STEPPED],
     {**EARLIER, "stepping_corrected_track_label": "Corrected", "stepping_preserved_track_label": "As on the disc"},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"default": 3}, {"name": 2}, {"name": 3}]),
    ("a stepped track asked to be FLAC", [S1, STEPPED], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"options": [2, {"convert_to_flac": True}]}]),
    ("a corrected track trimmed to the video's end", ["step1_short.mkv", STEPPED], {**ON, "trim_audio_to_video_duration": True}, SOUND_AND_LINES),
    ("Source 1's sound starts after its pictures", [S1_LATE, STEPPED], ON, SOUND_AND_LINES),
    ("Source 1's sound starts after its pictures, negative delays allowed", [S1_LATE, STEPPED], EARLIER, SOUND_AND_LINES),
    # ---- measured on the lossy tracks, and a trial track that must match better than they can ----
    ("measured on another track", [S1, STEPPED], {**EARLIER, "analysis_lang_source1": "eng", "analysis_lang_others": "eng"},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    # ---- the subtitles ----
    ("the subtitles are left to their one delay", [S1, STEPPED], {**EARLIER, "stepping_adjust_subtitles": False},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("subtitles alone, and the switch for them off", [S1, STEPPED], {**ON, "stepping_adjust_subtitles_no_audio": False},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("a line across a place goes with the part most of it is in", [S1, THREE], {**EARLIER, "stepping_boundary_mode": "majority"},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("a line across a place goes with the part its middle is in", [S1, THREE], {**EARLIER, "stepping_boundary_mode": "midpoint"},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("the subtitles' delay put into their lines, SubRip written as ASS", [S1, STEPPED], {**ON, "time_based_use_raw_values": True},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}, {"options": [4, {"convert_to_ass": True}]}]),
    ("video-verified sync and a stepped source", [S1, STEPPED], {**EARLIER, **gen_job.VERIFIED},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("video-verified sync, the stepped source's subtitles left alone", [S1, STEPPED], {**EARLIER, **gen_job.VERIFIED, "stepping_adjust_subtitles": False},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]),
    # ---- what a correction cannot put right, and what wants a look ----
    ("the source's end is another recording: the trial track is turned down", [S1, "step2_other_end.mkv"], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("sound where Source 1 is silent: the cut is longer than the silence", [S1, "step2_filled.mkv"], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("sound where Source 1 is silent, and a silence must be half a second long", [S1, "step2_filled.mkv"],
     {**EARLIER, "stepping_silence_min_duration_ms": 500.0}, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
]


class Driver(gen_job.Driver):
    build_media = staticmethod(stepping_job_media.build)


def speech_model() -> Path:
    """The Silero model file the speech reference was made with, where this machine has it."""
    made_on = json.loads((ROOT / "tests" / "data" / "stepping_speech.json").read_text(encoding="utf-8"))["made_on"]
    name = made_on["model_file"]
    places = [Path(os.environ["VSG_SPEECH_MODEL"])] if os.environ.get("VSG_SPEECH_MODEL") else []
    places += [ROOT / "dist" / "debug" / ".config" / "models" / "silero_vad" / name,
               Path.home() / "Applications" / "Media Tools" / "My Programs" / "Video-Sync-GUI" / "models" / "silero_vad" / name]
    for place in places:
        if place.is_file() and hashlib.sha256(place.read_bytes()).hexdigest() == made_on["model_sha256"]:
            return place
    raise SystemExit("the Silero model of tests/data/stepping_speech.json is not on this machine: nothing is fetched for a reference")


def flags_of(ctx, temp: str) -> dict:
    """What the analysis noted of each stepped source for its correction (Context.segment_flags)."""
    return {key: {"subs_only": flag["subs_only"], "base_delay": flag["base_delay"], "valid_clusters": sorted(int(c) for c in flag["valid_clusters"]),
                  "invalid_clusters": sorted(int(c) for c in flag["invalid_clusters"]), "correction_mode": flag["correction_mode"],
                  "fallback_mode": flag["fallback_mode"],
                  "stepping_data_path": gen_job.neutral(flag["stepping_data_path"], temp) if flag.get("stepping_data_path") else None}
            for key, flag in ctx.segment_flags.items()}


def main() -> None:
    fixed_here.apply()
    model = speech_model()
    silero.ensure_silero_model = lambda log=None: model  # (what the app's own gives when the model is there: its path, no line)
    driver = Driver()
    real = {STOP_BEFORE: getattr(orchestrator, STOP_BEFORE)}
    cases = []
    only = sys.argv[1:]
    for name, files, changed, steps in CASES:
        if only and not any(word in name for word in only):
            continue
        case, ctx, temp = gen_job.run_case(driver, None, (name, files, changed, steps, [], True), STOP_BEFORE, real)
        if ctx is not None:
            case["stepping"] = {"flags": flags_of(ctx, temp), "sources": ctx.stepping_sources, "detected_disabled": ctx.stepping_detected_disabled,
                                "detected_separated": ctx.stepping_detected_separated,
                                # what the correction left: every source's edit list, whose audio is corrected by it, what wants a look
                                "edls": {source: [{"start_s": s.start_s, "end_s": s.end_s, "delay_ms": s.delay_ms, "delay_raw": s.delay_raw} for s in edl]
                                         for source, edl in ctx.stepping_edls.items()},
                                "corrected": sorted(ctx.stepping_corrections),
                                "issues": [{"source": i["source"], "issue_type": i["issue_type"], "severity": i["severity"], "message": i["message"]}
                                           for i in ctx.stepping_quality_issues]}
        cases.append(case)
        if only:
            print("\n".join(case["log"]), case["error"], sep="\n")
        print(f"  {name:64s} {'stopped before ' + STOP_BEFORE if ctx is not None else 'ended: ' + (case['error'] or '').splitlines()[0][:70]}")
    if only:
        return
    target = ROOT / "tests" / "data" / "job_stepping.json"
    target.write_text(json.dumps({"made_with": {"torch": torch.__version__, "card": torch.cuda.get_device_name(0)}, "stop_before": STOP_BEFORE, "cases": cases},
                                 indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
