"""A job with a stepped source (a source whose delay against Source 1 changes at a few places) against the Python
app's own job, on the cases of tests/data/job_stepping.json (made by tests/reference/gen_job_stepping.py).

The files are made again here (tests/reference/stepping_job_media.py): a Source 1, and sources that have its
programme later by one amount up to a silence and by another after it. Every case is set up and run as
tests/test_job.py does it, and held against the reference in the same way: its lines (the correction's among them:
the places found, made exact by the pictures, checked against Source 1, the trial track's verdict; each audio
track's way), its plan (the corrected track and the original kept beside it), every audio track's outcome, the files
in its work folder byte for byte (the file the analysis is kept in, the trial track, the corrected FLACs, the cut
originals); and besides, what the analysis noted of the stepped source.

The correction asks the speech model (Silero VAD) whether anyone speaks at a cut. The jobs that get that far are run
with a copy of the programs in a folder of their own that has the model, where this machine has the model the
reference was made with (tests/test_stepping_speech.py finds it); without it they are skipped. Nothing is fetched.

Needs the GPU worker and a usable GPU (the analysis measures the sources' sound); skipped without them.
"""

import json
import shutil
import subprocess
import sys
from array import array
from pathlib import Path

import pytest

from helpers import FFMPEG, FFPROBE, ROOT, VSG, VSG_GPU
from test_gpu_correlate import needs_gpu
from test_job import STEPS, the_job_goes_as_the_python_job_goes
from test_stepping_speech import MODEL, beside

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import stepping_job_media  # noqa: E402

REFERENCE = json.loads((ROOT / "tests" / "data" / "job_stepping.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
NOT_BUILT = 567
# The jobs whose corrected track is held against the programme itself: the track's file, how much of the
# programme's end the made source lacks (the delay of its last part, in ms), and the samples that are not the
# programme's, each with where the programme's sample went (None: it is gone).
#
# Those samples are one rule of the Python app, kept as it is (the plan, "Python behaviour kept"): a cut put at a
# silence's start is moved to the nearest zero crossing, which is one sample before the silence's first sample. The
# last sample of sound before the silence (48000 * 13.5 - 1 = 647999 of the programme, and 1223999 before the second
# silence) is then cut away with a removal, or left on the far side of an inserted silence (250 ms on: 659999).
# Where the pictures, a keyframe or a missing silence put the cut elsewhere, the track is the programme to the sample.
LAST_BEFORE_SILENCE = (647999, 1223999)
# A moved subtitle track held against where its lines belong: the track's file, the source's delay (its first part's),
# and lines with the start each is written with.
#
# Another rule of the Python app kept as it is (the plan, "Python behaviour kept"): a line is moved by how much the
# delay has changed since the first part, the sync is then left out, and mkvmerge is told to apply no delay to the
# track. So the source's own delay is in the track only where it is 0 (a job in which the global shift makes it 0: the
# first job below); in the second job every line is the first part's 250 ms later than it belongs.
LINES_AS_WRITTEN = {
    "a stepped source's sound and subtitles": ("Source_2_track_step2_3.ass", 0, {"In the first part": "0:00:05.00", "In the second part": "0:00:19.75"}),
    "a stepped source's sound and subtitles, negative delays allowed": ("Source_2_track_step2_3.ass", -250,
                                                                        {"In the first part": "0:00:05.00", "In the second part": "0:00:19.75"}),
}
TRUTH = {"a stepped source's sound and subtitles, negative delays allowed": ("corrected_Source_2_track_step2_1.flac", 500, {}),
         "no silence where the delay changes": ("corrected_Source_2_track_step2_1.flac", 500, {}),
         "a cut moved to a keyframe of Source 1": ("corrected_Source_2_track_step2_1.flac", 500, {}),
         "the other looks switched off": ("corrected_Source_2_track_step2_1.flac", 500, {647999: None}),
         "three parts, only the sound edited": ("corrected_Source_2_track_step2_three_1.flac", 400, {647999: 659999, 1223999: None})}


def asks_the_model(case: dict) -> bool:
    """The job's correction gets as far as the places to cut and asks the speech model there (a track's line says what
    the model heard)."""
    return any("VAD=" in line for line in case["log"])


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("job_stepping") / "media"
    stepping_job_media.build(folder, FFMPEG)
    return folder


@pytest.fixture(scope="module")
def app(tmp_path_factory) -> Path | None:
    """The programs in a folder of their own whose model folder holds the speech model; nothing where this machine
    has not the model the reference was made with."""
    if MODEL is None:
        return None
    folder = tmp_path_factory.mktemp("job_stepping_app")
    for program in (VSG, VSG_GPU, FFMPEG, FFPROBE):
        beside(folder, program)
    place = folder / ".config" / "models" / "silero_vad"
    place.mkdir(parents=True)
    shutil.copy2(MODEL, place / "silero_vad.jit")
    return folder / "vsg"


def test_the_reference_is_whole():
    assert len(CASES) == 28 and REFERENCE["stop_before"] == "AttachmentsStep" and all(c["stop_before"] == REFERENCE["stop_before"] for c in CASES)
    by_name = {c["name"]: c for c in CASES}
    # ---- the analysis: a source's sound in the output (two parts, three parts), its subtitles alone, nothing of
    # it, the switch off, parts the usual limits turn down, a source without steps
    noted = {name: [(key, flag["subs_only"], flag["valid_clusters"]) for key, flag in c["stepping"]["flags"].items()] for name, c in by_name.items() if not c["error"]}
    first = ["a stepped source's sound and subtitles", "a stepped source's sound and subtitles, negative delays allowed", "three parts, only the sound edited",
             "a stepped source's subtitles alone", "a stepped source nothing is taken from", "stepping correction switched off",
             "parts too short for the usual limits", "a source without steps"]
    assert [noted[name] for name in first] == [[("Source 2_1", False, [0, 1])], [("Source 2_1", False, [0, 1])], [("Source 2_1", False, [0, 1, 2])],
                                               [("Source 2_1", True, [0, 1])], [], [("Source 2_1", False, [0, 1])], [], []]
    assert noted["measured on another track"] == [("Source 2_2", False, [0, 1])]
    # with its sound in the output the source's delay is its first part's (250 ms later; 500 ms for the three parts);
    # without, and with the switch off, the delay most windows have (the second part's, 500 ms)
    delays = {name: (by_name[name]["delays"]["source_delays_ms"]["Source 2"], by_name[name]["delays"]["global_shift_ms"]) for name in first}
    assert [delays[name] for name in first] == [(0, 250), (-250, 0), (-500, 0), (-500, 0), (-500, 0), (0, 500), (0, 500), (0, 250)]
    late = by_name["Source 1's sound starts after its pictures"]
    assert late["container_delays"]["Source 1"] == {"0": 0, "1": 120, "2": 120} and late["delays"]["global_shift_ms"] == 130

    # ---- the correction: the edit lists, whose sound is corrected by them, what wants a look
    left = {name: (c["stepping"]["edls"], c["stepping"]["corrected"], [i["issue_type"] for i in c["stepping"]["issues"]]) for name, c in by_name.items() if not c["error"]}
    two_parts = [{"start_s": 0.0, "end_s": 0.0, "delay_ms": -250, "delay_raw": -250.0}, {"start_s": 14.5, "end_s": 14.5, "delay_ms": -500, "delay_raw": -500.0}]
    assert left["a stepped source's sound and subtitles"] == ({"Source 2": two_parts}, ["Source 2"], [])
    # (a place at a silence's start is one sample before the silence's first sample: see TRUTH)
    assert [(s["start_s"], s["delay_ms"]) for s in left["three parts, only the sound edited"][0]["Source 2"]] == [
        (0.0, -500), ((14 * 48000 - 1) / 48000, -250), ((25.75 * 48000 - 1) / 48000, -400)]
    assert left["a stepped source's subtitles alone"] == ({"Source 2": two_parts}, [], [])  # (an edit list for the subtitles, no sound to correct)
    for name in ("a stepped source nothing is taken from", "stepping correction switched off", "parts too short for the usual limits", "a source without steps"):
        assert left[name] == ({}, [], []), name
    assert left["the source's end is another recording: the trial track is turned down"] == ({}, [], ["correction_not_applied"])
    assert left["sound where Source 1 is silent: the cut is longer than the silence"][1:] == (["Source 2"], ["silence_overflow"])
    # the places: in a silence at its start, moved by the pictures to the frame they change over at, at the middle
    # where no silence is found, at a keyframe of Source 1
    said = [line for c in CASES for line in c["log"]]
    for part in ("[Stepping Override] Using first segment's delay: -250ms (raw: -250.000ms)", "Source 2 delay determined: -500 ms (first segment, stepping corrected).",
                 "[Stepping] Stepping correction will be applied to audio tracks from Source 2.", "[Stepping] Full stepping analysis will run for verified subtitle EDL.",
                 "from this source are being used. Skipping stepping correction.", "[Stepping] Dense analysis data saved to Source_2_1.json",
                 "[Stepping Disabled] Stepping correction is disabled - timing may be inconsistent", "[Stepping Rejected] 1/2 clusters failed validation in 'full' mode.",
                 "[SteppingCorrection] 3 chapter markers found", "[SteppingCorrection] Analysis track Source 2_1 not in layout — extracting internally...",
                 "[Scene Detect] Source 2 is MPEG-2 or interlaced — skipping video layer (audio-only mode)", "[Edit] Position: 13.750s src2 | TRIM 250.0ms (at silence zone start)",
                 "[Edit] ⚠ No silence — fallback midpoint: 14.500s src2", "[Snap] Video keyframe: 13.500s → 13.500s", "VAD= clear  → TRUE SILENCE", "→ CROSSFADE",
                 "[Multi-track ⚠ RESIDUAL] eng_AC-3 at ", "[⚠ QUALITY] Silence zone too small for correction — 140ms silence vs 250ms correction",
                 "[FrameRefine] T1 → refined splice src2_time: 13.750s → 14.500s (drift +750.0 ms, first-AFTER frame 348)",
                 "[FrameRefine] T2 @ src2_t=25.750s — BEFORE +-12f (score 1.000), AFTER +-12f (score 1.000), jump +0f (audio -4f)",
                 "[Verify] All transitions match Source 1 timeline ✓", "[QA] PASSED - median=0.0ms, std=0.0ms, 68 windows",
                 "[QA] FAILED: Not enough confident windows (55/68 = 80.9%, need 90%)", "[SteppingCorrection] QA check FAILED — skipping correction.",
                 "[SteppingCorrection] Subs-only mode — EDL with 2 segments stored.", "[Validation] No stepping correction for Source 2; its audio keeps the analysis delay.",
                 "-> corrected: stepping EDL (3 segments), one verified encode", "  edits:  T12000-696000 T708000-", "Start: delay +0.000000 ms -> 0 samples of silence",
                 "[SUCCESS] Stepping correction applied for Commentary", "(preserved original) (A_AC3) -> passthrough: kept in its codec (original kept beside the corrected track)",
                 "  end:    trimmed 456048 samples (9501.000 ms) at the video end"):
        assert any(part in line for line in said), part
    assert sum(1 for c in CASES if "stepping_data/Source_2_1.json" in c["files_left"]) == 23
    # ---- the audio step: corrected tracks, the originals kept beside them, a source left with its one delay
    results = [r for c in CASES for r in c.get("audio", {}).get("results", [])]
    assert sum(r["route"] == "corrected" and r["ok"] for r in results) == 24 and sum(r["preserved_original"] for r in results) == 24
    items = [item for c in CASES for item in c.get("items", [])]
    assert sum(item["codec_id"] == "FLAC" and item["delay_baked"] for item in items) == 24 and sum(item["is_preserved"] for item in items) == 24
    # ---- the subtitle step: a stepped source's text tracks moved part by part and then not synced (22 of its 31 rows);
    # left to their one delay when that is switched off, for the subtitles alone or altogether; a line across a place
    # by its start, by the part most of it is in, by its middle; and with video-verified sync on
    assert sum(item["stepping_adjusted"] for item in items) == 22 and sum(item["type"] == "subtitles" and item["source"] == "Source 2" for item in items) == 31
    moved = {name: [item["stepping_adjusted"] for item in c["items"] if item["type"] == "subtitles"] for name, c in by_name.items() if not c["error"]}
    assert moved["the subtitles are left to their one delay"] == [False, False] and moved["subtitles alone, and the switch for them off"] == [False, False]
    assert moved["video-verified sync and a stepped source"] == [True, True] and moved["video-verified sync, the stepped source's subtitles left alone"] == [False]
    assert noted["subtitles alone, and the switch for them off"] == [] and left["subtitles alone, and the switch for them off"] == ({}, [], [])
    for part in ("[Stepping] Adjusted 5/10 events using 'start' mode", "[Stepping] Adjusted 7/10 events using 'majority' mode",
                 "[Stepping] Adjusted 7/10 events using 'midpoint' mode", "[Stepping] 2 event(s) span stepping boundaries",
                 "[SubtitleData] Skipping time-based - stepping already applied", "[SubtitleData] Skipping video-verified - stepping already applied",
                 "[Sync] Using pre-computed video-verified delay for Source 2"):
        assert any(part in line for line in said), part
    named = by_name["names for the corrected track and the kept original"]["items"]
    assert [(i["name"], i["codec_id"], i["is_default"], i["is_preserved"]) for i in named if i["source"] == "Source 2"] == [
        ("Corrected", "FLAC", False, False), ("Commentary (Corrected)", "FLAC", True, False), ("As on the disc", "A_PCM/INT/LIT", False, True),
        ("Commentary (As on the disc)", "A_AC3", False, True)]
    # a stepped track asked to be FLAC: the Python job's own check ends the job (the plan, "Python behaviour kept")
    ended = {c["name"]: c["error"] for c in CASES if c["error"]}
    assert ended == {"a stepped track asked to be FLAC": "Audio processing validation failed:\n  - Source 2 audio track 1: flagged for FLAC conversion but neither "
                                                         "converted nor recorded as skipped/failed"}


@needs_gpu
@pytest.mark.parametrize("case", [pytest.param(c, id=c["name"].replace(" ", "_")) for c in CASES])
def test_a_job_with_a_stepped_source_goes_as_the_python_job_goes(case, media, app, tmp_path):
    if asks_the_model(case) and app is None:
        pytest.skip("the Silero model of the reference is not on this machine")
    events = the_job_goes_as_the_python_job_goes(case, media, tmp_path, program=app)
    done = next(e for e in events if e["event"] == "job_finished")
    if case["error"]:
        return
    want = case["stepping"]
    # what the correction left: every stepped source's edit list, whose audio is corrected by it, what wants a look
    left = next(e for e in events if e["event"] == "job_plan")["stepping"]
    assert (left["edls"], left["corrected"], left["issues"]) == (want["edls"], want["corrected"], want["issues"])
    assert (done["stepping_sources"], done["stepping_detected_disabled"], done["stepping_detected_separated"]) == (
        want["sources"], want["detected_disabled"], want["detected_separated"])
    # what the analysis noted for the correction: the track it measured, the groups that passed, the file it kept
    noted = {f"{n['source']}_{n['track_id']}": (n["subs_only"], n["valid_clusters"], n["data_file"]) for n in done["stepping_noted"]}
    assert noted == {key: (flag["subs_only"], flag["valid_clusters"], Path(flag["stepping_data_path"]).name) for key, flag in want["flags"].items()}
    # nothing of the correction is "not built" any more, and the job's result says what was done
    assert not [e for e in events if e["event"] == "log" and e["code"] == NOT_BUILT]
    notes = [note for note in done["notes"] if ": stepping corrected in " in note or ": its subtitles are moved in " in note or
             note.startswith("stepping correction, ")]
    assert notes == [f"{source}: stepping corrected in {len(edl)} parts; each corrected track has its original kept beside it" if source in want["corrected"]
                     else f"{source}: its subtitles are moved in {len(edl)} parts (none of its audio is in the output)" for source, edl in want["edls"].items()] + \
        [f"stepping correction, {issue['source']} ({issue['severity']}): {issue['message']}" for issue in want["issues"]]
    written = LINES_AS_WRITTEN.get(case["name"])
    if written:
        track, source_delay_ms, lines = written
        plan = next(e for e in events if e["event"] == "job_plan")
        assert plan["delays"]["Source 2"] == source_delay_ms
        text = (Path(plan["work_folder"]) / track).read_text(encoding="utf-8-sig")
        starts = {line.rsplit(",", 1)[1]: line.split(",")[1] for line in text.splitlines() if line.startswith("Dialogue:")}
        assert {name: starts[name] for name in lines} == lines
        # (the row is merged with no delay: its times are final)
        row = next(item for item in plan["items"] if item["file"] and item["file"].endswith(track))
        assert row["stepping_adjusted"] is True
    truth = TRUTH.get(case["name"])
    if truth:
        # Ground truth, not the Python app's word: the corrected track is the programme as Source 1 has it, sample
        # for sample, as far as the source holds it (the made source lacks the programme's last stretch).
        track, lacking_ms, moved = truth
        folder = Path(next(e for e in events if e["event"] == "job_plan")["work_folder"])
        decoded = subprocess.run([str(FFMPEG), "-v", "error", "-i", str(folder / track), "-f", "s16le", "-"], capture_output=True, check=True).stdout
        samples = array("h")
        samples.frombytes(decoded)
        if sys.byteorder == "big":
            samples.byteswap()
        programme = stepping_job_media.programme("stepping-job-one")
        want_samples = programme[:len(programme) - stepping_job_media.ms(lacking_ms)]
        for was, now in moved.items():
            assert was in LAST_BEFORE_SILENCE and want_samples[was] != 0 and want_samples[was + 1] == 0
            if now is not None:
                want_samples[now] = want_samples[was]
            want_samples[was] = 0
        assert len(samples) == len(want_samples) and list(samples) == want_samples
