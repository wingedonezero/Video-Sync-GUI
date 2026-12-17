"""Writes tests/data/audit.json: what the Python app's final audit says of a job and its output (vsg_core/postprocess/
final_auditor.py and the auditors under postprocess/auditors/), for src/audit.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audit.py

Every case is a job as the audit sees it (the plan's rows, the sources, the delays, what the steps recorded), the
answers the tools would give (as text; null for a tool that fails; for a tool that writes files or streams bytes, what
it writes) and the files the job left (attached fonts, subtitle files, a chapter file, cut audio). Two kinds:

  one check   the auditor class itself, run on the output's answers: every line it logs (a tool it runs is a line
              too, "$ tool arguments"), and its issues
  the audit   FinalAuditor.run: the opening, the output read back, the plan put in the output's order, the track
              count, every check, the closing count

The tools are stood in for (the answers written for a case); the code under them is the app's own. A check that
src/audit does not have is left out of "the audit" cases: its class is replaced by one that does nothing, so only its
heading is logged (NOT_BUILT below; empty since the second go of part J8).

The audio of the passthrough cases (AC-3, AAC, Opus, PCM) is made here with the app's own ffmpeg (dist/debug) and
kept in the file, as are the few small pictures of the black-bar cases.
"""

from __future__ import annotations

import base64
import json
import random
import shutil
import struct
import subprocess
import sys
import wave
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.models.jobs import Delays, PlanItem  # noqa: E402
from vsg_core.models.media import StreamProps, Track  # noqa: E402
from vsg_core.postprocess import final_auditor  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_table import FrameGridNote  # noqa: E402
from vsg_core.subtitles.operations.duration_audit import SubtitleDurationAuditResult  # noqa: E402

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fixed_here  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "audit"
FILES = WORK / "files"
OUT, S1, S2, S3 = "/out/s1.mkv", "/media/s1.mkv", "/media/s2.mkv", "/media/s3.mka"

# heading -> the auditor's class name, in the order FinalAuditor runs them
CHECKS = {
    "Track Flags (Default/Forced)": "TrackFlagsAuditor",
    "Video Core Metadata (HDR, 3D, Color)": "VideoMetadataAuditor",
    "Dolby Vision Metadata": "DolbyVisionAuditor",
    "Object-Based Audio (Atmos/DTS:X)": "AudioObjectBasedAuditor",
    "Codec Integrity": "CodecIntegrityAuditor",
    "FLAC Conversion": "FlacConversionAuditor",
    "Audio Channel Layouts": "AudioChannelsAuditor",
    "Audio Quality Parameters": "AudioQualityAuditor",
    "Drift Corrections": "DriftCorrectionAuditor",
    "Stepping Correction Quality": "SteppingCorrectionAuditor",
    "Stepping Detected in Source-Separated Sources": "SteppingSeparatedAuditor",
    "Global Shift": "GlobalShiftAuditor",
    "Audio Sync Delays": "AudioSyncAuditor",
    "Audio Cut in Its Codec (Passthrough)": "AudioPassthroughAuditor",
    "Audio Duration vs Video": "AudioDurationAuditor",
    "Subtitle Duration vs Video": "SubtitleDurationAuditor",
    "Subtitle Formats": "SubtitleFormatsAuditor",
    "Rescaled Subtitles vs Black Bars": "SubtitleBarsAuditor",
    "Sliding-Window Verification Confidence": "SlidingConfidenceAuditor",
    "FrameLocked Subtitle Quality": "FrameLockedAuditor",
    "Frame Alignment (Rounding Drift)": "FrameAuditAuditor",
    "Bitmap Subtitle Timing (PGS/VobSub)": "BitmapTimingAuditor",
    "Subtitle Timestamp Clamping": "SubtitleClampingAuditor",
    "Chapters": "ChaptersAuditor",
    "Track Order": "TrackOrderAuditor",
    "Language Tags": "LanguageTagsAuditor",
    "Track Names": "TrackNamesAuditor",
    "Attachments": "AttachmentsAuditor",
}
# the checks src/audit does not have yet
NOT_BUILT: list[str] = []
FFMPEG = ROOT / "dist" / "debug" / "ffmpeg"
# data of the cases that is no text (audio, pictures), by a name; in the file as base64
BLOBS: dict[str, bytes] = {}
REAL = {label: getattr(final_auditor, name) for label, name in CHECKS.items()}


class Nothing(final_auditor.BaseAuditor):
    def run(self, final_mkv_path, final_mkvmerge_data, final_ffprobe_data=None):
        return 0


def tool_key(cmd: list[str]) -> str:
    """What a tool run is looked up by among a case's answers."""
    if cmd[0] == "mkvextract":
        return f"mkvextract|{cmd[1]}|{cmd[2]}"
    if cmd[0] == "ffmpeg" and "f32le" in cmd:  # (a seam of the output read back: asked once for every seam and track)
        return f"ffmpeg|seam|{cmd[cmd.index('-ss') + 1]}|{cmd[cmd.index('-map') + 1]}"
    if cmd[0] == "ffmpeg":
        return f"ffmpeg|{cmd[cmd.index('-i') + 1].split(':')[0]}"
    if cmd[0] == "ffprobe" and "-select_streams" in cmd:
        return f"ffprobe|{cmd[cmd.index('-select_streams') + 1]}|{cmd[cmd.index('-show_entries') + 1]}|{cmd[-1]}"
    return f"{cmd[0]}|{cmd[-1]}"


def data_of(what: dict) -> bytes:
    if "blob" in what:
        return BLOBS[what["blob"]]
    return what["text"].encode("utf-8") if "text" in what else b"\0" * what["size"]


class Runner:
    """In the tool runner's place: the answers written for a case; every run is a line of the log."""

    def __init__(self, tools: dict, lines: list[str]) -> None:
        self.tools, self.lines = tools, lines

    def _log_message(self, message: str) -> None:
        self.lines.append(message)

    def run(self, cmd, tool_paths=None, **more):
        cmd = [str(part) for part in cmd]
        self.lines.append("$ " + " ".join(cmd))
        answer = self.tools.get(tool_key(cmd))
        if isinstance(answer, dict):
            # a tool that writes files: every "<id>:<path>" of the command whose file name the answer holds
            for part in cmd:
                number, colon, path = part.partition(":")
                if colon and number.isdigit() and Path(path).name in answer["files"]:
                    Path(path).write_bytes(data_of(answer["files"][Path(path).name]))
            return ""
        return answer

    def stream_binary(self, cmd, tool_paths=None, cwd=None, **more):
        cmd = [str(part) for part in cmd]
        self.lines.append("$ " + " ".join(cmd))
        answer = self.tools.get(tool_key(cmd)) or {"error": "ffmpeg failed with exit code 1: no answer written for this run"}
        data = data_of(answer) if "error" not in answer or "blob" in answer else b""
        for at in range(0, len(data), 1000):
            yield data[at:at + 1000]
        if "error" in answer:
            raise RuntimeError(answer["error"])


# ---------------------------------------------------------------- a job, written down

def item(source="Source 1", id=0, type="video", codec_id="V_MPEG2", lang="und", name="", **more) -> dict:
    return {"source": source, "id": id, "type": type, "codec_id": codec_id, "lang": lang, "name": name, **more}


def job(items, **more) -> dict:
    out = {"items": items, "sources": {"Source 1": S1, "Source 2": S2}, "delays": {"source_delays_ms": {"Source 1": 0, "Source 2": 0}, "global_shift_ms": 0},
           "temp": "{FILES}/tmp", "sync_mode": "positive_only", "trim_audio_to_video_duration": False, "verify_passthrough_frames": False,
           "rename_chapters": False, "passthrough_cut_failures": [], "passthrough_warnings": [], "correlation_track_ids": {}, "container_delays": {},
           "video_verified": [], "chapters_xml": None, "chapter_source": None,
           "subtitle_delays_ms": {}, "attachments": [], "audio_results": [], "flac_conversion_failures": [], "flac_conversion_skips": [],
           "pal_drift": [], "linear_drift": [], "stepping_flags": [], "stepping_corrections": [], "stepping_audit": [], "stepping_source_count": 0, "stepping_detected_separated": [],
           "frame_grid_notes": [],
           "frame_audits": [], "bitmap_moves": [], "duration_audits": []}
    assert set(more) <= set(out), set(more) - set(out)
    out.update(more)
    return out


def plan_item(d: dict) -> PlanItem:
    clamped = d.get("clamped_to_zero")
    path = d.get("extracted_path")
    extra = {}
    if d.get("rescale_picture"):
        extra["rescale_picture"] = tuple(d["rescale_picture"])
    if d.get("pixel_verification"):
        extra["pixel_verification"] = dict(d["pixel_verification"])
    return PlanItem(
        track=Track(d["source"], d["id"], d["type"], StreamProps(d["codec_id"], d["lang"], d["name"])),
        extracted_path=Path(path.replace("{FILES}", str(FILES))) if path else None, rescale=d.get("rescale", False),
        size_multiplier=d.get("size_multiplier", 1.0), is_generated=d.get("is_generated", False), source_track_id=d.get("source_track_id"),
        filter_config=d.get("filter_config"), **extra,
        is_default=d.get("is_default", False), is_forced_display=d.get("is_forced_display", False),
        apply_track_name=d.get("apply_track_name", False), convert_to_ass=d.get("convert_to_ass", False),
        sync_to=d.get("sync_to"), is_preserved=d.get("is_preserved", False), flac_converted=d.get("flac_converted", False),
        is_corrected=d.get("is_corrected", False),
        delay_baked=d.get("delay_baked", False), mux_sync_ms=d.get("mux_sync_ms"), perform_ocr=d.get("perform_ocr", False),
        container_delay_ms=d.get("container_delay_ms", 0), custom_lang=d.get("custom_lang", ""), custom_name=d.get("custom_name", ""),
        # (what every sync leaves on a track: a record that holds none of the figures the check asks for)
        framelocked_stats={"delay_ms": 0.0} if d.get("sync_recorded") else None,
        clamping_info={"events_clamped": clamped["events"], "delay_ms": clamped["delay_ms"], "min_time_ms": clamped["min_time_ms"],
                       "max_time_ms": clamped["max_time_ms"]} if clamped else None)


def context(j: dict) -> SimpleNamespace:
    delays = j["delays"]
    here = lambda text: text.replace("{FILES}", str(FILES))  # noqa: E731

    def result(r: dict) -> SimpleNamespace:
        cut = r.get("cut")
        return SimpleNamespace(**{**r, "samples_trimmed_end": r.get("samples_trimmed_end", 0),
                                  "cut": SimpleNamespace(**{**cut, "output": here(cut["output"]) if cut["output"] else None}) if cut else None})

    asked = j["chapter_source"]
    outcome = None
    if asked:
        outcome = {"requested": asked["requested"], "actual": asked["actual"], "reason": asked["reason"], "fallback": asked["requested"] != asked["actual"]}
        if asked["pinned_from_ns"] is not None:
            outcome.update(pin_fired=True, pin_from_ns=asked["pinned_from_ns"])
    return SimpleNamespace(
        temp_dir=Path(here(j["temp"])), sync_mode=j["sync_mode"],
        settings=SimpleNamespace(trim_audio_to_video_duration=j["trim_audio_to_video_duration"], verify_passthrough_frames=j["verify_passthrough_frames"],
                                 rename_chapters=j["rename_chapters"]),
        passthrough_cut_failures=list(j["passthrough_cut_failures"]), passthrough_warnings=list(j["passthrough_warnings"]),
        correlation_track_ids=dict(j["correlation_track_ids"]),
        container_delays={source: {int(track): delay for track, delay in by_track.items()} for source, by_track in j["container_delays"].items()},
        chapters_xml=here(j["chapters_xml"]) if j["chapters_xml"] else None, chapter_source_outcome=outcome,
        extracted_items=[plan_item(d) for d in j["items"]], sources=dict(j["sources"]), tool_paths={},
        delays=Delays(source_delays_ms=dict(delays["source_delays_ms"]), global_shift_ms=delays["global_shift_ms"]) if delays else None,
        subtitle_delays_ms=dict(j["subtitle_delays_ms"]), attachments=[a.replace("{FILES}", str(FILES)) for a in j["attachments"]],
        audio_processing_results=[result(r) for r in j["audio_results"]],
        flac_conversion_failures=list(j["flac_conversion_failures"]), flac_conversion_skips=list(j["flac_conversion_skips"]),
        pal_drift_flags={key: {"rate": rate} for key, rate in j["pal_drift"]}, linear_drift_flags={key: {"rate": rate} for key, rate in j["linear_drift"]},
        segment_flags={key: {"subs_only": subs_only, **({"audit_metadata": dict(j["stepping_audit"])[key]} if key in dict(j["stepping_audit"]) else {})}
                       for key, subs_only in j["stepping_flags"]},
        stepping_corrections={source: [] for source in j["stepping_corrections"]}, stepping_sources=["a source"] * j["stepping_source_count"], stepping_quality_issues=[],
        stepping_detected_separated=list(j["stepping_detected_separated"]),
        frame_grid_notes=[FrameGridNote("warning" if n["warning"] else "info", n["message"], n["label"]) for n in j["frame_grid_notes"]],
        frame_audit_results={key: SimpleNamespace(**r) for key, r in j["frame_audits"]},
        bitmap_audit_results={key: SimpleNamespace(**{**r, "tier1": SimpleNamespace(**r["tier1"]), "tier2": SimpleNamespace(**r["tier2"]) if r["tier2"] else None})
                              for key, r in j["bitmap_moves"]},
        subtitle_duration_audit_results={key: SubtitleDurationAuditResult(**r) for key, r in j["duration_audits"]},
        video_verified_sources={source: {"details": details} for source, details in j["video_verified"]})


# ---------------------------------------------------------------- the tools' answers, written down

def track(type, id, **properties) -> dict:
    return {"id": id, "type": type, "codec": "x", "properties": properties}


def mkv(*tracks, attachments=None, **more) -> dict:
    return {"container": {"type": "Matroska"}, "tracks": list(tracks), "attachments": attachments or [], **more}


def video(**more) -> dict:
    return {"index": 0, "codec_name": "mpeg2video", "codec_type": "video", "width": 720, "height": 480, "pix_fmt": "yuv420p", "field_order": "progressive",
            "display_aspect_ratio": "4:3", "avg_frame_rate": "24000/1001", "color_range": "tv", "chroma_location": "left", **more}


def audio(codec="ac3", channels=2, layout="stereo", rate="48000", **more) -> dict:
    return {"codec_name": codec, "codec_type": "audio", "channels": channels, "channel_layout": layout, "sample_rate": rate, "bits_per_sample": 0, **more}


def subs(codec="ass", **more) -> dict:
    return {"codec_name": codec, "codec_type": "subtitle", **more}


def ff(*streams) -> dict:
    return {"streams": [{**s, "index": i} for i, s in enumerate(streams)], "format": {"duration": "60.000000"}}


def answers(**by_tool_and_file) -> dict:
    """{"mkvmerge|<file>": text or None}: keys given as mkvmerge_out, ffprobe_s1, ..."""
    files = {"out": OUT, "s1": S1, "s2": S2, "s3": S3}
    out = {}
    for key, answer in by_tool_and_file.items():
        tool, file = key.split("_")
        out[f"{tool}|{files[file]}"] = answer if answer is None or isinstance(answer, str) else json.dumps(answer, ensure_ascii=False)
    return out


def packets(selector: str, entries: str, answer, file: str = OUT) -> dict:
    """ffprobe asked for a stream's packets."""
    return {f"ffprobe|{selector}|{entries}|{file}": answer if answer is None or isinstance(answer, str) else json.dumps(answer)}


def first_packet(index: int, pts) -> dict:
    return packets(f"a:{index}", "packet=pts_time", {"packets": [] if pts is None else [{"pts_time": pts}]})


def last_packets(selector: str, *ends) -> dict:
    """(pts, duration) of the packets ffprobe finds near the end."""
    return packets(selector, "packet=pts_time,duration_time", {"packets": [{"pts_time": pts, **({} if duration is None else {"duration_time": duration})} for pts, duration in ends]})


def chapters_of(file: str, xml: str | None) -> dict:
    return {f"mkvextract|{file}|chapters": xml}


CASES: list[dict] = []


def one(name: str, check: str, j: dict, out_mkv, out_ff=None, tools: dict | None = None, files: list | None = None) -> None:
    """One check alone."""
    CASES.append({"name": name, "check": check, "job": j, "output": OUT,
                  "output_mkvmerge": json.dumps(out_mkv, ensure_ascii=False),
                  "output_ffprobe": None if out_ff is None else json.dumps(out_ff, ensure_ascii=False),
                  "tools": tools or {}, "files": files or []})


def whole(name: str, j: dict, tools: dict, files: list | None = None) -> None:
    """The audit from its first line to its last."""
    CASES.append({"name": name, "check": "all", "job": j, "output": OUT, "output_mkvmerge": None, "output_ffprobe": None, "tools": tools,
                  "files": files or []})


# ---------------------------------------------------------------- the cases

V = item()                                                                           # Source 1's video
A1 = item(id=1, type="audio", codec_id="A_AC3", lang="jpn", name="Stereo")
A2 = item("Source 2", 1, "audio", "A_AC3", "eng")
T1 = item(id=2, type="subtitles", codec_id="S_TEXT/ASS", lang="eng", name="Signs")
T2 = item("Source 2", 2, "subtitles", "S_TEXT/UTF8", "ger")


def track_flags() -> None:
    check = "Track Flags (Default/Forced)"
    plan = job([V, A1, T1])
    one("flags: one default of each kind", check, plan, mkv(track("video", 0, default_track=True), track("audio", 1, default_track=True),
                                                           track("subtitles", 2, default_track=True, forced_track=True)))
    one("flags: no default audio", check, plan, mkv(track("video", 0, default_track=True), track("audio", 1, default_track=False), track("subtitles", 2)))
    one("flags: no audio at all, no default needed", check, plan, mkv(track("video", 0), track("subtitles", 2)))
    one("flags: two of everything", check, plan, mkv(track("video", 0, default_track=True), track("video", 1, default_track=True),
                                                    track("audio", 2, default_track=True), track("audio", 3, default_track=True), track("audio", 4, default_track=True),
                                                    track("subtitles", 5, default_track=True, forced_track=True), track("subtitles", 6, default_track=True, forced_track=True),
                                                    track("subtitles", 7, forced_track=True)))
    one("flags: a track without properties, a flag that is null or a number", check, plan,
        mkv({"id": 0, "type": "video"}, track("audio", 1, default_track=None), track("audio", 2, default_track=1), {"id": 3}, track("buttons", 4, default_track=True)))
    one("flags: no tracks", check, plan, mkv())


def track_order() -> None:
    check = "Track Order"
    plan = job([V, A1, T1])
    one("order: video, audio, subtitles", check, plan, mkv(track("video", 0), track("audio", 1), track("audio", 2), track("subtitles", 3)))
    one("order: audio before video", check, plan, mkv(track("audio", 0), track("video", 1), track("subtitles", 2)))
    one("order: a subtitle track between the audio tracks", check, plan, mkv(track("video", 0), track("audio", 1), track("subtitles", 2), track("audio", 3)))
    one("order: both wrong, and a track of no known kind", check, plan, mkv(track("subtitles", 0), track("audio", 1), {"id": 2}, track("video", 3)))
    one("order: subtitles and video only", check, plan, mkv(track("subtitles", 0), track("video", 1)))
    kept = {**A2, "is_preserved": True, "name": "Original"}
    one("order: a kept original after a track of its source", check, job([V, A2, kept]), mkv(track("video", 0), track("audio", 1), track("audio", 2)))
    one("order: a kept original with no track of its source before it", check, job([V, A1, kept, {**T2, "is_preserved": True}]),
        mkv(track("video", 0), track("audio", 1), track("audio", 2), track("subtitles", 3)))
    one("order: a kept original before its track, and one after another kept one only", check,
        job([V, {**A2, "is_preserved": True}, A2, {**T2, "is_preserved": True, "name": "Kept"}, {**T2, "is_preserved": True}]),
        mkv(track("video", 0), track("audio", 1), track("audio", 2), track("subtitles", 3), track("subtitles", 4)))


def languages_and_names() -> None:
    check = "Language Tags"
    plan = job([V, A1, {**A2, "custom_lang": "fre"}, T1, {**T2, "lang": ""}])
    one("languages: all as planned (the track's own, a custom one, none)", check, plan,
        mkv(track("video", 0, language="und"), track("audio", 1, language="jpn"), track("audio", 2, language="fre"), track("subtitles", 3, language="eng"),
            track("subtitles", 4)))
    one("languages: every kind of difference", check, plan,
        mkv(track("video", 0, language="eng"), track("audio", 1), track("audio", 2, language="eng"), track("subtitles", 3, language=None), {"id": 4, "type": "subtitles"}))
    one("languages: fewer tracks than rows, more tracks than rows", check, job([V, A1, T1]), mkv(track("video", 0, language="und")))
    one("languages: more tracks than rows", check, job([V]), mkv(track("video", 0, language="und"), track("audio", 1, language="zxx")))

    check = "Track Names"
    plan = job([{**V, "name": "Film", "apply_track_name": True}, {**A1, "custom_name": "Japanisch"}, {**A2, "apply_track_name": True},
                {**T1, "custom_name": "Schilder", "apply_track_name": True}, T2])
    one("names: all as planned (kept, custom, nothing to keep, both, none asked)", check, plan,
        mkv(track("video", 0, track_name="Film"), track("audio", 1, track_name="Japanisch"), track("audio", 2), track("subtitles", 3, track_name="Schilder"),
            track("subtitles", 4, track_name="whatever")))
    one("names: every kind of difference", check, plan,
        mkv(track("video", 0, track_name="film"), track("audio", 1, track_name="Stereo"), track("audio", 2, track_name="x"), track("subtitles", 3), {"id": 4}))
    one("names: fewer tracks than rows", check, plan, mkv(track("video", 0)))
    one("names: nothing asked of any row", check, job([V, A1, T1]), mkv(track("video", 0), track("audio", 1), track("subtitles", 2)))


def codecs() -> None:
    check = "Codec Integrity"
    kinds = [("V_MPEG2", "mpeg2video"), ("V_MPEG4/ISO/AVC", "h264"), ("V_MPEGH/ISO/HEVC", "hevc"), ("V_MPEG1", "mpeg1video"), ("V_VP9", "vp9"), ("V_AV1", "av1"),
             ("A_AC3", "ac3"), ("A_EAC3", "eac3"), ("A_DTS", "dts"), ("A_TRUEHD", "truehd"), ("A_FLAC", "flac"), ("A_AAC", "aac"), ("A_OPUS", "opus"),
             ("A_VORBIS", "vorbis"), ("A_PCM/INT/LIT", "pcm_s16le"), ("A_PCM/INT/BIG", "pcm_s24be"), ("A_PCM/FLOAT/IEEE", "pcm_f32le"), ("S_HDMV/PGS", "hdmv_pgs_subtitle"),
             ("S_TEXT/UTF8", "subrip"), ("S_TEXT/ASS", "ass"), ("S_TEXT/SSA", "ssa"), ("S_VOBSUB", "dvd_subtitle"), ("A_MPEG/L2", "mp2"), ("A_ALAC", "alac"),
             ("V_MS/VFW/FOURCC", "mpeg4"), ("a_ac3", "AC3"), ("FLAC", "flac"), ("S_TEXT/WEBVTT", "webvtt")]
    rows = [item(id=n, type="audio", codec_id=codec, name="" if n % 3 else f"T{n}") for n, (codec, _) in enumerate(kinds)]
    one("codecs: every pair of names the check knows, and some it does not", check, job(rows), mkv(), ff(*[{"codec_name": name, "codec_type": "x"} for _, name in kinds]))
    one("codecs: each against the next one's name", check, job(rows), mkv(), ff(*[{"codec_name": name, "codec_type": "x"} for _, name in kinds[1:] + kinds[:1]]))
    one("codecs: a stream without a codec name, fewer streams than rows", check, job(rows[:4]), mkv(), ff({"codec_type": "video"}, {"codec_name": "h264"}))
    plan = job([V, {**item(id=1, type="subtitles", codec_id="S_VOBSUB"), "perform_ocr": True}, {**item(id=2, type="subtitles", codec_id="S_TEXT/UTF8"), "convert_to_ass": True},
                {**item(id=3, type="subtitles", codec_id="S_HDMV/PGS"), "perform_ocr": True, "is_preserved": True, "name": "Original"},
                {**item(id=4, type="audio", codec_id="A_AC3"), "perform_ocr": True, "convert_to_ass": True}])
    one("codecs: a track read by OCR and one written as ASS are ASS, a kept original is what it was", check, plan, mkv(),
        ff(video(), subs("ass"), subs("ass"), subs("hdmv_pgs_subtitle"), audio()))
    one("codecs: the same rows, not as they should be", check, plan, mkv(), ff(video(), subs("dvd_subtitle"), subs("subrip"), subs("ass"), audio("flac")))
    # a track put right by stepping correction is a FLAC, whatever codec id its row holds; the original kept beside it is what it was
    stepped = job([item(), {**item(id=1, type="audio", codec_id="FLAC"), "is_corrected": True}, {**item(id=2, type="audio", codec_id="A_AC3"), "is_corrected": True},
                   {**item(id=1, type="audio", codec_id="A_PCM/INT/LIT"), "is_preserved": True}])
    one("codecs: corrected tracks are FLAC, a kept original is what it was", check, stepped, mkv(), ff(video(), audio("flac"), audio("flac"), audio("pcm_s16le")))
    one("codecs: corrected tracks that are not FLAC", check, stepped, mkv(), ff(video(), audio("ac3"), audio("pcm_s24le"), audio("flac")))
    one("codecs: a track made FLAC (the plan says so), and one the plan still calls PCM", check,
        job([V, item(id=1, type="audio", codec_id="A_FLAC"), item(id=2, type="audio", codec_id="A_PCM/INT/LIT")]), mkv(), ff(video(), audio("flac"), audio("flac")))


def flac() -> None:
    check = "FLAC Conversion"
    made = {**item("Source 2", 1, "audio", "A_FLAC"), "flac_converted": True}
    result = {"label": "Source 2 audio track 1", "route": "flac", "ok": True, "channels": 2, "channel_layout": "stereo", "native_layout": True}
    one("flac: none asked for", check, job([V, A1]), mkv(track("video", 0), track("audio", 1, codec_id="A_AC3")))
    one("flac: a track made FLAC and found as one", check, job([V, made], audio_results=[result]), mkv(track("video", 0), track("audio", 1, codec_id="A_FLAC")))
    one("flac: a track made FLAC, found as something else, lower case, without a codec id, without properties", check,
        job([V, made, {**made, "id": 2}, {**made, "id": 3}, {**made, "id": 4}, {**made, "id": 5}, {**made, "id": 6}]),
        mkv(track("video", 0), track("audio", 1, codec_id="A_PCM/INT/LIT"), track("audio", 2, codec_id="a_flac"), track("audio", 3), {"id": 4, "type": "audio"},
            track("audio", 5, codec_id=None)))
    one("flac: one failed, two not tried", check,
        job([V, A1, made], flac_conversion_failures=["Source 1 audio track 1: encode failed"],
            flac_conversion_skips=["Source 2 audio track 3: lossy codec (A_AC3)", "Source 2 audio track 4: object-based audio"]),
        mkv(track("video", 0), track("audio", 1, codec_id="A_AC3"), track("audio", 2, codec_id="A_FLAC")))
    one("flac: only skips", check, job([V, A1], flac_conversion_skips=["Source 1 audio track 1: lossy codec (A_AC3)"]), mkv(track("video", 0), track("audio", 1)))
    layouts = [{**result, "label": "L1", "channels": 6, "channel_layout": ""}, {**result, "label": "L2", "channels": 2, "channel_layout": ""},
               {**result, "label": "L3", "channels": 3, "channel_layout": ""}, {**result, "label": "L4", "channels": 6, "channel_layout": "5.1(side)", "native_layout": False},
               {**result, "label": "L5", "channels": 6, "channel_layout": "5.1"}, {**result, "label": "L6", "channels": 8, "channel_layout": "", "ok": False},
               {**result, "label": "L7", "route": "passthrough", "channels": 6, "channel_layout": ""},
               {**result, "label": "L8", "route": "corrected", "channels": 4, "channel_layout": "quad(side)", "native_layout": False},
               {**result, "label": "L9", "route": "untouched", "channel_layout": "weird", "native_layout": False}]
    one("flac: layouts that are not FLAC's own, sources that name none", check, job([V, made], audio_results=layouts),
        mkv(track("video", 0), track("audio", 1, codec_id="A_FLAC")))
    one("flac: a layout to say and nothing converted", check, job([V, A1], audio_results=layouts[:1]), mkv(track("video", 0), track("audio", 1)))


def attachments() -> None:
    check = "Attachments"
    plan = job([V])
    fonts = [{"name": "A.ttf", "size": 1000}, {"name": "B b.otf", "size": 123456789}, {"name": "C.ttf", "size": 2000}, {"name": "D.ttf", "size": 50}, {"name": "E.ttf", "size": 0}]
    paths = ["{FILES}/" + f["name"] for f in fonts]

    def att(name, size=None, **more):
        return {"file_name": name, **({} if size is None else {"size": size}), **more}

    one("attachments: none planned, none found", check, plan, mkv(track("video", 0)))
    one("attachments: none planned, two found", check, plan, mkv(track("video", 0), attachments=[att("x.ttf", 5), att("y.ttf", 6)]))
    one("attachments: all there, byte for byte", check, job([V], attachments=paths), mkv(attachments=[att(f["name"], f["size"]) for f in fonts]), files=fonts)
    one("attachments: fewer than planned, one missing, one cut short, one within 5 %, one beyond, one of no size", check, job([V], attachments=paths),
        mkv(attachments=[att("A.ttf", 1050), att("B b.otf", 99), att("C.ttf", 2101), att("D.ttf")]), files=fonts)
    one("attachments: more than planned, exactly 5 % apart, smaller, an empty file grown", check, job([V], attachments=paths[:1] + paths[2:]),
        mkv(attachments=[att("A.ttf", 950), att("C.ttf", 1899), att("D.ttf", 99), att("E.ttf", 100), att("Z.ttf", 1), att("A.ttf", 1000)]), files=fonts)
    one("attachments: the planned files are gone", check, job([V], attachments=["{FILES}/gone.ttf", "{FILES}/gone too.ttf"]), mkv(attachments=[att("gone.ttf", 5)]), files=fonts)
    one("attachments: one of the planned files is gone", check, job([V], attachments=["{FILES}/gone.ttf", paths[0]]), mkv(attachments=[att("A.ttf", 1000), att("gone.ttf", 5)]),
        files=fonts)
    one("attachments: the output lists none", check, job([V], attachments=paths[:2]), {"tracks": []}, files=fonts)


HDR = {"color_transfer": "smpte2084", "color_primaries": "bt2020", "color_space": "bt2020nc", "pix_fmt": "yuv420p10le"}
MASTERING = {"side_data_type": "Mastering display metadata", "red_x": "35400/50000", "red_y": "14600/50000", "green_x": "8500/50000", "green_y": "39850/50000",
             "blue_x": "6550/50000", "blue_y": "2300/50000", "white_point_x": "15635/50000", "white_point_y": "16450/50000", "min_luminance": "50/10000",
             "max_luminance": "10000000/10000"}
LIGHT = {"side_data_type": "Content light level metadata", "max_content": 1000, "max_average": 400}
DOVI = {"side_data_type": "DOVI configuration record", "dv_profile": 8, "dv_level": 6, "rpu_present_flag": 1, "el_present_flag": 0, "dv_bl_signal_compatibility_id": 1}


def video_checks() -> None:
    check = "Video Core Metadata (HDR, 3D, Color)"
    plan = job([V, A1])
    src_listed = mkv(track("video", 0, field_order=0), track("audio", 1))
    same = video()

    def run(name, source_stream, output_stream, source_track=None, output_track=None, plan=plan, **tool_answers):
        listed = mkv(track("video", 0, **(source_track or {})), track("audio", 1))
        tools = answers(mkvmerge_s1=listed, ffprobe_s1=ff(source_stream, audio())) if not tool_answers else answers(**tool_answers)
        one(name, check, plan, mkv(track("video", 0, **(output_track or {})), track("audio", 1)), ff(output_stream, audio()), tools)

    run("video: the same in every respect", same, same)
    run("video: another size", video(width=1920, height=1080), video(width=1280, height=720))
    run("video: only the height differs, the output has no width", video(), {k: v for k, v in video(height=576).items() if k != "width"})
    run("video: interlaced in the source, progressive in the output", video(field_order="tt"), video())
    for order in ("bb", "tb", "bt"):
        run(f"video: field order {order} against progressive", video(field_order=order), video(field_order="progressive"))
    run("video: progressive in the source, interlaced in the output", video(), video(field_order="tt"))
    run("video: no field order in either", {k: v for k, v in video().items() if k != "field_order"}, {k: v for k, v in video().items() if k != "field_order"})
    run("video: no field order in the output", video(field_order="tb"), {k: v for k, v in video().items() if k != "field_order"})
    run("video: an unknown field order against none", video(field_order="unknown"), {k: v for k, v in video().items() if k != "field_order"})
    run("video: the container's field order lost", same, same, {"field_order": 1}, {})
    run("video: the container's field order 0 against none (lost, and not said so)", same, same, {"field_order": 0}, {})
    run("video: the container's field order appears, and changes", same, same, {}, {"field_order": 2})
    run("video: the container's field order changes", same, same, {"field_order": 1}, {"field_order": 2})
    run("video: 3D mode lost, gained, changed", same, same, {"stereo_mode": 1, "field_order": 0}, {"field_order": 0})
    run("video: 3D mode gained", same, same, {}, {"stereo_mode": 3})
    run("video: 3D mode changed, and the field order with it", same, same, {"stereo_mode": 1, "field_order": 1}, {"stereo_mode": 2, "field_order": None})
    run("video: HDR10's transfer lost", video(**HDR), video(**{**HDR, "color_transfer": "bt709"}))
    run("video: HLG's transfer lost, the output names none", video(color_transfer="arib-std-b67"), video())
    run("video: another transfer changed", video(color_transfer="bt709"), video(color_transfer="smpte170m"))
    run("video: the source names no transfer, the output does", video(), video(color_transfer="bt709"))
    run("video: primaries, space, range and chroma location all differ", video(color_primaries="bt709", color_space="bt709", color_range="tv", chroma_location="left"),
        video(color_primaries="smpte170m", color_space=None, color_range="pc", chroma_location="topleft"))
    run("video: the output has what the source has not", {k: v for k, v in video().items() if k not in ("color_range", "chroma_location")}, video())
    run("video: 10 bits become 8", video(pix_fmt="yuv420p10le"), video(pix_fmt="yuv420p"))
    run("video: 8 bits become 10", video(pix_fmt="yuv420p"), video(pix_fmt="yuv420p10le"))
    for source_fmt, output_fmt in (("yuv444p", "yuv420p"), ("yuv422p10le", "yuv420p10le"), ("yuv420p", "yuv444p"), ("yuv444p", "gbrp"), ("rgb24", "yuv422p"),
                                   ("nv12", "yuv420p"), ("yuv411p", "yuv420p"), ("yuv420p", "yuv411p"), ("gray", "yuv420p"), ("YUV420P", "yuv420p"), ("uyvy422", "yuyv422"),
                                   ("gbrap", "nv21"), ("yuv410p", "yuv410p")):
        run(f"video: pixel format {source_fmt} against {output_fmt}", video(pix_fmt=source_fmt), video(pix_fmt=output_fmt))
    run("video: no pixel format in the source", {k: v for k, v in video().items() if k != "pix_fmt"}, video())
    run("video: no pixel format in either", {k: v for k, v in video().items() if k != "pix_fmt"}, {k: v for k, v in video().items() if k != "pix_fmt"})
    run("video: another shape, another frame rate", video(display_aspect_ratio="16:9", avg_frame_rate="24000/1001"), video(display_aspect_ratio="4:3", avg_frame_rate="25/1"))
    run("video: shape and frame rate missing from the output", video(), {k: v for k, v in video().items() if k not in ("display_aspect_ratio", "avg_frame_rate")})
    run("video: the mastering display record kept", video(**HDR, side_data_list=[MASTERING, LIGHT]), video(**HDR, side_data_list=[LIGHT, MASTERING]))
    run("video: the mastering display record lost, the light level too", video(**HDR, side_data_list=[MASTERING, LIGHT]), video(**HDR))
    run("video: the mastering display record lost: an empty list, values of every kind in it",
        video(**HDR, side_data_list=[{**MASTERING, "note": "it's \"so\"", "n": 1.5, "flag": True, "none": None, "list": [1, "a", {"k": 0.1}], "back": "a\\b\n"}]),
        video(**HDR, side_data_list=[]))
    run("video: the mastering display record changed in three values, one of them gone",
        video(**HDR, side_data_list=[MASTERING]),
        video(**HDR, side_data_list=[{**{k: v for k, v in MASTERING.items() if k != "min_luminance"}, "red_x": "1/2", "max_luminance": "1000/1"}]))
    run("video: the light level changed", video(**HDR, side_data_list=[LIGHT]), video(**HDR, side_data_list=[{**LIGHT, "max_content": 4000}]))
    run("video: the light level's average changed, and it has no peak", video(**HDR, side_data_list=[{k: v for k, v in LIGHT.items() if k != "max_content"}]),
        video(**HDR, side_data_list=[{"side_data_type": "Content light level metadata", "max_average": 399}]))
    run("video: the light level lost, with no values in it but its type and one", video(**HDR, side_data_list=[{"side_data_type": "Content light level metadata", "max_average": 5}]),
        video(**HDR))
    run("video: records only in the output", video(**HDR), video(**HDR, side_data_list=[MASTERING, LIGHT, DOVI]))
    # what cannot be compared is passed over
    run("video: the source's track list cannot be read", same, video(width=1), mkvmerge_s1=None, ffprobe_s1=ff(video(), audio()))
    run("video: ffprobe gives nothing for the source", same, same, mkvmerge_s1=src_listed, ffprobe_s1=None)
    run("video: ffprobe gives an empty answer for the source", same, same, mkvmerge_s1=src_listed, ffprobe_s1="")
    run("video: ffprobe gives an empty document for the source", same, same, mkvmerge_s1=src_listed, ffprobe_s1={})
    run("video: the source has no video stream", same, same, mkvmerge_s1=src_listed, ffprobe_s1=ff(audio()))
    one("video: the output has no video stream", check, plan, mkv(track("audio", 1)), ff(audio()), answers(mkvmerge_s1=src_listed, ffprobe_s1=ff(video(), audio())))
    one("video: no video row in the plan", check, job([A1, T1]), mkv(track("audio", 1)), ff(audio()))
    one("video: a video row of a source the job has not, and one of a source with no file", check,
        job([item("Source 7"), item("Source 2")], sources={"Source 1": S1, "Source 2": ""}), mkv(track("video", 0)), ff(video()))
    one("video: neither file lists a video track", check, plan, mkv(track("audio", 1)), ff(video(width=5)), answers(mkvmerge_s1=mkv(track("audio", 1)), ffprobe_s1=ff(video())))
    one("video: a source that starts late is looked into for longer", check, plan, mkv(track("video", 0)), ff(video()),
        answers(mkvmerge_s1=mkv(track("video", 0, minimum_timestamp=5000000001), track("audio", 1, minimum_timestamp=7250000000), track("subtitles", 2, minimum_timestamp=0),
                                track("subtitles", 3)), ffprobe_s1=ff(video())))
    one("video: a source that starts at 5 seconds exactly is not", check, plan, mkv(track("video", 0)), ff(video()),
        answers(mkvmerge_s1=mkv(track("video", 0, minimum_timestamp=5000000000), track("audio", 1, minimum_timestamp=None)), ffprobe_s1=ff(video())))
    one("video: two video rows, of two sources", check, job([V, item("Source 2")]), mkv(track("video", 0)), ff(video()),
        answers(mkvmerge_s1=src_listed, ffprobe_s1=ff(video(width=1)), mkvmerge_s2=src_listed, ffprobe_s2=ff(video(height=2))))

    check = "Dolby Vision Metadata"

    def dolby(name, source_stream, output_stream, plan=plan, **tool_answers):
        tools = answers(ffprobe_s1=ff(source_stream, audio()), mkvmerge_s1=src_listed) if not tool_answers else answers(**tool_answers)
        one(name, check, plan, mkv(track("video", 0)), ff(output_stream) if output_stream else ff(audio()), tools)

    dolby("dolby vision: none in the source", video(), video())
    dolby("dolby vision: kept", video(side_data_list=[MASTERING, DOVI]), video(side_data_list=[DOVI]))
    dolby("dolby vision: lost", video(side_data_list=[DOVI]), video(side_data_list=[MASTERING]))
    dolby("dolby vision: only the output has it", video(), video(side_data_list=[DOVI]))
    dolby("dolby vision: a record with no type, one whose type holds the words", video(side_data_list=[{"x": 1}, {"side_data_type": "A DOVI configuration of sorts"}]), video())
    dolby("dolby vision: ffprobe gives nothing for the source", video(), video(), ffprobe_s1=None, mkvmerge_s1=src_listed)
    dolby("dolby vision: the source has no video stream", video(), video(), ffprobe_s1=ff(audio()), mkvmerge_s1=src_listed)
    dolby("dolby vision: the output has no video stream, the source has the record", video(side_data_list=[DOVI]), None)
    dolby("dolby vision: no video row", video(), video(), plan=job([A1]))
    dolby("dolby vision: two video rows, the second source has it", video(), video(side_data_list=[DOVI]), plan=job([V, item("Source 2")]),
          ffprobe_s1=ff(video()), mkvmerge_s1=src_listed, ffprobe_s2=ff(video(side_data_list=[DOVI])), mkvmerge_s2=src_listed)
    dolby("dolby vision: a video row of a source the job has not", video(), video(), plan=job([item("Source 9")]))


def audio_checks() -> None:
    # Source 2 lists: video 0, audio 1 (ac3 5.1), subtitles 2, audio 3 (truehd Atmos), audio 5 (dts X)
    listed = mkv(track("video", 0), track("audio", 1), track("subtitles", 2), track("audio", 3), track("audio", 5))
    truehd = audio("truehd", 8, "7.1", profile="Dolby TrueHD + Dolby Atmos", bits_per_raw_sample="24")
    dtsx = audio("dts", 8, "7.1", profile="DTS-HD MA + DTS:X", bits_per_raw_sample="24")
    probed = ff(video(), audio("ac3", 6, "5.1(side)", profile=""), subs(), truehd, dtsx)
    rows = [V, item("Source 2", 1, "audio", "A_AC3"), item("Source 2", 3, "audio", "A_TRUEHD", name="Atmos"), item("Source 2", 5, "audio", "A_DTS")]
    plan = job(rows)
    tools = answers(mkvmerge_s2=listed, ffprobe_s2=probed)
    out = mkv(track("video", 0), track("audio", 1), track("audio", 2), track("audio", 3))

    check = "Object-Based Audio (Atmos/DTS:X)"
    one("objects: Atmos and DTS:X kept", check, plan, out, ff(video(), audio("ac3", 6), truehd, dtsx), tools)
    one("objects: both lost", check, plan, out, ff(video(), audio("ac3", 6), audio("truehd", 8, profile="Dolby TrueHD"), audio("dts", 8, profile="DTS-HD MA")), tools)
    one("objects: the output's streams have no profile", check, plan, out, ff(video(), audio(), {"codec_type": "audio"}, {"codec_type": "audio"}), tools)
    one("objects: a source with both in one profile", check, job([item("Source 2", 3, "audio", "A_TRUEHD")]), out, ff(audio(profile="x Atmos y DTS:X")),
        answers(mkvmerge_s2=listed, ffprobe_s2=ff(video(), audio(), subs(), audio(profile="Atmos + DTS:X"), dtsx)))
    one("objects: fewer audio streams in the output than audio rows", check, plan, out, ff(video(), audio("ac3", 6), truehd), tools)
    one("objects: a row whose track the source has not, a row of a source the job has not", check,
        job([V, item("Source 2", 4, "audio", "A_AC3"), item("Source 9", 1, "audio", "A_AC3"), item("Source 2", 5, "audio", "A_DTS")]), out,
        ff(video(), audio(), audio(), dtsx), tools)
    one("objects: the source lists more audio tracks than ffprobe finds streams", check, plan, out, ff(video(), audio(), truehd, dtsx),
        answers(mkvmerge_s2=listed, ffprobe_s2=ff(video(), audio("ac3", 6), subs(), truehd)))
    one("objects: the source's track list cannot be read", check, plan, out, ff(video(), audio(), truehd, dtsx), answers(mkvmerge_s2=None, ffprobe_s2=probed))
    one("objects: ffprobe gives nothing for the source", check, plan, out, ff(video(), audio(), truehd, dtsx), answers(mkvmerge_s2=listed, ffprobe_s2=None))
    one("objects: two rows that hold the same", check, job([V, rows[2], rows[2], rows[3]]), out, ff(video(), truehd, audio("truehd", 8, profile="Dolby TrueHD"), dtsx), tools)
    one("objects: no audio row", check, job([V, T1]), out, ff(video(), subs()), tools)

    check = "Audio Channel Layouts"
    one("channels: all as they were", check, plan, out, ff(video(), audio("ac3", 6, "5.1(side)"), truehd, dtsx), tools)
    one("channels: mixed down, mixed up", check, plan, out, ff(video(), audio("ac3", 2, "stereo"), audio("truehd", 8, "7.1"), audio("dts", 16, "hexadecagonal")), tools)
    one("channels: the same count in another layout, a layout only one side names", check, plan, out,
        ff(video(), audio("ac3", 6, "5.1"), audio("truehd", 8, ""), {"codec_type": "audio", "channels": 8}), tools)
    one("channels: the output's stream has no channel count", check, plan, out, ff(video(), {"codec_type": "audio"}, truehd, dtsx), tools)
    one("channels: neither has a channel count", check, job([V, item("Source 2", 1, "audio", "A_AC3")]), out, ff(video(), {"codec_type": "audio", "channel_layout": "a"}),
        answers(mkvmerge_s2=listed, ffprobe_s2=ff(video(), {"codec_type": "audio", "channel_layout": "b"})))
    one("channels: a track with a name of its own", check, job([V, rows[2]]), out, ff(video(), audio("truehd", 6, "5.1")), tools)
    one("channels: two rows that hold the same, the second stream differs", check, job([V, rows[1], rows[1]]), out, ff(video(), audio("ac3", 6, "5.1(side)"), audio("ac3", 2)), tools)
    one("channels: what cannot be found is passed over", check, job([V, item("Source 2", 4, "audio", "A_AC3"), item("Source 9", 1, "audio", "A_AC3"), rows[3]]), out,
        ff(video(), audio(), audio()), tools)

    check = "Audio Quality Parameters"
    pcm = audio("pcm_s24le", 2, rate="96000", bits_per_sample=24)
    quality = answers(mkvmerge_s2=listed, ffprobe_s2=ff(video(), pcm, subs(), truehd, dtsx))
    one("quality: all as it was", check, plan, out, ff(video(), pcm, truehd, dtsx), quality)
    one("quality: sampled down, bits lost", check, plan, out, ff(video(), audio("pcm_s16le", 2, rate="48000", bits_per_sample=16), audio("truehd", 8, bits_per_raw_sample="16"),
                                                                 audio("dts", 8, rate="44100", bits_per_raw_sample="24")), quality)
    one("quality: sampled up, bits gained (said, not counted)", check, plan, out,
        ff(video(), audio("pcm_s32le", 2, rate="192000", bits_per_sample=32), audio("truehd", 8, bits_per_raw_sample="32"), dtsx), quality)
    one("quality: figures only one side has", check, plan, out, ff(video(), {"codec_type": "audio"}, audio("truehd", 8, rate=""), audio("dts", 8, bits_per_raw_sample="")), quality)
    one("quality: the stored bits against the raw ones, numbers as text and as numbers", check, job([V, rows[1]]), out,
        ff(video(), audio("flac", 2, rate=96000, bits_per_sample=0, bits_per_raw_sample="16")), quality)
    one("quality: a raw bit depth that is no number", check, job([V, rows[2]]), out, ff(video(), audio("truehd", 8, bits_per_raw_sample="N/A")), quality)
    one("quality: a track with a name of its own, sampled down", check, job([V, rows[2]]), out, ff(video(), audio("truehd", 8, rate="44100", bits_per_raw_sample="24")), quality)
    one("quality: what cannot be found is passed over", check, job([V, item("Source 2", 4, "audio", "A_AC3"), item("Source 9", 1, "audio", "A_AC3")]), out,
        ff(video(), audio(), audio()), quality)


def floats(name: str, samples: list[float]) -> dict:
    """A seam's window as ffmpeg hands it over: 32-bit floats."""
    BLOBS[name] = struct.pack(f"<{len(samples)}f", *samples)
    return {"blob": name}


def stepping_checks() -> None:
    """The stepping check: every place of a verified correction by what the correction recorded of it, and the
    corrected tracks of the output read around every seam."""
    check = "Stepping Correction Quality"
    flac = lambda id, **p: {**track("audio", id, **p), "codec": "FLAC"}  # noqa: E731
    out = mkv(track("video", 0), flac(1, language="jpn"))

    def place(at=600.0, change=-250.0, zone=(599.8, 600.9), **more) -> dict:
        b = {"target_time_s": at, "delay_change_ms": change, "no_silence_found": zone is None, "zone_start": zone[0] if zone else 0, "zone_end": zone[1] if zone else 0,
             "avg_db": -84.25 if zone else 0, "score": round((zone[1] - zone[0]) * 1000.0, 3) if zone else 0.0, "overlaps_speech": False, "near_transient": False,
             "video_snap_skipped": False, "multitrack_residual": None, "output_seam_t_before_s": at - 0.25, "output_seam_t_after_s": at - 0.5,
             "frame_refinement": None}
        assert set(more) <= set(b), set(more) - set(b)
        return {**b, **more}

    def stepped(places, key="Source 2_1", sources=1, **more) -> dict:
        return {"stepping_flags": [[key, False]], "stepping_corrections": [key.split("_")[0]], "stepping_audit": [[key, places]], "stepping_source_count": sources,
                **more}

    quiet = [0.0] * 960
    hum = [0.01 * ((i * 37) % 11 - 5) / 5 for i in range(960)]          # sound without a jump over the limit
    click = hum[:480] + [v + 0.3 for v in hum[480:]]                    # a jump of 0.3 in the middle
    faint_click = [0.0] * 480 + [0.02] + [0.0] * 479                    # a jump, in a window too quiet to count
    edge = [0.0101 if i == 500 else 0.0 for i in range(960)]            # a jump just over the limit... in near silence

    def seams(p: dict, track_id=1, before=None, after=None) -> dict:
        """The two reads of one place on one track (None: ffmpeg fails)."""
        half = 0.01
        out = {}
        for name, t, data in (("b", p["output_seam_t_before_s"], before), ("a", p["output_seam_t_after_s"], after)):
            out[f"ffmpeg|seam|{max(0.0, t - half)}|0:{track_id}"] = None if data is None else data
        return out

    A2f = {**A2, "codec_id": "FLAC", "is_corrected": True, "delay_baked": True}
    rows = [V, A2f, {**A2, "is_preserved": True}]
    one("stepping: nothing flagged", check, job([V, A2]), out)
    one("stepping: flagged and not corrected (no places kept)", check, job([V, A2], stepping_flags=[["Source 2_1", False]], stepping_source_count=1), out)
    one("stepping: subtitles alone", check, job([V, T2], stepping_flags=[["Source 2_1", True]], stepping_source_count=1), out)
    p = place()
    one("stepping: one clean removal, the seams quiet", check, job(rows, **stepped([p])), out, tools=seams(p, before=floats("quiet", quiet), after=floats("quiet", quiet)))
    one("stepping: the seams have sound and no jump", check, job(rows, **stepped([p])), out, tools=seams(p, before=floats("hum", hum), after=floats("hum", hum)))
    one("stepping: a click at the first edge", check, job(rows, **stepped([p])), out, tools=seams(p, before=floats("click", click), after=floats("hum", hum)))
    one("stepping: a click at both edges, a jump in near silence, a read that fails", check, job(rows, **stepped([p, place(900.0, 83.0, (899.0, 901.0)), place(1200.0)])),
        mkv(track("video", 0), flac(1, language="jpn"), flac(2), {**track("audio", 3, language="eng"), "codec": "AC-3"}, {"type": "audio", "codec": "FLAC"},
            {**flac(5), "codec": "A_FLAC", "properties": {"language": None}}),
        tools={**seams(p, 1, floats("click", click), floats("click", click)), **seams(p, 2, floats("faint", faint_click), floats("edge", edge)),
               **seams(p, 5, floats("hum", hum), None), **seams(place(900.0, 83.0), 1, floats("two", [0.5, -0.5]), floats("one", [0.5])),
               **seams(place(900.0, 83.0), 2, floats("click", click), {"error": "no such stream"}),
               **seams(place(1200.0), 1, floats("bytes", [0.1] * 3), {"blob": "odd"})})
    BLOBS["odd"] = b"\x00\x01\x02\x03\x04"
    one("stepping: an insert, a large insert, a change of nothing", check,
        job(rows, **stepped([place(change=1506.0), place(700.0, 3000.5), place(800.0, 3000.0), place(850.0, 0.0), place(860.0, -3200.0, (858.0, 863.0))])), out)
    one("stepping: no silence found (a removal, an insert)", check, job(rows, **stepped([place(zone=None), place(650.0, 40.0, zone=None)])), out)
    one("stepping: a removal longer than four fifths of its silence, and one exactly at it", check,
        job(rows, **stepped([place(change=-900.0), place(700.0, -880.0), place(800.0, -1500.0), place(900.0, -80.0, (899.95, 900.05)),
                             place(950.0, -100.0, (949.0, 949.125))])), out)
    one("stepping: weak silences (the score under 12, at 12)", check,
        job(rows, **stepped([place(change=5.0, score=11.9), place(700.0, 5.0, score=12.0), place(800.0, -5.0, (799.99, 800.0), score=0.0)])), out)
    one("stepping: speech, a sudden loud moment, both, the snap skipped", check,
        job(rows, **stepped([place(overlaps_speech=True), place(700.0, 90.0, near_transient=True), place(800.0, overlaps_speech=True, near_transient=True),
                             place(900.0, video_snap_skipped=True), place(950.0, 5000.0, near_transient=True), place(960.0, 9.0, score=3.0, overlaps_speech=True)])), out)
    mt = {"loudest_track": "eng_AC-3", "loudest_db": -17.3, "best_alternative_t_s": 600.1, "best_alternative_worst_db": -120.0, "shift_ms_would_be": 100.0,
          "improvement_db_would_be": 102.7, "per_track_db_at_splice": {"jpn_PCM": -120.0, "eng_AC-3": -17.3}}
    one("stepping: sound on another track at the place (loud, less loud, at the limit)", check,
        job(rows, **stepped([place(multitrack_residual=mt), place(700.0, multitrack_residual={**mt, "loudest_db": -30.0, "shift_ms_would_be": -0.4}),
                             place(800.0, multitrack_residual={**mt, "loudest_db": -44.96, "loudest_track": "jpn_DTS-HDMasterAudio", "shift_ms_would_be": 0.5}),
                             place(900.0, zone=None, multitrack_residual=mt)])), out)

    def fr(mode, **more) -> dict:
        r = {"mode": mode, "reason": "", "before_offset_frames": -7, "after_offset_frames": 29, "before_score": 0.957, "after_score": 0.9485,
             "audio_expected_jump_frames": 36, "measured_jump_frames": 36, "jump_confirmed": True, "last_before_frame": 14450, "first_after_frame": 14485,
             "audio_src2_time_s": 602.685, "video_src2_time_s": 604.145, "frame_drift_ms": 1459.8, "target_fps": 23.976023976023978}
        return {**r, **more}

    modes = [fr("refined"), fr("refined", audio_expected_jump_frames=None, first_after_frame=None, video_src2_time_s=None, measured_jump_frames=-4),
             fr("refined", target_fps=None, frame_drift_ms=-41.7, audio_expected_jump_frames=-6, measured_jump_frames=-6),
             fr("skipped_disabled"), fr("fallback_outside_silence", reason="first-AFTER frame at 604.145s is outside the silence 602.346s - 603.900s"),
             fr("fallback_outside_silence", video_src2_time_s=None, reason=""), fr("fallback_no_first_after", reason="no frame of the dead zone matches the part after"),
             fr("fallback_no_first_after"), fr("skipped_low_confidence", before_score=0.574, after_score=0.5, reason="anchor scores under 0.6"),
             fr("skipped_jump_mismatch", measured_jump_frames=-4, audio_expected_jump_frames=2, reason="video jump -4f vs audio +2f"),
             fr("skipped_jump_mismatch", measured_jump_frames=None), fr("skipped_gate", reason="Source 2 is MPEG-2"), fr("skipped_gate"), fr("skipped_no_video"),
             fr("something else", reason="it's \"new\"")]
    one("stepping: what the pictures said, every way", check,
        job(rows, **stepped([place(600.0 + 10 * n, 1506.0 if n % 2 else -250.0, frame_refinement=mode) for n, mode in enumerate(modes)])), out)
    two = {"stepping_flags": [["Source 2_3", False], ["Source 3_1", False], ["Source 4_0", True], ["Source 5_2", False]],
           "stepping_corrections": ["Source 2", "Source 5"], "stepping_source_count": 3,
           "stepping_audit": [["Source 5_2", [place(change=-900.0), place(700.0, overlaps_speech=True)]], ["Source 2_3", [place(100.0, 40.0)]]]}
    one("stepping: several sources (corrected, not corrected, subtitles alone, corrected with findings), no FLAC in the output", check,
        job([V, A2f, {**A2f, "source": "Source 5", "id": 2}], **two), mkv(track("video", 0), {**track("audio", 1), "codec": "AC-3"}))
    one("stepping: no source corrected with the correction on", check, job(rows, **stepped([place()], sources=0)), mkv(track("video", 0)))


def analysis_checks() -> None:
    check = "Drift Corrections"
    none = mkv(track("video", 0))
    one("drift: nothing flagged", check, job([V, A2]), none)
    one("drift: PAL", check, job([V, A2], pal_drift=[["Source 2_1", -40.96]]), none)
    one("drift: linear, of two sources, and a PAL one", check,
        job([V, A2], pal_drift=[["Source 3_0", 41.0]], linear_drift=[["Source 2_1", 0.004999], ["Source 4_12", -0.005], ["Source 5_1", 0.0], ["Odd_name_3", 1.0]]), none)
    one("drift: a stepped source with audio (nothing corrected it)", check, job([V, A2], stepping_flags=[["Source 2_1", False]]), none)
    one("drift: a stepped source whose subtitles alone are merged", check, job([V, T2], stepping_flags=[["Source 2_1", True]]), none)
    one("drift: drift and steps together", check,
        job([V, A2], pal_drift=[["Source 2_1", 1.005]], stepping_flags=[["Source 3_0", False], ["Source 4_2", True], ["Source 5_1", False]]), none)
    # a stepped source with a verified edit list: its audio is corrected FLACs, with an original kept beside them
    fixed = {**A2, "codec_id": "FLAC", "is_corrected": True, "delay_baked": True}
    kept = {**A2, "is_preserved": True}
    stepped = {"stepping_flags": [["Source 2_1", False]], "stepping_corrections": ["Source 2"]}
    one("drift: a corrected source, its original kept", check, job([V, fixed, kept], **stepped), none)
    one("drift: two corrected tracks, one with a name, one without", check,
        job([V, {**fixed, "name": ""}, {**fixed, "id": 2, "name": "Commentary (Corrected)"}, kept, {**kept, "id": 2}], **stepped), none)
    one("drift: a verified edit list and no corrected track", check, job([V, A2, kept], **stepped), none)
    one("drift: a corrected track that is not a FLAC", check, job([V, {**fixed, "codec_id": "A_FLAC"}, kept], **stepped), none)
    one("drift: a corrected track and no original kept", check, job([V, fixed], **stepped), none)
    one("drift: an edit list for a source whose subtitles alone are merged", check,
        job([V, T2], stepping_flags=[["Source 2_1", True]], stepping_corrections=["Source 2"]), none)
    one("drift: one source corrected, another not, another's tracks corrected by no list", check,
        job([V, fixed, kept, {**fixed, "source": "Source 3"}],
            stepping_flags=[["Source 2_1", False], ["Source 3_1", False], ["Source 4_1", False]], stepping_corrections=["Source 2", "Source 4"]), none)

    check = "Stepping Detected in Source-Separated Sources"
    one("separated stepping: none", check, job([V, A2]), none)
    one("separated stepping: one source", check, job([V, A2], stepping_detected_separated=["Source 2"]), none)
    one("separated stepping: two sources", check, job([V, A2], stepping_detected_separated=["Source 3", "Source 2"]), none)

    check = "Global Shift"

    def shifted(shift, delays, rows, **more):
        return job(rows, delays={"source_delays_ms": delays, "global_shift_ms": shift}, **more)

    one("global shift: no delays at all", check, job([V, A2], delays=None), none)
    one("global shift: none needed", check, job([V, A1, A2]), none)
    one("global shift: applied, nothing left before 0", check, shifted(250, {"Source 1": 250, "Source 2": 0}, [V, A1, A2]), none)
    one("global shift: a source left before 0", check, shifted(100, {"Source 1": 100, "Source 2": -150, "Source 3": -1}, [V, A1, A2, item("Source 3", 0, "audio", "A_FLAC", name="Third")]),
        none)
    one("global shift: Source 1's audio keeps its container delay", check,
        shifted(50, {"Source 1": 50}, [V, {**A1, "container_delay_ms": -80}, {**A1, "id": 2, "container_delay_ms": -50, "name": ""}, {**A1, "id": 3, "container_delay_ms": 40}]), none)
    one("global shift: a delay put into the samples, a cut track's remainder, subtitles are not looked at", check,
        shifted(10, {"Source 1": 10, "Source 2": -500}, [V, {**A2, "delay_baked": True}, {**A2, "id": 3, "mux_sync_ms": 7}, {**A2, "id": 4, "mux_sync_ms": 0, "delay_baked": True}, T2]), none)
    one("global shift: a source the delays do not name, a file from outside", check,
        shifted(10, {"Source 1": 10, "Source 2": -20}, [V, item("Source 8", 1, "audio", "A_AC3"), item("External", 0, "audio", "A_AC3", sync_to="Source 2"),
                                                        item("External", 1, "audio", "A_AC3")]), none)
    one("global shift: a shift below 0 is said as it stands", check, shifted(-5, {"Source 1": -5, "Source 2": -30}, [V, A2]), none)


def duration(label, video_ms, total, overflow, start_past, max_end, overflow_ms, clamp=False, clamped=0, dropped=0) -> dict:
    return {"track_label": label, "video_duration_ms": video_ms, "events_total": total, "events_overflow": overflow, "events_start_past_video": start_past,
            "max_end_ms": max_end, "overflow_ms": overflow_ms, "clamp_applied": clamp, "events_clamped": clamped, "events_dropped": dropped}


def frame_audit(**more) -> dict:
    out = {"start_early": 0, "start_late": 0, "end_early": 0, "end_late": 0, "span_changed": 0, "duration_delta_10ms": 0, "duration_delta_frame_time": 0,
           "duration_delta_20ms": 0, "duration_delta_large": 0, "ocr_origin": False, "correction_applied": False, "corrected_timing_points": 0}
    assert set(more) <= set(out)
    return {**out, **more}


def tier1(**more) -> dict:
    out = {"events_total": 100, "events_dropped_pre_shift": 0, "events_clamped_start": 0, "events_overflow_video": 0, "events_zero_duration": 0,
           "events_negative_duration": 0, "events_excessive_duration": 0, "events_below_min_duration": 0, "monotonicity_violations": 0, "video_duration_known": True}
    assert set(more) <= set(out)
    return {**out, **more}


def tier2(**more) -> dict:
    out = {"target_fps": 23.976023976023978, "frame_period_ms": 41.708333333333336, "frame_shift": 6, "starts_total": 100, "starts_on_target": 100, "ends_total": 100,
           "ends_on_target": 100, "starts_drifted": 0, "ends_drifted": 0, "max_start_drift_ms": 0, "max_end_drift_ms": 0, "grid_label": "real timestamps"}
    assert set(more) <= set(out)
    return {**out, **more}


def moved(label="Source 2 / track 5 / PGS / eng", kind="vv-frame", requested=250.25, applied=250, t1=None, t2=None, enabled=True) -> dict:
    return {"track_label": label, "format_tag": "PGS", "delay_source_kind": kind, "requested_delay_ms": requested, "applied_delay_ms": applied, "target_fps": 23.976,
            "tier1": t1 or tier1(), "tier2": t2, "frame_alignment_audit_enabled": enabled}


def subtitle_checks() -> None:
    none = mkv(track("video", 0))
    check = "Subtitle Duration vs Video"
    one("subtitle ends: no track was looked at", check, job([V, T1]), none)
    one("subtitle ends: inside the video", check, job([V, T1], duration_audits=[["Source 1_t2", duration("Source 1 subtitles track 2", 60000.0, 12, 0, 0, 59000.5, -999.5)]]), none)
    one("subtitle ends: past the end, with lines that start after it", check,
        job([V, T1, T2], duration_audits=[["Source 1_t2", duration("S1 t2", 60000.0, 12, 3, 0, 61234.5, 1234.5)], ["Source 2_t2", duration("S2 t2", 60000.0, 9, 2, 1, 75000.0, 15000.0)],
                                          ["Source 2_t9", duration("S2 t9", 1234.567, 1, 1, 0, 1235.067, 0.5)]]), none)
    one("subtitle ends: the video's length is not known", check, job([V, T1], duration_audits=[["Source 1_t2", duration("S1 t2", None, 5, 0, 0, 0.0005, 0.0)]]), none)
    one("subtitle ends: what the clamp did, and what it left", check,
        job([V, T1], duration_audits=[["a", duration("A", 60000.0, 12, 0, 0, 60000.0, 0.0, True, 3, 0)], ["b", duration("B", 60000.0, 12, 0, 0, 59999.0, -1.0, True, 0, 2)],
                                      ["c", duration("C", 60000.0, 12, 1, 1, 60500.0, 500.0, True, 4, 5)], ["d", duration("D", 60000.0, 12, 0, 0, 100.0, -59900.0, True, 0, 0)],
                                      ["e", duration("E", 60000.0, 12, 0, 0, 100.0, -59900.0, False, 7, 7)], ["f", duration("F", 0.0, 2, 2, 2, 2.5, 2.5)],
                                      ["g", duration("G", 60000.0, 0, 0, 0, 0.0, -60000.0)]]), none)

    check = "FrameLocked Subtitle Quality"
    one("sync records: none", check, job([V, A1, T1]), none)
    one("sync records: of every track that went through a sync", check,
        job([V, {**T1, "sync_recorded": True}, {**T2, "sync_recorded": True}, {**T2, "id": 7, "name": ""}, {**T2, "id": 9, "name": "Named", "sync_recorded": True}]), none)

    check = "Frame Alignment (Rounding Drift)"
    notes = [{"warning": False, "message": "first frame at 41.708 ms", "label": "Source 1 frame grid"},
             {"warning": True, "message": "3 gap(s) in the stream: 1 frame at 00:01:02.000", "label": "Source 1 frame grid"},
             {"warning": True, "message": "Source 2: frames are not where the formula puts them", "label": "Frame grid"}]
    one("frame audit: nothing to say", check, job([V, T1]), none)
    one("frame audit: only notes of Source 1's timeline", check, job([V, T1], frame_grid_notes=notes), none)
    one("frame audit: an info note alone", check, job([V, T1], frame_grid_notes=notes[:1]), none)
    one("frame audit: clean tracks", check, job([V, T1], frame_audits=[["s1_Source1_t2", frame_audit()], ["s1_Source2_t3_gen", frame_audit(duration_delta_frame_time=4)]]), none)
    one("frame audit: starts, ends, spans and lengths off", check,
        job([V, T1], frame_audits=[["a", frame_audit(start_early=1, start_late=2, end_early=3, end_late=4, span_changed=5, duration_delta_10ms=6, duration_delta_20ms=7, duration_delta_large=8)],
                                   ["b", frame_audit(span_changed=1)], ["c", frame_audit(duration_delta_10ms=2)], ["d", frame_audit(end_late=1, duration_delta_frame_time=3)]]), none)
    one("frame audit: found and put right by the rounding", check,
        job([V, T1], frame_audits=[["a", frame_audit(start_early=2, end_late=1, correction_applied=True, corrected_timing_points=3)],
                                   ["b", frame_audit(correction_applied=True, corrected_timing_points=9)],
                                   ["c", frame_audit(duration_delta_20ms=1, correction_applied=True, duration_delta_frame_time=2)]]), none)
    one("frame audit: a track read by OCR: small length changes are said, not counted", check,
        job([V, T1], frame_audits=[["a", frame_audit(ocr_origin=True, duration_delta_10ms=90)], ["b", frame_audit(ocr_origin=True, duration_delta_10ms=5, duration_delta_20ms=1)],
                                   ["c", frame_audit(ocr_origin=True, duration_delta_10ms=3, duration_delta_frame_time=2, start_late=1, correction_applied=True, corrected_timing_points=1)],
                                   ["d", frame_audit(ocr_origin=True)], ["e", frame_audit(ocr_origin=True, duration_delta_large=2, duration_delta_frame_time=1)]]), none)
    one("frame audit: notes and results together", check, job([V, T1], frame_grid_notes=notes, frame_audits=[["a", frame_audit()], ["b", frame_audit(start_early=1)]]), none)

    check = "Bitmap Subtitle Timing (PGS/VobSub)"
    one("image tracks: none moved", check, job([V, T1]), none)
    one("image tracks: moved by whole frames, all on their frames", check, job([V, T2], bitmap_moves=[["Source 2_t5", moved(t2=tier2())]]), none)
    one("image tracks: every kind of delay, with and without a frame audit", check,
        job([V, T2], bitmap_moves=[["a", moved(kind="vv-correlation-fallback", requested=-250.0, applied=-250, t2=None, enabled=True)],
                                   ["b", moved(kind="correlation", requested=0.4995, applied=0, t2=None, enabled=False)],
                                   ["c", moved(kind="zero", requested=0.0, applied=0, t2=tier2(frame_shift=0, grid_label=""))],
                                   ["d", moved(kind="something else", requested=-0.0005, applied=-1, t2=tier2(frame_shift=-3))]]), none)
    one("image tracks: everything the first tier counts", check,
        job([V, T2], bitmap_moves=[["a", moved(t1=tier1(events_total=7, events_dropped_pre_shift=1, events_clamped_start=2, events_overflow_video=3, events_negative_duration=4,
                                                         events_zero_duration=5, events_excessive_duration=6, events_below_min_duration=7, monotonicity_violations=8))],
                                   ["b", moved(t1=tier1(events_below_min_duration=1), t2=tier2())], ["c", moved(t1=tier1(events_total=0), t2=tier2(starts_total=0, ends_total=0,
                                                                                                                                                 starts_on_target=0, ends_on_target=0))]]), none)
    one("image tracks: starts and ends off their frames", check,
        job([V, T2], bitmap_moves=[["a", moved(t2=tier2(starts_on_target=97, starts_drifted=3, max_start_drift_ms=12))],
                                   ["b", moved(t2=tier2(ends_total=99, ends_on_target=33, ends_drifted=66, max_end_drift_ms=41))],
                                   ["c", moved(t2=tier2(starts_total=3, starts_on_target=1, starts_drifted=2, max_start_drift_ms=1, ends_total=3, ends_on_target=2, ends_drifted=1,
                                                         max_end_drift_ms=2, target_fps=25.0, frame_period_ms=40.0, frame_shift=-1))]]), none)

    check = "Subtitle Timestamp Clamping"
    clamp = {"events": 3, "delay_ms": 0.0, "min_time_ms": -250.4, "max_time_ms": -0.5}
    one("lines put at 0: none", check, job([V, A1, T1, T2]), none)
    one("lines put at 0: of two tracks", check,
        job([V, {**T1, "clamped_to_zero": clamp}, T2, {**T2, "id": 4, "clamped_to_zero": {"events": 1, "delay_ms": -291.667, "min_time_ms": -41.5, "max_time_ms": -41.5}}]), none)
    one("lines put at 0: a record on a track that is no subtitle track is not read", check, job([V, {**A1, "clamped_to_zero": clamp}]), none)


def audio_sync() -> None:
    check = "Audio Sync Delays"

    def a(source, id, codec="A_AC3", **more):
        return item(source, id, "audio", codec, **more)

    def out(*audio_tracks):
        return mkv(track("video", 0), *[track("audio", n + 1, **props) for n, props in enumerate(audio_tracks)])

    def shifted(rows, delays, shift=0, **more):
        return job(rows, delays={"source_delays_ms": delays, "global_shift_ms": shift}, **more)

    def packets_at(*times):
        tools = {}
        for index, time in enumerate(times):
            if time != "none":
                tools.update(first_packet(index, time))
        return tools

    one("sync: no delays at all", check, job([V, A1], delays=None), out({}))
    rows = [V, a("Source 1", 1, name="Main", lang="jpn"), a("Source 2", 1, lang="")]
    one("sync: every track where it should be", check, shifted(rows, {"Source 1": 0, "Source 2": 250}), out({"minimum_timestamp": 0}, {"minimum_timestamp": 250000000}),
        tools=packets_at("0.000000", "0.250000"))
    one("sync: off by more than the tag's millisecond and the packet's ten", check, shifted(rows, {"Source 1": 0, "Source 2": 250}),
        out({"minimum_timestamp": 2000000}, {"minimum_timestamp": 239000000}), tools=packets_at("0.011000", "0.239000"))
    one("sync: just inside (1 ms, 10 ms), the delay as codec_delay, both tags", check, shifted(rows, {"Source 1": 0, "Source 2": 250}),
        out({"codec_delay": 1000000}, {"codec_delay": 249000000, "minimum_timestamp": 999000000}), tools=packets_at(0.01, "0.2600"))
    one("sync: another number of audio tracks in the output", check, shifted(rows, {"Source 1": 0, "Source 2": 250}), out({}))
    one("sync: a track cut in its codec is the passthrough check's", check,
        shifted([V, a("Source 1", 1), a("Source 2", 1, mux_sync_ms=7, name="Cut"), a("Source 2", 3, mux_sync_ms=0)], {"Source 1": 0, "Source 2": -250}),
        out({}, {"minimum_timestamp": 7000000}, {}), tools=packets_at("0.000000"))
    one("sync: a delay above five seconds: only the packet counts", check, shifted(rows, {"Source 1": 0, "Source 2": 5001}),
        out({}, {}), tools=packets_at("0.000000", "5.001000"))
    one("sync: a delay above five seconds, the packet elsewhere", check, shifted(rows, {"Source 1": 0, "Source 2": -6000}),
        out({}, {}), tools=packets_at("0.000000", "0.000000"))
    one("sync: a delay put into the samples, Source 1's own container delay and the global shift", check,
        shifted([V, a("Source 1", 1, container_delay_ms=40), a("Source 2", 1, "A_FLAC", delay_baked=True)], {"Source 1": 100, "Source 2": 350}, 100),
        out({"minimum_timestamp": 140000000}, {"minimum_timestamp": 0}), tools=packets_at("0.140000", "0.000000"))
    one("sync: what cannot be read of the first packet", check,
        shifted([V] + [a("Source 2", n) for n in range(1, 7)], {"Source 1": 0, "Source 2": 0}),
        out({}, {}, {}, {}, {}, {}),
        tools={**packets_at("none", None), **packets("a:2", "packet=pts_time", {"packets": [{}]}), **packets("a:3", "packet=pts_time", {"packets": [{"pts_time": "N/A"}]}),
               **packets("a:4", "packet=pts_time", ""), **packets("a:5", "packet=pts_time", {"streams": []})})
    # delays before 0, where they are allowed: mkvmerge cuts whole frames
    codecs = [("A_AC3", 48000, -250, "0.006000", 6000000), ("A_EAC3", 44100, -100, "0.004490", 4000000), ("A_DTS", 48000, -33, "0.009667", 9000000),
              ("A_TRUEHD", 48000, -1, "0.000667", 0), ("A_MLP", 96000, -11, "0.000000", 0), ("A_AAC", 48000, -250, "0.006000", 6000000),
              ("A_MPEG/L3", 44100, -40, "0.012245", 12000000), ("A_MP3", 48000, -24, "0.000000", 0), ("A_OPUS", 48000, -250, "0.010000", 10000000),
              ("A_VORBIS", 48000, -250, "0.006000", 6000000), ("A_FLAC", 48000, -250, "-0.250000", -250000000), ("A_PCM/INT/LIT", 48000, -250, "0.000000", 0),
              ("A_ALAC", 44100, -5, "-0.005000", -5000000), ("A_MS/ACM WAV", 48000, -5, "-0.004000", -5000000), ("A_WEIRD", 48000, -250, "-0.200000", -200000000),
              ("A_WEIRD", 48000, -250, "0.000000", 0), ("A_AC3", None, -250, "0.100000", 100000000), ("", 48000, -20, "-0.020000", None)]
    for n, (codec, rate, delay, pts, tag) in enumerate(codecs):
        props = {**({} if rate is None else {"audio_sampling_frequency": rate}), **({} if tag is None else {"minimum_timestamp": tag})}
        one(f"sync: a delay before 0, allowed ({n}: {codec or 'no codec'}, {rate} Hz, {delay} ms)", check,
            shifted([V, a("Source 2", 1, codec, name="" if n % 2 else "Dub", lang="eng")], {"Source 1": 0, "Source 2": delay}, sync_mode="allow_negative"),
            out(props), tools=packets_at(pts))
    one("sync: a delay before 0 where none is allowed is held to as it stands", check,
        shifted([V, a("Source 2", 1)], {"Source 1": 0, "Source 2": -250}), out({"minimum_timestamp": 6000000}), tools=packets_at("0.006000"))
    # a track that starts at another time in its file than the track its source was measured on
    rows = [V, a("Source 1", 1), a("Source 2", 1), a("Source 2", 3, name="Late one"), a("Source 2", 4), a("Source 2", 5), a("Source 2", 6, is_preserved=True),
            a("Source 3", 0), a("External", 0), a("Source 4", 2)]
    one("sync: tracks that start apart from the measured one in their file", check,
        shifted(rows, {"Source 1": 0, "Source 2": 0, "Source 3": 0, "Source 4": 0}, correlation_track_ids={"Source 2": 1, "Source 1": 9, "Source 4": 7},
                container_delays={"Source 2": {"1": 0, "3": 80, "4": -12, "5": 0, "6": 500}, "Source 1": {"1": 40}, "Source 3": {"0": 5}, "Source 4": {"2": 3}, "External": {"0": 1}}),
        out(*[{}] * 9), tools=packets_at(*["0.000000"] * 9))


def audio_duration() -> None:
    check = "Audio Duration vs Video"
    V_END = ("59.958", "0.042")

    def out(seconds=60.0):
        return {**mkv(track("video", 0), track("audio", 1)), "container": {"properties": {} if seconds is None else {"duration": int(seconds * 1e9)}}}

    def ends(*audio_ends, video=(V_END,)):
        tools = {} if video is None else last_packets("v:0", *video)
        for index, packets_of in enumerate(audio_ends):
            if packets_of is not None:
                tools.update(last_packets(f"a:{index}", *packets_of))
        return tools

    rows = [V, A1, A2]
    two = ff(video(), audio(), audio())
    one("ends: ffprobe gave nothing for the output", check, job(rows), out(), None)
    one("ends: no video stream, no audio stream, no length", check, job(rows), out(), ff(audio()))
    one("ends: no audio stream", check, job(rows), out(), ff(video()))
    one("ends: the container states no length", check, job(rows), out(None), two, tools=ends([("59.9", "0.032")]))
    one("ends: no container block at all", check, job(rows), mkv(track("video", 0)), two)
    one("ends: the video's end cannot be found", check, job(rows), out(), two, tools=ends([("59.9", "0.032")], video=()))
    one("ends: ffprobe fails for the video", check, job(rows), out(), two, tools=ends(video=None))
    one("ends: all inside, a short file is read from its start", check, job(rows), out(10.4), two, tools=ends([("59.968", "0.032")], [("59.0", "0.5"), ("58.0", "0.1")]))
    one("ends: a long file is read from 15 seconds before its end", check, job(rows), out(3600.9), two, tools=ends([("59.968", "0.032")], [("60.0", None)]))
    one("ends: past the video's end, trimming off", check, job(rows), out(), two, tools=ends([("60.7", "0.032")], [("60.57", "0.031")]))
    one("ends: exactly 0.6 s past is let through", check, job(rows), out(), ff(video(), audio()), tools=ends([("60.0", "0.6")], video=[("59.0", "1.0")]))
    trim = dict(trim_audio_to_video_duration=True)
    one("ends: past the video's end with trimming on: Source 1's, a converted track, a track of another codec", check,
        job([V, A1, {**A2, "delay_baked": True}, {**A2, "id": 3}], **trim), out(), ff(video(), audio(), audio(), audio()),
        tools=ends([("61.0", "0.032")], [("62.0", "0.5")], [("63.25", None)]))
    result = {"label": "Source 2 audio track 1", "route": "flac", "ok": True, "channels": 2, "channel_layout": "stereo", "native_layout": True, "samples_trimmed_end": 4800}
    one("ends: a track trimmed to the sample ends at the video's end", check, job([V, A1, {**A2, "delay_baked": True}], audio_results=[result], **trim), out(), two,
        tools=ends([("59.968", "0.032")], [("59.970", "0.032")]))
    one("ends: a trimmed track that ends elsewhere, and one whose trim was not of its end", check,
        job([V, {**A2, "delay_baked": True}, {**A2, "id": 2, "delay_baked": True}, {**A2, "id": 3}],
            audio_results=[result, {**result, "label": "Source 2 audio track 2", "samples_trimmed_end": 0}, {**result, "label": "Source 2 audio track 3"}], **trim),
        out(), ff(video(), audio(), audio(), audio()), tools=ends([("59.9", "0.0971")], [("59.9", "0.9")], [("59.9", "0.9")]))
    cut = {"kind": "ac3", "sync_ms": 6, "output": None, "end_overrun_ns": 20000000}
    cut_result = {**result, "route": "passthrough", "samples_trimmed_end": 0, "cut": cut}
    one("ends: a track cut in its codec ends one unit's rest after the video", check, job(rows, audio_results=[{**cut_result, "label": "Source 2 audio track 1"}], **trim),
        out(), two, tools=ends([("59.0", "0.5")], [("59.988", "0.032")]))
    one("ends: a cut track that ends elsewhere; a cut that was not of its end; a kept original has its own label", check,
        job([V, A2, {**A2, "id": 2}, {**A2, "is_preserved": True}],
            audio_results=[{**cut_result, "label": "Source 2 audio track 1"}, {**cut_result, "label": "Source 2 audio track 2", "cut": {**cut, "end_overrun_ns": None}},
                           {**cut_result, "label": "Source 2 audio track 1 (preserved original)", "cut": {**cut, "end_overrun_ns": 0}}], **trim),
        out(), ff(video(), audio(), audio(), audio()), tools=ends([("59.99", "0.033")], [("60.5", "0.2")], [("59.9", "0.1")]))
    one("ends: more audio streams than audio rows, a stream with no packets, times that are no numbers", check, job([V, A1]), out(),
        ff(video(), audio(), audio(), audio(), audio()),
        tools={**ends([("59.0", "0.5")], [("70.0", "1.0")], None), **last_packets("a:3", ("N/A", "1.0")), **packets("a:2", "packet=pts_time,duration_time", {"packets": []})})
    one("ends: packets without a time or a length", check, job([V, A1]), out(), ff(video(), audio()),
        tools={**last_packets("v:0", (None, "1.0"), ("59.0", "")), **last_packets("a:0", ("10", None), ("59.5", 0.25), (58, "3"))})


def matched(**more) -> dict:
    out = {"reason": "sliding-matched", "backend": "phash", "backend_display_name": "pHash (64-bit)", "audio_correlation_ms": -250.0, "video_offset_ms": -291.667,
           "final_offset_ms": -291.667, "frame_offset": -7, "confidence": "HIGH", "consensus_count": 9, "num_positions": 9, "mean_score": 0.99123,
           "pts_correction_applied": False, "src_start_pts_s": 0.0, "tgt_start_pts_s": 0.0, "pts_delta_s": 0.0, "pts_delta_frames": 0,
           "timeline_src_ok": True, "timeline_src_missing_slots": 0, "timeline_src_first_gap_s": None, "timeline_tgt_ok": True, "timeline_tgt_missing_slots": 0,
           "timeline_tgt_first_gap_s": None, "timeline_correction_applied": False, "timeline_correction_frames": 0, "timeline_divergence_inconsistent": False,
           "index_consensus_frames": -7, "positions_pts_based": 9}
    assert set(more) <= set(out) | {"cross_check"}, set(more) - set(out)
    return {**out, **more}


def frame_match() -> None:
    check = "Sliding-Window Verification Confidence"
    none = mkv(track("video", 0))

    def verified(*sources):
        return job([V, T2], video_verified=[list(pair) for pair in sources])

    def cross(**more):
        return {"backend": "sscd", "offset_ms": -291.667, "agreed": True, "failed": False, "failed_reason": "", "diff_frames": 0.0, "tolerance_frames": 1, **more}

    one("match: no source was matched", check, verified(), none)
    one("match: a source whose pictures are not matched at all", check, verified(("Source 2", {"reason": "skipped-MPEG-2-content", "content_type": "progressive", "codec": "mpeg2video"})), none)
    one("match: sure", check, verified(("Source 2", matched())), none)
    one("match: fairly sure, by a backend without a display name; a confidence that is not given", check,
        verified(("Source 2", {k: v for k, v in matched(confidence="MEDIUM", consensus_count=7, mean_score=0.96).items() if k != "backend_display_name"}),
                 ("Source 3", {k: v for k, v in matched().items() if k not in ("confidence", "backend_display_name", "backend")})), none)
    one("match: not sure", check, verified(("Source 2", matched(confidence="LOW", consensus_count=4, mean_score=0.87654321, video_offset_ms=41.7083, audio_correlation_ms=0.0))), none)
    one("match: the matcher could not run", check,
        verified(("Source 3", {"reason": "fallback-open-failed", "error": "could not open the video", "backend": "isc", "audio_correlation_ms": 12.34}),
                 ("Source 2", {"reason": "fallback-no-consensus", "audio_correlation_ms": -250.0}), ("Source 4", {"reason": "fallback-exception: boom"})), none)
    one("match: one sure, one failed, one skipped", check,
        verified(("Source 2", matched()), ("Source 3", {"reason": "fallback-x", "backend": "phash", "audio_correlation_ms": 0.05}), ("Source 4", {"reason": "skipped-interlaced-content"})), none)
    one("match: the two files do not start at the same time", check,
        verified(("Source 2", matched(pts_correction_applied=True, src_start_pts_s=0.083417, tgt_start_pts_s=0.0, pts_delta_s=0.083417, pts_delta_frames=2)),
                 ("Source 3", matched(pts_correction_applied=True, src_start_pts_s=-0.0417083, tgt_start_pts_s=1.5, pts_delta_s=-1.5417083, pts_delta_frames=-37))), none)
    one("match: corrected for frame slots that are missing or too many", check,
        verified(("Source 2", matched(timeline_correction_applied=True, timeline_correction_frames=1, index_consensus_frames=-8, frame_offset=-7, timeline_src_ok=False,
                                      timeline_src_missing_slots=1, timeline_src_first_gap_s=123.4567)),
                 ("Source 3", matched(timeline_correction_applied=True, timeline_correction_frames=-2, index_consensus_frames=5, frame_offset=3, timeline_tgt_ok=False,
                                      timeline_tgt_missing_slots=-2, timeline_src_ok=False, timeline_src_missing_slots=0)),
                 ("Source 4", matched(timeline_correction_applied=True, timeline_correction_frames=0, timeline_src_ok=None, timeline_tgt_ok=True))), none)
    one("match: a gap that changed nothing", check,
        verified(("Source 2", matched(timeline_src_ok=False, timeline_src_missing_slots=3, timeline_src_first_gap_s=0.0)),
                 ("Source 3", matched(timeline_tgt_ok=False, timeline_tgt_missing_slots=-1, timeline_src_ok=False, timeline_src_missing_slots=2, timeline_src_first_gap_s=1.00049))), none)
    one("match: frame times that could not be read", check,
        verified(("Source 2", matched(positions_pts_based=6)), ("Source 3", matched(timeline_src_ok=None)), ("Source 4", matched(timeline_tgt_ok=None, timeline_src_ok=False)),
                 ("Source 5", matched(num_positions=0, positions_pts_based=0, timeline_src_ok=False, consensus_count=0)),
                 ("Source 6", matched(num_positions=0, positions_pts_based=0, consensus_count=0))), none)
    one("match: the difference of numbers and times varies over the file", check,
        verified(("Source 2", matched(timeline_divergence_inconsistent=True)),
                 ("Source 3", matched(timeline_divergence_inconsistent=True, timeline_correction_applied=True, timeline_correction_frames=1, timeline_src_ok=False, timeline_src_missing_slots=1))), none)
    one("match: the second backend agrees", check, verified(("Source 2", matched(cross_check=cross(tolerance_frames=2)))), none)
    one("match: the second backend failed, with and without a word why", check,
        verified(("Source 2", matched(cross_check=cross(failed=True, agreed=False, offset_ms=None, diff_frames=None, failed_reason="fallback-open-failed"))),
                 ("Source 3", matched(cross_check=cross(failed=True, agreed=False, offset_ms=None, diff_frames=None)))), none)
    one("match: the second backend disagrees", check,
        verified(("Source 2", matched(cross_check=cross(agreed=False, offset_ms=-250.0, diff_frames=0.99904))),
                 ("Source 3", matched(video_offset_ms=41.7, cross_check=cross(agreed=False, offset_ms=83.41666666666667, diff_frames=None, backend="isc", tolerance_frames=0)))), none)
    one("match: everything at once", check,
        verified(("Source 2", matched(confidence="LOW", pts_correction_applied=True, pts_delta_frames=1, pts_delta_s=0.0417, timeline_divergence_inconsistent=True, positions_pts_based=1,
                                      cross_check=cross(agreed=False, offset_ms=1e-05, diff_frames=12.25)))), none)


def chapter_xml(*atoms, bom=False, extra="") -> str:
    """atoms: (start, end or None, name or None)"""
    body = ""
    for start, end, name in atoms:
        body += "    <ChapterAtom>\n      <ChapterUID>1</ChapterUID>\n"
        if start is not None:
            body += f"      <ChapterTimeStart>{start}</ChapterTimeStart>\n"
        if end is not None:
            body += f"      <ChapterTimeEnd>{end}</ChapterTimeEnd>\n"
        if name is not None:
            body += f"      <ChapterDisplay>\n        <ChapterString>{name}</ChapterString>\n        <ChapterLanguage>eng</ChapterLanguage>\n      </ChapterDisplay>\n"
        body += "    </ChapterAtom>\n"
    return ("﻿" if bom else "") + f'<?xml version="1.0"?>\n<!-- <!DOCTYPE Chapters SYSTEM "matroskachapters.dtd"> -->\n<Chapters>\n  <EditionEntry>\n{extra}{body}  </EditionEntry>\n</Chapters>\n'


THREE = [("00:00:00.000000000", "00:00:10.000000000", "Opening"), ("00:00:10.000000000", "00:00:25.000000000", "Part A"), ("00:00:25.000000000", "00:01:00.000000000", "Part B")]


def chapters() -> None:
    check = "Chapters"
    none = mkv(track("video", 0))
    made = "{FILES}/s1_chapters_modified.xml"

    def left(xml: str) -> list:
        return [{"name": "s1_chapters_modified.xml", "text": xml}]

    def both(source, final):
        return {**chapters_of(S1, source), **chapters_of(OUT, final)}

    three = chapter_xml(*THREE)
    # no chapter file was made: the output against Source 1's own
    one("chapters: none in the source, none in the output", check, job([V]), none, tools=both(None, None))
    one("chapters: mkvextract says there are none; prints only white space", check, job([V]), none, tools=both("No chapters found in this file.\n", "  \n"))
    one("chapters: only the output has some", check, job([V]), none, tools=both("", three))
    one("chapters: the source's are missing from the output", check, job([V]), none, tools=both(three, None))
    one("chapters: as many as the source has", check, job([V]), none, tools=both(three, chapter_xml(*THREE[::-1])))
    one("chapters: another number than the source has", check, job([V]), none, tools=both(three, chapter_xml(*THREE[:2])))
    one("chapters: the job has no Source 1", check, job([V], sources={"Source 2": S2}), none)
    # whose chapters
    def asked(requested, actual, reason="", pinned=None):
        return {"requested": requested, "actual": actual, "reason": reason, "pinned_from_ns": pinned}

    one("chapters: none asked for, and the source has some", check, job([V], chapter_source=asked("None", "None")), none, tools=both(three, None))
    one("chapters: another source's, taken", check, job([V], chapters_xml=made, chapter_source=asked("Source 2", "Source 2")), none, tools=both(three, three), files=left(three))
    one("chapters: another source's, not taken", check, job([V], chapters_xml=made, chapter_source=asked("Source 2", "Source 1", "donor is MPEG-2/DVD")), none,
        tools=both(three, three), files=left(three))
    one("chapters: another source's, not taken, no reason given, no chapters at all", check, job([V], chapter_source=asked("Source 9", "Source 1")), none, tools=both(None, None))
    one("chapters: another source's, its first chapter put back at 0", check, job([V], chapters_xml=made, chapter_source=asked("Source 2", "Source 2", "", 250000000)), none,
        tools=both(three, three), files=left(three))
    one("chapters: put back from before 0, and a fraction", check, job([V], chapters_xml=made, chapter_source=asked("Source 2", "Source 2", "", -41708333)), none,
        tools=both(three, three), files=left(three))
    # the output against the chapter file the job made
    processed = job([V], chapters_xml=made)
    one("chapters: the made file's chapters are in the output", check, processed, none, tools=both(three, three), files=left(three))
    one("chapters: with a byte order mark in both, and ends that differ", check, processed, none,
        tools=both(three, chapter_xml(THREE[0], (THREE[1][0], "00:00:24.999000000", "Part A"), THREE[2], bom=True)), files=left(chapter_xml(*THREE, bom=True)))
    one("chapters: the made file is gone", check, job([V], chapters_xml="{FILES}/gone.xml"), none, tools=both(three, three))
    one("chapters: made, and missing from the output", check, processed, none, tools=both(three, None), files=left(three))
    one("chapters: another number than the made file has", check, processed, none, tools=both(three, chapter_xml(*THREE[:1])), files=left(three))
    one("chapters: starts that differ from the made file's", check, processed, none,
        tools=both(three, chapter_xml(("00:00:00.250000000", THREE[0][1], "Opening"), THREE[1], ("00:00:25.000000001", THREE[2][1], "Part B"))), files=left(three))
    one("chapters: a chapter without a start, without an end, without a name", check, processed, none,
        tools=both(three, chapter_xml((None, "00:00:10.000000000", "Opening"), ("00:00:10.000000000", None, None), THREE[2])),
        files=left(chapter_xml(THREE[0], (THREE[1][0], THREE[1][1], None), (THREE[2][0], None, "Part B"))))
    renamed = [(start, end, f"Chapter {n:02d}") for n, (start, end, _) in enumerate(THREE, 1)]
    one("chapters: renamed, as asked", check, job([V], chapters_xml=made, rename_chapters=True), none, tools=both(three, chapter_xml(*renamed)), files=left(chapter_xml(*renamed)))
    one("chapters: not renamed, though asked", check, job([V], chapters_xml=made, rename_chapters=True), none,
        tools=both(three, chapter_xml(renamed[0], (THREE[1][0], THREE[1][1], "Chapter 2"), (THREE[2][0], THREE[2][1], "chapter 03"))), files=left(chapter_xml(*renamed)))
    one("chapters: names the rename check lets through or not", check, job([V], chapters_xml=made, rename_chapters=True), none,
        tools=both(three, chapter_xml((THREE[0][0], THREE[0][1], "Chapter 99"), (THREE[1][0], THREE[1][1], ""), (THREE[2][0], THREE[2][1], "Chapter 030"))),
        files=left(chapter_xml(*renamed)))
    one("chapters: not renamed, and none asked", check, processed, none, tools=both(three, three), files=left(three))
    twice = [THREE[0], THREE[1], (THREE[1][0], THREE[2][1], "Again")]
    one("chapters: two at one time", check, processed, none, tools=both(three, chapter_xml(*twice)), files=left(chapter_xml(*twice)))
    disorder = [THREE[1], THREE[0], ("00:00:30.000000000", "00:00:30.000000000", "No length"), ("00:00:40.000000000", "00:00:35.000000000", "Backwards")]
    one("chapters: out of order, ending before they start", check, processed, none, tools=both(three, chapter_xml(*disorder)), files=left(chapter_xml(*disorder)))
    nested = chapter_xml(THREE[0], extra="    <EditionFlagDefault>0</EditionFlagDefault>\n").replace(
        "    </ChapterAtom>\n", "      <ChapterAtom>\n        <ChapterTimeStart>00:00:05.000000000</ChapterTimeStart>\n      </ChapterAtom>\n    </ChapterAtom>\n")
    one("chapters: a chapter inside a chapter", check, processed, none, tools=both(three, nested), files=left(nested))


def sound(name: str, how: list[str], seconds: float = 0.25, seed: int = 5) -> bytes:
    """A little noise as a codec's raw file, made once with the app's ffmpeg."""
    if name not in BLOBS:
        work = WORK / "sound"
        work.mkdir(parents=True, exist_ok=True)
        rng = random.Random(seed)
        with wave.open(str(work / f"{name}.wav"), "wb") as out:
            out.setnchannels(2), out.setsampwidth(2), out.setframerate(48000)
            out.writeframes(bytes(rng.randrange(256) for _ in range(int(48000 * seconds) * 4)))
        if how:
            target = work / f"{name}.{how[-1]}"
            subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(work / f"{name}.wav"), "-bitexact", *how[:-1], str(target)], check=True)
            BLOBS[name] = target.read_bytes()
        else:
            BLOBS[name] = (work / f"{name}.wav").read_bytes()
    return BLOBS[name]


def passthrough() -> None:
    from vsg_core.audio_processing.frames import parse_file

    check = "Audio Cut in Its Codec (Passthrough)"

    def a(id, codec="A_AC3", name="", **more):
        return item("Source 2", id, "audio", codec, name=name, **more)

    def cut(label, kind="ac3", sync=6, output="{FILES}/cut.ac3", overrun=None):
        return {"label": label, "route": "passthrough", "ok": True, "channels": 2, "channel_layout": "stereo", "native_layout": True,
                "cut": {"kind": kind, "sync_ms": sync, "output": output, "end_overrun_ns": overrun}}

    def out(*firsts, scale=1000000):
        tracks = [track("audio", n + 1, **({} if first is None else {"minimum_timestamp": first})) for n, first in enumerate(firsts)]
        return {**mkv(track("video", 0), *tracks), "container": {"properties": {} if scale is None else {"timestamp_scale": scale}}}

    label = "Source 2 audio track {}".format
    one("cuts: none was made", check, job([V, a(1)]), out(0))
    one("cuts: none was made, but two were refused and one went through with a word", check,
        job([V, a(1)], passthrough_cut_failures=["Source 2 audio track 1: no entry frame", "Source 2 audio track 2: file too short"],
            passthrough_warnings=["Source 2 audio track 5: Opus is muxed with lacing"]), out(0))
    rows = [V, a(1), a(2, name="Named"), a(3), a(4), a(5)]
    cuts = [cut(label(1), sync=6), cut(label(2), sync=0), cut(label(3), sync=31), cut(label(5), sync=10)]
    one("cuts: first frames where they were planned, at half a millisecond, a track without a first time", check, job(rows, audio_results=cuts),
        out(6000000, 500000, 31500000, 777, None))
    one("cuts: first frames elsewhere", check, job(rows, audio_results=cuts), out(7000000, 500001, 30499999, 0, 123456789))
    one("cuts: a file with a finer time unit", check, job(rows, audio_results=cuts), out(6000050, 51, 31000000, 0, 9999949, scale=100))
    one("cuts: no time unit stated", check, job(rows[:2], audio_results=cuts[:1]), out(6500000, scale=None))
    one("cuts: another number of audio tracks in the output", check, job(rows, audio_results=cuts), out(6000000))
    one("cuts: a cut recorded for a track that is not in the plan", check, job([V, a(1)], audio_results=[cut(label(9))]), out(0))
    one("cuts: a kept original has its own label, the last record of a label counts", check,
        job([V, a(1), a(1, is_preserved=True)], audio_results=[cut(label(1), sync=99), cut(label(1), sync=6), cut(label(1) + " (preserved original)", sync=40)]),
        out(6000000, 40000000))

    # ---- every frame, taken out of the output again ----
    ac3 = sound("ac3", ["-c:a", "ac3", "-b:a", "192k", "ac3"])
    other_ac3 = sound("ac3_other", ["-c:a", "ac3", "-b:a", "192k", "ac3"], seed=6)
    aac = sound("aac", ["-c:a", "aac", "-b:a", "128k", "-f", "adts", "aac"])
    other_aac = sound("aac_other", ["-c:a", "aac", "-b:a", "128k", "-f", "adts", "aac"], seed=6)
    opus = sound("opus", ["-c:a", "opus", "-strict", "-2", "-b:a", "96k", "opus"])
    other_opus = sound("opus_other", ["-c:a", "opus", "-strict", "-2", "-b:a", "96k", "opus"], seed=6)
    pcm, other_pcm = sound("pcm", []), sound("pcm_other", [], seed=6)
    sound("pcm_shorter", [], seconds=0.2)
    BLOBS["ac3_damaged"] = ac3[:2000] + bytes([ac3[2000] ^ 1]) + ac3[2001:]
    BLOBS["ac3_shorter"] = ac3[:len(ac3) // 2 // 768 * 768]
    assert other_ac3 != ac3 and other_aac != aac and other_opus != opus and other_pcm != pcm

    def units(family: str, blob: str) -> tuple[list[int], int]:
        path = WORK / "sound" / f"count.{family}"
        path.write_bytes(BLOBS[blob])
        frames = parse_file(family, path)
        return list(frames.samples), frames.rate

    def times(family: str, blob: str, sync: int, moved: dict | None = None, count: int | None = None, exact: bool = False) -> str:
        """The frame times mkvextract would write: each frame at the millisecond nearest its exact time, and the end."""
        samples, rate = units(family, blob)
        lines, offset = ["# timestamp format v2"], 0
        for n, length in enumerate(samples[:count] + [0]):
            at = sync + offset * 1000 / rate
            lines.append(f"{at:.6f}" if exact else str(round(at) + (moved or {}).get(n, 0)))
            offset += length
        return "\n".join(lines) + "\n"

    def taken(*, track=None, times_text=None, id=1):
        files = {}
        if track is not None:
            files[f"{id}.track"] = {"blob": track}
        if times_text is not None:
            files[f"{id}.times"] = {"text": times_text}
        return {f"mkvextract|{OUT}|tracks": {"files": files}, f"mkvextract|{OUT}|timestamps_v2": {"files": files}}

    def full(name, row, record, tools, files, firsts=(6000000,)):
        one(name, check, job([V, row], audio_results=[record], verify_passthrough_frames=True), out(*firsts), tools=tools, files=files)

    row = a(1, extracted_path="{FILES}/cut.ac3")
    written = [{"name": "cut.ac3", "blob": "ac3"}]
    full("cuts, every frame: an AC-3 track as it was written", row, cut(label(1)), taken(track="ac3", times_text=times("ac3", "ac3", 6)), written)
    full("cuts, every frame: times with a fraction", row, cut(label(1)), taken(track="ac3", times_text=times("ac3", "ac3", 6, exact=True)), written)
    full("cuts, every frame: one byte of the track is another", row, cut(label(1)), taken(track="ac3_damaged", times_text=times("ac3", "ac3", 6)), written)
    full("cuts, every frame: the track is another altogether", row, cut(label(1)), taken(track="ac3_other", times_text=times("ac3", "ac3_other", 6)), written)
    full("cuts, every frame: fewer frame times than frames", row, cut(label(1)), taken(track="ac3", times_text=times("ac3", "ac3", 6, count=3)), written)
    full("cuts, every frame: the first frame elsewhere", row, cut(label(1)), taken(track="ac3", times_text=times("ac3", "ac3", 7)), written)
    full("cuts, every frame: the fourth frame a millisecond late", row, cut(label(1)), taken(track="ac3", times_text=times("ac3", "ac3", 6, moved={3: 1})), written)
    full("cuts, every frame: the first frame elsewhere and another track", row, cut(label(1)), taken(track="ac3_other", times_text=times("ac3", "ac3_other", 99)), written)
    full("cuts, every frame: no frame times at all", row, cut(label(1)), taken(track="ac3", times_text="# timestamp format v2\n"), written)
    full("cuts, every frame: one line of times (the end alone)", row, cut(label(1)), taken(track="ac3", times_text="# timestamp format v2\n\n6\n"), written)
    full("cuts, every frame: mkvextract wrote no times", row, cut(label(1)), taken(track="ac3"), written)
    full("cuts, every frame: mkvextract wrote no track", row, cut(label(1)), taken(times_text=times("ac3", "ac3", 6)), written)
    full("cuts, every frame: the written file is gone", row, cut(label(1)), taken(track="ac3", times_text=times("ac3", "ac3", 6)), [])
    full("cuts, every frame: a row without a file", a(1), cut(label(1)), taken(track="ac3", times_text=times("ac3", "ac3", 6)), written)
    # a track that was not written anew (the extraction went in as it was): only its frames' times
    kept = cut(label(1), output=None)
    full("cuts, every frame: a track muxed as it was extracted", row, kept, taken(times_text=times("ac3", "ac3", 6)), written)
    full("cuts, every frame: a track muxed as it was extracted, with fewer frames in the output", row, kept, taken(times_text=times("ac3", "ac3", 6, count=4)), written)
    full("cuts, every frame: a track muxed as it was extracted, a frame's time off", row, kept, taken(times_text=times("ac3", "ac3", 6, moved={2: -1})), written)
    # the other kinds
    aac_row, aac_file = a(1, "A_AAC", extracted_path="{FILES}/cut.aac"), [{"name": "cut.aac", "blob": "aac"}]
    full("cuts, every frame: AAC, by its payloads", aac_row, cut(label(1), "aac", output="{FILES}/cut.aac"), taken(track="aac", times_text=times("aac", "aac", 6)), aac_file)
    full("cuts, every frame: AAC, another track", aac_row, cut(label(1), "aac", output="{FILES}/cut.aac"), taken(track="aac_other", times_text=times("aac", "aac_other", 6)), aac_file)
    opus_row, opus_file = a(1, "A_OPUS", extracted_path="{FILES}/cut.opus"), [{"name": "cut.opus", "blob": "opus"}]
    few = "# timestamp format v2\n10\n30\n50\n70\n"
    full("cuts, every frame: Opus, by its packets", opus_row, cut(label(1), "opus", 10, "{FILES}/cut.opus"), taken(track="opus", times_text=few), opus_file, firsts=(10000000,))
    full("cuts, every frame: Opus, other packets", opus_row, cut(label(1), "opus", 10, "{FILES}/cut.opus"), taken(track="opus_other", times_text=few), opus_file, firsts=(10000000,))
    full("cuts, every frame: Opus, muxed as it was extracted (nothing but its first time is looked at)", opus_row, cut(label(1), "opus", 10, None), taken(times_text=few), opus_file)
    pcm_row, pcm_file = a(1, "A_PCM/INT/LIT", extracted_path="{FILES}/cut.wav"), [{"name": "cut.wav", "blob": "pcm"}]
    full("cuts, every frame: PCM, by its samples", pcm_row, cut(label(1), "pcm", 0, "{FILES}/cut.wav"), taken(track="pcm", times_text="0\n20\n40\n"), pcm_file, firsts=(0,))
    full("cuts, every frame: PCM, other samples", pcm_row, cut(label(1), "pcm", 0, "{FILES}/cut.wav"), taken(track="pcm_other", times_text="0\n20\n40\n"), pcm_file, firsts=(0,))
    full("cuts, every frame: PCM, fewer samples", pcm_row, cut(label(1), "pcm", 0, "{FILES}/cut.wav"), taken(track="pcm_shorter", times_text="0\n20\n40\n"), pcm_file, firsts=(0,))
    # two tracks in one run of mkvextract: one written anew, one not
    one("cuts, every frame: two tracks, one written anew", check,
        job([V, a(1, extracted_path="{FILES}/cut.ac3"), a(2, "A_AAC", name="Dub", extracted_path="{FILES}/cut.aac")],
            audio_results=[cut(label(1), output=None), cut(label(2), "aac", 21, "{FILES}/cut.aac")], verify_passthrough_frames=True),
        out(6000000, 21000000),
        tools={key: {"files": {"1.times": {"text": times("ac3", "ac3", 6)}, "2.times": {"text": times("aac", "aac", 21)}, "2.track": {"blob": "aac"}}}
               for key in (f"mkvextract|{OUT}|tracks",)},
        files=written + aac_file)


ASS = """[Script Info]
ScriptType: v4.00+
PlayResX: {x}
PlayResY: {y}

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour
{styles}
[Events]
Format: Layer, Start, End, Style, Text
Dialogue: 0,0:00:01.00,0:00:02.00,Default,Hello
"""


def script(x=720, y=480, sizes=(40, 30)) -> str:
    return ASS.format(x=x, y=y, styles="".join(f"Style: S{n},Arial,{size},&H00FFFFFF\n" for n, size in enumerate(sizes)))


def subtitle_formats() -> None:
    check = "Subtitle Formats"

    def t(id, codec="S_TEXT/ASS", name="", source="Source 2", **more):
        return item(source, id, "subtitles", codec, name=name, **more)

    def out(*codecs):
        return mkv(track("video", 0), *[track("subtitles", n + 1, **({} if codec is None else {"codec_id": codec})) for n, codec in enumerate(codecs)])

    one("formats: no subtitle rows", check, job([V, A1]), out())
    one("formats: rows that ask for nothing", check, job([V, t(1), t(2, "S_HDMV/PGS")]), out("S_TEXT/ASS", "S_HDMV/PGS"))
    signs = t(3, name="Signs", is_generated=True, source_track_id=1, filter_config={"filter_mode": "include", "filter_styles": ["Signs", "it's"], "forced_include": [], "forced_exclude": []})
    one("formats: with a signs track", check, job([V, t(1), signs]), out("S_TEXT/ASS", "S_TEXT/ASS"))
    one("formats: fewer tracks in the output than rows: a plain row and signs tracks are missing", check,
        job([V, t(1), t(2, custom_name="Custom"), t(4, name="Own name"), signs, {**signs, "id": 5, "name": "", "filter_config": None, "source_track_id": None},
             {**signs, "id": 6, "custom_name": "Songs", "filter_config": {"filter_mode": "exclude"}}]), out("S_TEXT/ASS"))
    one("formats: more tracks in the output than rows", check, job([V, t(1)]), out("S_TEXT/ASS", "S_TEXT/ASS", "S_VOBSUB"))
    ocr = [V, t(1, "S_TEXT/ASS", perform_ocr=True, name="Read"), t(1, "S_VOBSUB", perform_ocr=True, is_preserved=True, name="Read (Original)"),
           t(2, "S_TEXT/ASS", perform_ocr=True, convert_to_ass=True), t(3, "S_TEXT/UTF8", convert_to_ass=True)]
    one("formats: tracks read by OCR and written as ASS, a kept original", check, job(ocr), out("S_TEXT/ASS", "S_VOBSUB", "S_TEXT/UTF8", "S_TEXT/SSA"))
    one("formats: not read, not written as ASS", check, job(ocr), out("S_VOBSUB", "S_VOBSUB", None, "S_TEXT/UTF8"))
    one("formats: lower case codec ids, a track without properties", check, job(ocr), mkv(track("video", 0), track("subtitles", 1, codec_id="s_text/ass"), track("subtitles", 2),
                                                                                          {"id": 3, "type": "subtitles"}, track("subtitles", 4, codec_id="s_text/ssa")))
    counts = lambda **more: {"clean": 100, "empty": 2, "paddle_empty": 0, "outside": 0, "bleed": 0, **more}  # noqa: E731
    one("formats: what OCR's pixel check counted", check,
        job([V, t(1, perform_ocr=True, name="A", pixel_verification=counts(paddle_empty=5, outside=3)), t(2, perform_ocr=True, name="B", pixel_verification=counts(paddle_empty=4, paddle_empty_recovered=4)),
             t(3, perform_ocr=True, name="C", pixel_verification=counts(paddle_empty=4, paddle_empty_recovered=1)), t(4, perform_ocr=True, name="D", pixel_verification=counts()),
             t(5, perform_ocr=True, name="E", pixel_verification={"outside": 1}), t(6, name="F", pixel_verification=counts(outside=9)),
             t(7, perform_ocr=True, is_preserved=True, name="G", pixel_verification=counts(outside=9)), t(8, perform_ocr=True, is_generated=True, name="H", pixel_verification=counts(outside=2))]),
        out(*["S_TEXT/ASS"] * 8))
    # the script's size against Source 1's video
    probed = answers(mkvmerge_s1=mkv(track("video", 0)), ffprobe_s1=ff(video(width=1920, height=1080), audio()))
    path = "{FILES}/t.ass"

    def scripts(*texts):
        return [{"name": f"t{n}.ass" if n else "t.ass", "text": text} for n, text in enumerate(texts)]

    rescaled = lambda n=0, **more: t(1 + n, rescale=True, name=f"R{n}", extracted_path=f"{{FILES}}/t{n}.ass" if n else path, **more)  # noqa: E731
    one("formats: rescaled to the video's size", check, job([V, rescaled()]), out("S_TEXT/ASS"), tools=probed, files=scripts(script(1920, 1080)))
    one("formats: not rescaled", check, job([V, rescaled(), rescaled(1), rescaled(2)]), out(*["S_TEXT/ASS"] * 3), tools=probed,
        files=scripts(script(640, 480), script(1920, 480), script(1280, 1080)))
    odd = ["[Script Info]\n  PlayResX:1920\n\tPlayResY:   1080\n", "; PlayResX: 1\nPlayResX: 1920x\nPlayResY:\n\n 1080\n", "PlayResX: abc\nPlayResY: 1080\nplayresx: 9\n",
           "Title: PlayResX: 5\nPlayResY: 5\n", "﻿PlayResX: 1920\r\nPlayResY: 1080\r\n", "x\n\n \nPlayResX: 0001920\nPlayResY: 1080.5\n", "PlayResX: 1920", "PlayResY: 1080\n"]
    one("formats: every way the size is written in a script", check, job([V] + [rescaled(n) for n in range(len(odd))]), out(*["S_TEXT/ASS"] * len(odd)), tools=probed, files=scripts(*odd))
    one("formats: rescale asked of a file that is gone, of a SubRip file, of a row without a file", check,
        job([V, rescaled(), t(2, rescale=True, extracted_path="{FILES}/t.srt"), t(3, rescale=True), t(4, rescale=True, extracted_path="{FILES}/T.SSA")]),
        out(*["S_TEXT/ASS"] * 4), tools=probed, files=[{"name": "t.srt", "text": "1\n"}, {"name": "T.SSA", "text": script(1920, 1080)}])
    for name, tools in (("no Source 1", None), ("ffprobe gives nothing", answers(mkvmerge_s1=mkv(track("video", 0)), ffprobe_s1=None)),
                        ("the source has no video stream", answers(mkvmerge_s1=mkv(), ffprobe_s1=ff(audio()))),
                        ("the video has no size", answers(mkvmerge_s1=mkv(), ffprobe_s1=ff({"codec_type": "video", "width": 0, "height": 1080})))):
        one(f"formats: rescale cannot be checked: {name}", check, job([V, rescaled()], **({"sources": {"Source 2": S2}} if tools is None else {})), out("S_TEXT/ASS"),
            tools=tools or {}, files=scripts(script(640, 480)))
    # the size multiplier against the styles' sizes
    sized = lambda times, n=0: t(1 + n, size_multiplier=times, name=f"M{n}", extracted_path=f"{{FILES}}/t{n}.ass" if n else path)  # noqa: E731
    one("formats: sizes after a multiplier above 1.5", check, job([V, sized(2.0), sized(1.51, 1), sized(3.0, 2)]), out(*["S_TEXT/ASS"] * 3),
        files=scripts(script(sizes=(80, 60)), script(sizes=(44.9, 45)), script(sizes=(45,))))
    one("formats: sizes after a multiplier below 0.8", check, job([V, sized(0.5), sized(0.79, 1), sized(0.75, 2)]), out(*["S_TEXT/ASS"] * 3),
        files=scripts(script(sizes=(20, 15)), script(sizes=(25, 25.1)), script(sizes=(25,))))
    one("formats: a multiplier in between, one too near 1 to look at", check, job([V, sized(1.2), sized(0.8, 1), sized(1.5, 2), sized(1.01, 3), sized(0.989, 4)]),
        out(*["S_TEXT/ASS"] * 5), files=scripts(*[script(sizes=(1,))] * 5))
    lines = ["Style: A,Arial, 60 ,x\nStyle: B,Arial,abc\nStyle:C,Arial,1e2,x\nStyle: D\nStyle: E,Arial\n Style: F,Arial,1,x\nstyle: G,Arial,1\nStyle:\n\nH,Arial,20,x\nStyle:   \nStyle: \n",
             "﻿Style: A,Arial,50\r\nStyle: B,Arial,60\r\n", "Style: A,Arial,inf\n", "Style: A,Arial,nan\n", "no styles here\n", "Style: A,Arial,x\nStyle: B\n", "Style: A,Arial,١٢٣\n",
             "Style: A,Arial,1_0\nStyle: B,Arial,+90.\nStyle: C,Arial,.5e2", "Style:"]
    one("formats: every way a style line is written", check, job([V] + [sized(2.0, n) for n in range(len(lines))]), out(*["S_TEXT/ASS"] * len(lines)), files=scripts(*lines))
    one("formats: a multiplier on a file that is gone, on a SubRip file, on a row without a file", check,
        job([V, sized(2.0), t(2, size_multiplier=2.0, extracted_path="{FILES}/t.srt"), t(3, size_multiplier=2.0)]), out(*["S_TEXT/ASS"] * 3),
        files=[{"name": "t.srt", "text": "Style: A,Arial,10\n"}])
    one("formats: everything on one row", check,
        job([V, t(1, "S_TEXT/ASS", perform_ocr=True, convert_to_ass=True, rescale=True, size_multiplier=2.0, custom_name="All", extracted_path=path, pixel_verification=counts(outside=1))]),
        out("S_TEXT/ASS"), tools=probed, files=scripts(script(1920, 1080, sizes=(96,))))


def picture(width: int, height: int, box: tuple[int, int, int, int], value: int = 200, around: int = 16) -> bytes:
    """A gray frame: `value` inside the box (x0, y0, x1, y1), `around` elsewhere."""
    x0, y0, x1, y1 = box
    return bytes(value if x0 <= x < x1 and y0 <= y < y1 else around for y in range(height) for x in range(width))


def black_bars() -> None:
    check = "Rescaled Subtitles vs Black Bars"
    W, H = 64, 48
    path = "{FILES}/t.ass"
    stream = video(width=W, height=H, r_frame_rate="24000/1001", avg_frame_rate="24000/1001")
    probed = ff(stream, audio())
    keyframes = f"ffmpeg|{S1}"
    render = "ffmpeg|color=black"

    def t(picture_at, id=1, name="Signs", **more):
        return item("Source 2", id, "subtitles", "S_TEXT/ASS", name=name, rescale=True, rescale_picture=list(picture_at), extracted_path=path, **more)

    def frames(name: str, *pictures: bytes) -> dict:
        BLOBS[name] = b"".join(pictures)
        return {"blob": name}

    def strips(name: str, size: int, count: int, lit: set) -> dict:
        BLOBS[name] = b"".join((b"\x00" * (size - 1) + b"\x01") if n in lit else b"\x00" * size for n in range(count))
        return {"blob": name}

    sides = (8.0, 0.0, 56.0, 48.0)          # bars of 8 pixels left and right
    with_bars = frames("bars_sides", picture(W, H, (8, 0, 56, 48)), picture(W, H, (10, 2, 50, 40), 90))
    source_length = answers(mkvmerge_s1=mkv(track("video", 0)), ffprobe_s1={"streams": [], "format": {"duration": "2.002000"}})
    files = [{"name": "t.ass", "text": script()}]
    none_lit = strips("strips_none", 16 * H, 48, set())

    one("bars: no rescale put any", check, job([V, T1, item("Source 2", 2, "subtitles", "S_TEXT/ASS", rescale=True)]), mkv(track("video", 0)), probed)
    one("bars: the output has no video stream with a size", check, job([V, t(sides)]), mkv(track("video", 0)), ff({"codec_type": "video", "width": 0, "height": 48}, audio()))
    one("bars: the job has no Source 1", check, job([V, t(sides)], sources={"Source 2": S2}), mkv(track("video", 0)), probed)
    one("bars: there, and no subtitle lands in them", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: with_bars, render: none_lit, **source_length}, files=files)
    lit = strips("strips_some", 16 * H, 48, {0, 1, 2, 10, 24, 25, 47})
    one("bars: there, and subtitles land in them", check, job([V, t(sides)]), mkv(track("video", 0)), probed, tools={keyframes: with_bars, render: lit, **source_length}, files=files)
    many = strips("strips_many", 16 * H, 60, set(range(0, 60, 2)))
    one("bars: more moments than are listed, a custom name, a stream with its own length and another rate", check,
        job([V, t(sides, custom_name="Schilder")]), mkv(track("video", 0)), ff({**stream, "duration": "2.500000", "r_frame_rate": "0/0", "avg_frame_rate": "25/1"}, audio()),
        tools={keyframes: with_bars, render: many}, files=files)
    one("bars: the output's fonts are taken out for the drawing", check, job([V, t(sides), t(sides, 2, "")]),
        mkv(track("video", 0), attachments=[{"id": 1, "file_name": "A b.ttf", "size": 5}, {"id": 2, "file_name": "", "size": 5}, {"id": 3, "file_name": "x/y.otf"}]), probed,
        tools={keyframes: with_bars, render: none_lit, **source_length}, files=files)
    one("bars: a soft edge of two pixels counts as the same", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_soft", picture(W, H, (10, 2, 54, 46))), render: none_lit, **source_length}, files=files)
    one("bars: Source 1 has picture where the bars were put", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_wide", picture(W, H, (5, 0, 56, 48)))}, files=files)
    one("bars: Source 1's picture is smaller than the rescale took it for", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_small", picture(W, H, (11, 0, 56, 48)))}, files=files)
    one("bars: picture past one edge and short of another", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_both", picture(W, H, (12, 0, 60, 48)))}, files=files)
    one("bars: Source 1 is black in every keyframe; just above black", check, job([V, t(sides), t(sides, 2, "Two")]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_black", picture(W, H, (8, 0, 56, 48), 40))}, files=files)
    one("bars: a value of 41 is picture", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_41", picture(W, H, (8, 0, 56, 48), 41)), render: none_lit, **source_length}, files=files)
    one("bars: no frame of Source 1 decoded; half a frame", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_half", picture(W, H, (8, 0, 56, 48))[:1000])}, files=files)
    one("bars: Source 1 cannot be read", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: {"error": "ffmpeg failed with exit code 1: Invalid data found when processing input"}}, files=files)
    one("bars: Source 1 fails after some frames", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: {**with_bars, "error": "ffmpeg failed with exit code 69: boom"}}, files=files)
    one("bars: the subtitles cannot be drawn", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: with_bars, render: {"error": "ffmpeg failed with exit code 1: No such filter: 'ass'"}, **source_length}, files=files)
    one("bars: no frame rate, no length", check, job([V, t(sides), t(sides, 2, "Two")]), mkv(track("video", 0)), ff({**stream, "r_frame_rate": "x/1", "avg_frame_rate": "0/1"}, audio()),
        tools={keyframes: with_bars, **source_length}, files=files)
    one("bars: a length nobody states", check, job([V, t(sides)]), mkv(track("video", 0)), probed,
        tools={keyframes: with_bars, **answers(mkvmerge_s1=mkv(), ffprobe_s1={"streams": [], "format": {}})}, files=files)
    # bars above and below; a bar on one side only; fractions
    letterbox = (0.0, 6.0, 64.0, 42.0)
    one("bars: above and below", check, job([V, t(letterbox)]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_letterbox", picture(W, H, (0, 6, 64, 42))), render: strips("strips_rows", 12 * W, 48, {5}), **source_length}, files=files)
    one("bars: halves are rounded to the even pixel, a bar on one side alone", check, job([V, t((8.5, 0.0, 63.5, 48.0))]), mkv(track("video", 0)), probed,
        tools={keyframes: frames("bars_one_side", picture(W, H, (8, 0, 64, 48))), render: strips("strips_one", 8 * H, 48, {7, 8}), **source_length}, files=files)
    one("bars: a SubRip file is not drawn, nor a row without a file", check,
        job([V, {**t(sides), "extracted_path": "{FILES}/t.srt"}, {**t(sides, 2, "Two"), "extracted_path": None}]), mkv(track("video", 0)), probed,
        tools={keyframes: with_bars, **source_length}, files=[{"name": "t.srt", "text": "1\n"}])



def the_audit() -> None:
    rows = [V, A1, {**A2, "container_delay_ms": 0}, T1]
    out_listed = mkv(track("video", 0, default_track=True, language="und"), track("audio", 1, default_track=True, language="jpn"), track("audio", 2, language="eng"),
                     track("subtitles", 3, language="eng"))
    out_probed = ff(video(), audio(), audio(), subs())
    s1 = answers(mkvmerge_s1=mkv(track("video", 0), track("audio", 1), track("subtitles", 2)), ffprobe_s1=ff(video(), audio(), subs()))
    s2 = answers(mkvmerge_s2=mkv(track("video", 0), track("audio", 1), track("subtitles", 2)), ffprobe_s2=ff(video(), audio(), subs()))
    good = {**answers(mkvmerge_out=out_listed, ffprobe_out=out_probed), **s1, **s2}

    whole("audit: a clean job", job(rows), good)
    whole("audit: the output's track list cannot be read", job(rows), {**good, **answers(mkvmerge_out=None)})
    whole("audit: mkvmerge prints nothing for the output", job(rows), {**good, **answers(mkvmerge_out="")})
    whole("audit: the output's answer lists no tracks", job(rows), {**good, **answers(mkvmerge_out={"container": {}})})
    whole("audit: the output's answer is an empty document", job(rows), {**good, **answers(mkvmerge_out={})})
    whole("audit: ffprobe gives nothing for the output: the checks that need it are passed over", job(rows), {**good, **answers(ffprobe_out=None)})
    whole("audit: ffprobe gives an empty document for the output", job(rows), {**good, **answers(ffprobe_out={})})
    whole("audit: fewer tracks in the output than in the plan", job(rows + [T2]), good)
    whole("audit: more tracks in the output than in the plan", job(rows[:2]), good)
    whole("audit: findings of several checks are counted together",
          job([V, {**A1, "custom_lang": "ger", "custom_name": "Deutsch"}, A2, T1], pal_drift=[["Source 2_1", 40.0]], stepping_detected_separated=["Source 2"],
              attachments=["{FILES}/A.ttf"]),
          {**good, **answers(mkvmerge_out=mkv(track("video", 0), track("audio", 1, language="jpn"), track("subtitles", 2), track("audio", 3)),
                             ffprobe_out=ff(video(width=1), audio(channels=1), subs(), audio()))}, files=[{"name": "A.ttf", "size": 10}])
    # a track that starts late hides from ffprobe's short look
    late = {"source_delays_ms": {"Source 1": 0, "Source 2": 5001, "Source 3": -9000}, "global_shift_ms": 0}
    whole("audit: a delay above 5 seconds: ffprobe looks longer", job(rows, delays=late), good)
    whole("audit: 5 seconds exactly: not longer", job(rows, delays={"source_delays_ms": {"Source 1": 0, "Source 2": 5000}, "global_shift_ms": 0}), good)
    whole("audit: a large delay before 0", job([V, item("Source 3", 0, "audio", "A_AC3")], delays=late, sources={"Source 1": S1, "Source 3": S3}),
          {**answers(mkvmerge_out=mkv(track("video", 0), track("audio", 1, default_track=True, language="und")), ffprobe_out=ff(video(), audio()),
                     mkvmerge_s3=mkv(track("audio", 0)), ffprobe_s3=ff(audio())), **s1})
    whole("audit: Source 1's container delay and the global shift together", job([V, {**A1, "container_delay_ms": 4000}], delays={"source_delays_ms": {"Source 1": 1001}, "global_shift_ms": 1001}),
          {**answers(mkvmerge_out=mkv(track("video", 0), track("audio", 1, default_track=True, language="jpn")), ffprobe_out=ff(video(), audio())), **s1})
    whole("audit: a subtitle delay of its own, rounded to the even millisecond (5000.5: not above)", job([V, A1, T2], subtitle_delays_ms={"Source 2": 5000.5}),
          {**answers(mkvmerge_out=mkv(track("video", 0), track("audio", 1, default_track=True, language="jpn"), track("subtitles", 2, language="ger")),
                     ffprobe_out=ff(video(), audio(), subs("subrip"))), **s1, **s2})
    whole("audit: a subtitle delay of its own (5001.5: above)", job([V, A1, T2], subtitle_delays_ms={"Source 2": -5001.5}),
          {**answers(mkvmerge_out=mkv(track("video", 0), track("audio", 1, default_track=True, language="jpn"), track("subtitles", 2, language="ger")),
                     ffprobe_out=ff(video(), audio(), subs("subrip"))), **s1, **s2})
    whole("audit: a subtitle delay of its own does not count for audio; a file from outside takes its source's", job(
        [V, A2, item("External", 0, "subtitles", "S_TEXT/ASS", sync_to="Source 2"), item("External", 1, "subtitles", "S_TEXT/ASS")],
        subtitle_delays_ms={"Source 2": 6000.0}, delays={"source_delays_ms": {"Source 1": 0, "Source 2": 10, "": 7000}, "global_shift_ms": 0}),
          {**answers(mkvmerge_out=mkv(track("video", 0), track("audio", 1, default_track=True, language="eng"), track("subtitles", 2), track("subtitles", 3)),
                     ffprobe_out=ff(video(), audio(), subs(), subs())), **s1, **s2})
    whole("audit: no delays at all", job([V, A1], delays=None, subtitle_delays_ms={"Source 1": 9999.0}),
          {**answers(mkvmerge_out=mkv(track("video", 0), track("audio", 1, default_track=True, language="jpn")), ffprobe_out=ff(video(), audio())), **s1})
    # kept originals: the plan is put in the output's order before anything is compared
    kept_audio = {**A2, "is_preserved": True, "lang": "zxx", "name": "Original"}
    kept_subs = {**T2, "is_preserved": True, "codec_id": "S_VOBSUB", "name": "Original"}
    listed = mkv(track("video", 0, language="und"), track("audio", 1, default_track=True, language="jpn"), track("audio", 2, language="eng"), track("audio", 3, language="zxx"),
                 track("subtitles", 4, language="eng"), track("subtitles", 5, language="ger"), track("subtitles", 6, language="ger"))
    probed = ff(video(), audio(), audio(), audio(), subs(), subs("subrip"), subs("dvd_subtitle"))
    whole("audit: kept originals are put after the last track of their kind", job([V, kept_audio, A1, kept_subs, A2, T1, T2]), {**good, **answers(mkvmerge_out=listed, ffprobe_out=probed)})
    whole("audit: a kept audio original and no other audio", job([V, kept_audio, T1]),
          {**good, **answers(mkvmerge_out=mkv(track("video", 0, language="und"), track("subtitles", 1, language="eng"), track("audio", 2, default_track=True, language="zxx")),
                             ffprobe_out=ff(video(), subs(), audio()))})
    whole("audit: a kept subtitle original and no other subtitles, a kept video row leaves the plan", job([V, {**V, "is_preserved": True}, A1, kept_subs]),
          {**good, **answers(mkvmerge_out=mkv(track("video", 0, language="und"), track("audio", 1, default_track=True, language="jpn"), track("subtitles", 2, language="ger")),
                             ffprobe_out=ff(video(), audio(), subs("dvd_subtitle")))})
    # the sources are asked once, whatever check asks first
    whole("audit: a source ffprobe cannot read, a source mkvmerge cannot read", job(rows), {**good, **answers(ffprobe_s1=None, mkvmerge_s2=None)})
    whole("audit: a source that starts late is looked into for longer", job(rows),
          {**good, **answers(mkvmerge_s2=mkv(track("video", 0), track("audio", 1, minimum_timestamp=9000000000), track("subtitles", 2)))})
    whole("audit: what the steps recorded reaches the count", job(
        [V, {**A1, "flac_converted": True, "codec_id": "A_FLAC"}, A2, {**T1, "sync_recorded": True, "clamped_to_zero": {"events": 2, "delay_ms": 0.0, "min_time_ms": -9.0, "max_time_ms": -1.0}}],
        flac_conversion_failures=["Source 2 audio track 1: verify failed"], frame_grid_notes=[{"warning": True, "message": "1 gap", "label": "Source 1 frame grid"}],
        frame_audits=[["a", frame_audit(start_early=1)]], bitmap_moves=[["b", moved(t1=tier1(events_zero_duration=1))]],
        duration_audits=[["c", duration("C", 60000.0, 5, 1, 0, 60100.0, 100.0)]],
        audio_results=[{"label": "L", "route": "flac", "ok": True, "channels": 6, "channel_layout": "", "native_layout": True}]),
          {**good, **answers(mkvmerge_out=mkv(track("video", 0, default_track=True, language="und"), track("audio", 1, default_track=True, language="jpn", codec_id="A_FLAC"),
                                              track("audio", 2, language="eng"), track("subtitles", 3, language="eng")), ffprobe_out=ff(video(), audio("flac"), audio(), subs()))})


def random_track_lists() -> None:
    rng = random.Random(8)
    types, langs, names = ["video", "audio", "subtitles"], ["und", "eng", "jpn", "", "ger"], ["", "A", "Signs & Songs", "it's"]
    for n in range(60):
        rows, tracks = [], []
        for position in range(rng.randint(0, 7)):
            kind = rng.choice(types)
            row = item(rng.choice(["Source 1", "Source 2"]), position, kind, "A_AC3", rng.choice(langs), rng.choice(names), custom_lang=rng.choice(["", "", "fre"]),
                       custom_name=rng.choice(["", "", "Custom"]), apply_track_name=rng.random() < 0.5, is_preserved=rng.random() < 0.2)
            rows.append(row)
        for position in range(max(0, len(rows) + rng.randint(-2, 2))):
            properties = {}
            if rng.random() < 0.8:
                properties["language"] = rng.choice(langs[:3] + ["fre"])
            if rng.random() < 0.6:
                properties["track_name"] = rng.choice(names + ["Custom"])
            properties["default_track"] = rng.random() < 0.4
            properties["forced_track"] = rng.random() < 0.3
            tracks.append(track(rng.choice(types), position, **properties))
        for check in ("Track Flags (Default/Forced)", "Track Order", "Language Tags", "Track Names"):
            one(f"random track list {n}: {check}", check, job(rows), mkv(*tracks))


def run(case: dict) -> dict:
    lines: list[str] = []
    tools = {key.replace("{FILES}", str(FILES)): answer for key, answer in case["tools"].items()}
    runner = Runner(tools, lines)

    def seam_read(cmd, capture_output=False, check=False, **more):
        """In subprocess.run's place for the stepping check, which runs ffmpeg itself: the answer written for the
        case, the run a line of the log as every other tool run is."""
        cmd = [str(part) for part in cmd]
        lines.append("$ " + " ".join(cmd))
        answer = tools.get(tool_key(cmd))
        if answer is None or "error" in answer:
            raise subprocess.CalledProcessError(1, cmd)
        return SimpleNamespace(stdout=data_of(answer))

    real_run, subprocess.run = subprocess.run, seam_read
    try:
        return checked(case, lines, runner)
    finally:
        subprocess.run = real_run


def checked(case: dict, lines: list, runner) -> dict:
    ctx = context(case["job"])
    if case["check"] == "all":
        for label, name in CHECKS.items():
            setattr(final_auditor, name, Nothing if label in NOT_BUILT else REAL[label])
        total, issues = final_auditor.FinalAuditor(ctx, runner).run(Path(case["output"]))
        assert total == len(issues)
    else:
        auditor = REAL[case["check"]](ctx, runner)
        probed = case["output_ffprobe"]
        auditor.run(Path(case["output"]), json.loads(case["output_mkvmerge"]), None if probed is None else json.loads(probed))
        issues = auditor.issues
    there = lambda text: text.replace(str(FILES), "{FILES}")  # noqa: E731
    return {"log": [there(line) for line in lines], "issues": [[issue.auditor, issue.severity, there(issue.message)] for issue in issues],
            # what the stepping check adds to the job's result besides its findings
            "notes": [[n["source"], n["issue_type"], n["severity"], there(n["message"])] for n in ctx.stepping_quality_issues]}


def main() -> None:
    fixed_here.apply_audit()  # (the audit's rule fixed in the native app: tests/reference/fixed_here.py)
    shutil.rmtree(WORK, ignore_errors=True)
    FILES.mkdir(parents=True)
    for make in (track_flags, track_order, languages_and_names, codecs, flac, attachments, video_checks, audio_checks, analysis_checks, stepping_checks,
                 subtitle_checks, audio_sync,
                 audio_duration, frame_match, chapters, passthrough, subtitle_formats, black_bars, the_audit, random_track_lists):
        make()
    assert len({c["name"] for c in CASES}) == len(CASES)
    for case in CASES:
        (FILES / "tmp").mkdir()
        for file in case["files"]:
            (FILES / file["name"]).write_bytes(data_of(file))
        case["want"] = run(case)
        shutil.rmtree(FILES)
        FILES.mkdir()
    for label, name in CHECKS.items():
        setattr(final_auditor, name, REAL[label])
    target = ROOT / "tests" / "data" / "audit.json"
    target.write_text(json.dumps({"not_built": NOT_BUILT, "not_built_names": [CHECKS[label].removesuffix("Auditor") for label in NOT_BUILT],
                                  "checks": list(CHECKS), "blobs": {name: base64.b64encode(data).decode("ascii") for name, data in BLOBS.items()},
                                  "cases": CASES}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    by_check: dict[str, int] = {}
    for case in CASES:
        by_check[case["check"]] = by_check.get(case["check"], 0) + 1
    print(f"{len(CASES)} cases -> {target} ({target.stat().st_size // 1024} KiB)")
    for check, count in by_check.items():
        print(f"  {count:4d}  {check}")


if __name__ == "__main__":
    main()
