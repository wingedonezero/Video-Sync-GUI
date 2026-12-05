"""Made-up audio for the GPU correlation's reference, built the same way by
the generator (gen_gpu_correlate.py) and by the test (test_gpu_correlate.py),
so the samples themselves need not be committed.

Only whole-number arithmetic and a fixed hash go into a sample, so every
machine and every Python builds the same 32-bit floats: noise is the output of
SHAKE-256 read as 16-bit numbers, and a sample is such a number times a power
of two.

A signal pair is a row of segments, one per kind, each two windows long. The
second signal of a segment is the first one changed in the way the kind says
(later, earlier, a faint copy under other noise, ...).
"""

import hashlib
import sys
from array import array

SCALE = 2.0**-15


def noise(seed: str, n: int) -> list[int]:
    """n whole numbers from -8192 to 8191."""
    raw = array("h")
    raw.frombytes(hashlib.shake_256(seed.encode()).digest(2 * n))
    if sys.byteorder == "big":
        raw.byteswap()
    return [v >> 2 for v in raw]


def shifted(x: list[int], d: int) -> list[int]:
    """x delayed by d samples (d < 0: earlier); zeros where nothing is known."""
    if d >= 0:
        return [0] * d + x[: len(x) - d]
    return x[-d:] + [0] * -d


def segment_delay(seed: str, window: int) -> int:
    """The delay a segment uses: 1 to a quarter of the window."""
    return 1 + int.from_bytes(hashlib.sha256(seed.encode()).digest()[:4], "little") % max(1, window // 4)


def segment(seed: str, kind: str, window: int) -> tuple[list[float], list[float]]:
    n = 2 * window
    base, other = noise(seed + "/base", n), noise(seed + "/other", n)
    d = segment_delay(seed, window)
    scale = SCALE
    ref = base
    if kind == "later":
        tgt = shifted(base, d)
    elif kind == "earlier":
        tgt = shifted(base, -d)
    elif kind.startswith("faint/"):  # faint/<n>: a copy at 1/n of its level, under other noise
        part = int(kind.split("/")[1])
        tgt = [o + b // part for o, b in zip(other, shifted(base, d))]
    elif kind.startswith("echo/"):  # echo/<n>: the copy, and a weaker one n slices of 512 samples after it
        gap = 512 * int(kind.split("/")[1])
        tgt = [a + (3 * b) // 4 for a, b in zip(shifted(base, d), shifted(base, d + gap))]
    elif kind == "unrelated":
        tgt = other
    elif kind == "same":
        tgt = base
    elif kind == "silence_both":
        ref, tgt = [0] * n, [0] * n
    elif kind == "silence_one":
        tgt = [0] * n
    elif kind == "constant":
        ref, tgt = [8192] * n, [-16384] * n
    elif kind == "square":  # a repeating wave: many lags fit equally well
        ref = [6000 if (i // 24) % 2 == 0 else -6000 for i in range(n)]
        tgt = shifted(ref, d)
    elif kind == "quiet":
        tgt = shifted(base, d)
        scale = 2.0**-27
    elif kind == "clipped":
        ref = [max(-8192, min(8191, 4 * v)) for v in base]
        tgt = shifted(ref, d)
    elif kind == "inverted":
        tgt = [-v for v in shifted(base, d)]
    elif kind in ("not_a_number", "infinite"):  # one sample that is no number; set below
        tgt = shifted(base, d)
    else:
        raise ValueError(kind)
    ref_f, tgt_f = [v * scale for v in ref], [v * scale for v in tgt]
    if kind == "not_a_number":
        ref_f[n // 2] = float("nan")
    if kind == "infinite":
        tgt_f[n // 2] = float("inf")
    return ref_f, tgt_f


def build(seed: str, window: int, kinds: list[str]) -> tuple[array, array]:
    """Both signals as 32-bit floats: the segments of kinds, one after another."""
    ref, tgt = array("f"), array("f")
    for i, kind in enumerate(kinds):
        r, t = segment(f"{seed}/{i}/{kind}", kind, window)
        ref.extend(r)
        tgt.extend(t)
    if sys.byteorder == "big":
        ref.byteswap()
        tgt.byteswap()
    return ref, tgt


def window_starts(window: int, segments: int) -> list[int]:
    """Per segment: its first half, its second half, one in between, and (but
    for the last) one that is half in the next segment."""
    starts = []
    for s in range(segments):
        at = s * 2 * window
        starts += [at, at + window // 2, at + window]
        if s + 1 < segments:
            starts.append(at + window + window // 2)
    return starts
