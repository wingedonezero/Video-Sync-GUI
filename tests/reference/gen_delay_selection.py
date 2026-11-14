"""Writes tests/data/delay_selection.json: what the Python app's delay
selection (vsg_core/analysis/delay_selection.py) chooses from made-up
correlation results, for src/analysis/delay_selection.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_delay_selection.py

The file holds the runs once (each a list of window results [rounded delay,
raw delay, accepted]); a case names a run, the settings, a mode and a role; the answer is the delay chosen (the raw value as
the hex of its 8 bytes) and every log line. "first_stable" cases call
find_first_stable_segment_delay alone, some with the early share overridden.

The results are of the kinds a real run gives: one delay with a little
noise, a delay that sits between two whole milliseconds, a delay that steps
(with a short or a long first stretch), noise, outliers, too few accepted
windows, ties for the most common delay.
"""

from __future__ import annotations

import json
import random
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.analysis.delay_selection import calculate_delay, find_first_stable_segment_delay  # noqa: E402
from vsg_core.analysis.types import ChunkResult  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

MODES = ["Mode (Most Common)", "Mode (Clustered)", "Mode (Early Cluster)", "First Stable", "Average", "Something Else"]
DEFAULTS = {"min_accepted_pct": 5.0, "first_stable_early_pct": 15.0, "early_cluster_early_pct": 15.0,
            "early_cluster_min_presence_pct": 10.0}


def bits(x: float) -> str:
    return struct.pack(">d", x).hex()


def windows(rng: random.Random) -> list[list]:
    """[rounded delay, raw delay, accepted] for each window of a made-up run."""
    kind = rng.choice(["uniform", "uniform", "between", "stepping", "stepping_short", "noisy", "outliers", "few", "tie",
                       "tiny", "big", "three_steps"])
    n = rng.choice([0, 1, 2, 3, 5, 9, 10, 11, 20, 40, 100, 300]) if kind in ("tiny", "few") else rng.choice([12, 19, 20, 21, rng.randint(12, 60), rng.randint(12, 220)])
    base = rng.choice([0.0, 145.3, -1001.5, -10.834789, 41.708333, 2500.49, -0.5, 0.5, 1.5, -86399.999, rng.uniform(-5000, 5000)])
    out = []
    for i in range(n):
        accepted = rng.random() < (0.3 if kind == "few" else 0.9)
        raw = base + rng.gauss(0, 0.05)
        if kind == "between":
            raw = round(base) + 0.5 + rng.gauss(0, 0.2)
        elif kind == "stepping":
            raw += 0 if i < n * 0.4 else 250.25
        elif kind == "stepping_short":
            raw += 0 if i < n * 0.06 else -120.75
        elif kind == "three_steps":
            raw += [0, 83.4, -41.7][min(i * 3 // max(n, 1), 2)]
        elif kind == "noisy":
            raw = base + rng.uniform(-400, 400)
        elif kind == "outliers" and rng.random() < 0.15:
            raw = base + rng.choice([-10000.0, 10000.0, rng.uniform(-3000, 3000)])
        elif kind == "tie":
            raw = base + (i % 2) * 7.0
        elif kind == "big":
            raw = base * 1e6 + rng.gauss(0, 0.3)
        if rng.random() < 0.05:
            raw = float(round(raw)) + rng.choice([0.5, -0.5, 0.0])   # exact halves and whole values
        out.append([round(raw), raw, accepted])
    return out


def chunk(w: list, i: int) -> ChunkResult:
    return ChunkResult(delay_ms=w[0], raw_delay_ms=w[1], match_pct=80.0 if w[2] else 3.0, start_s=5.0 + i, accepted=w[2])


def main() -> None:
    rng = random.Random(61)
    cases = []
    runs = [windows(rng) for _ in range(190)]
    runs += [[], [[5, 5.2, True]] * 2, [[5, 5.2, True]] * 3, [[5, 5.2, False]] * 30, [[5, 5.2, True]] * 9 + [[5, 5.2, False]] * 300,
             [[5, 5.2, True]] * 10, [[7, 7.0, True]] * 6 + [[9, 9.0, True]] * 6, [[9, 9.0, True]] * 6 + [[7, 7.0, True]] * 6,
             [[1, 0.5000001, True], [0, 0.4999999, True]] * 20, [[i, float(i), True] for i in range(40)],
             [[0, 0.5, True]] * 15, [[2, 1.5, True]] * 15, [[-2, -1.5, True]] * 15, [[2, 2.5, True]] * 15]
    for run_index, results in enumerate(runs):
        chunks = [chunk(w, i) for i, w in enumerate(results)]
        for mode in MODES:
            values = dict(DEFAULTS)
            if rng.random() < 0.5:
                values = {"min_accepted_pct": rng.choice([5.0, 0.0, 1.0, 50.0, 95.0, 2.5]),
                          "first_stable_early_pct": rng.choice([15.0, 5.0, 50.0, 100.0, 0.0, 33.3]),
                          "early_cluster_early_pct": rng.choice([15.0, 5.0, 50.0, 100.0, 0.0, 7.5]),
                          "early_cluster_min_presence_pct": rng.choice([10.0, 0.0, 5.0, 40.0, 100.0, 12.5])}
            settings = AppSettings().model_copy(update=values)
            role = rng.choice(["Source 2", "source 3", "SOURCE 2", "", "source 2 (QA)"])
            lines: list[str] = []
            got = calculate_delay(chunks, settings, mode, lines.append, role)
            cases.append({"op": "calculate", "run": run_index, "settings": values, "mode": mode, "role": role,
                          "out": [None if got is None else [got.rounded_ms, bits(got.raw_ms), got.selection_method,
                                                            got.accepted_windows, got.total_windows], lines]})
        for override in (None, 5.0, 25.0, 100.0):
            values = dict(DEFAULTS, first_stable_early_pct=rng.choice([15.0, 40.0, 3.0]))
            settings = AppSettings().model_copy(update=values)
            lines = []
            raw = find_first_stable_segment_delay(chunks, settings, True, lines.append, override_early_pct=override)
            rounded = find_first_stable_segment_delay(chunks, settings, False, lambda _line: None, override_early_pct=override)
            cases.append({"op": "first_stable", "run": run_index, "settings": values, "override": override,
                          "out": [None if raw is None else bits(raw), rounded, lines]})
    out = ROOT / "tests" / "data" / "delay_selection.json"
    out.write_text('{"generated_by": "tests/reference/gen_delay_selection.py", "runs": [\n' +
                   ",\n".join(json.dumps(r, separators=(",", ":")) for r in runs) + '\n],\n"cases": [\n' +
                   ",\n".join(json.dumps(c, separators=(",", ":")) for c in cases) + "\n]}\n", encoding="utf-8")
    methods = {}
    for c in cases:
        if c["op"] == "calculate":
            key = c["out"][0][2] if c["out"][0] else "none"
            methods[key] = methods.get(key, 0) + 1
    print(f"{len(cases)} cases -> tests/data/delay_selection.json ({out.stat().st_size // 1024} KB)")
    print(methods)


if __name__ == "__main__":
    main()
