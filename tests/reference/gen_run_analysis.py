"""Writes tests/data/run_analysis.json: what the Python app makes of a
correlation run's results, for src/analysis: the groups of delays
(scikit-learn's DBSCAN, for dbscan.h), the summary of a pass
(_log_dense_summary in vsg_core/analysis/correlation/dense.py, for dense.h),
the diagnosis of drift and stepping (vsg_core/analysis/drift_detection.py,
for diagnosis.h), the stability check (vsg_core/analysis/sync_stability.py,
for sync_stability.h) and the statistics module's mean and stdev (for
src/base/pystats.h).

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_run_analysis.py

Numbers that must be exact are the hex of their 8 bytes.

Ops:
  dbscan   values, eps, min_samples -> the label of each value. "out" is by
           the plain rule the native code uses (two values are neighbours
           when |x - y| <= eps), worked out here value by value; "sklearn"
           is scikit-learn's answer. They differ only in sets that hold
           values eps apart to the last digit, where scikit-learn's answer
           depends on how its search tree split.
  summary  a run's results (described, see below) -> every line of the
           Python app's summary
  pystats  values -> statistics.mean and statistics.stdev
  diagnose a run, settings that differ from the defaults, the video's frame
           rate as ffprobe would print it, the audio codec -> the kind, the
           log, and for stepping the groups and their checks. The slope of a
           drift ("rate") is by the plain formula the native code uses;
           "rate_numpy" is numpy's (through LAPACK), which agrees to its far
           digits.
  stability  a run, the diagnosis settings, the stability settings -> the
           record for the report and the log; a stepped run is checked group
           by group

A run's results are described, not stored: "run" is a place in the file's
"runs". Window i of a run's n has
  place   t0 + i * hop                      (seconds)
  delay   level + i * step + (h - 2048) / 2048 * jitter, level being that of
          the last of "segments" [first window, level] that starts at or
          before i, and
          h = ((i * 2654435761 + seed * 40503 + 12345) >> 5) % 4096;
          or the value "outliers" [window, delay] gives it
  match   base + g / 1000 * spread, g = ((i * 40503 + seed * 2654435761 + 977) >> 3) % 1000,
          base and spread being "match", or those of the last of "match_ranges"
          [first window, end, base, spread] that holds i; 0 for the windows
          of "rejected"
and is accepted when its match is at least min_match.
"""

from __future__ import annotations

import hashlib
import json
import math
import random
import struct
import sys
import warnings
from collections import Counter
from pathlib import Path

import numpy as np
import sklearn
from sklearn.cluster import DBSCAN

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

import statistics  # noqa: E402

from vsg_core.analysis import drift_detection, sync_stability  # noqa: E402
from vsg_core.analysis.correlation import dense  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.analysis.types import ChunkResult  # noqa: E402


def bits(x: float) -> str:
    return struct.pack(">d", float(x)).hex()


def number(b: str) -> float:
    return struct.unpack(">d", bytes.fromhex(b))[0]


# ---------------------------------------------------------------- described runs

def describe(n, segments, jitter, seed, t0=5.0, hop=2.0, outliers=(), base=60.0, spread=40.0, min_match=10.0, rejected=(),
             match_ranges=(), step=0.0):
    return {"step": bits(step), "n": n, "t0": bits(t0), "hop": bits(hop), "segments": [[i, bits(level)] for i, level in segments], "jitter": bits(jitter),
            "seed": seed, "outliers": [[i, bits(v)] for i, v in outliers], "match": [bits(base), bits(spread)],
            "match_ranges": [[a, b, bits(c), bits(d)] for a, b, c, d in match_ranges], "min_match": bits(min_match),
            "rejected": list(rejected)}


RUNS: list[dict] = []  # every run a case names, once


def run_id(run: dict) -> int:
    if run not in RUNS:
        RUNS.append(run)
    return RUNS.index(run)


def results_of(run: dict) -> list[ChunkResult]:
    t0, hop, jitter, step = number(run["t0"]), number(run["hop"]), number(run["jitter"]), number(run["step"])
    base, spread, min_match = number(run["match"][0]), number(run["match"][1]), number(run["min_match"])
    given = {i: number(v) for i, v in run["outliers"]}
    out = []
    for i in range(run["n"]):
        h = ((i * 2654435761 + run["seed"] * 40503 + 12345) >> 5) % 4096
        level = [number(v) for first, v in run["segments"] if first <= i][-1]
        raw = given.get(i, level + i * step + (h - 2048) / 2048.0 * jitter)
        g = ((i * 40503 + run["seed"] * 2654435761 + 977) >> 3) % 1000
        own_base, own_spread = base, spread
        for first, end, b, sp in run["match_ranges"]:
            if first <= i < end:
                own_base, own_spread = number(b), number(sp)
        match = 0.0 if i in run["rejected"] else own_base + g / 1000.0 * own_spread
        out.append(ChunkResult(delay_ms=int(round(raw)), raw_delay_ms=raw, match_pct=match, start_s=t0 + i * hop,
                               accepted=match >= min_match))
    return out


def runs(rng: random.Random) -> list[dict]:
    """Runs of every kind a real one is: one delay, steps, noise, too little."""
    out = []
    for n in (0, 1, 2, 5, 9, 10, 11, 19, 20, 21, 60, 200, 720, 1800):
        out.append(describe(n, [(0, -1001.375)], 0.0, n))
        out.append(describe(n, [(0, 145.3)], 0.4, n + 1))
    for seed in range(40):
        n = rng.choice([24, 60, 120, 240, 400, 720])
        kind = seed % 8
        level = rng.uniform(-3000, 3000)
        if kind == 0:    # one delay, between two whole milliseconds, a little noise
            out.append(describe(n, [(0, round(level) + 0.5)], rng.choice([0.0, 0.02, 0.6]), seed))
        elif kind == 1:  # steps of different sizes
            cuts = sorted(rng.sample(range(1, n), rng.randint(1, 4)))
            levels, at = [(0, level)], level
            for cut in cuts:
                at += rng.choice([-1, 1]) * rng.choice([24.0, 41.7, 83.4, 500.0, 1001.0, 2002.0])
                levels.append((cut, at))
            out.append(describe(n, levels, rng.choice([0.0, 0.3, 3.0]), seed))
        elif kind == 2:  # steps, with windows that fit nowhere and some not matched
            cuts = sorted(rng.sample(range(1, n), 2))
            wild = [(rng.randrange(n), rng.uniform(-9000, 9000)) for _ in range(max(1, n // 12))]
            out.append(describe(n, [(0, level), (cuts[0], level + 250.0), (cuts[1], level - 125.5)], 1.5, seed, outliers=wild,
                                rejected=rng.sample(range(n), n // 10), base=40.0, spread=60.0))
        elif kind == 3:  # two levels closer than, at, and just past what makes one group (20 ms)
            gap = rng.choice([12.0, 19.9, 20.0, 20.1, 26.0, 39.0, 40.0, 41.0])
            out.append(describe(n, [(0, level), (n // 3, level + gap), (2 * n // 3, level)], rng.choice([0.0, 0.5]), seed))
        elif kind == 4:  # noise all over
            out.append(describe(n, [(0, level)], rng.choice([30.0, 400.0, 5000.0]), seed, base=5.0, spread=95.0,
                                min_match=rng.choice([10.0, 50.0, 99.0])))
        elif kind == 5:  # a delay that creeps (drift)
            out.append(describe(n, [(0, level)], 0.2, seed, step=rng.choice([0.05, 0.9])))
        elif kind == 6:  # a short group at the start or the end, and a step back to an earlier level
            out.append(describe(n, [(0, level + 100.0), (3, level), (n // 2, level + 100.0), (n - 2, level - 300.0)], 0.1, seed))
        else:            # nothing matched, or almost nothing
            out.append(describe(n, [(0, level)], 2.0, seed, rejected=range(rng.choice([0, 3]), n)))
    # places: a long file (hours), a late start, windows out of order in time never happen; hop of a fraction
    out.append(describe(1800, [(0, 10.0), (900, 510.0)], 0.2, 77, t0=7205.0, hop=2.0))
    out.append(describe(300, [(0, -20.0), (100, 30.0), (200, -20.0)], 0.0, 78, t0=0.25, hop=0.5))
    return out


# ---------------------------------------------------------------- dbscan

def plain_dbscan(values: list[float], eps: float, min_samples: int) -> list[int]:
    """DBSCAN with |x - y| <= eps for "near", following scikit-learn's walk."""
    n = len(values)
    hoods = [[j for j in range(n) if abs(values[i] - values[j]) <= eps] for i in range(n)]
    labels, label = [-1] * n, 0
    for i in range(n):
        if labels[i] != -1 or len(hoods[i]) < min_samples:
            continue
        stack = [i]
        while stack:
            p = stack.pop()
            if labels[p] == -1:
                labels[p] = label
                if len(hoods[p]) >= min_samples:
                    stack.extend(q for q in hoods[p] if labels[q] == -1)
        label += 1
    return labels


def dbscan_cases(rng: random.Random) -> list[dict]:
    sets = [([], 20.0, 2), ([5.0], 20.0, 2), ([5.0], 20.0, 1), ([5.0, 5.0], 20.0, 2), ([0.0, 20.0, 40.0, 60.0], 20.0, 2),
            ([0.0, 20.0, 40.0, 60.0], 20.0, 3), ([0.0, 20.0, 40.0, 60.0], 20.0, 4), ([0.0, 21.0, 42.0], 20.0, 2),
            ([-0.0, 0.0, 1e-300, -1e-300], 1e-320, 2), ([1.0, 2.0, 3.0, 100.0, 101.0, 102.0, 50.0], 1.0, 2),
            ([1.0, 2.0, 3.0, 100.0, 101.0, 102.0, 50.0], 48.0, 3), ([1.0, 2.0, 3.0, 100.0, 101.0, 102.0, 50.0], 49.0, 4)]
    for trial in range(170):
        eps = rng.choice([20.0, 20.0, 20.0, 5.0, 0.3, 17.77])
        n = rng.choice([6, 12, 30, 31, 61, 120, 200])
        centres = [rng.uniform(-3000, 3000) for _ in range(rng.randint(1, 4))]
        values = [rng.choice(centres) + rng.gauss(0, eps * rng.choice([0.05, 0.4, 1.5])) for _ in range(n)]
        if trial % 3 == 0:  # values eps apart to the last digit, and one step of a float either side
            for _ in range(n // 3):
                v = values[rng.randrange(n)] + rng.choice([-1, 1]) * eps
                values[rng.randrange(n)] = rng.choice([v, math.nextafter(v, math.inf), math.nextafter(v, -math.inf)])
        if trial % 5 == 0:  # delays as a run gives them: whole samples at 48 kHz, in ms
            values = [round(v * 48) / 48000 * 1000.0 for v in values]
        sets.append((values, eps, rng.choice([2, 2, 3, 5, max(2, int(n * 1.5 / 100.0))])))
    cases = []
    for values, eps, min_samples in sets:
        theirs = DBSCAN(eps=eps, min_samples=min_samples).fit(np.array(values).reshape(-1, 1)).labels_.tolist() if values else []
        cases.append({"op": "dbscan", "values": [bits(v) for v in values], "eps": bits(eps), "min_samples": min_samples,
                      "sklearn": theirs, "out": plain_dbscan(values, eps, min_samples)})
    return cases


# ---------------------------------------------------------------- summary

def summary_cases(rng: random.Random) -> list[dict]:
    cases = []
    for run in runs(rng):
        results = results_of(run)
        last = results[-1].start_s if results else 0.0
        for variant in range(2):
            c = {"silence": rng.choice([0, 0, 3, 41]), "method": rng.choice(["Phase Correlation (GCC-PHAT)", "Onset Detection"]),
                 "outlier_ms": 50.0, "eps": 20.0, "pct": 1.5, "duration": last + 5.0, "scan_start": 0.0, "scan_end": last + 5.0}
            if variant:  # other settings, a scan range inside the file, a file of no length
                c.update(outlier_ms=rng.choice([0.5, 10.0, 200.0]), eps=rng.choice([5.0, 30.0, 0.3]), pct=rng.choice([0.5, 5.0, 25.0]),
                         duration=rng.choice([0.0, last * 2 + 3600.0, last + 5.0]), scan_start=rng.choice([0.0, 71.49, 3599.5]),
                         scan_end=rng.choice([last, 3600.4, 59.5]))
            lines: list[str] = []
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")
                dense._log_dense_summary(results, c["silence"], c["method"], c["outlier_ms"], c["duration"], c["scan_start"],
                                         c["scan_end"], lines.append, c["eps"], c["pct"])
            cases.append({"op": "summary", "run": run_id(run), "silence": c["silence"], "method": c["method"],
                          **{k: bits(c[k]) for k in ("outlier_ms", "eps", "pct", "duration", "scan_start", "scan_end")}, "out": lines})
    return cases


# ---------------------------------------------------------------- statistics

def pystats_cases(rng: random.Random) -> list[dict]:
    lists = [[1.0, 2.0], [0.0, 0.0], [-0.0, -0.0, 0.0], [0.1, 0.2, 0.3], [1e16, 1.0, -1e16], [1e308, 1e308], [5e-324, 5e-324, 1e-323],
             [1e-300, 1e300], [2.5, 2.5, 2.5], [661.7916666666666] * 7, [-1001.375, -1001.3958333333334], [1e-9, -1e-9, 3e-9],
             [1.7976931348623157e308, -1.7976931348623157e308, 1.0], [2.2250738585072014e-308, 4.4501477170144023e-308],
             [1.0] * 999 + [1.0000000000000002], [0.1] * 10, [1.5, 2.5], [3.0, 5.0, 4.0], [1e200, 1e-200, 1.0, -1e200]]
    for _ in range(110):
        n = rng.choice([2, 3, 4, 7, 10, 33, 100, 720, 2000])
        kind = rng.choice(["delays", "samples", "wide", "tiny", "mixed"])
        if kind == "delays":
            values = [rng.gauss(-1001.4, rng.choice([0.0, 0.3, 40.0])) for _ in range(n)]
        elif kind == "samples":  # as a run gives them: whole samples at 48 kHz, in ms
            at = rng.randint(-200000, 200000)
            values = [(at + rng.randint(-2, 2)) / 48000 * 1000.0 for _ in range(n)]
        elif kind == "wide":
            values = [rng.uniform(-1, 1) * 10.0 ** rng.randint(-300, 300) for _ in range(n)]
        elif kind == "tiny":
            values = [rng.uniform(-1, 1) * 10.0 ** rng.randint(-323, -300) for _ in range(n)]
        else:
            values = [rng.choice([rng.uniform(-2000, 2000), rng.uniform(-1, 1) * 1e12, rng.uniform(-1, 1) * 1e-9]) for _ in range(n)]
        lists.append(values[: min(n, 130)])
    return [{"op": "pystats", "in": [bits(v) for v in values],
             "out": {"mean": bits(statistics.mean(values)), "stdev": bits(statistics.stdev(values))}} for values in lists]


# ---------------------------------------------------------------- diagnosis

class Runner:
    """What diagnose_audio_issue needs of the tool runner: the log, and ffprobe's answer for the frame rate."""

    def __init__(self, ffprobe_says) -> None:
        self.lines: list[str] = []
        self.ffprobe_says = ffprobe_says

    def _log_message(self, message: str) -> None:
        self.lines.append(message)

    def run(self, cmd, tool_paths):
        return self.ffprobe_says


def fit_line(x: list[float], y: list[float]) -> tuple[float, float]:
    """The slope and intercept by the plain formulas, in the native code's order of steps."""
    n = float(len(x))
    sum_x = sum_y = 0.0
    for a, b in zip(x, y):
        sum_x += a
        sum_y += b
    mean_x, mean_y = sum_x / n, sum_y / n
    sxy = sxx = 0.0
    for a, b in zip(x, y):
        sxy += (a - mean_x) * (b - mean_y)
        sxx += (a - mean_x) * (a - mean_x)
    slope = sxy / sxx
    return slope, mean_y - slope * mean_x


def ranges(numbers: list[int]) -> str:
    """Whole numbers in rising order as "0-79,81,90-95"."""
    out, i = [], 0
    while i < len(numbers):
        j = i
        while j + 1 < len(numbers) and numbers[j + 1] == numbers[j] + 1:
            j += 1
        out.append(f"{numbers[i]}-{numbers[j]}" if j > i else f"{numbers[i]}")
        i = j + 1
    return ",".join(out)


def digest(values) -> str:
    """Many floats as the SHA-256 of their 8 bytes each (low byte first)."""
    return hashlib.sha256(b"".join(struct.pack("<d", v) for v in values)).hexdigest()


def diagnosis_out(result, runner: Runner, results) -> dict:
    out = {"kind": result.diagnosis, "log": runner.lines}
    if result.diagnosis in ("PAL_DRIFT", "LINEAR_DRIFT"):
        accepted = [r for r in results if r.accepted]
        slope = fit_line([r.start_s for r in accepted], [r.raw_delay_ms for r in accepted])[0]
        out["rate"], out["rate_numpy"] = bits(slope), bits(result.rate)
    if result.diagnosis == "STEPPING":
        out.update({
            "cluster_count": result.cluster_count, "correction_mode": result.correction_mode, "fallback_mode": result.fallback_mode,
            "details": [[d.cluster_id, bits(d.mean_delay_ms), bits(d.std_delay_ms), d.chunk_count, ranges(d.chunk_numbers),
                         digest(d.raw_delays), bits(d.time_range[0]), bits(d.time_range[1]), bits(d.mean_match_pct),
                         bits(d.min_match_pct)] for d in result.cluster_details],
            "valid": [[int(label), ranges(members)] for label, members in result.valid_clusters.items()],
            "invalid": [[int(label), ranges(members)] for label, members in result.invalid_clusters.items()],
            "validation": [[int(label), v.valid, [[c.passed, bits(c.value), bits(c.threshold), c.label] for c in v.checks.values()],
                            v.passed_count, v.total_checks, v.cluster_size, bits(v.cluster_percentage), bits(v.cluster_duration_s),
                            bits(v.avg_match_quality), bits(v.min_match_quality), bits(v.time_range[0]), bits(v.time_range[1])]
                           for label, v in result.validation_results.items()],
            "noise": [[bits(t), bits(d)] for t, d in result.noise_points]})
    return out


DIAGNOSIS_SETTINGS = [
    {}, {}, {}, {"stepping_correction_mode": "filtered"}, {"stepping_correction_mode": "strict"},
    {"stepping_correction_mode": "disabled"}, {"stepping_correction_mode": "something else"},
    {"stepping_correction_mode": "something else", "stepping_min_cluster_percentage": 40.0},
    {"stepping_correction_mode": "filtered", "stepping_filtered_fallback": "reject"},
    {"stepping_correction_mode": "filtered", "stepping_filtered_fallback": "interpolate", "stepping_quality_mode": "strict"},
    {"stepping_quality_mode": "strict"}, {"stepping_quality_mode": "lenient"}, {"stepping_quality_mode": "unknown"},
    {"stepping_quality_mode": "custom", "stepping_min_cluster_percentage": 1.0, "stepping_min_cluster_duration_s": 1.0,
     "stepping_min_match_quality_pct": 10.0, "stepping_min_total_clusters": 3},
    {"stepping_quality_mode": "custom", "stepping_min_cluster_percentage": 30.0, "stepping_correction_mode": "filtered"},
    {"stepping_diagnostics_verbose": False}, {"detection_dbscan_epsilon_ms": 5.0}, {"detection_dbscan_epsilon_ms": 300.0},
    {"detection_dbscan_min_samples_pct": 10.0}, {"dense_window_s": 2.0, "stepping_correction_mode": "filtered"},
    {"drift_detection_slope_threshold_lossy": 0.01, "drift_detection_slope_threshold_lossless": 0.01,
     "drift_detection_r2_threshold": 0.5, "drift_detection_r2_threshold_lossless": 0.5},
]
FRAME_RATES = ["24000/1001\n", "24000/1001\n", "25/1\n", "25/1\n", "2997/120\n", "249/10\n", "2491/100\n", "251/10\n", "0/0\n",
               "", None, "N/A\n", "30000/1001\n", "x/y\n", "25/0\n"]
CODECS = ["A_AC3", "A_FLAC", "A_TRUEHD", "A_PCM/INT/LIT", "A_DTS", "A_AAC", "", None, "a_flac", "A_EAC3", "Opus"]


def stepped_runs() -> list[dict]:
    """Runs with clear steps, for every way the checks of a group can come out."""
    good = {"base": 88.0, "spread": 12.0}
    return [
        describe(240, [(0, 100.0), (80, 350.0), (160, -25.0)], 0.3, 900, **good),                      # three good groups
        describe(240, [(0, 100.0), (120, 350.0)], 0.0, 901, **good),                                   # two, no noise at all
        describe(240, [(0, 100.0), (80, 350.0), (160, 600.0), (200, 850.0)], 0.3, 902, **good),        # steps of one size, all up
        describe(240, [(0, 850.0), (80, 600.0), (160, 350.0)], 0.3, 903, **good),                      # all down
        describe(240, [(0, 100.0), (115, 350.0), (120, 100.0)], 0.3, 904, **good),                     # a group of 5 windows: too small
        describe(240, [(0, 100.0), (117, 350.0), (126, 100.0)], 0.3, 905, **good),                     # 9 windows, 26 s: long enough, small
        describe(240, [(0, 100.0), (80, 350.0), (160, -25.0)], 0.3, 906, **good,
                 match_ranges=[(80, 160, 60.0, 20.0)]),                                                # one group matched poorly
        describe(240, [(0, 100.0), (80, 350.0), (160, -25.0)], 0.3, 907, **good,
                 outliers=[(10, 5000.0), (11, -4000.0), (150, 2222.2), (239, 0.0)]),                   # windows that fit nowhere
        describe(240, [(0, 100.0), (80, 350.0), (160, 100.0)], 0.3, 908, **good),                      # back to the first level
        describe(40, [(0, 100.0), (20, 350.0)], 0.3, 909, **good),                                     # a short file
        describe(240, [(0, 100.0), (80, 350.0), (160, -25.0)], 6.0, 910, **good),                      # unsteady inside the groups
        describe(240, [(0, 100.0), (80, 350.0), (160, -25.0)], 0.3, 911, **good, rejected=range(100, 140)),
        describe(8, [(0, 100.0), (4, 350.0)], 0.0, 912, **good),                                       # the fewest windows
        describe(240, [(0, 100.0), (238, 350.0)], 0.3, 913, **good),                                   # two windows at the end
    ]


def analysis_runs(rng: random.Random) -> list[dict]:
    """The runs of the summary, and more with a steady drift at rates around what each test looks for."""
    out = runs(rng)
    for seed in range(60):
        n = rng.choice([6, 8, 30, 120, 400])
        rate = rng.choice([40.9, 40.9, 36.0, 35.8, 45.8, 46.0, 0.7, 0.71, 0.69, 0.2, 0.21, 0.19, -0.9, -40.9, 3.0, 0.0])
        level = rng.uniform(-500, 500)
        # (a hop of 2 s: the delay grows by 2 * rate from one window to the next)
        out.append(describe(n, [(0, level)], rng.choice([0.0, 0.05, 2.0, 60.0]), 500 + seed, step=2.0 * rate))
    return out


def diagnose_cases(rng: random.Random) -> tuple[list[dict], int]:
    cases, apart = [], 0
    todo = [(run, rng.choice(DIAGNOSIS_SETTINGS), rng.choice(FRAME_RATES), rng.choice(CODECS))
            for run in analysis_runs(rng) for _ in range(2)]
    todo += [(run, changes, "24000/1001\n", "A_AC3") for run in stepped_runs() for changes in DIAGNOSIS_SETTINGS[2:]]
    for run, changes, says, codec in todo:
        results = results_of(run)
        if True:
            runner = Runner(says)
            framerate = drift_detection._get_video_framerate("video.mkv", runner, {})
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")
                result = drift_detection.diagnose_audio_issue("video.mkv", results, AppSettings().model_copy(update=changes), runner,
                                                              {}, codec)
            out = diagnosis_out(result, runner, results)
            if "rate" in out:
                apart += out["rate"] != out["rate_numpy"]
                assert abs(number(out["rate"]) - result.rate) <= 1e-9 * max(1.0, abs(result.rate))
            cases.append({"op": "diagnose", "run": run_id(run), "settings": changes, "framerate": bits(framerate), "codec": codec or "",
                          "out": out})
    return cases, apart


# ---------------------------------------------------------------- stability

def tagged(value):
    """A result as JSON with every float as the hex of its bytes."""
    if isinstance(value, bool) or value is None or isinstance(value, (int, str)):
        return value
    if isinstance(value, float):
        return "f:" + bits(value)
    if isinstance(value, dict):
        return {k: tagged(v) for k, v in value.items()}
    return [tagged(v) for v in value]


STABILITY_SETTINGS = [
    {}, {}, {}, {"sync_stability_enabled": False}, {"sync_stability_variance_threshold": 0.0},
    {"sync_stability_variance_threshold": -1.0}, {"sync_stability_variance_threshold": 0.05},
    {"sync_stability_variance_threshold": 250.5}, {"sync_stability_outlier_mode": "any"},
    {"sync_stability_outlier_mode": "any", "sync_stability_variance_threshold": 0.0}, {"sync_stability_outlier_threshold": 0.01},
    {"sync_stability_outlier_threshold": 100.0}, {"sync_stability_min_windows": 1}, {"sync_stability_min_windows": 0},
    {"sync_stability_min_windows": 30}, {"sync_stability_outlier_mode": "nothing known"},
]


def stability_cases(rng: random.Random) -> list[dict]:
    cases = []
    lenient = {"stepping_quality_mode": "custom", "stepping_min_cluster_percentage": 1.0, "stepping_min_cluster_duration_s": 1.0,
               "stepping_min_match_quality_pct": 10.0}
    diagnoses = [{}, {}, {"stepping_correction_mode": "filtered"}, {"stepping_quality_mode": "lenient"}, lenient]
    todo = [(run, rng.choice(diagnoses), rng.choice(STABILITY_SETTINGS), rng.choice(["Source 2", "Source 3"]))
            for run in analysis_runs(rng) for _ in range(2)]
    todo += [(run, diag, changes, "Source 2") for run in stepped_runs() for diag in ({}, lenient) for changes in STABILITY_SETTINGS[2:9]]
    # no window accepted, one, two; with settings that ask for none, one, three
    for accepted in (0, 1, 2):
        few = describe(30, [(0, 5.0), (1, 5.5)], 0.0, 950 + accepted, rejected=range(accepted, 30))
        todo += [(few, {}, {"sync_stability_min_windows": need}, "Source 2") for need in (0, 1, 3)]
    for run, diag, changes, source in todo:
        results = results_of(run)
        if True:
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")
                diagnosis = drift_detection.diagnose_audio_issue("video.mkv", results, AppSettings().model_copy(update=diag),
                                                                 Runner("24000/1001\n"), {}, "A_AC3")
            clusters = (diagnosis.cluster_details or None) if diagnosis.diagnosis == "STEPPING" else None
            lines: list[str] = []
            python = "ran"
            try:
                result = sync_stability.analyze_sync_stability(results, source, AppSettings().model_copy(update=changes), lines.append,
                                                               clusters)
            except statistics.StatisticsError:
                # No accepted window at all, and a setting that asks for none: the Python app stops with this
                # error. The native code gives the record it gives for one window.
                python = "StatisticsError"
                result = {"source": source, "variance_detected": False, "reason": "insufficient_chunks", "chunk_count": 0}
            cases.append({"op": "stability", "run": run_id(run), "diagnosis_settings": diag, "settings": changes, "source": source,
                          "python": python, "out": {"stability": tagged(result), "log": lines, "stepped": clusters is not None}})
    return cases


def main() -> None:
    rng = random.Random(20261115)
    cases = dbscan_cases(rng) + summary_cases(rng) + pystats_cases(rng)
    diagnosed, slopes_apart = diagnose_cases(rng)
    cases += diagnosed + stability_cases(rng)
    out = ROOT / "tests" / "data" / "run_analysis.json"
    out.write_text(json.dumps({"sklearn": sklearn.__version__, "numpy": np.__version__, "runs": RUNS, "cases": cases}, separators=(",", ":"),
                              ensure_ascii=False) + "\n", encoding="utf-8")
    print(out, out.stat().st_size, "bytes;", dict(Counter(c["op"] for c in cases)))
    apart = [c for c in cases if c["op"] == "dbscan" and c["sklearn"] != c["out"]]
    print("dbscan: scikit-learn differs from the plain rule on", len(apart), "sets")
    lines = [line for c in cases if c["op"] == "summary" for line in c["out"]]
    print("diagnoses:", dict(Counter(c["out"]["kind"] for c in cases if c["op"] == "diagnose")), "| slopes whose last digits are not numpy's:",
          slopes_apart)
    steady = [c["out"] for c in cases if c["op"] == "stability"]
    print("stability:", dict(Counter("none" if o["stability"] is None else "stepped" if o["stepped"] else
                                     "variance" if o["stability"]["variance_detected"] else "steady" for o in steady)))
    print("stability cases where the Python app raises:", sum(c.get("python") == "StatisticsError" for c in cases))
    print("summary lines:", len(lines), "| results:", dict(Counter(line.split("(")[0].strip() for line in lines if "Result:" in line)),
          "| cluster analyses:", sum("Cluster Analysis" in line for line in lines), "| transitions:", sum(" → " in line for line in lines))


if __name__ == "__main__":
    main()
