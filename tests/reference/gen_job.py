"""Reference for a whole job's steps after the analysis (src/engine: `vsg merge`): the Python app's own job, run on
made files, gives the answers.

    cd python && HIP_VISIBLE_DEVICES=0 QT_QPA_PLATFORM=offscreen <python with the app's packages> ../tests/reference/gen_job.py

Writes tests/data/job.json. With words after it, only the cases whose names hold one of them are run, what each
logged is printed, and nothing is written (for looking at one case). The files are job_media's (three sources of one programme, in build/reference-work/job).
For every case:

  * the job is set up as a user sets it up: the steps of the case done in the Python app's own set-up window
    (gen_layouts.run_setup), the layout saved by its layout manager and read back as its queue reads it;
  * the Python job is run on it as its worker runs it (Orchestrator.run with and_merge), up to the step named in
    STOP_BEFORE: the steps before it run for real, and what they leave is written down:
      - every line the job logs (a file's folder written as {MEDIA}, the job's work folder as {TEMP});
      - the delays, the container delays, the layout as the extraction leaves it;
      - every plan item: its track, its file, what was ticked on it, what the audio step did to it;
      - what the audio step left: every audio track's outcome, and its lists (made FLAC, not made FLAC and why,
        failed, not cut, what is to be known of a track);
      - every file in the work folder with its size and its SHA-256 (not a video's frame index: its name holds the
        file's time, and what is in it is the frame reader's matter; an Ogg file without its serial number, which
        mkvextract draws anew at every run: job_media.file_sum);
      - or the error the job ends with.

The correlation needs the GPU. It is run inside this process, held to 12 GiB, as gen_analyze.py does.

`vsg --json merge --stop-after <step>` on the same files and the same set-up must log the same lines and leave the
same plan and the same files.
"""

import copy
import dataclasses
import json
import os
import re
import shutil
import sys
from pathlib import Path

os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parent.parent.parent
os.environ["PATH"] = str(ROOT / "dist" / "debug") + os.pathsep + os.environ["PATH"]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

torch.cuda.set_per_process_memory_fraction(0.75, 0)  # this machine: 12 GiB of 16

import fixed_here  # noqa: E402
import gen_layouts  # noqa: E402  (the driver of the Python set-up window)
import job_media  # noqa: E402
import vsg_core.orchestrator.pipeline as orchestrator  # noqa: E402
from vsg_core.extraction.tracks import get_track_info_for_dialog  # noqa: E402
from vsg_core.io.runner import CommandRunner  # noqa: E402
from vsg_core.job_layouts import JobLayoutManager  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.pipeline_components.tool_validator import ToolValidator  # noqa: E402
from vsg_core.reporting import DebugOutputManager, DebugPathResolver  # noqa: E402
from vsg_qt.job_queue_dialog.logic import JobQueueLogic  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "job"
MEDIA = WORK / "media"
# The step the reference stops before: everything before it has run. It moves on as the native steps are built.
STOP_BEFORE = "AttachmentsStep"
# ... but for these (none since the subtitle step is whole): a job with a row a native step cannot do yet
STOP_EARLY: dict = {}
# Whose chapters a job takes, written into what the queue hands the job (the set-up window does not offer a source
# whose video it refuses, or one the job has not)
CHAPTER_SOURCE = {"another source's chapters asked for, its pictures MPEG-2": "Source 2", "chapters of a source the job has not": "Source 9"}
# OCR: the rules and word lists, the fonts folder, and (in OcrStandIn) answers in the model's place
OCR_FOLDER = ROOT / "tests" / "data" / "ocr_fixups" / "rules"
FONTS = ROOT / "tests" / "data" / "fonts" / "find"
# The style editor's records put on a row after the layout was read (no step of the set-up window makes them: they are
# the editor's): by case, the row (in the user's order) and its fields.
STYLE_PATCH = {"Default": {"fontname": "Test Sans", "fontsize": 60.0, "primary_color": "#FF00FF00", "bold": False}, "Signs": {"outline": 3.0, "italic": True}}
ROW_EDITS = {
    "style changes, a font of the user's, Rescale and a bigger size": {2: {"style_patch": STYLE_PATCH, "font_replacements": {
        "Default": {"original_font": "Open Sans Semibold", "new_font_name": "Test Sans", "font_file_path": "{MEDIA}/parts/Test Sans.ttf"}}}},
    "a signs track with its lines chosen": {1: {"filter_config": {"filter_mode": "include", "filter_styles": ["Signs", "OP Romaji", "Not There"],
                                                                 "forced_include": [0, 9], "forced_exclude": [4]}}},
    "video-verified: the pictures say what the sound says": {4: {"filter_config": {"filter_mode": "include", "filter_styles": ["Signs"], "forced_include": [],
                                                                                    "forced_exclude": []}}},
    "a signs track that drops styles": {2: {"filter_config": {"filter_mode": "exclude", "filter_styles": ["Default"], "forced_include": [], "forced_exclude": []}}},
}

S1, S2, S3, CODECS, P1, P2 = "s1.mkv", "s2.mkv", "s3.mka", "s2_codecs.mkv", "p1.mkv", "p2.mkv"
# video-verified sync, the pictures described by their perceptual hash (whole numbers: the same on any torch), in this
# process as the correlation is
VERIFIED = {"subtitle_sync_mode": "video-verified", "video_verified_backend": "phash", "video_verified_run_in_subprocess": False}
VIDEO, EVERY1 = {"add": ["Source 1", 0]}, [{"add": ["Source 1", n]} for n in range(5)]
# name, the files of Source 1, 2, ..., settings that differ from the defaults (by the Python names), the set-up's steps,
# rows put into the layout by hand after it was read (what no set-up window makes), whether the job has a layout at all
CASES = [
    ("one source, every track", [S1], {}, EVERY1 + [{"attachments": ["Source 1"]}], [], True),
    ("one source, what is ticked on a row", [S1], {},
     EVERY1 + [{"default": 2}, {"name": 2}, {"forced": 4}, {"options": [1, {"convert_to_flac": True}]},
               {"options": [3, {"rescale": True, "size_multiplier": 1.2, "custom_lang": "jpn", "custom_name": "Vollständig"}]},
               {"options": [4, {"convert_to_ass": True}]}, {"move": [4, -1]}], [], True),
    ("two sources", [S1, S2], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]},
      {"add": ["Source 2", 5]}, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}, {"options": [7, {"perform_ocr": True}]},
      {"attachments": ["Source 1", "Source 2"]}], [], True),
    ("two sources, negative delays allowed", [S1, S2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 2", 4]}], [], True),
    ("three sources, a source that comes first", [S1, S2, S3], {},
     [VIDEO, {"add": ["Source 1", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 3", 0]}], [], True),
    ("only subtitles of another source", [S1, S2], {}, [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 4]}, {"add": ["Source 2", 5]}], [], True),
    ("a signs track beside the track it is made of", [S1, S2], {},
     [VIDEO, {"add": ["Source 2", 4]}, {"signs": ["Source 2", 4]}], [], True),
    ("a signs track alone", [S1, S2], {}, [VIDEO, {"signs": ["Source 2", 4]}], [], True),
    ("a signs track of Source 1's own subtitles", [S1], {}, [VIDEO, {"add": ["Source 1", 1]}, {"signs": ["Source 1", 3]}], [], True),
    ("a subtitle file from outside", [S1, S2], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"external": "{MEDIA}/outside.srt"}, {"add": ["External", 0]}, {"sync-to": [2, "Source 2"]}], [], True),
    # what no set-up window makes
    ("pictures of another source are left out", [S1, S2], {}, [VIDEO, {"add": ["Source 2", 1]}],
     [{"source": "Source 2", "id": 0, "type": "video", "codec_id": "V_MPEG2", "lang": "und", "name": ""}], True),
    ("a track its file has not", [S1, S2], {}, [VIDEO, {"add": ["Source 2", 1]}],
     [{"source": "Source 2", "id": 42, "type": "audio", "codec_id": "A_AC3", "lang": "eng", "name": ""}], True),
    ("pictures alone", [S1], {}, [VIDEO], [], True),
    ("Source 1's pictures start late", ["s1_late.mkv"], {}, [VIDEO, {"add": ["Source 1", 1]}], [], True),
    ("a source without sound to measure", [S1, "analysis/no_audio.mkv"], {}, [VIDEO, {"add": ["Source 1", 1]}], [], True),
    ("no layout", [S1, S2], {}, [], [], False),
    # ---- the audio step: each track's way ----
    ("a file's own audio: a FLAC that needs nothing, a track that starts late", [S2], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 2]}, {"add": ["Source 1", 3]}], [], True),
    ("audio moved later: silence in a FLAC, the rest left to mkvmerge", [S1, S2], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 2]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]},
      {"options": [1, {"convert_to_flac": True}]}, {"options": [3, {"convert_to_flac": True}]}], [], True),
    ("audio moved earlier: cut in a FLAC, cut in its codec", [S1, S2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]},
      {"options": [2, {"convert_to_flac": True}]}], [], True),
    ("every codec kept in its own", [S1, CODECS], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}] + [{"add": ["Source 2", n]} for n in range(1, 12)], [], True),
    ("every codec that may be asked to be FLAC", [S1, CODECS], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}] + [{"add": ["Source 2", n]} for n in range(1, 12)] + [{"options": [n, {"convert_to_flac": True}]} for n in (2, 8, 9, 11, 12)],
     [], True),  # (the PCM, TrueHD and DTS rows: the set-up window ticks "convert to FLAC" on no other codec)
    ("every codec moved later", [S1, CODECS, S3], {}, [VIDEO] + [{"add": ["Source 2", n]} for n in range(1, 12)] + [{"add": ["Source 3", 0]}], [], True),
    ("dialogue normalisation taken out", [S1, CODECS], {"sync_mode": "allow_negative", "apply_dialog_norm_gain": True},
     [VIDEO, {"add": ["Source 1", 2]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}], [], True),
    ("audio trimmed to the video's end", [S1, S2, S3], {"trim_audio_to_video_duration": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 3", 0]}, {"add": ["Source 3", 1]},
      {"add": ["Source 3", 2]}, {"add": ["Source 3", 3]}, {"options": [2, {"convert_to_flac": True}]}], [], True),
    ("audio trimmed to the video's end, made FLAC", [S1, S3], {"trim_audio_to_video_duration": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 0]}, {"options": [1, {"convert_to_flac": True}]}, {"options": [2, {"convert_to_flac": True}]}], [], True),
    ("a FLAC that does not decode, an AC-3 track with a broken frame", [S1, "s2_damaged.mkv"], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}], [], True),
    ("Source 1's sound starts after its pictures, made FLAC", ["s1_late.mkv"], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"options": [1, {"convert_to_flac": True}]}], [], True),
    # ---- the subtitle step: a text track's way ----
    ("style changes, a font of the user's, Rescale and a bigger size", [S1, S2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 4]}, {"options": [2, {"rescale": True, "size_multiplier": 1.5}]}], [], True),
    ("a signs track with its lines chosen", [S1, S2], {}, [VIDEO, {"signs": ["Source 2", 4]}], [], True),
    ("a signs track that drops styles", [S1], {}, [VIDEO, {"add": ["Source 1", 3]}, {"signs": ["Source 1", 3]}], [], True),
    ("the delay put into the lines", [S1, S2], {"sync_mode": "allow_negative", "time_based_use_raw_values": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 3]}, {"add": ["Source 1", 4]}, {"add": ["Source 2", 4]}, {"add": ["Source 2", 5]},
      {"external": "{MEDIA}/outside.srt"}, {"add": ["External", 0]}, {"sync-to": [6, "Source 2"]}, {"options": [3, {"convert_to_ass": True}]}], [], True),
    ("the delay put into the lines, everything moved later", [S1, S2], {"time_based_use_raw_values": True},
     [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 1", 3]}, {"add": ["Source 1", 4]}, {"add": ["Source 2", 4]}], [], True),
    ("SubRip written as ASS, times rounded up", [S1], {"subtitle_rounding": "ceil"},
     [VIDEO, {"add": ["Source 1", 4]}, {"options": [1, {"convert_to_ass": True}]}], [], True),
    ("SubRip written as ASS, times rounded to the nearest", [S1], {"subtitle_rounding": "round"},
     [VIDEO, {"add": ["Source 1", 4]}, {"options": [1, {"convert_to_ass": True}]}], [], True),
    ("lines that outlast the video cut", [S1], {"subtitle_clamp_to_video_end": True},
     [VIDEO, {"add": ["Source 1", 3]}, {"add": ["Source 1", 4]}, {"options": [1, {"size_multiplier": 0.8}]}, {"options": [2, {"convert_to_ass": True}]}], [], True),
    ("a size no one means", [S1], {}, [VIDEO, {"add": ["Source 1", 3]}, {"options": [1, {"size_multiplier": 3.0}]}], [], True),
    # ---- video-verified sync: a source's subtitles moved by what its pictures say ----
    ("video-verified: MPEG-2 pictures are not matched", [S1, S2], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 3]}, {"add": ["Source 2", 4]}, {"add": ["Source 2", 5]}], [], True),
    ("video-verified: a file's own subtitles", [S1], VERIFIED, [VIDEO, {"add": ["Source 1", 3]}, {"add": ["Source 1", 4]}], [], True),
    ("video-verified: the pictures say what the sound says", [P1, P2], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 2]}, {"add": ["Source 2", 2]}, {"signs": ["Source 2", 2]},
      {"external": "{MEDIA}/outside.srt"}, {"add": ["External", 0]}, {"sync-to": [5, "Source 2"]}], [], True),
    ("video-verified: the pictures say one frame more than the sound", [P1, "p2_frame.mkv"], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 1", 3]}, {"options": [4, {"convert_to_ass": True}]}],
     [], True),
    ("video-verified: everything moved later", [P1, "p2_frame.mkv"], VERIFIED,
     [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 1", 2]}], [], True),
    # ---- image subtitle tracks: read by OCR, or moved in the app ----
    ("image tracks read by OCR, the user's font attached", [S1, S2], {"sync_mode": "allow_negative", "ocr_font_name": "Find Alpha"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}, {"options": [2, {"perform_ocr": True}]},
      {"options": [3, {"perform_ocr": True}]}, {"name": 2}, {"attachments": ["Source 1"]}], [], True),
    ("an image track read by OCR, with the debug folder and a font no one has", [S2], {"ocr_debug_output": True, "ocr_font_name": "Nobody"},
     [VIDEO, {"add": ["Source 1", 6]}, {"options": [1, {"perform_ocr": True}]}], [], True),
    ("the delay put into image tracks", [S1, S2], {"sync_mode": "allow_negative", "time_based_use_raw_values": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}], [], True),
    ("a file's own image tracks, on its own frames", [S2], {"time_based_use_raw_values": True}, [VIDEO, {"add": ["Source 1", 6]}, {"add": ["Source 1", 7]}], [], True),
    ("video-verified: image tracks moved by whole frames", [P1, P2], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}], [], True),
    ("video-verified: image tracks, a frame more than the sound", [P1, "p2_frame.mkv"], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}], [], True),
    ("video-verified: image tracks, everything moved later", [P1, P2], VERIFIED, [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}],
     [], True),
    ("video-verified: an image track read by OCR, another kept as it is", [P1, P2], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}, {"options": [1, {"perform_ocr": True}]}], [], True),
    ("video-verified, MPEG-2 pictures: image tracks keep the sound's delay", [S1, S2], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}], [], True),
    # ---- chapters (every job above that has not said otherwise takes Source 1's) ----
    ("chapters snapped to the keyframe before and renamed", [S1], {"snap_chapters": True, "rename_chapters": True}, [VIDEO, {"add": ["Source 1", 1]}], [], True),
    ("chapters snapped to the nearest keyframe, ends too, everything moved later", [S1, S2],
     {"snap_chapters": True, "snap_mode": "nearest", "snap_starts_only": False, "snap_threshold_ms": 5},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}], [], True),
    ("no chapters asked for", [S1], {}, [VIDEO, {"add": ["Source 1", 1]}, {"chapters": "None"}], [], True),
    ("another source's chapters, by the sound's delay", [P1, P2], {"sync_mode": "allow_negative", "snap_chapters": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"chapters": "Source 2"}], [], True),
    ("another source's chapters, that source the later one: its first chapter stays at the start", [P2, P1], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"chapters": "Source 2"}], [], True),
    ("another source's chapters, everything moved later", [P1, P2], {"rename_chapters": True},
     [VIDEO, {"add": ["Source 2", 1]}, {"chapters": "Source 2"}], [], True),
    ("another source's chapters, by its pictures as measured for its subtitles", [P1, "p2_frame.mkv"], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 2]}, {"chapters": "Source 2"}], [], True),
    ("another source's chapters, its pictures measured for the chapters alone", [P1, "p2_frame.mkv"], {**VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"chapters": "Source 2"}], [], True),
    ("another source's chapters, and it has none", [P1, "p2_bare.mkv"], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"chapters": "Source 2"}], [], True),
    ("another source's chapters asked for, its pictures MPEG-2", [S1, S2], {"sync_mode": "allow_negative"}, [VIDEO, {"add": ["Source 1", 1]}], [], True),
    ("chapters of a source the job has not", [S1], {}, [VIDEO, {"add": ["Source 1", 1]}], [], True),
]


class StopHere(BaseException):
    """Raised where the reference stops: no `except Exception` of the job takes it."""

    def __init__(self, ctx) -> None:
        super().__init__("stopped")
        self.ctx = ctx


class Stopper:
    def run(self, ctx, runner):
        raise StopHere(ctx)


def neutral(text: str, temp: str | None = None) -> str:
    if temp:
        text = text.replace(temp, "{TEMP}")
    text = text.replace(str(MEDIA), "{MEDIA}").replace(str(WORK), "{WORK}")
    # (a signs track's copy is named with a Python object's address; ffmpeg names its parts by theirs)
    return re.sub(r"0x[0-9a-f]{6,}", "0xN", re.sub(r"_generated_\d+\.", "_generated_N.", text))


def item_of(item, temp: str) -> dict:
    return {"source": item.track.source, "id": item.track.id, "type": item.track.type, "codec_id": item.track.props.codec_id, "lang": item.track.props.lang,
            "name": item.track.props.name, "file": neutral(str(item.extracted_path), temp) if item.extracted_path else None,
            "container_delay_ms": item.container_delay_ms, "aspect_ratio": item.aspect_ratio,
            "is_default": item.is_default, "is_forced_display": item.is_forced_display, "apply_track_name": item.apply_track_name,
            "perform_ocr": item.perform_ocr, "convert_to_ass": item.convert_to_ass, "convert_to_flac": item.convert_to_flac, "rescale": item.rescale,
            "size_multiplier": item.size_multiplier, "style_patch": item.style_patch, "font_replacements": item.font_replacements, "sync_to": item.sync_to,
            "custom_lang": item.custom_lang, "custom_name": item.custom_name, "is_generated": item.is_generated, "source_track_id": item.source_track_id,
            "filter_config": item.filter_config, "original_style_list": item.original_style_list, "is_preserved": item.is_preserved,
            "original_file": neutral(str(item.original_extracted_path), temp) if item.original_extracted_path else None,
            "flac_converted": item.flac_converted, "delay_baked": item.delay_baked, "mux_sync_ms": item.mux_sync_ms,
            "dialnorm_removed": item.dialnorm_removed, "keep_dialnorm": item.keep_dialnorm,
            "frame_adjusted": item.frame_adjusted, "stepping_adjusted": item.stepping_adjusted}


def outcome_of(result, temp: str) -> dict:
    """One audio track's outcome (AudioProcessingResult), the cut of a track kept in its codec with it."""
    out = {f.name: getattr(result, f.name) for f in dataclasses.fields(result) if f.name != "cut"}
    out["problems"] = [neutral(p, temp) for p in result.problems]
    cut = result.cut
    out["cut"] = None if cut is None else {
        "kind": cut.kind, "unit": cut.unit_name, "rate": cut.rate, "sync_ms": cut.sync_ms, "output": neutral(str(cut.output), temp) if cut.output else None,
        "units_total": cut.units_total, "dropped_start": cut.dropped_start, "dropped_end": cut.dropped_end, "first_kept_ns": cut.first_kept_ns,
        "end_overrun_ns": cut.end_overrun_ns, "longest_unit_ns": cut.longest_unit_ns, "dialnorm_frames": cut.dialnorm_frames}
    return out


def files_of(temp: Path) -> dict:
    out = {}
    for path in sorted(temp.rglob("*")):
        if path.is_file() and path.name != "pipeline_audit_trail.json" and path.parent.name != "ffindex":
            out[neutral(str(path.relative_to(temp)))] = job_media.file_sum(path)
    return out


class Driver:
    """What sets a job up as a user does: the Python app's set-up window, its layout manager, its queue."""

    build_media = staticmethod(job_media.build)  # (another reference's driver makes its own files)

    def __init__(self) -> None:
        shutil.rmtree(WORK / "temp", ignore_errors=True)
        shutil.rmtree(WORK / "layouts", ignore_errors=True)
        self.build_media(MEDIA, ROOT / "dist" / "debug" / "ffmpeg")
        self.manager = JobLayoutManager(str(WORK / "layouts"), log_callback=lambda message: None)
        self.runner = CommandRunner(AppSettings(), lambda message: None)
        self.tools = {t: shutil.which(t) for t in ["mkvmerge", "mkvextract", "ffmpeg", "ffprobe"]}
        gen_layouts.dialog_ui.quick_probe = gen_layouts.compat.quick_probe  # the real one: the files are real
        self.logic = JobQueueLogic.__new__(JobQueueLogic)

    def set_up(self, name: str, files: list, steps: list, by_hand: list, has_layout: bool, row_edits: dict | None = None) -> tuple:
        """The sources, the steps as done, the saved layout's file, and what the queue hands the job (its rows in the
        user's order, the sources of its attachments, its source settings, where its chapters come from)."""
        sources = {f"Source {i + 1}": str(MEDIA / file) for i, file in enumerate(files)}
        steps = json.loads(json.dumps(steps).replace("{MEDIA}", str(MEDIA)))
        saved = None
        manual_layout, attachment_sources, source_settings, chapter_source = None, [], {}, "Source 1"
        if has_layout:
            info = get_track_info_for_dialog(sources, self.runner, self.tools)
            done = gen_layouts.run_setup(self.manager, name, info, steps, sources=sources)
            assert done["refused"] == [], (name, done["refused"])
            saved = done["file"]
            layout = self.manager.load_job_layout(self.manager.generate_job_id(sources))
            assert layout is not None, name
            # (the queue: the saved rows in the user's order, as its window takes them)
            manual_layout = self.logic._convert_enhanced_to_dialog_format(layout["enhanced_layout"]) + copy.deepcopy(by_hand)
            # (the style editor's records of a row, as its window would have left them on it)
            for row, fields in (row_edits or {}).items():
                manual_layout[row].update(json.loads(json.dumps(fields).replace("{MEDIA}", str(MEDIA))))
            attachment_sources = layout.get("attachment_sources", [])
            source_settings = layout.get("source_settings", {})
            chapter_source = layout.get("chapter_source", "Source 1")
        return sources, steps, saved, manual_layout, attachment_sources, source_settings, chapter_source


class OcrStandIn:
    """OCR without the model, as gen_ocr_command.py has it: the app's backend class is given, in place of the network's
    output, an answer written for every subtitle of the track that is read; everything else of the app's OCR runs.
    The answers are kept by the track's file name: the native job is run from them (`vsg merge --answers <folder>`)."""

    def __init__(self) -> None:
        import enchant
        import gen_ocr_command as stand_in
        from vsg_core.subtitles import ocr as ocr_package
        from vsg_core.subtitles.ocr import dictionaries, postprocess, vlm_backends
        from vsg_core.subtitles.ocr import report as report_mod

        self.answers: dict = {}
        # (no spell checker: the same on every machine)
        enchant.dict_exists = lambda tag: False
        postprocess.ENCHANT_AVAILABLE = report_mod.ENCHANT_AVAILABLE = False
        rules = WORK / "ocr"
        shutil.rmtree(rules, ignore_errors=True)
        shutil.copytree(OCR_FOLDER, rules)
        dictionaries.get_dictionaries(rules)
        real = ocr_package.run_ocr_unified

        def read(subtitle_path, lang, runner, tool_paths, settings, **more):
            answers = stand_in.answers_for(Path(subtitle_path)) or []
            self.answers[Path(subtitle_path).name] = [{"index": a[0], "spotting": a[1], "text_only": a[2]} for a in answers]
            vlm_backends.get_vlm_backend = lambda engine: stand_in.SequenceBackend([a[1:] for a in answers])
            return real(subtitle_path, lang, runner, tool_paths, settings, **more)

        ocr_package.run_ocr_unified = read


def settings_with(changed: dict) -> AppSettings:
    settings = AppSettings()
    settings.fonts_directory = str(FONTS)
    settings.ocr_run_in_subprocess = False
    settings.temp_root = str(WORK / "temp")
    settings.output_folder = str(WORK / "out")
    settings.logs_folder = str(WORK / "logs")
    settings.correlation_run_in_subprocess = False
    for key, value in changed.items():
        setattr(settings, key, value)
    return settings


def run_case(driver: Driver, ocr, case: tuple, stop_before: str, real: dict) -> tuple:
    """One case: the job set up and run to the step it is stopped before. What is written down of it, and the job's
    record where the job got that far (for what a caller writes down besides)."""
    name, files, changed, steps, by_hand, has_layout = case
    sources, steps, saved, manual_layout, attachment_sources, source_settings, chapter_source = driver.set_up(name, files, steps, by_hand, has_layout,
                                                                                                             ROW_EDITS.get(name))
    chapter_source = CHAPTER_SOURCE.get(name, chapter_source)
    settings = settings_with(changed)
    for step, its_own in real.items():
        setattr(orchestrator, step, Stopper if step == stop_before else its_own)
    lines: list[str] = []
    shutil.rmtree(WORK / "temp", ignore_errors=True)
    shutil.rmtree(WORK / "out" / "debug", ignore_errors=True)
    shutil.rmtree(WORK / "logs", ignore_errors=True)
    (WORK / "logs").mkdir(parents=True)  # (the app's logs folder is there; an OCR report that cannot be written fails the reading)
    if ocr is not None:
        ocr.answers.clear()
    ctx, error, kind = None, None, None
    try:
        if manual_layout is None:
            # (JobPipeline.run_job: a merge without a layout never reaches the steps)
            lines.append("[ERROR] Manual layout required for merge.")
            error, kind = "Manual layout required for merge.", "refused"
        else:
            # (the job's debug folder, as the Python worker hands it to every job: made only where a debug setting is on)
            debug_paths = DebugOutputManager(output_dir=WORK / "out", is_batch=False, settings=settings).register_job(
                DebugPathResolver.sanitize_job_name(sources["Source 1"]))
            orchestrator.Orchestrator().run(settings=settings, tool_paths=ToolValidator.validate_tools(), log=lines.append, progress=lambda value: None,
                                            sources=sources, and_merge=True, output_dir=str(WORK / "out"), manual_layout=copy.deepcopy(manual_layout),
                                            attachment_sources=attachment_sources, source_settings=source_settings, chapter_source=chapter_source,
                                            debug_paths=debug_paths)
            raise AssertionError(f"{name}: the job ran past {stop_before}")
    except StopHere as stop:
        ctx = stop.ctx
    except Exception as failure:  # noqa: BLE001
        error, kind = str(failure), type(failure).__name__
    temps = sorted((WORK / "temp").glob("orch_*")) if (WORK / "temp").exists() else []
    temp = str(temps[0]) if temps else None
    case = {"name": name, "files": files, "settings": changed, "steps": json.loads(neutral(json.dumps(steps))), "by_hand": by_hand, "has_layout": has_layout,
            "stop_before": stop_before, "row_edits": {str(row): fields for row, fields in ROW_EDITS.get(name, {}).items()},
            "ocr_answers": dict(ocr.answers) if ocr is not None else {}, "debug": job_media.debug_facts(WORK / "out" / "debug"),
            "logs_folder": sorted(p.name for p in (WORK / "logs").rglob("*")) if (WORK / "logs").exists() else [],
            "saved_layout": json.loads(neutral(json.dumps(saved))) if saved else None,
            "manual_layout": json.loads(neutral(json.dumps(manual_layout))) if manual_layout is not None else None,
            "attachment_sources": attachment_sources, "source_settings": source_settings, "chapter_source": chapter_source,
            "log": [neutral(line, temp) for line in lines], "error": neutral(error, temp) if error else None, "error_kind": kind,
            "files_left": files_of(Path(temp)) if temp else {}}
    if ctx is not None:
        case["delays"] = {"source_delays_ms": ctx.delays.source_delays_ms, "raw_source_delays_ms": ctx.delays.raw_source_delays_ms,
                          "global_shift_ms": ctx.delays.global_shift_ms, "raw_global_shift_ms": ctx.delays.raw_global_shift_ms}
        case["container_delays"] = {source: {str(tid): delay for tid, delay in delays.items()} for source, delays in ctx.container_delays.items()}
        case["layout_after"] = json.loads(neutral(json.dumps(ctx.manual_layout)))
        case["items"] = [item_of(item, temp) for item in ctx.extracted_items]
        case["global_shift_is_required"] = ctx.global_shift_is_required
        case["chapters_xml"] = neutral(str(ctx.chapters_xml), temp) if ctx.chapters_xml else None
        case["chapter_source_outcome"] = ctx.chapter_source_outcome
        case["audio"] = {"results": [outcome_of(result, temp) for result in ctx.audio_processing_results],
                         "flac_conversions": ctx.flac_conversions, "flac_conversion_skips": ctx.flac_conversion_skips,
                         "flac_conversion_failures": [neutral(entry, temp) for entry in ctx.flac_conversion_failures],
                         "passthrough_cut_failures": [neutral(entry, temp) for entry in ctx.passthrough_cut_failures],
                         "passthrough_warnings": ctx.passthrough_warnings}
    return case, ctx, temp


def main() -> None:
    fixed_here.apply()  # (the rules fixed in the native app: tests/reference/fixed_here.py)
    driver = Driver()
    ocr = OcrStandIn()
    real = {step: getattr(orchestrator, step) for step in {STOP_BEFORE, *STOP_EARLY.values()}}
    cases = []
    only = sys.argv[1:]
    for entry in CASES:
        name = entry[0]
        if only and not any(word in name for word in only):
            continue
        stop_before = STOP_EARLY.get(name, STOP_BEFORE)
        case, ctx, _ = run_case(driver, ocr, entry, stop_before, real)
        error = case["error"]
        cases.append(case)
        if only:
            print("\n".join(case["log"]), case["error"], sep="\n")
        print(f"  {name:48s} {'stopped before ' + stop_before if ctx is not None else 'ended: ' + (error or '').splitlines()[0][:70]}")
    if only:
        return
    target = ROOT / "tests" / "data" / "job.json"
    target.write_text(json.dumps({"made_with": {"torch": torch.__version__, "card": torch.cuda.get_device_name(0)}, "stop_before": STOP_BEFORE, "cases": cases},
                                 indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
