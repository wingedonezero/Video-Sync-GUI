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


def test_silence_needs_no_gpu_and_gives_no_delay(config, pair):
    """Every window is skipped, so the worker is never started; with nothing
    measured no delay can be chosen and the command fails."""
    run = vsg(config, *FAST, "correlate", str(pair / "first.wav"), str(pair / "silent.wav"))
    assert run.code == 1 and run.status == "failed"
    found = run.one("correlation")
    assert found["total_windows"] == 17 and found["silent_windows"] == 17 and found["device"] == "" and found["delay"] is None
    assert found["methods"] == [{"name": "Phase Correlation (GCC-PHAT)", "windows": []}]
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
