"""The Python app with the rules that are fixed in the native app (docs/plans/native-rewrite.md, "Fixed here: the
Python app is wrong"), for the reference scripts of stepping correction: the Python app itself is frozen and stays as
it is, so a reference that is to hold the fixed rule runs it with the rule put right in place.

apply() is called once by a reference script, before it runs anything.

  * The zero-crossing snap of a cut (boundary_refiner._snap_to_zero_crossing). A crossing lies between two samples;
    the Python rule gives the first of the two as the cut, which puts that sample on the far side of the cut. A cut
    at a silence's first sample was so moved one sample back, into the sound: the last sample before the silence was
    cut away, or left behind an inserted silence. Fixed: the cut is the second of the two samples.
  * The audio step's check of a row with "convert to FLAC" ticked (StepValidator.validate_audio_processing). A track
    put right by stepping correction is a FLAC, but the check counted the tick as done only for the FLAC route and
    ended the job. Fixed: a corrected track answers the tick.
  * The job's font replacement (SubtitleData.apply_font_replacement as the track processor calls it). A row's
    replacements are kept by style name ({"Default": {"original_font": ..., "new_font_name": ..., ...}}), and the
    operation looked a style's font name up in that record: it changed nothing, and the new names reached the output
    only through the style changes. Fixed: each named style is given its font.
  * The image track kept beside its OCR'd text (SubtitlesStep.run). It was added after the rows had been gone through,
    so mkvmerge always moved it. Fixed: it is moved as an image row of its own would be.
  * The track list's details (extraction/tracks.py). (a) What ffprobe prints as a complaint comes in the same text
    as its answer; one complaint made the answer unreadable and every track of the file was listed without its
    details. Fixed: the answer is read out of the text. (b) A video's level was shown by the number's first two
    digits whatever the codec: HEVC's 5.1 (the number 153) as "L1.5", a level ffprobe does not know (-99) as
    "L-.9". Fixed: each codec's own counting, and an unknown level is not shown.
  * The extraction's failure report (extract_tracks). The suggested mkvextract command took a track's id back out of
    the report's own line, where a track name that holds "ID " gave another number. Fixed: the track's id.
  * The Ogg Opus reader (audio_processing/ogg_opus.read_ogg_opus), which reads a track before the app cuts it. It
    took every page as it came: a page with a wrong checksum was cut and written like a sound one, a missing page
    was not noticed, and a file that ends inside a page gave short packets. Fixed: such a file is refused (and so
    left to mkvmerge, with the reason said).
  * The final audit's check that a text track ends with the video (track_processor.process_subtitle_track). Its
    result was kept by "<source>_t<track id>", which a signs track made from a track shares with it: the signs
    track's result took the full track's place, and the full track was never reported. Fixed: a made track's result
    is kept apart ("_gen").

apply_audit() is called by the final audit's reference (gen_audit.py) alone:

  * The final audit when ffprobe gives no answer for the output (FinalAuditor.run). The eight checks that need its
    answer were passed over without a word, and the audit could say it passed. Fixed: after the checks, a warning
    names the ones that were not made.
"""

import copy
import json
import re
import struct
from pathlib import Path
from datetime import datetime

import numpy as np


def snap_to_zero_crossing(pcm, sr, target_s, search_radius_ms=2.0):
    target_sample = int(target_s * sr)
    radius_samples = max(1, int((search_radius_ms / 1000.0) * sr))
    lo = max(0, target_sample - radius_samples)
    hi = min(len(pcm) - 1, target_sample + radius_samples)
    if hi <= lo:
        return target_s
    signs = np.sign(pcm[lo: hi + 1].astype(np.float64))
    crossings = np.where(np.diff(signs) != 0)[0]
    if len(crossings) == 0:
        return target_s
    cuts = crossings + lo + 1  # (the cut falls between the crossing's two samples: it is the second one)
    return cuts[np.argmin(np.abs(cuts - target_sample))] / sr


def apply() -> None:
    from vsg_core.correction.stepping import boundary_refiner
    from vsg_core.orchestrator.validation import StepValidator

    boundary_refiner._snap_to_zero_crossing = snap_to_zero_crossing
    if getattr(StepValidator, "fixed_here", False):
        return
    check = StepValidator.validate_audio_processing

    def validate_audio_processing(ctx):
        corrected = [item for item in (ctx.extracted_items or []) if item.is_corrected and item.convert_to_flac]
        for item in corrected:
            item.convert_to_flac = False
        try:
            check(ctx)
        finally:
            for item in corrected:
                item.convert_to_flac = True

    StepValidator.validate_audio_processing = staticmethod(validate_audio_processing)
    StepValidator.fixed_here = True

    from vsg_core.orchestrator.steps import subtitles_step
    from vsg_core.subtitles.data import OperationRecord, OperationResult, SubtitleData

    def font_replacement_by_style(self, replacements, runner=None):
        if not replacements:
            return OperationResult(success=True, operation="font_replacement", summary="No replacements provided")
        new_fonts = {name: (record.get("new_font_name") or "") if isinstance(record, dict) else str(record) for name, record in replacements.items()}
        styles_affected, changes = 0, []
        for style in self.styles.values():
            new_font = new_fonts.get(style.name)
            if not new_font or new_font == style.fontname:
                continue
            changes.append(f"{style.name}: {style.fontname} -> {new_font}")
            style.fontname = new_font
            styles_affected += 1
        record = OperationRecord(operation="font_replacement", timestamp=datetime.now(), parameters={"replacements": new_fonts},
                                 styles_affected=styles_affected, summary=f"Replaced fonts in {styles_affected} style(s)")
        self.operations.append(record)
        if runner:
            runner._log_message(f"[FontReplacement] Replaced {styles_affected} font(s)")
        return OperationResult(success=True, operation="font_replacement", styles_affected=styles_affected, summary=record.summary,
                               details={"changes": changes})

    SubtitleData.apply_font_replacement = font_replacement_by_style

    step_run = subtitles_step.SubtitlesStep.run

    def run_with_kept_originals_moved(self, ctx, runner):
        before = {id(item) for item in ctx.extracted_items or []}
        ctx = step_run(self, ctx, runner)
        for item in ctx.extracted_items or []:
            if id(item) in before or item.track.type != "subtitles" or not item.is_preserved or item.extracted_path is None:
                continue
            kind = item.extracted_path.suffix.lower()
            if kind not in (".sup", ".sub"):
                continue
            as_row = copy.copy(item)  # (the row without what was ticked for the text)
            as_row.perform_ocr = as_row.convert_to_ass = as_row.rescale = False
            as_row.size_multiplier, as_row.style_patch, as_row.font_replacements = 1.0, None, None
            if self._should_bypass_processing(as_row, ctx, None):
                continue
            (subtitles_step._shift_pgs_track if kind == ".sup" else subtitles_step._shift_vobsub_track)(item, ctx, runner)
        return ctx

    subtitles_step.SubtitlesStep.run = run_with_kept_originals_moved

    from vsg_core.extraction import tracks

    def detailed_stream_info(filepath, runner, tool_paths):
        out = runner.run(["ffprobe", "-v", "error", "-show_streams", "-of", "json", str(filepath)], tool_paths)
        if not out:
            return {}
        try:
            data = json.loads(out)
        except json.JSONDecodeError:
            start = 0 if out.startswith("{") else out.find("\n{")
            end = out.rfind("}")
            try:
                if start < 0 or end < 0:
                    raise ValueError
                data = json.loads(out[(0 if start == 0 else start + 1):end + 1])
            except ValueError:
                runner._log_message("[WARN] Failed to parse ffprobe JSON output.")
                return {}
        return {s["index"]: s for s in data.get("streams", [])}

    tracks._get_detailed_stream_info = detailed_stream_info

    describe = tracks._build_track_description

    def level_text(codec, level):
        if level < 0:
            return ""
        if codec == "hevc":
            return f"@L{level // 30}.{(level % 30) // 3}"
        if codec == "av1":
            return f"@L{2 + level // 4}.{level % 4}"
        return f"@L{level // 10}.{level % 10}" if level >= 10 else f"@L{level}"

    def description_with_levels(track):
        text = describe(track)
        info = track.get("ffprobe_info", {}) or {}
        level, profile = info.get("level"), info.get("profile")
        if type(level) is not int or not isinstance(profile, str) or "profile" not in info:
            return text
        was = str(level)
        was = profile + (f"@L{was[0]}.{was[1]}" if len(was) > 1 else f"@L{was}")
        return text.replace(was, profile + level_text(info.get("codec_name"), level), 1)

    tracks._build_track_description = description_with_levels

    extract = tracks.extract_tracks

    def extract_tracks(*args, **more):
        try:
            return extract(*args, **more)
        except RuntimeError as failure:
            text = str(failure)
            # the ids of the failed tracks, in the report's order: the last "(ID <n>, " of each of their lines
            ids = [re.findall(r"\(ID (\d+), ", line)[-1] for line in text.split("\n") if line.startswith("  ✗ ")]
            given = iter(ids)
            fixed = re.sub(r'(     mkvextract ".*" tracks ).*:test_track_.*\.bin', lambda m: (lambda n: f"{m[1]}{n}:test_track_{n}.bin")(next(given)), text)
            raise RuntimeError(fixed) from failure

    tracks.extract_tracks = extract_tracks

    # A moved image track's per-event report is named after its job too, as the frame audit's is
    # ("10_Source2_t5_bitmap_timing.txt"): without the job, every job of a batch writes over the one before.
    from vsg_core.orchestrator.steps import subtitles_step

    write_detail = subtitles_step._write_bitmap_timing_detail

    def write_detail_named_after_the_job(audit_key, result, ctx, runner):
        source1 = ctx.sources.get("Source 1") if ctx.sources else None
        job = Path(str(source1)).stem + "_" if source1 else ""
        return write_detail(job + audit_key.replace(" ", ""), result, ctx, runner)

    subtitles_step._write_bitmap_timing_detail = write_detail_named_after_the_job

    from vsg_core.audio_processing import ogg_opus

    read = ogg_opus.read_ogg_opus

    def read_sound_ogg(path):
        data = Path(path).read_bytes()
        pos, serial, expected, open_packet = 0, None, None, False
        while pos < len(data):
            # (where the reader itself stops, it is left to say so)
            if data[pos:pos + 4] != b"OggS" or pos + 18 > len(data):
                break
            page_serial = struct.unpack_from("<I", data, pos + 14)[0]
            if serial is not None and page_serial != serial:
                break
            serial = page_serial
            if pos + 26 >= len(data):
                break
            nseg = data[pos + 26]
            lacing = data[pos + 27:pos + 27 + nseg]
            end = pos + 27 + nseg + sum(lacing)
            if len(lacing) < nseg or end > len(data):
                raise ogg_opus.OggOpusError(f"Ogg file ends inside the page at byte {pos}")
            page = bytearray(data[pos:end])
            stored, sequence = struct.unpack_from("<I", page, 22)[0], struct.unpack_from("<I", page, 18)[0]
            page[22:26] = bytes(4)
            if ogg_opus.ogg_crc(bytes(page)) != stored:
                raise ogg_opus.OggOpusError(f"Ogg page at byte {pos} has a wrong checksum")
            if expected is not None and sequence != expected:
                raise ogg_opus.OggOpusError(f"Ogg page {sequence} comes where page {expected} should (a page is missing or out of order)")
            expected = (sequence + 1) & 0xFFFFFFFF
            if bool(page[5] & 1) != open_packet:
                raise ogg_opus.OggOpusError(f"Ogg page at byte {pos} does not go on where the page before it stopped")
            open_packet = bool(lacing) and lacing[-1] == 255
            pos = end
        return read(path)

    ogg_opus.read_ogg_opus = read_sound_ogg
    # (the two that took the reader by name: the cut in a track's own codec, and the final audit's check of it)
    from vsg_core.audio_processing import passthrough
    from vsg_core.postprocess.auditors import audio_passthrough

    passthrough.read_ogg_opus = audio_passthrough.read_ogg_opus = read_sound_ogg

    # a made track's end check kept apart from the track it was made from
    from vsg_core.subtitles import track_processor

    class Results(dict):
        made = False  # (the row being worked on is a made one: its key is set apart)

        def __setitem__(self, key, value):
            super().__setitem__(f"{key}_gen" if Results.made else key, value)

    process = track_processor.process_subtitle_track

    def process_subtitle_track(*args, **kwargs):
        ctx, item = kwargs["ctx"], kwargs["item"]
        if not isinstance(ctx.subtitle_duration_audit_results, Results):
            ctx.subtitle_duration_audit_results = Results(ctx.subtitle_duration_audit_results)
        Results.made = bool(getattr(item, "is_generated", False))
        try:
            return process(*args, **kwargs)
        finally:
            Results.made = False

    track_processor.process_subtitle_track = process_subtitle_track


# the checks of the final audit that need ffprobe's answer for the output (FinalAuditor.run's table), in its order
NEEDS_FFPROBE = ["Video Core Metadata (HDR, 3D, Color)", "Dolby Vision Metadata", "Object-Based Audio (Atmos/DTS:X)",
                 "Codec Integrity", "Audio Channel Layouts", "Audio Quality Parameters", "Audio Duration vs Video",
                 "Rescaled Subtitles vs Black Bars"]


def apply_audit() -> None:
    from vsg_core.postprocess import final_auditor
    from vsg_core.postprocess.auditors.issue import AuditIssue

    run = final_auditor.FinalAuditor.run

    def run_saying_what_was_not_made(self, *args, **kwargs):
        # (the last check of the table, Attachments, always runs: the warning comes after it, where the native audit
        # writes it, and its issue is among the audit's)
        last = final_auditor.AttachmentsAuditor

        class Last(last):
            def run(self, final_mkv_path, final_mkvmerge_data, final_ffprobe_data=None):
                found = super().run(final_mkv_path, final_mkvmerge_data, final_ffprobe_data)
                if not final_ffprobe_data:
                    message = (f"ffprobe could not read the output: {len(NEEDS_FFPROBE)} check(s) were not made "
                               f"({'; '.join(NEEDS_FFPROBE)})")
                    self.log(f"[WARNING] {message}")
                    self.issues.append(AuditIssue(auditor="FinalAuditor", severity="warning", message=message))
                return found

        Last.__name__ = Last.__qualname__ = last.__name__  # (an issue is named after its check's class)
        final_auditor.AttachmentsAuditor = Last
        try:
            return run(self, *args, **kwargs)
        finally:
            final_auditor.AttachmentsAuditor = last

    final_auditor.FinalAuditor.run = run_saying_what_was_not_made
