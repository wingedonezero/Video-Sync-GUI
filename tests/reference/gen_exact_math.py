"""Writes tests/data/exact_math.json: the true values of sin, cos, tan, exp,
log, log10, atan, hypot and pow, for src/base/crmath.h (CORE-MATH).

Run it with a Python that has mpmath, from the repo root:

    python tests/reference/gen_exact_math.py

Unlike the other reference files this one is not what the Python app gives:
neither Python nor the system's maths library always gives the right last
digit for these functions. Each expected value is the true value worked out
to 400 bits (mpmath) and rounded once to the nearest double.

For each function: values of the kinds the app meets, values over a wide
range of sizes, the special ones (zeros, infinities, not-a-number, the
smallest numbers), and "hard" values: ones where the system library of the
machine that generated the file gave a different last digit from the true
value. A value and its answer are written as the hex of their 8 bytes ("nan"
for not-a-number).
"""

from __future__ import annotations

import json
import math
import random
import struct
import sys
from pathlib import Path

import mpmath

ROOT = Path(__file__).resolve().parents[2]
mpmath.mp.prec = 400
INF, NAN = math.inf, math.nan


def bits(x: float) -> str:
    return "nan" if math.isnan(x) else struct.pack(">d", x).hex()


def nearest(value) -> float:
    """An mpmath number rounded once to the nearest double."""
    return float(value)


ONE = {
    "sin": (mpmath.sin, math.sin), "cos": (mpmath.cos, math.cos), "tan": (mpmath.tan, math.tan),
    "exp": (mpmath.exp, math.exp), "log": (mpmath.log, math.log), "log10": (mpmath.log10, math.log10),
    "atan": (mpmath.atan, math.atan),
}
HALF_PI = nearest(mpmath.pi / 2)
SPECIAL = {
    "sin": [(0.0, 0.0), (-0.0, -0.0), (INF, NAN), (-INF, NAN), (NAN, NAN), (5e-324, 5e-324), (-5e-324, -5e-324)],
    "cos": [(0.0, 1.0), (-0.0, 1.0), (INF, NAN), (-INF, NAN), (NAN, NAN), (5e-324, 1.0)],
    "tan": [(0.0, 0.0), (-0.0, -0.0), (INF, NAN), (-INF, NAN), (NAN, NAN), (5e-324, 5e-324)],
    "exp": [(0.0, 1.0), (-0.0, 1.0), (INF, INF), (-INF, 0.0), (NAN, NAN), (710.0, INF), (-746.0, 0.0), (5e-324, 1.0)],
    "log": [(1.0, 0.0), (0.0, -INF), (-0.0, -INF), (INF, INF), (-1.0, NAN), (-INF, NAN), (NAN, NAN)],
    "log10": [(1.0, 0.0), (0.0, -INF), (-0.0, -INF), (INF, INF), (-1.0, NAN), (NAN, NAN), (10.0, 1.0), (1e22, 22.0),
              (1000.0, 3.0), (0.001, -3.0)],
    "atan": [(0.0, 0.0), (-0.0, -0.0), (INF, HALF_PI), (-INF, -HALF_PI), (NAN, NAN), (5e-324, 5e-324)],
}


def values(name: str, rng: random.Random, count: int) -> list[float]:
    out = []
    for i in range(count):
        if name in ("sin", "cos", "tan"):
            x = [rng.uniform(0, HALF_PI), rng.uniform(-100, 100), rng.uniform(-1e6, 1e6),
                 math.ldexp(rng.uniform(-1, 1), rng.randint(-60, 300))][i % 4]
        elif name == "exp":
            x = [rng.uniform(-20, 20), rng.uniform(-700, 700), math.ldexp(rng.uniform(-1, 1), rng.randint(-60, 9))][i % 3]
        elif name in ("log", "log10"):
            x = [rng.uniform(0, 10) + 1e-300, math.ldexp(rng.uniform(0.5, 1), rng.randint(-1000, 1000)),
                 1 + math.ldexp(rng.uniform(-1, 1), rng.randint(-50, -1))][i % 3]
        else:
            x = [rng.uniform(-50, 50), math.ldexp(rng.uniform(-1, 1), rng.randint(-300, 300))][i % 2]
        out.append(x)
    return out


def main() -> None:
    rng = random.Random(97)
    cases = []
    hard_found = {}
    for name, (exact, system) in ONE.items():
        for x, want in SPECIAL[name]:
            cases.append({"f": name, "x": bits(x), "out": bits(want)})
        for x in values(name, rng, 1500):
            cases.append({"f": name, "x": bits(x), "out": bits(nearest(exact(mpmath.mpf(x))))})
        # values the system library of this machine gets wrong in the last digit
        hard = 0
        for x in values(name, rng, 400000):
            try:
                got = system(x)
            except (ValueError, OverflowError):
                continue
            truth = nearest(exact(mpmath.mpf(x)))
            if got != truth:
                cases.append({"f": name, "x": bits(x), "out": bits(truth), "hard": True})
                hard += 1
                if hard == 150:
                    break
        hard_found[name] = hard
        print(f"{name}: {hard} hard values", flush=True)
    for x, y, want in ((3.0, 4.0, 5.0), (0.0, -0.0, 0.0), (INF, NAN, INF), (NAN, -INF, INF), (NAN, 1.0, NAN), (1.5e308, 1.5e308, INF),
                       (5e-324, 0.0, 5e-324), (-5.0, 12.0, 13.0)):
        cases.append({"f": "hypot", "x": bits(x), "y": bits(y), "out": bits(want)})
    for i in range(1500):
        e = rng.randint(-1000, 1000) if i % 2 else rng.randint(-5, 5)
        x, y = math.ldexp(rng.uniform(-1, 1), e), math.ldexp(rng.uniform(-1, 1), e + rng.randint(-30, 30))
        truth = nearest(mpmath.sqrt(mpmath.mpf(x) ** 2 + mpmath.mpf(y) ** 2))
        cases.append({"f": "hypot", "x": bits(x), "y": bits(y), "out": bits(truth)})
    # powers: whole ones (a filter's gain is a band width to the power of its order) and any
    for x, y, want in ((2.0, 10.0, 1024.0), (0.0, 0.0, 1.0), (5.0, 0.0, 1.0), (-2.0, 3.0, -8.0), (-2.0, 0.5, NAN), (0.0, -1.0, INF),
                       (INF, -1.0, 0.0), (NAN, 0.0, 1.0), (1.0, NAN, 1.0), (2.0, 1024.0, INF), (2.0, -1080.0, 0.0), (10.0, -2.0, 0.01)):
        cases.append({"f": "pow", "x": bits(x), "y": bits(y), "out": bits(want)})
    def powers(count):
        for i in range(count):
            x = [rng.uniform(0, 20), math.ldexp(rng.uniform(0.5, 1), rng.randint(-40, 40))][i % 2]
            y = float(rng.randint(0, 12)) if i % 3 else rng.uniform(-6, 6)
            yield x, y
    for x, y in powers(1500):
        cases.append({"f": "pow", "x": bits(x), "y": bits(y), "out": bits(nearest(mpmath.power(mpmath.mpf(x), mpmath.mpf(y))))})
    hard = 0
    for x, y in powers(400000):
        truth = nearest(mpmath.power(mpmath.mpf(x), mpmath.mpf(y)))
        if math.pow(x, y) != truth:
            cases.append({"f": "pow", "x": bits(x), "y": bits(y), "out": bits(truth), "hard": True})
            hard += 1
            if hard == 150:
                break
    hard_found["pow"] = hard
    print(f"pow: {hard} hard values", flush=True)
    out = ROOT / "tests" / "data" / "exact_math.json"
    out.write_text('{"generated_by": "tests/reference/gen_exact_math.py", "hard": ' + json.dumps(hard_found) + ', "cases": [\n' +
                   ",\n".join(json.dumps(c, separators=(",", ":")) for c in cases) + "\n]}\n", encoding="utf-8")
    print(f"{len(cases)} cases -> tests/data/exact_math.json ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
