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
"""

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
