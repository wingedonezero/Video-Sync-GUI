"""Writes tests/data/audit.json: what the Python app's final audit says of a job and its output (vsg_core/postprocess/
final_auditor.py and the auditors under postprocess/auditors/), for src/audit.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audit.py

Every case is a job as the audit sees it (the plan's rows, the sources, the delays, what the steps recorded), the
answers the tools would give (mkvmerge -J and ffprobe for the output and for the sources, as text; null for a tool
that fails) and the files that were attached. Two kinds:

  one check   the auditor class itself, run on the output's answers: every line it logs (a tool it runs is a line
              too, "$ tool arguments"), and its issues
  the audit   FinalAuditor.run: the opening, the output read back, the plan put in the output's order, the track
              count, every check, the closing count

The tools are stood in for (the answers written for a case); the code under them is the app's own. The checks that
src/audit does not have yet are left out of "the audit" cases: their classes are replaced by one that does nothing,
so only their headings are logged (NOT_BUILT below: empty it as they are built).
"""

from __future__ import annotations

import json
import random
import shutil
import sys
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.models.jobs import Delays, PlanItem  # noqa: E402
from vsg_core.models.media import StreamProps, Track  # noqa: E402
from vsg_core.postprocess import final_auditor  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_table import FrameGridNote  # noqa: E402
from vsg_core.subtitles.operations.duration_audit import SubtitleDurationAuditResult  # noqa: E402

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
NOT_BUILT = ["Audio Sync Delays", "Audio Cut in Its Codec (Passthrough)", "Audio Duration vs Video", "Subtitle Formats",
             "Rescaled Subtitles vs Black Bars", "Sliding-Window Verification Confidence", "Chapters"]
REAL = {label: getattr(final_auditor, name) for label, name in CHECKS.items()}


class Nothing(final_auditor.BaseAuditor):
    def run(self, final_mkv_path, final_mkvmerge_data, final_ffprobe_data=None):
        return 0


class Runner:
    """In the tool runner's place: the answers written for a case; every run is a line of the log."""

    def __init__(self, tools: dict, lines: list[str]) -> None:
        self.tools, self.lines = tools, lines

    def _log_message(self, message: str) -> None:
        self.lines.append(message)

    def run(self, cmd, tool_paths=None, **more):
        self.lines.append("$ " + " ".join(cmd))
        return self.tools.get(f"{cmd[0]}|{cmd[-1]}")


# ---------------------------------------------------------------- a job, written down

def item(source="Source 1", id=0, type="video", codec_id="V_MPEG2", lang="und", name="", **more) -> dict:
    return {"source": source, "id": id, "type": type, "codec_id": codec_id, "lang": lang, "name": name, **more}


def job(items, **more) -> dict:
    out = {"items": items, "sources": {"Source 1": S1, "Source 2": S2}, "delays": {"source_delays_ms": {"Source 1": 0, "Source 2": 0}, "global_shift_ms": 0},
           "subtitle_delays_ms": {}, "attachments": [], "audio_results": [], "flac_conversion_failures": [], "flac_conversion_skips": [],
           "pal_drift": [], "linear_drift": [], "stepping_flags": [], "stepping_detected_separated": [], "frame_grid_notes": [],
           "frame_audits": [], "bitmap_moves": [], "duration_audits": []}
    assert set(more) <= set(out), set(more) - set(out)
    out.update(more)
    return out


def plan_item(d: dict) -> PlanItem:
    clamped = d.get("clamped_to_zero")
    return PlanItem(
        track=Track(d["source"], d["id"], d["type"], StreamProps(d["codec_id"], d["lang"], d["name"])),
        is_default=d.get("is_default", False), is_forced_display=d.get("is_forced_display", False),
        apply_track_name=d.get("apply_track_name", False), convert_to_ass=d.get("convert_to_ass", False),
        sync_to=d.get("sync_to"), is_preserved=d.get("is_preserved", False), flac_converted=d.get("flac_converted", False),
        delay_baked=d.get("delay_baked", False), mux_sync_ms=d.get("mux_sync_ms"), perform_ocr=d.get("perform_ocr", False),
        container_delay_ms=d.get("container_delay_ms", 0), custom_lang=d.get("custom_lang", ""), custom_name=d.get("custom_name", ""),
        # (what every sync leaves on a track: a record that holds none of the figures the check asks for)
        framelocked_stats={"delay_ms": 0.0} if d.get("sync_recorded") else None,
        clamping_info={"events_clamped": clamped["events"], "delay_ms": clamped["delay_ms"], "min_time_ms": clamped["min_time_ms"],
                       "max_time_ms": clamped["max_time_ms"]} if clamped else None)


def context(j: dict) -> SimpleNamespace:
    delays = j["delays"]
    return SimpleNamespace(
        extracted_items=[plan_item(d) for d in j["items"]], sources=dict(j["sources"]), tool_paths={},
        delays=Delays(source_delays_ms=dict(delays["source_delays_ms"]), global_shift_ms=delays["global_shift_ms"]) if delays else None,
        subtitle_delays_ms=dict(j["subtitle_delays_ms"]), attachments=[a.replace("{FILES}", str(FILES)) for a in j["attachments"]],
        audio_processing_results=[SimpleNamespace(**r) for r in j["audio_results"]],
        flac_conversion_failures=list(j["flac_conversion_failures"]), flac_conversion_skips=list(j["flac_conversion_skips"]),
        pal_drift_flags={key: {"rate": rate} for key, rate in j["pal_drift"]}, linear_drift_flags={key: {"rate": rate} for key, rate in j["linear_drift"]},
        segment_flags={key: {"subs_only": subs_only} for key, subs_only in j["stepping_flags"]}, stepping_corrections={}, stepping_sources=[],
        stepping_detected_separated=list(j["stepping_detected_separated"]),
        frame_grid_notes=[FrameGridNote("warning" if n["warning"] else "info", n["message"], n["label"]) for n in j["frame_grid_notes"]],
        frame_audit_results={key: SimpleNamespace(**r) for key, r in j["frame_audits"]},
        bitmap_audit_results={key: SimpleNamespace(**{**r, "tier1": SimpleNamespace(**r["tier1"]), "tier2": SimpleNamespace(**r["tier2"]) if r["tier2"] else None})
                              for key, r in j["bitmap_moves"]},
        subtitle_duration_audit_results={key: SubtitleDurationAuditResult(**r) for key, r in j["duration_audits"]},
        video_verified_sources={})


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
    tools = dict(case["tools"])
    runner = Runner(tools, lines)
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
    return {"log": lines, "issues": [[issue.auditor, issue.severity, issue.message] for issue in issues]}


def main() -> None:
    shutil.rmtree(WORK, ignore_errors=True)
    FILES.mkdir(parents=True)
    for make in (track_flags, track_order, languages_and_names, codecs, flac, attachments, video_checks, audio_checks, analysis_checks, subtitle_checks, the_audit,
                 random_track_lists):
        make()
    assert len({c["name"] for c in CASES}) == len(CASES)
    for case in CASES:
        for file in case["files"]:
            (FILES / file["name"]).write_bytes(b"\0" * file["size"])
        case["want"] = run(case)
        for file in case["files"]:
            (FILES / file["name"]).unlink()
    for label, name in CHECKS.items():
        setattr(final_auditor, name, REAL[label])
    target = ROOT / "tests" / "data" / "audit.json"
    target.write_text(json.dumps({"not_built": NOT_BUILT, "not_built_names": [CHECKS[label].removesuffix("Auditor") for label in NOT_BUILT],
                                  "checks": list(CHECKS), "cases": CASES}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    by_check: dict[str, int] = {}
    for case in CASES:
        by_check[case["check"]] = by_check.get(case["check"], 0) + 1
    print(f"{len(CASES)} cases -> {target} ({target.stat().st_size // 1024} KiB)")
    for check, count in by_check.items():
        print(f"  {count:4d}  {check}")


if __name__ == "__main__":
    main()
