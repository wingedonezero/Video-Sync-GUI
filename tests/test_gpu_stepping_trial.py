"""The trial track of a stepping correction, through `vsg stepping trial`:
the source's audio with the cuts' edits made, written as a FLAC by our
ffmpeg, correlated against Source 1 by the worker, and the verdict.

The audio is made here: twenty seconds of noise at 48 kHz, and a source that
has it 100 ms later for its first ten seconds and 50 ms later after that.
With the right cut the trial track is Source 1's audio but for the 50 ms the
source does not have, and every window matches at no delay; with the second
delay given wrong, half the windows are 100 ms off and the correction is
turned down.

Needs the worker and a usable GPU; skipped without them."""

import json
import subprocess
import sys
import wave
from array import array

import pytest

from helpers import FFPROBE, ROOT, vsg
from test_gpu_correlate import needs_gpu

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

RATE = 48000
FAST = ("--set", "analysis.dense_window_s=2.0", "--set", "analysis.dense_hop_s=0.5")
DATA_UNREADABLE = 750


def write_wav(path, samples: list[int]) -> None:
    data = array("h", samples)
    if sys.byteorder == "big":
        data.byteswap()
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(data.tobytes())


@pytest.fixture(scope="module")
def made(tmp_path_factory):
    folder = tmp_path_factory.mktemp("stepping_trial")
    base = gpu_signals.noise("stepping trial", 20 * RATE)
    write_wav(folder / "source1.wav", base)
    write_wav(folder / "source2.wav", gpu_signals.shifted(base, 4800)[: 10 * RATE] + gpu_signals.shifted(base, 2400)[10 * RATE:])
    groups = [(-100.0, 1.0, 8.0), (-50.0, 11.0, 18.0)]
    (folder / "data.json").write_text(json.dumps({
        "source_key": "Source 2", "track_id": 0, "windows": [], "noise_points": [],
        "clusters": [{"cluster_id": i, "mean_delay_ms": delay, "std_delay_ms": 0.0, "chunk_count": 0, "chunk_numbers": [], "raw_delays": [],
                      "time_range": [start, end], "mean_match_pct": 100.0, "min_match_pct": 100.0} for i, (delay, start, end) in enumerate(groups)]}),
        encoding="utf-8")
    (folder / "right.json").write_text(json.dumps({"cuts": [{"src2_time_s": 10.0, "delay_after_ms": -50.0}]}), encoding="utf-8")
    (folder / "wrong.json").write_text(json.dumps({"cuts": [{"src2_time_s": 10.0, "delay_after_ms": 50.0}]}), encoding="utf-8")
    return folder


def texts(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


@needs_gpu
def test_a_right_correction_passes_and_a_wrong_one_does_not(config, made, tmp_path):
    folder = made
    data, one, two = str(folder / "data.json"), str(folder / "source1.wav"), str(folder / "source2.wav")
    kept = tmp_path / "trial.flac"
    run = vsg(config, *FAST, "--keep", str(kept), "stepping", "trial", data, str(folder / "right.json"), one, two)
    assert run.status == "ok", run.events
    event = run.one("stepping_trial")
    assert (event["passed"], event["reason"], event["median_delay"], event["std_dev"]) == (True, "", 0.0, 0.0)
    assert event["accepted"] == event["total"] >= 20 and (event["qa_threshold"], event["qa_min_accepted_pct"]) == (85.0, 90.0)
    assert [(s["start_s"], s["delay_raw"]) for s in event["segments"]] == [(0.0, -100.0), (10.0, -50.0)]
    # the trial track: 100 ms cut from the start, 50 ms of silence put in at 10 s; a FLAC of one channel
    assert event["samples"] == 20 * RATE - 4800 + 2400 and event["sample_rate"] == RATE and event["track"] == str(kept)
    probed = json.loads(subprocess.run([str(FFPROBE), "-v", "error", "-show_entries", "stream=codec_name,channels,sample_rate,duration_ts", "-of", "json",
                                        str(kept)], capture_output=True, text=True, check=True).stdout)["streams"][0]
    assert (probed["codec_name"], probed["channels"], probed["sample_rate"], probed["duration_ts"]) == ("flac", 1, "48000", 20 * RATE - 2400)
    said = texts(run)
    for line in ("  [Assembly] QA track from 2 segment(s) -> trial.flac", "    Start: delay -100.000000 ms -> cut 4800 samples",
                 "    At 10.000s: insert 50.000ms (2400 samples) silence", "  [Assembly] ✓ trial.flac",
                 "  [QA] Running dense correlation on corrected audio...", f"  [QA] PASSED - median=0.0ms, std=0.0ms, {event['accepted']} windows"):
        assert line in said, line
    assert not (kept.parent / (kept.name + ".s32")).exists()

    # the second delay given the wrong way: from 10 s on the trial track is 100 ms off
    run = vsg(config, *FAST, "stepping", "trial", data, str(folder / "wrong.json"), one, two)
    assert run.status == "failed"
    event = run.one("stepping_trial")
    assert event["passed"] is False and event["reason"] in ("median_mismatch", "unstable") and event["track"] is None
    assert event["accepted"] == event["total"] and event["std_dev"] > 15.0
    assert any(line.startswith("  [QA] FAILED: ") for line in texts(run))

    # limits of one's own: with a match of 100.5 % asked for no window counts
    run = vsg(config, *FAST, "stepping", "trial", data, str(folder / "right.json"), one, two, "100.5", "50")
    event = run.one("stepping_trial")
    assert run.status == "failed" and (event["reason"], event["accepted"], event["qa_threshold"], event["qa_min_accepted_pct"]) == (
        "insufficient_accepted", 0, 100.5, 50.0)


def test_what_the_trial_cannot_use(config, made):
    folder = made
    one, two = str(folder / "source1.wav"), str(folder / "source2.wav")
    run = vsg(config, "stepping", "trial", str(folder / "not there.json"), str(folder / "right.json"), one, two)
    assert run.status == "failed" and len(run.log(DATA_UNREADABLE)) == 1
    # a cut longer than its piece: no edits, no trial
    (folder / "long.json").write_text(json.dumps({"cuts": [{"src2_time_s": 5.0, "delay_after_ms": -9000.0}, {"src2_time_s": 6.0, "delay_after_ms": 0.0}]}),
                                      encoding="utf-8")
    run = vsg(config, "stepping", "trial", str(folder / "data.json"), str(folder / "long.json"), one, two)
    assert run.status == "failed" and len(run.log(752)) == 1 and not run.of("stepping_trial")
    assert any(line.startswith("  [Assembly] ERROR: segment at 5.000s is shorter than the ") for line in texts(run))
