"""Writes tests/data/filters.json: the band-pass filter's coefficients and
filtered samples, for src/analysis/filtering.h.

Run it with a Python that has scipy and mpmath and can import the Python
app, from the repo root:

    python tests/reference/gen_filters.py

The expected coefficients are not scipy's own: those depend on the CPU (its
tan on AVX-512, numpy's complex arithmetic on fused multiply-add). They are
scipy's sequence of steps (filter_design.py, next to this file, checked here
against scipy itself) with every maths function on the way correctly rounded
(mpmath at 400 bits). Refusals are scipy's own, word for word.

Cases:
  butter   order, low, high (fractions of Nyquist, as bits) -> b and a as bits, or scipy's refusal
  lfilter  a filter (order, low, high) and samples made from a seed -> the SHA-256 of the
           filtered 32-bit samples and the first eight of them
  apply    the Python app's apply_bandpass: sample rate, cut-offs in Hz, order, samples
           -> the SHA-256 of what comes back and the log lines
"""

from __future__ import annotations

import hashlib
import json
import math
import random
import struct
import sys
from pathlib import Path

import mpmath
import numpy as np
from scipy.signal import butter, lfilter

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(ROOT / "tests" / "reference"))

import filter_design as fd  # noqa: E402

from vsg_core.analysis.correlation.filtering import apply_bandpass  # noqa: E402

mpmath.mp.prec = 400


def mp(x: float):
    return mpmath.mpf(x)


EXACT = fd.Functions(
    tan=lambda x: float(mpmath.tan(mp(x))),
    sin=lambda x: float(mpmath.sin(mp(x))),
    cos=lambda x: float(mpmath.cos(mp(x))),
    hypot=lambda x, y: float(mpmath.sqrt(mp(x) ** 2 + mp(y) ** 2)),
    power=lambda x, n: float(mp(x) ** n),
    square=lambda x: x * x,
)


def bits(x: float) -> str:
    return struct.pack(">d", x).hex()


def samples(seed: int, count: int) -> list[float]:
    """Samples in [-1, 1) that 32-bit floats hold exactly; the same in tests/unit/analysis_cases.cpp."""
    x, out = seed & 0x7FFFFFFF, []
    for _ in range(count):
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        out.append((((x >> 8) & 0xFFFF) - 32768) / 32768.0)
    return out


def as_f32(values) -> bytes:
    return np.asarray(values, dtype=np.float64).astype(np.float32).tobytes()


def filtered(b: list[float], a: list[float], x: list[float]) -> bytes:
    """What the filter gives as 32-bit samples: the step-by-step loop; one coefficient is a plain gain."""
    if len(a) == 1:
        return as_f32([v * (b[0] / a[0]) for v in x])
    return as_f32(fd.lfilter(b, a, x))


def main() -> None:
    rng = random.Random(101)
    cases = []
    settings = [(5, 300.0 / 24000, 3400.0 / 24000), (5, 300.0 / 22050, 3400.0 / 22050), (0, 0.1, 0.5), (1, 0.1, 0.5)]
    settings += [(order, 300.0 / 24000, 3400.0 / 24000) for order in range(1, 13)]
    settings += [(5, lo / (0.5 * sr), hi / (0.5 * sr)) for sr in (48000, 44100, 96000, 22050, 8000)
                 for lo, hi in ((300.0, 3400.0), (100.0, 3000.0), (80.0, 3900.0))]
    for _ in range(400):
        sr = rng.choice([48000, 48000, 44100, 96000, 22050, 16000])
        lo, hi = rng.uniform(20, 1000), rng.uniform(1500, min(12000, sr / 2 - 100))
        settings.append((rng.choice([1, 2, 3, 4, 5, 5, 5, 6, 7, 8, 10, 12, 16]), lo / (0.5 * sr), hi / (0.5 * sr)))
    settings += [(5, 1e-6, 0.999999), (3, 0.4999, 0.5), (5, 1e-9, 1e-8), (2, 0.9, 0.99999), (20, 0.05, 0.3)]
    scipy_same = scipy_checked = 0
    for order, low, high in settings:
        b, a = fd.butter_bandpass(order, low, high, EXACT) if order else ([1.0], [1.0])
        sb, sa = butter(order, [low, high], btype="band")
        scipy_checked += 1
        scipy_same += (not np.iscomplexobj(sa)) and list(sb) == b and list(sa) == a
        cases.append({"op": "butter", "order": order, "low": bits(low), "high": bits(high),
                      "out": {"b": [bits(v) for v in b], "a": [bits(v) for v in a]}})
    for order, low, high in ((5, 0.0, 0.5), (5, -0.1, 0.5), (5, 0.5, 0.5), (5, 0.6, 0.5), (5, 0.1, 1.0), (5, 0.1, 1.5),
                             (-1, 0.1, 0.5), (-3, 0.0, 0.5), (-3, 0.5, 0.1), (5, float("nan"), 0.5), (5, 0.1, float("nan")),
                             (5, 0.5, 0.0), (5, 1.2, 1.5), (-2, 0.1, 1.0), (5, float("inf"), 0.5)):
        try:
            butter(order, [low, high], btype="band")
            raise AssertionError((order, low, high))
        except ValueError as error:
            cases.append({"op": "butter", "order": order, "low": bits(low), "high": bits(high), "out": {"error": str(error)}})

    # the filter loop on its own: against scipy's lfilter first (the same coefficients in both), then recorded
    check_b, check_a = butter(5, [300 / 24000, 3400 / 24000], btype="band")
    x = samples(9, 4000)
    assert as_f32(lfilter(check_b, check_a, np.asarray(x, dtype=np.float32))) == as_f32(fd.lfilter(list(check_b), list(check_a), x))
    for order, low, high, seed, count in [(5, 300.0 / 24000, 3400.0 / 24000, 1, 20000), (5, 300.0 / 24000, 3400.0 / 24000, 2, 1),
                                          (5, 300.0 / 24000, 3400.0 / 24000, 3, 0), (0, 0.1, 0.5, 4, 500), (1, 0.1, 0.5, 5, 3000),
                                          (12, 0.05, 0.4, 6, 3000), (2, 0.9, 0.99999, 7, 3000), (5, 1e-6, 0.999999, 8, 3000)] + \
            [(rng.choice([2, 3, 5, 8]), rng.uniform(0.001, 0.05), rng.uniform(0.08, 0.6), rng.randrange(1, 10**6), 2500) for _ in range(12)]:
        b, a = fd.butter_bandpass(order, low, high, EXACT) if order else ([1.0], [1.0])
        out = filtered(b, a, samples(seed, count))
        cases.append({"op": "lfilter", "order": order, "low": bits(low), "high": bits(high), "seed": seed, "count": count,
                      "out": [hashlib.sha256(out).hexdigest(), out[:32].hex()]})

    # the Python app's own function: what comes back and what is logged
    for sr, lowcut, highcut, order, seed, count in [(48000, 300.0, 3400.0, 5, 11, 6000), (44100, 300.0, 3400.0, 5, 12, 6000),
                                                    (48000, 80.0, 8000.0, 3, 13, 3000), (48000, 300.0, 3400.0, 0, 14, 2000),
                                                    (48000, 3400.0, 300.0, 5, 15, 500), (48000, 0.0, 3400.0, 5, 16, 500),
                                                    (48000, 300.0, 24000.0, 5, 17, 500), (48000, 300.0, 30000.0, 5, 18, 500),
                                                    (48000, 300.0, 3400.0, -1, 19, 500), (0, 300.0, 3400.0, 5, 20, 500),
                                                    (48000, -5.0, 3400.0, 5, 21, 500), (8000, 300.0, 3400.0, 5, 22, 3000),
                                                    (8000, 300.0, 4000.0, 5, 23, 500), (48000, 300.0, 3400.0, 5, 24, 0)]:
        x = samples(seed, count)
        lines: list[str] = []
        got = apply_bandpass(np.asarray(x, dtype=np.float32), sr, lowcut, highcut, order, lines.append)
        if lines:   # refused: the samples come back as they were
            assert got.tobytes() == as_f32(x)
            out = got.tobytes()
        else:       # filtered: the expected samples are the exact design's, not this machine's scipy's
            nyquist = 0.5 * sr
            b, a = fd.butter_bandpass(order, lowcut / nyquist, highcut / nyquist, EXACT) if order else ([1.0], [1.0])
            out = filtered(b, a, x)
        cases.append({"op": "apply", "sr": sr, "lowcut": bits(lowcut), "highcut": bits(highcut), "order": order, "seed": seed,
                      "count": count, "out": [hashlib.sha256(out).hexdigest(), lines]})

    out_path = ROOT / "tests" / "data" / "filters.json"
    out_path.write_text('{"generated_by": "tests/reference/gen_filters.py", "scipy_same": ' +
                        json.dumps([scipy_same, scipy_checked]) + ', "cases": [\n' +
                        ",\n".join(json.dumps(c, separators=(",", ":")) for c in cases) + "\n]}\n", encoding="utf-8")
    print(f"{len(cases)} cases -> tests/data/filters.json ({out_path.stat().st_size // 1024} KB)")
    print(f"scipy on this machine gives the same coefficients on {scipy_same} of {scipy_checked} settings")


if __name__ == "__main__":
    main()
