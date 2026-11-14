"""Writes tests/data/dense.json: the Python app's correlation run over a file
(vsg_core/analysis/correlation/dense.py, dense_runner.py, run.py) without its
GPU part, for src/analysis/dense.h; and numpy's sums and statistics for
src/base/npmath.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_dense.py

No GPU is used. The correlation methods' find_delay is replaced by one that
hands out scripted values (the case records them), the clock by a scripted
one, and the summary at the end of a pass (the next piece of the port) by
nothing. Everything else is the Python app's own code: the window schedule,
the silence check, the rounding, what is accepted, every log line.

Numbers that must be exact are the hex of their 8 bytes (4 for a 32-bit one).

Ops:
  np       numpy on a list of values: mean, median and std of the 64-bit
           values, the sum of the same values as 32-bit ones
  level    one window at a threshold. "rms" is numpy's sqrt(mean(s * s)) of
           the 32-bit samples. Is it silent: "python" is the Python app's
           answer, "out" the answer by the exact rule the native code uses
           (the log of the same 32-bit rms taken exactly, mpmath). They
           differ only on windows within a few millionths of the threshold,
           where numpy's 32-bit log10 is not exact
  job      run_correlation_job: the log, the chosen method, the results

A signal of a job is described, not stored: "n" samples, sample i is
level * (h - 512) / 512 with h = ((i * 2654435761 + seed) >> 7) % 1024, and
"ranges" [first, end, level] give stretches another level (0 for silence).
"""

from __future__ import annotations

import json
import random
import struct
import sys
import warnings
from pathlib import Path

import mpmath
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.analysis.correlation import dense, dense_runner, gpu_backend  # noqa: E402
from vsg_core.analysis.correlation.methods import (  # noqa: E402
    GccPhat, GccScot, GccWhiten, OnsetDetection, Scc, SpectrogramCorrelation)
from vsg_core.models.settings import AppSettings  # noqa: E402

mpmath.mp.prec = 300
METHODS = [Scc, GccPhat, OnsetDetection, GccScot, GccWhiten, SpectrogramCorrelation]
FLAGS = ["multi_corr_scc", "multi_corr_gcc_phat", "multi_corr_onset", "multi_corr_gcc_scot", "multi_corr_gcc_whiten",
         "multi_corr_spectrogram"]


def bits(x: float) -> str:
    return struct.pack(">d", float(x)).hex()


def bits32(x) -> str:
    return struct.pack(">f", np.float32(x)).hex()


# ---------------------------------------------------------------- numpy

def numpy_cases(rng: random.Random) -> list[dict]:
    cases = []
    lists = [[], [0.0], [-0.0], [1.5], [1.0, 2.0], [3.0, 1.0, 2.0], [1e308, 1e308], [1.0, float("nan"), 2.0],
             [float("inf"), 1.0], [0.1] * 7, [0.1] * 8, [0.1] * 9, [0.1] * 128, [0.1] * 129, [0.1] * 1000]
    for _ in range(75):
        n = rng.choice([1, 2, 3, 5, 7, 8, 9, 15, 16, 17, 64, 127, 128, 129, 130, 255, 256, 257, 300, 1000, 1337])
        kind = rng.choice(["delays", "wide", "mixed"])
        if kind == "delays":
            values = [rng.gauss(-1001.4, 0.3) for _ in range(n)]
        elif kind == "wide":
            values = [rng.uniform(-1e6, 1e6) for _ in range(n)]
        else:
            values = [rng.choice([rng.uniform(-2000, 2000), rng.uniform(-1, 1) * 1e12, rng.uniform(-1, 1) * 1e-9]) for _ in range(n)]
        lists.append(values)
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        for values in lists:
            a = np.array(values, dtype=np.float64)
            def number(v):  # which of the many "not a number" values it is does not matter
                return "nan" if np.isnan(v) else bits(v)

            cases.append({"op": "np", "in": [bits(v) for v in values], "out": {
                "mean": number(np.mean(a)), "median": number(np.median(a)), "std": number(np.std(a)),
                "sum32": bits32(np.sum(a.astype(np.float32)))}})
    return cases


# ---------------------------------------------------------------- silence

def samples_of(spec: dict) -> np.ndarray:
    if "const" in spec:
        return np.full(spec["n"], struct.unpack(">f", bytes.fromhex(spec["const"]))[0], dtype=np.float32)
    if "bytes" in spec:
        return np.frombuffer(bytes.fromhex(spec["bytes"]), dtype="<f4").copy()
    return signal(spec)


def signal(spec: dict) -> np.ndarray:
    i = np.arange(spec["n"], dtype=np.int64)
    h = (((i * 2654435761 + spec["seed"]) >> 7) % 1024 - 512).astype(np.float64)
    x = struct.unpack(">d", bytes.fromhex(spec["level"]))[0] * h / 512.0
    for first, end, level in spec["ranges"]:
        x[first:end] = struct.unpack(">d", bytes.fromhex(level))[0] * h[first:end] / 512.0
    return x.astype(np.float32)


def exact_silent(s: np.ndarray, threshold: float) -> bool:
    """The native rule: -120 below an rms of 1e-12 (compared in 32 bits, as
    numpy does), else 20 times the exact log10 of the 32-bit rms, as a
    64-bit value."""
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        rms = np.sqrt(np.mean(s * s))
    if rms < np.float32(1e-12):
        return -120.0 < threshold
    if np.isnan(rms) or np.isinf(rms):
        return False
    return 20.0 * float(mpmath.log10(mpmath.mpf(float(rms)))) < threshold


def silence_cases(rng: random.Random) -> list[dict]:
    specs: list[tuple[dict, float]] = []
    edge = np.float32(0.001)
    for n in (1, 7, 8, 100, 129, 1000):
        v = edge
        for _ in range(40):
            v = np.nextafter(v, np.float32(0))
        for _ in range(81):  # 40 values each side of 0.001: the level crosses -60 dB among them
            specs.append(({"const": bits32(v), "n": n}, -60.0))
            v = np.nextafter(v, np.float32(1))
    for threshold in (-60.0, -55.3, -40.0, -20.5, -90.0):
        at = 10 ** (threshold / 20)
        for _ in range(60):
            n = rng.choice([1, 2, 5, 16, 33, 64])
            level = at * rng.choice([1.0, 1.0, 1.0, 0.5, 2.0, 1.0001, 0.9999]) * rng.uniform(0.999999, 1.000001)
            s = np.array([level * rng.choice([-1, 1]) for _ in range(n)], dtype=np.float32)
            specs.append(({"bytes": s.astype("<f4").tobytes().hex()}, threshold))
        for _ in range(25):
            n = rng.choice([3, 8, 31, 64])
            s = np.array([rng.gauss(0, at * rng.uniform(0.3, 3)) for _ in range(n)], dtype=np.float32)
            specs.append(({"bytes": s.astype("<f4").tobytes().hex()}, threshold))
    # nothing at all, almost nothing (the -120 rule), and thresholds on both sides of -120
    for value in (0.0, 1e-13, 9.9e-13, 1e-12, 1.1e-12, 1e-11, 1e-7):
        for threshold in (-60.0, -119.0, -120.0, -121.0, -130.0, -250.0):
            specs.append(({"const": bits32(value), "n": 16}, threshold))
    for odd in ([float("nan"), 0.5], [float("inf"), 0.5], [1e30, 1e30], [0.5, -0.5]):
        specs.append(({"bytes": np.array(odd, dtype="<f4").tobytes().hex()}, -60.0))
    for seed in range(6):  # windows of the real size
        level = 10 ** (-60 / 20) * rng.uniform(0.5, 2) * 1.7
        specs.append(({"n": 480000, "seed": seed, "level": bits(level), "ranges": []}, -60.0))
    cases = []
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        for spec, threshold in specs:
            s = samples_of(spec)
            cases.append({"op": "level", "samples": spec, "threshold": bits(threshold),
                          "python": bool(dense._rms_db(s) < threshold),
                          "out": {"rms": bits32(np.sqrt(np.mean(s * s))), "silent": exact_silent(s, threshold)}})
    return cases


# ---------------------------------------------------------------- the run

class Script:
    """What the stand-in for find_delay hands out, and what it was asked."""

    def __init__(self, rng: random.Random, min_match: float) -> None:
        self.rng, self.min_match = rng, min_match
        self.values: dict[str, list[list[str]]] = {}
        self.peak_fit: bool | None = None

    def find(self, method, ref_chunk, tgt_chunk, sr):
        if isinstance(method, Scc):
            self.peak_fit = method.peak_fit
        r = self.rng
        delay = r.choice([r.uniform(-3000, 3000), r.gauss(-1001.4, 0.4), float(r.randint(-40, 40)) + 0.5,
                          float(r.randint(-40, 40)), -0.0, 0.5, -0.5, 1.5, 2.5, r.gauss(120.0, 80.0)])
        confidence = r.choice([r.uniform(0, 100), r.uniform(0, 100), self.min_match, self.min_match - 1e-9,
                               self.min_match + 1e-9, 0.0, 100.0, float("nan")])
        self.values.setdefault(method.name, [[], []])
        self.values[method.name][0].append(bits(delay))
        self.values[method.name][1].append(bits(confidence))
        return delay, confidence


class Clock:
    """0.0 until the call numbered `after`, then `then`."""

    def __init__(self, after: int, then: float) -> None:
        self.after, self.then, self.calls = after, then, 0

    def __call__(self) -> float:
        self.calls += 1
        return self.then if self.calls >= self.after else 0.0


def job_case(rng: random.Random, c: dict) -> dict:
    settings = AppSettings().model_copy(update={
        "dense_window_s": c["window_s"], "dense_hop_s": c["hop_s"], "dense_silence_threshold_db": c["threshold"],
        "correlation_method": c["method"], "correlation_method_source_separated": c["method_separated"],
        "audio_peak_fit": c["peak_fit"], **dict(zip(FLAGS, c["multi_flags"]))})
    case = {"op": "job", "rate": c["rate"], "ref": c["ref"], "tgt": c["tgt"], "window_s": bits(c["window_s"]),
            "hop_s": bits(c["hop_s"]), "threshold": bits(c["threshold"]), "method": c["method"],
            "method_separated": c["method_separated"], "peak_fit": c["peak_fit"], "multi_flags": c["multi_flags"],
            "source_separated": c["source_separated"], "multi": c["multi"], "min_match": bits(c["min_match"]),
            "start_pct": bits(c["start_pct"]), "end_pct": bits(c["end_pct"])}
    # What the native code refuses and the Python app would not survive with
    # real methods (windows of no samples) or at all (a hop of nothing or
    # less): not run here.
    # Nor sizes beyond 4e18 samples, which Python's unbounded whole numbers
    # take in their stride (and find no window for).
    rate = c["rate"]
    try:
        min_len = min(c["ref"]["n"], c["tgt"]["n"])
        sizes = [c["window_s"] * rate, c["hop_s"] * rate, min_len / rate * (c["start_pct"] / 100.0) * rate,
                 min_len / rate * (c["end_pct"] / 100.0) * rate]
        window, hop, start = (int(round(x)) for x in sizes[:3])
        refused = window <= 0 or hop <= 0 or start < 0 or any(abs(x) >= 4e18 for x in sizes)
    except (ValueError, OverflowError):
        refused = False  # Python raises by itself below
    if refused:
        return {**case, "python": "not run", "out": {"error": True}}

    script, clock, log = Script(rng, c["min_match"]), Clock(*c["clock"]), []
    dense.time.perf_counter = clock
    for method in METHODS:
        method.find_delay = lambda self, ref_chunk, tgt_chunk, sr: script.find(self, ref_chunk, tgt_chunk, sr)
    ref, tgt = signal(c["ref"]), signal(c["tgt"])
    try:
        with warnings.catch_warnings():
            warnings.simplefilter("ignore")
            result = dense_runner.run_correlation_job(
                ref, tgt, rate, settings, use_source_separated=c["source_separated"], multi_corr=c["multi"],
                min_match=c["min_match"], start_pct=c["start_pct"], end_pct=c["end_pct"], log=log.append)
    except (KeyError, ValueError, OverflowError, ZeroDivisionError) as e:
        return {**case, "python": type(e).__name__, "out": {"error": True}}
    progress = [line for line in log if line.startswith("  [")]
    assert len(progress) <= 1
    case["elapsed"] = bits(clock.then if clock.calls >= clock.after and not c["multi"] else 0.0)
    if c["multi"]:
        assert clock.after == 1  # one time for the whole run in the native code: only "no time at all" compares
    case["progress_done"] = int(progress[0].split("]")[1].split("/")[0]) if progress else None
    names = list(result.results_by_method)
    case["values"] = [script.values.get(name, [[], []]) for name in names]
    out = {"log": log, "selected": result.selected_method, "methods": names,
           "results": [[[r.delay_ms, bits(r.raw_delay_ms), bits(r.match_pct), bits(r.start_s), r.accepted] for r in
                        result.results_by_method[name]] for name in names]}
    if script.peak_fit is not None:
        out["scc_peak_fit"] = script.peak_fit
    return {**case, "python": "ran", "out": out}


def job_cases(rng: random.Random) -> list[dict]:
    names = [m().name for m in METHODS]
    base = {"rate": 1000, "window_s": 10.0, "hop_s": 2.0, "threshold": -60.0, "method": names[1], "method_separated": names[1],
            "peak_fit": False, "multi_flags": [True, True, False, False, False, False], "source_separated": False,
            "multi": False, "min_match": 10.0, "start_pct": 0.0, "end_pct": 100.0, "clock": (1, 0.0)}

    def sig(n, seed, level=0.1, ranges=()):
        return {"n": n, "seed": seed, "level": bits(level), "ranges": [[a, b, bits(l)] for a, b, l in ranges]}

    todo = []

    def add(**changes):
        c = {**base, **changes}
        c.setdefault("ref", sig(60000, 1))
        c.setdefault("tgt", sig(60000, 2))
        todo.append(c)

    # every method by name, and names that are not one
    for name in names + ["VideoDiff", "", "My SCC thing", "Standard Correlation", "scc", "Phase Correlation (GCC-PHAT) "]:
        add(method=name)
        add(method=names[1], method_separated=name, source_separated=True)
    add(method=names[0], peak_fit=True)
    # several methods at once: every pair of switches, all, none, with the peak fit
    for flags in ([True] * 6, [False] * 6, [False, True, False, False, False, False], [True, False, True, False, True, False],
                  [False, False, False, True, True, True], [True, True, False, False, False, False]):
        add(multi=True, multi_flags=flags)
        add(multi=True, multi_flags=flags, peak_fit=True, method=names[5], min_match=rng.choice([0.0, 35.0, 100.0]))
    add(multi=True, multi_flags=[False] * 6, method="nothing known")
    add(multi=True, multi_flags=[True, True, True, False, False, False], min_match=101.0)  # nothing accepted
    # silence: in one signal, in the other, at the edges, all of it, levels around the threshold
    quiet = 10 ** (-60 / 20)
    add(ref=sig(60000, 3, ranges=[(0, 15000, 0.0)]))
    add(tgt=sig(60000, 3, ranges=[(20000, 41000, 0.0)]))
    add(ref=sig(60000, 3, ranges=[(0, 9000, 0.0)]), tgt=sig(60000, 4, ranges=[(50000, 60000, 0.0)]), multi=True)
    add(ref=sig(60000, 3, level=0.0), multi=True)
    add(ref=sig(60000, 3, level=0.0))
    add(ref=sig(60000, 5, ranges=[(10000, 30000, quiet * 1.6), (30000, 50000, quiet * 1.8)]))
    add(ref=sig(60000, 5, ranges=[(10000, 30000, quiet * 3.0)]), threshold=-50.0)
    add(ref=sig(60000, 5), tgt=sig(60000, 6), threshold=-10.0)
    add(ref=sig(60000, 5), tgt=sig(60000, 6), threshold=-200.0)
    # lengths: unequal, shorter than a window, exactly one window, one sample more or less, nothing
    for n_ref, n_tgt in ((60000, 45000), (45000, 60000), (9999, 60000), (10000, 10000), (10001, 12000), (11999, 12000),
                         (12000, 12000), (12001, 12000), (0, 60000), (0, 0), (1, 1), (13579, 24680)):
        add(ref=sig(n_ref, 7), tgt=sig(n_tgt, 8))
    # the scan range
    for start, end in ((5.0, 95.0), (12.5, 87.5), (50.0, 50.0), (60.0, 40.0), (0.0, 150.0), (99.0, 100.0), (33.333, 66.667),
                       (0.0, 0.0), (100.0, 100.0), (150.0, 200.0), (0.0, -5.0), (-5.0, 100.0), (0.4, 99.6), (0.5, 99.5),
                       (float("nan"), 100.0), (0.0, float("inf")), (1e300, 100.0)):
        add(start_pct=start, end_pct=end, ref=sig(61234, 9), tgt=sig(60007, 10))
    # windows and hops: halves that round to the even number, text forms of the numbers, sizes of nothing
    for rate, window_s, hop_s in ((1, 2.5, 1.0), (1, 3.5, 1.0), (1, 4.5, 2.5), (1, 5.0, 3.5), (3, 2.5, 0.5), (1000, 0.5, 0.1),
                                  (1000, 1.0, 3.3), (1000, 10.0, 10.0), (1000, 10.0, 25.0), (1000, 0.0125, 0.0075),
                                  (1000, 1e-05, 2.0), (1000, 0.0005, 2.0), (1000, 10.0, 0.0), (1000, 10.0, 0.0004),
                                  (1000, 10.0, -2.0), (1000, 0.0, 2.0), (1000, -1.0, 2.0), (1000, float("nan"), 2.0),
                                  (1000, 10.0, float("inf")), (1000, 1e16, 2.0), (1000, 1e22, 1e16), (8, 123456789.125, 0.25),
                                  (44100, 0.25, 0.05), (48000, 0.1, 0.02)):
        n = 60000  # about 30 windows where the sizes allow it
        if rate < 100:
            n = 400
        elif 0 < window_s < 1e6 and 0 < hop_s < 1e6:
            n = max(400, min(60000, int(rate * (window_s + 30 * hop_s)) + 7))
        add(rate=rate, window_s=window_s, hop_s=hop_s, ref=sig(n, 11), tgt=sig(n - 3, 12))
        add(rate=rate, window_s=window_s, hop_s=hop_s, ref=sig(n, 11), tgt=sig(n - 3, 12), multi=True)
    # the clock: the progress line after 5 s at several places, and the time in the last line
    for after, then in ((2, 5.0), (2, 5.000001), (2, 7.25), (5, 61.0), (12, 3600.5), (27, 9.99), (28, 12.0), (29, 0.0004),
                        (2, 0.05), (3, 0.0015), (2, 1e9), (400, 8.0), (2, 0.25)):
        add(clock=(after, then))
        add(clock=(after, then), ref=sig(60000, 13, ranges=[(0, 20000, 0.0)]))
    add(clock=(2, 30.0), ref=sig(5000, 1), tgt=sig(5000, 2))  # no window at all
    # a real size: a minute at 48 kHz
    add(rate=48000, ref=sig(2880000, 14, ranges=[(480000, 1200000, 0.0)]), tgt=sig(2870000, 15), clock=(2, 2.75))
    add(rate=48000, ref=sig(2880000, 14), tgt=sig(2870000, 15), multi=True, start_pct=5.0, end_pct=95.0)
    return [job_case(rng, c) for c in todo]


def main() -> None:
    rng = random.Random(20261114)
    dense._log_dense_summary = lambda *args, **kwargs: None  # the next piece of the port
    gpu_backend.cleanup_gpu = lambda: None  # would load torch; nothing here uses the GPU
    cases = numpy_cases(rng) + silence_cases(rng) + job_cases(rng)
    out = ROOT / "tests" / "data" / "dense.json"
    out.write_text(json.dumps({"numpy": np.__version__, "cases": cases}, indent=None, separators=(",", ":")) + "\n", encoding="utf-8")
    from collections import Counter
    print(out, out.stat().st_size, "bytes;", dict(Counter(c["op"] for c in cases)))
    silent = [c for c in cases if c["op"] == "level"]
    print("silent: Python differs from the exact rule on", sum(c["python"] != c["out"]["silent"] for c in silent), "of", len(silent))
    jobs = [c for c in cases if c["op"] == "job"]
    print("jobs:", dict(Counter(c["python"] for c in jobs)), "| windows:", sum(len(r) for c in jobs if c["python"] == "ran"
                                                                              for r in c["out"]["results"]))


if __name__ == "__main__":
    main()
