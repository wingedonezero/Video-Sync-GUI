"""Where a stepped source's delay really changes, through `vsg stepping seams` (src/stepping/seam.h).

The audio is made here: twenty seconds of noise, and a source that has it 100 ms later for its first ten seconds
and 50 ms later after that. With sound right across the change the seam is that place to within the 10 ms a look
takes; with a silence there the seam is the silence, since quiet audio fits either delay."""

import json
import sys

import pytest

from helpers import ROOT, vsg
from test_gpu_stepping_trial import RATE, write_wav

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402


def made(folder, quiet: bool):
    base = gpu_signals.noise("stepping seams", 20 * RATE)
    if quiet:  # Source 1 is silent from 9.5 s to 10.0 s
        base[int(9.5 * RATE):10 * RATE] = [0] * (RATE // 2)
    write_wav(folder / "source1.wav", base)
    write_wav(folder / "source2.wav", gpu_signals.shifted(base, 4800)[: 10 * RATE] + gpu_signals.shifted(base, 2400)[10 * RATE:])
    (folder / "data.json").write_text(json.dumps({
        "source_key": "Source 2", "track_id": 0, "windows": [], "noise_points": [],
        "clusters": [{"cluster_id": i, "mean_delay_ms": delay, "std_delay_ms": 0.0, "chunk_count": 0, "chunk_numbers": [], "raw_delays": [],
                      "time_range": [start, end], "mean_match_pct": 100.0, "min_match_pct": 100.0}
                     for i, (delay, start, end) in enumerate([(-100.0, 1.0, 8.0), (-50.0, 11.0, 18.0)])]}), encoding="utf-8")
    run = vsg(folder / "vsg.toml", "stepping", "seams", str(folder / "data.json"), str(folder / "source1.wav"), str(folder / "source2.wav"))
    assert run.code == 0, run.stderr
    seams = run.one("stepping_seams")["seams"]
    assert len(seams) == 1 and seams[0]["found"] and seams[0]["stray"] == 0
    return seams[0]


def test_the_seam_is_the_place_the_delay_changes(tmp_path):
    seam = made(tmp_path, quiet=False)
    assert (seam["delay_before_ms"], seam["delay_after_ms"]) == (-100.0, -50.0)
    # the source changes at its 10.0 s: sure of "before" up to there and of "after" from there, a look's length apart at most
    assert seam["before_end_s"] == pytest.approx(10.0, abs=0.011) and seam["after_start_s"] == pytest.approx(10.0, abs=0.011)


def test_a_silence_at_the_change_is_the_seam(tmp_path):
    seam = made(tmp_path, quiet=True)
    # Source 1's silence lies in the source at 9.6 s to 10.0 s (100 ms later), and on at 10.0 s to 10.05 s (50 ms later)
    assert seam["before_end_s"] == pytest.approx(9.6, abs=0.011) and seam["after_start_s"] == pytest.approx(10.05, abs=0.011)
    # all that lies between is quiet
    assert seam["quiet_ms"] == pytest.approx((seam["after_start_s"] - seam["before_end_s"]) * 1000, abs=1) and seam["quiet_ms"] > 420
