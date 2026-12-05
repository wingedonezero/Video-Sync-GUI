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
"""

import copy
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
