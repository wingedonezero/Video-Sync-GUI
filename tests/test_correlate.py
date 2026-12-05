"""`vsg correlate`: the whole measurement of one audio track against another,
through the engine: decode, filter, the windows, the GPU worker with the
audio in shared memory, the delay chosen.

The audio is made here: noise, and the same noise moved by a known number of
samples, as two WAV files. What the worker measures is compared with the
Python app elsewhere (test_gpu_correlate.py, and whole runs on real files
outside the suite); here the answer is known because the shift is.

Tests that reach the GPU are skipped without one."""

import hashlib
import sys
import wave
from array import array

import pytest

from helpers import ROOT, vsg
from test_gpu_correlate import needs_gpu

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

RATE = 48000
FAST = ("--set", "analysis.dense_window_s=2.0", "--set", "analysis.dense_hop_s=0.5")  # 17 windows in 10 s
NO_SELECTION = 700  # message number (src/base/msg.h)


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
def pair(tmp_path_factory):
    """Ten seconds of noise, and the same with its sound 4,800 samples (100 ms) later."""
    folder = tmp_path_factory.mktemp("correlate")
    base = gpu_signals.noise("correlate", 10 * RATE)
    write_wav(folder / "first.wav", base)
    write_wav(folder / "later.wav", gpu_signals.shifted(base, 4800))
    write_wav(folder / "earlier.wav", gpu_signals.shifted(base, -1234))
    write_wav(folder / "silent.wav", [0] * (10 * RATE))
    # 100 ms later for its first five seconds, 50 ms later after that
    # sound with things happening in it: bursts of the noise at uneven places, and the same ten slices of 512
    # samples (106.67 ms) later
    events, at = [0] * (10 * RATE), 3000
    while at < 470000:
        pick = hashlib.sha256(str(at).encode()).digest()
        length = 2000 + int.from_bytes(pick[:2], "little") % 6000
        events[at:at + length] = base[at:at + length]
        at += length + 4000 + int.from_bytes(pick[2:4], "little") % 30000
    write_wav(folder / "events.wav", events)
    write_wav(folder / "events_later.wav", gpu_signals.shifted(events, 5120))
    write_wav(folder / "stepped.wav", gpu_signals.shifted(base, 4800)[: 5 * RATE] + gpu_signals.shifted(base, 2400)[5 * RATE:])
    return folder


@needs_gpu
def test_the_known_shift_is_found(config, pair):
    run = vsg(config, *FAST, "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    assert run.code == 0 and run.status == "ok", run.events[-3:]
    found = run.one("correlation")
    assert found["ref"] == {"path": str(pair / "first.wav"), "stream": 0, "samples": 480000}
    assert found["tgt"]["samples"] == 480000 and found["rate"] == RATE and found["device"] == "cuda"
    assert (found["window_samples"], found["hop_samples"], found["scan_start"], found["scan_end"]) == (96000, 24000, 0, 480000)
    assert found["total_windows"] == 17 and found["silent_windows"] == 0
    # sound that comes 100 ms later has to be moved 100 ms earlier
    assert found["delay"] == {"rounded_ms": -100, "raw_ms": -100.0, "method": "mode", "accepted_windows": 17, "total_windows": 17}
    assert [m["name"] for m in found["methods"]] == ["Phase Correlation (GCC-PHAT)"]
    windows = found["methods"][0]["windows"]
    assert [w[0] for w in windows] == [1.0 + 0.5 * i for i in range(17)]  # each window's middle
    assert all(w[1:] == [-100, -100.0, 100.0, True] for w in windows)
    texts = [e["text"] for e in run.of("log")]
    assert "Applying Dialogue Band-Pass filter..." in texts and "[Dense Correlation] Phase Correlation (GCC-PHAT)" in texts
    assert "  Window: 2.0s, Hop: 0.5s, Range: 0%-100% (0.0s - 10.0s)" in texts and "  Total windows: 17" in texts
    assert any(t.startswith("  Done: 17 active + 0 silence = 17 windows in ") for t in texts)
    assert any(e["event"] == "progress" and e["task"] == "correlate" for e in run.events)
    # the summary of the pass, what kind of result it is, and how steady
    assert "  CORRELATION SUMMARY — Phase Correlation (GCC-PHAT)" in texts
    assert "  Result:      ⚠ LOW DATA (only 17 accepted windows)" in texts and "  Agreement:   100.0% at -100ms (17/17 windows)" in texts
    # (no video in a WAV file, and mkvmerge names no Matroska codec for its track: "unknown", as in the Python app)
    assert found["diagnosis"] == {"kind": "UNIFORM", "ref_framerate": 0.0, "tgt_codec_id": "unknown"}
    assert "[DBSCAN] eps=20ms, min_samples=2 (1.5% of 17 windows)" in texts
    assert "[DriftDiagnosis] Codec: unknown (lossless=False). Using R²>0.90, slope>0.7 ms/s." in texts
    assert found["stability"] == {"source": "Source 2", "variance_detected": False, "chunk_count": 17, "max_variance_ms": 0.0,
                                  "std_dev_ms": 0.0, "mean_delay_ms": -100.0, "min_delay_ms": -100.0, "max_delay_ms": -100.0,
                                  "outlier_count": 0, "outliers": [], "cluster_count": 1, "is_stepping": False}
    assert "[Sync Stability] Source 2: OK - consistent results (variance: 0.0000ms)" in texts


@needs_gpu
def test_several_methods_the_peak_fit_and_the_other_direction(config, pair):
    run = vsg(config, *FAST, "--set", "analysis.multi_correlation_enabled=true", "--set", "analysis.audio_peak_fit=true",
              "--set", "analysis.filtering_method=None", "--set", "analysis.delay_selection_mode=Average", "--role", "Source 3",
              "correlate", str(pair / "first.wav"), str(pair / "earlier.wav"))
    assert run.status == "ok"
    found = run.one("correlation")
    assert [m["name"] for m in found["methods"]] == ["Standard Correlation (SCC)", "Phase Correlation (GCC-PHAT)"]
    assert all(len(m["windows"]) == 17 for m in found["methods"])
    # 1,234 samples earlier is 25.708 ms; the delay is chosen from the first method's windows
    assert found["delay"]["rounded_ms"] == 26 and abs(found["delay"]["raw_ms"] - 1234 / 48) < 1e-3
    assert found["delay"]["method"] == "average" and found["delay_mode"] == "Average"
    assert all(w[1] == 26 and w[4] for m in found["methods"] for w in m["windows"])
    # (the peak fit puts SCC's delays a hair off the whole sample the phase method gives, so the two means differ)
    means = [sum(w[2] for w in m["windows"]) / 17 for m in found["methods"]]
    assert found["delay"]["raw_ms"] == means[0] != means[1] == 1234 / 48
    texts = [e["text"] for e in run.of("log")]
    assert "\n[MULTI-CORRELATION] Running 2 methods (dense sliding window)" in texts
    assert "[MULTI-CORRELATION] Using 'Standard Correlation (SCC)' results for delay calculation" in texts
    assert any(t.startswith("Source 3 delay determined: +26ms") for t in texts)
    assert not any("Applying" in t for t in texts)


@needs_gpu
def test_each_window_is_measured_where_it_is(config, pair):
    run = vsg(config, *FAST, "correlate", str(pair / "first.wav"), str(pair / "stepped.wav"))
    assert run.status == "ok"
    found = run.one("correlation")
    # the eight windows of the first half, then the nine that reach into the second
    assert [w[1] for w in found["methods"][0]["windows"]] == [-100] * 8 + [-50] * 9
    assert found["delay"] == {"rounded_ms": -50, "raw_ms": -50.0, "method": "mode", "accepted_windows": 17, "total_windows": 17}
    # two groups of delays are seen, but each lasts 5 s where 20 are asked for: taken as one delay
    texts = [e["text"] for e in run.of("log")]
    assert "\n  Cluster Analysis (2 groups, 0 noise points):" in texts
    assert "    -100.0ms → -50.0ms between 0:04 and 0:05" in texts
    assert "[Stepping Detection] Found 2 timing clusters" in texts
    assert "[Stepping Rejected] 2/2 clusters failed validation in 'full' mode." in texts
    assert found["diagnosis"]["kind"] == "UNIFORM"
    assert found["stability"]["variance_detected"] and found["stability"]["max_variance_ms"] == 50.0
    assert found["stability"]["outlier_count"] == 17 and len(found["stability"]["outliers"]) == 10
    assert "[Sync Stability] Source 2: Variance detected!" in texts


@needs_gpu
def test_a_stepped_track_is_diagnosed(config, pair):
    """With groups allowed to be as short as these, the same pair is a stepped track."""
    run = vsg(config, *FAST, "--set", "analysis.stepping_quality_mode=custom", "--set", "analysis.stepping_min_cluster_duration_s=1.0",
              "correlate", str(pair / "first.wav"), str(pair / "stepped.wav"))
    assert run.status == "ok"
    found = run.one("correlation")
    diagnosis = found["diagnosis"]
    assert diagnosis["kind"] == "STEPPING" and diagnosis["cluster_count"] == 2 and diagnosis["noise_points"] == 0
    assert [(c["mean_delay_ms"], c["windows"], c["time_start"], c["time_end"]) for c in diagnosis["clusters"]] == [
        (-100.0, 8, 1.0, 4.5), (-50.0, 9, 5.0, 9.0)]
    assert diagnosis["valid_clusters"] == [0, 1] and diagnosis["invalid_clusters"] == []
    assert diagnosis["correction_mode"] == "full" and diagnosis["fallback_mode"] is None
    texts = [e["text"] for e in run.of("log")]
    assert "[Stepping Accepted] All 2 clusters passed validation." in texts
    assert "  Cluster 1: delay=-100±0.0ms, chunks 1-8 (@1.0s - @4.5s), match=100.0% (min=100.0%)" in texts
    # each group is steady in itself
    assert found["stability"] == {"source": "Source 2", "variance_detected": False, "chunk_count": 17, "max_variance_ms": 0.0,
                                  "outlier_count": 0, "outliers": [], "cluster_count": 2, "is_stepping": True, "cluster_issues": []}
    assert "[Sync Stability] Source 2: OK - clusters internally consistent" in texts


@needs_gpu
def test_a_stepped_analysis_is_kept_for_stepping(config, pair, tmp_path):
    """--stepping-data: every window's result and the groups go into a file (the one a job keeps in its work
    folder), which `stepping` reads: one stretch in which the delay changes, and the edits for a cut in it."""
    import json

    kept = tmp_path / "kept.json"
    stepped = ("--set", "analysis.stepping_quality_mode=custom", "--set", "analysis.stepping_min_cluster_duration_s=1.0")
    run = vsg(config, *FAST, *stepped, "--stepping-data", str(kept), "--role", "Source 3", "--tgt-track", "0", "correlate",
              str(pair / "first.wav"), str(pair / "stepped.wav"))
    assert run.status == "ok"
    assert f"[Stepping] Dense analysis data saved to {kept}" in [e["text"] for e in run.of("log")]
    data = json.loads(kept.read_text(encoding="utf-8"))
    assert list(data) == ["source_key", "track_id", "windows", "clusters", "noise_points"]
    assert (data["source_key"], data["track_id"], len(data["windows"]), data["noise_points"]) == ("Source 3", 0, 17, [])
    # (the command's own record of a window: its place, the delay, the delay as measured, the match, accepted)
    results = run.one("correlation")["methods"][0]["windows"]
    assert [[w["start_s"], w["delay_ms"], w["raw_delay_ms"], w["match_pct"], w["accepted"]] for w in data["windows"]] == results
    assert [(c["cluster_id"], c["mean_delay_ms"], c["chunk_count"], c["time_range"]) for c in data["clusters"]] == [
        (0, -100.0, 8, [1.0, 4.5]), (1, -50.0, 9, [5.0, 9.0])]
    assert kept.read_text(encoding="utf-8").startswith('{\n  "source_key": "Source 3",\n  "track_id": 0,\n  "windows": [\n    {\n')

    zones = vsg(config, "stepping", "zones", str(kept)).one("stepping_zones")
    assert zones["zones"] == [{"ref_start_s": 4.5, "ref_end_s": 5.0, "delay_before_ms": -100.0, "delay_after_ms": -50.0,
                               "correction_ms": 50.0}]
    (tmp_path / "cuts.json").write_text(json.dumps({"cuts": [{"src2_time_s": 5.0, "delay_after_ms": -50.0}]}), encoding="utf-8")
    edits = vsg(config, "stepping", "edits", str(kept), str(tmp_path / "cuts.json"), "48000").one("stepping_edits")
    assert edits["plan"] == "T4800-240000 S2400 T240000-"

    # a pair whose delay is one number: nothing is kept, and that is said
    run = vsg(config, *FAST, "--stepping-data", str(tmp_path / "none.json"), "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    assert run.status == "ok" and not (tmp_path / "none.json").exists()
    assert any("do not come in steps" in e["text"] for e in run.of("log"))
    # a file that cannot be written
    run = vsg(config, *FAST, *stepped, "--stepping-data", str(tmp_path / "no folder" / "kept.json"), "correlate",
              str(pair / "first.wav"), str(pair / "stepped.wav"))
    assert run.status == "failed" and len(run.log(751)) == 1


@needs_gpu
def test_the_video_frame_rate_and_the_codec_reach_the_diagnosis(config, sample_mkv):
    """A file with video and AC-3 audio against itself: too short for a delay
    to be chosen (one window), but what the diagnosis is given shows."""
    run = vsg(config, "--set", "analysis.dense_window_s=2.0", "correlate", str(sample_mkv), str(sample_mkv))
    found = run.one("correlation")
    assert run.status == "failed" and found["delay"] is None and found["stability"] is None
    assert found["diagnosis"] == {"kind": "UNIFORM", "ref_framerate": 24000 / 1001, "tgt_codec_id": "A_AC3"}


def test_silence_needs_no_gpu_and_gives_no_delay(config, pair):
    """Every window is skipped, so the worker is never started; with nothing
    measured no delay can be chosen and the command fails."""
    run = vsg(config, *FAST, "correlate", str(pair / "first.wav"), str(pair / "silent.wav"))
    assert run.code == 1 and run.status == "failed"
    found = run.one("correlation")
    assert found["total_windows"] == 17 and found["silent_windows"] == 17 and found["device"] == "" and found["delay"] is None
    assert found["methods"] == [{"name": "Phase Correlation (GCC-PHAT)", "windows": []}]
    assert found["diagnosis"]["kind"] == "UNIFORM" and found["stability"] is None
    assert "\n  [Summary] Phase Correlation (GCC-PHAT): NO ACCEPTED WINDOWS (all 0 rejected)" in [e["text"] for e in run.of("log")]
    assert "  Done: 0 active + 17 silence = 17 windows in " in " | ".join(e["text"] for e in run.of("log"))
    assert len(run.log(NO_SELECTION)) >= 1


@needs_gpu
def test_all_six_methods(config, pair):
    every = [arg for name in ("scc", "gcc_phat", "onset", "gcc_scot", "gcc_whiten", "spectrogram")
             for arg in ("--set", f"analysis.multi_corr_{name}=true")]
    run = vsg(config, *FAST, "--set", "analysis.multi_correlation_enabled=true", *every, "correlate", str(pair / "events.wav"),
              str(pair / "events_later.wav"))
    assert run.status == "ok", run.events[-3:]
    found = run.one("correlation")
    assert [m["name"] for m in found["methods"]] == [
        "Standard Correlation (SCC)", "Phase Correlation (GCC-PHAT)", "Onset Detection", "GCC-SCOT", "Whitened Cross-Correlation",
        "Spectrogram Correlation"]
    # every method finds the ten slices in every window
    for method in found["methods"]:
        assert [w[1:3] for w in method["windows"]] == [[-107, -5120 / 48]] * 17, method["name"]
        assert all(w[4] for w in method["windows"])
    assert found["delay"]["rounded_ms"] == -107 and found["silent_windows"] == 0
    texts = [e["text"] for e in run.of("log")]
    assert "\n[MULTI-CORRELATION] Running 6 methods (dense sliding window)" in texts
    assert sum(" median | std=" in t for t in texts) == 6


@needs_gpu
def test_a_single_feature_method_by_its_setting(config, pair):
    for name in ("Onset Detection", "Spectrogram Correlation", "GCC-SCOT", "Whitened Cross-Correlation"):
        run = vsg(config, *FAST, "--set", f"analysis.correlation_method={name}", "correlate", str(pair / "events.wav"),
                  str(pair / "events_later.wav"))
        found = run.one("correlation")
        assert run.status == "ok" and [m["name"] for m in found["methods"]] == [name]
        assert found["delay"]["rounded_ms"] == -107 and f"[Dense Correlation] {name}" in [e["text"] for e in run.of("log")]


def test_what_cannot_be_decoded_fails(config, pair, tmp_path):
    assert vsg(config, "correlate", str(pair / "first.wav"), str(tmp_path / "missing.wav")).status == "failed"
    assert vsg(config, "--tgt-track", "3", "correlate", str(pair / "first.wav"), str(pair / "later.wav")).status == "failed"


def test_usage(config, pair):
    import subprocess

    from helpers import VSG

    for args in (["correlate", "one.wav"], ["--ref-track", "x", "correlate", "a", "b"], ["--tgt-track", "-1", "correlate", "a", "b"]):
        done = subprocess.run([str(VSG), "--config", str(config), *args], capture_output=True, text=True, timeout=60)
        assert done.returncode == 2, args
