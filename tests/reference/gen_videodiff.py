"""Writes tests/data/videodiff.json: the Python app's VideoDiff
(vsg_core/analysis/videodiff.py) on made-up frames, for
src/analysis/videodiff.h; and numpy's random whole numbers, for
src/base/nprandom.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_videodiff.py

No video is read: the frames and fingerprints are described and built here
and, the same way, by the native test runner.

Ops:
  np_integers  default_rng(seed).integers(0, n), count times
  dhash    a 32 x 32 grey frame -> its fingerprint (_compute_dhash)
  match    two lists of fingerprints, a frame rate each, the most bits they
           may differ in -> the matched pairs of times
  analyze  run_native_videodiff with the frame reading replaced by described
           fingerprints -> the result and the log, or the error
  probe_fps  what ffprobe printed for the frame rate -> the rate _probe_fps
           makes of it (23.976 for anything it cannot read, which includes a
           line that ends in a comma), and the arguments it runs ffprobe with

Where several reference frames are equally near a target frame, the Python
app takes the one numpy's sort (not a stable one) puts first, which depends
on the CPU numpy runs on. The native code takes the earliest. "out" is the
Python app run with numpy's sort made stable, which is that rule; "python"
tells whether the Python app as it is, on the machine this ran on, gives the
same.

A frame ("frame"): kind and seed.
  noise   byte i is (x >> 16) & 255 with x going x * 1103515245 + 12345 (31
          bits) from seed * 2654435761
  blocks  one such byte for each 4 x 4 block
  smooth  base + (a * column + b * row + 1000) // 2 - 500 + (a noise byte & 3),
          kept within 0 to 255; base = seed % 200, a = (seed >> 3) % 7 - 3,
          b = (seed >> 6) % 7 - 3
  flat    every pixel seed % 256

Fingerprints of a pair of videos ("videos"), with mix(x) being splitmix64:
  reference frame i   mix(seed * 1000003 + s), s = i, or a for i inside one of
                      "static" [a, b) (a still picture)
  target frame j      the reference frame j + shift (shift2 from frame
                      second_at on), with f bits turned over, f =
                      ((j * 2654435761) >> 11) % (max_flips + 1), bit number
                      (j * 31 + k * 17) % 64 for k below f; or an unrelated
                      mix(seed * 7919 + 21845 + j) when that frame does not
                      exist or j % junk_every == 1
  times               frame number * (1000 / fps), each video its own fps
"""

from __future__ import annotations

import json
import random
import struct
import sys
import types
from collections import Counter
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.analysis import videodiff  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

MASK = (1 << 64) - 1
NUMPY_ARGSORT = np.argsort


def bits(x: float) -> str:
    return struct.pack(">d", float(x)).hex()


def stable_sort(on: bool) -> None:
    np.argsort = (lambda a, *args, **kwargs: NUMPY_ARGSORT(a, kind="stable")) if on else NUMPY_ARGSORT


# ---------------------------------------------------------------- frames

def frame_bytes(kind: str, seed: int) -> bytes:
    x = (seed * 2654435761) & 0x7FFFFFFF

    def noise() -> int:
        nonlocal x
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        return (x >> 16) & 0xFF

    if kind == "noise":
        return bytes(noise() for _ in range(1024))
    if kind == "blocks":
        blocks = [noise() for _ in range(64)]
        return bytes(blocks[(i // 32 // 4) * 8 + (i % 32) // 4] for i in range(1024))
    if kind == "smooth":
        base, a, b = seed % 200, (seed >> 3) % 7 - 3, (seed >> 6) % 7 - 3
        return bytes(max(0, min(255, base + (a * (i % 32) + b * (i // 32) + 1000) // 2 - 500 + (noise() & 3))) for i in range(1024))
    return bytes([seed % 256]) * 1024


def dhash_cases() -> list[dict]:
    cases = []
    for kind, count in (("noise", 60), ("blocks", 60), ("smooth", 120), ("flat", 6)):
        for seed in range(count):
            frame = np.frombuffer(frame_bytes(kind, seed * 37 + 5), dtype=np.uint8).reshape(32, 32)
            cases.append({"op": "dhash", "frame": [kind, seed * 37 + 5], "out": f"{int(videodiff._compute_dhash(frame)):016x}"})
    return cases


# ---------------------------------------------------------------- videos

def mix(x: int) -> int:
    x = (x + 0x9E3779B97F4A7C15) & MASK
    x = ((x ^ (x >> 30)) * 0xBF58476D1CE4E5B9) & MASK
    x = ((x ^ (x >> 27)) * 0x94D049BB133111EB) & MASK
    return x ^ (x >> 31)


def videos(v: dict) -> tuple[list[int], list[float], list[int], list[float]]:
    def scene(i: int) -> int:
        for a, b in v["static"]:
            if a <= i < b:
                return a
        return i

    ref = [mix(v["seed"] * 1000003 + scene(i)) for i in range(v["n_ref"])]
    target = []
    for j in range(v["n_target"]):
        source = j + (v["shift2"] if v["second_at"] is not None and j >= v["second_at"] else v["shift"])
        if not 0 <= source < v["n_ref"] or (v["junk_every"] and j % v["junk_every"] == 1):
            target.append(mix(v["seed"] * 7919 + 21845 + j))
            continue
        h = ref[source]
        for k in range(((j * 2654435761) >> 11) % (v["max_flips"] + 1)):
            h ^= 1 << ((j * 31 + k * 17) % 64)
        target.append(h)
    ms_ref, ms_target = 1000.0 / v["fps_ref"], 1000.0 / v["fps_target"]
    return ref, [i * ms_ref for i in range(len(ref))], target, [j * ms_target for j in range(len(target))]


def describe(n_ref, n_target, seed, shift, max_flips=0, junk_every=0, static=(), second_at=None, shift2=0, fps_ref=24000 / 1001,
             fps_target=24000 / 1001) -> dict:
    return {"n_ref": n_ref, "n_target": n_target, "seed": seed, "shift": shift, "max_flips": max_flips, "junk_every": junk_every,
            "static": [list(s) for s in static], "second_at": second_at, "shift2": shift2, "fps_ref": fps_ref, "fps_target": fps_target}


class Runner:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def _log_message(self, message: str) -> None:
        self.lines.append(message)


def run_python(v: dict, changes: dict):
    ref, ref_ms, target, target_ms = videos(v)
    given = {"ref.mkv": ([np.uint64(h) for h in ref], ref_ms), "target.mkv": ([np.uint64(h) for h in target], target_ms)}
    videodiff._extract_frame_hashes = lambda path, sample_fps, log: given[path]
    runner = Runner()
    try:
        r = videodiff.run_native_videodiff("ref.mkv", "target.mkv", AppSettings().model_copy(update=changes), runner, {})
    except RuntimeError as e:
        return {"error": str(e), "log": runner.lines}
    return {"result": [r.offset_ms, bits(r.raw_offset_ms), r.matched_frames, r.inlier_count, bits(r.inlier_ratio),
                       bits(r.mean_residual_ms), r.confidence, r.ref_frames_extracted, r.target_frames_extracted,
                       r.speed_drift_detected], "log": runner.lines}


def analyze_cases(rng: random.Random) -> list[dict]:
    pal = 25.0
    todo = [
        (describe(300, 300, 1, 0), {}), (describe(300, 300, 2, 12), {}), (describe(300, 300, 3, -12), {}),
        (describe(600, 560, 4, 37, max_flips=3), {}), (describe(600, 560, 5, 37, max_flips=5), {}),
        (describe(600, 560, 6, 37, max_flips=8), {}), (describe(600, 560, 6, 37, max_flips=8), {"videodiff_match_threshold": 8}),
        (describe(600, 560, 7, 37, max_flips=2, junk_every=3), {}), (describe(600, 560, 8, 37, max_flips=2, junk_every=2), {}),
        (describe(400, 400, 9, 5, static=[(100, 180)]), {}), (describe(400, 400, 10, 5, static=[(0, 60), (200, 390)], max_flips=2), {}),
        (describe(400, 400, 11, 0, static=[(0, 400)]), {}),
        (describe(900, 900, 12, 10, second_at=300, shift2=40), {}), (describe(900, 900, 13, 10, second_at=450, shift2=40), {}),
        (describe(900, 900, 14, 10, second_at=600, shift2=40, max_flips=3), {}),
        (describe(900, 900, 15, 10, second_at=450, shift2=12), {}),  # two offsets 83 ms apart: both within reach of one another
        (describe(900, 900, 15, 10, second_at=450, shift2=12), {"videodiff_inlier_threshold_ms": 40.0}),
        (describe(40, 40, 16, 2), {}), (describe(60, 60, 17, 2), {}), (describe(60, 60, 17, 2), {"videodiff_min_matches": 59}),
        (describe(49, 80, 18, 0), {}), (describe(50, 80, 18, 0), {}), (describe(120, 120, 19, 3), {"videodiff_min_matches": 1}),
        (describe(0, 50, 20, 0), {}), (describe(50, 0, 21, 0), {}), (describe(0, 0, 22, 0), {}),
        (describe(300, 300, 23, 400), {}), (describe(300, 300, 24, 0), {"videodiff_match_threshold": 0}),
        (describe(300, 300, 25, 0, max_flips=1), {"videodiff_match_threshold": 0}),
        (describe(300, 300, 26, 0, max_flips=64), {"videodiff_match_threshold": 64, "videodiff_min_matches": 1}),
        (describe(300, 300, 27, 7), {"videodiff_sample_fps": 2.0}), (describe(300, 300, 27, 7), {"videodiff_sample_fps": 0.5}),
        (describe(300, 300, 28, 7), {"videodiff_inlier_threshold_ms": 0.0, "videodiff_min_matches": 1}),
        (describe(300, 300, 29, 7), {"videodiff_inlier_threshold_ms": 1e9}),
        # different speeds: the same frames on two clocks, so the distance grows with time
        (describe(1500, 1500, 30, 0, fps_target=pal), {}), (describe(1500, 1500, 31, 0, fps_target=pal), {"videodiff_inlier_threshold_ms": 5000.0}),
        (describe(1500, 1500, 32, 0, fps_ref=pal, max_flips=2), {"videodiff_inlier_threshold_ms": 900.0}),
        (describe(700, 700, 33, 0, fps_target=24.0), {}), (describe(700, 700, 34, 3, fps_ref=30000 / 1001, fps_target=30000 / 1001), {}),
        (describe(2500, 2400, 35, 61, max_flips=3, junk_every=7, static=[(500, 520), (1800, 1900)]), {}),
        (describe(2500, 2400, 36, -30, max_flips=4, junk_every=5), {}),
        # a step of one frame part of the way in: how far the distance goes with time is sqrt(3 p (1 - p)) for a
        # step at share p of the file, which is 0.75 at a quarter (drift) and 0.69 at a fifth (none)
        (describe(900, 900, 70, 10, second_at=225, shift2=11), {}), (describe(900, 900, 71, 10, second_at=180, shift2=11), {}),
        (describe(900, 900, 72, 10, second_at=700, shift2=9), {}), (describe(900, 900, 73, 10, second_at=450, shift2=11), {}),
        # exactly as many inliers as each confidence asks for, and one fewer
        (describe(100, 100, 74, 0), {}), (describe(99, 99, 75, 0), {}), (describe(50, 50, 76, 0), {}),
        (describe(49, 49, 77, 0), {"videodiff_min_matches": 40}),
        # exactly the share of inliers each asks for: 70 of 100, 170 of 200
        (describe(200, 100, 80, 0, second_at=70, shift2=60), {}), (describe(200, 100, 81, 0, second_at=69, shift2=60), {}),
        (describe(400, 200, 82, 0, second_at=170, shift2=60), {}), (describe(400, 200, 83, 0, second_at=169, shift2=60), {}),
    ]
    for seed in range(40, 70):
        n = rng.choice([80, 150, 400, 1000])
        todo.append((describe(n, n - rng.randrange(0, 30), seed, rng.randint(-25, 25), max_flips=rng.choice([0, 2, 4, 6, 9]),
                              junk_every=rng.choice([0, 0, 4, 9]),
                              static=[(a, a + rng.randrange(2, 40))] if (a := rng.randrange(0, n - 50)) % 3 == 0 else [],
                              second_at=rng.choice([None, None, n // 2]), shift2=rng.randint(-25, 25)),
                     rng.choice([{}, {}, {"videodiff_match_threshold": 3}, {"videodiff_match_threshold": 9},
                                 {"videodiff_min_matches": 20}, {"videodiff_inlier_threshold_ms": 30.0}])))
    cases = []
    for v, changes in todo:
        stable_sort(True)
        out = run_python(v, changes)
        stable_sort(False)
        as_is = run_python(v, changes)
        cases.append({"op": "analyze", "videos": v, "settings": changes, "python": "same" if as_is == out else "another answer",
                      "out": out})
    return cases


def match_cases() -> list[dict]:
    cases = []
    for v, max_hamming in [(describe(30, 30, 100, 0), 5), (describe(30, 30, 101, 3, max_flips=6), 5), (describe(30, 30, 101, 3, max_flips=6), 2),
                           (describe(80, 70, 102, -4, max_flips=3, static=[(10, 40)]), 5), (describe(80, 70, 103, 2, junk_every=2), 5),
                           (describe(64, 64, 104, 0, max_flips=20), 64), (describe(64, 64, 105, 0, max_flips=20), 20),
                           (describe(64, 64, 106, 1, max_flips=4), 0), (describe(5, 90, 107, 0, max_flips=1), 5),
                           (describe(90, 5, 108, 30, max_flips=1), 5), (describe(0, 5, 109, 0), 5), (describe(5, 0, 110, 0), 5),
                           (describe(40, 40, 111, 0, static=[(0, 40)]), 5), (describe(40, 60, 112, 0, static=[(0, 40)], max_flips=2), 5)]:
        ref, ref_ms, target, target_ms = videos(v)
        answers = []
        for stable in (True, False):
            stable_sort(stable)
            lines: list[str] = []
            pairs = videodiff._match_frames([np.uint64(h) for h in ref], ref_ms, [np.uint64(h) for h in target], target_ms, max_hamming,
                                            lines.append)
            answers.append([[bits(a), bits(b)] for a, b in pairs])
        cases.append({"op": "match", "videos": v, "max_hamming": max_hamming, "python": "same" if answers[0] == answers[1] else
                      "another answer", "out": answers[0]})
    return cases


def integer_cases() -> list[dict]:
    cases = []
    for seed in (42, 0, 1, 7, 2**32 - 1, 2**32, 2**40 + 12345, 2**63, 2**64 - 1):
        # (with n = 3 * 2**30 and 2**31 + 1, and 3 * 2**61 for 64-bit draws, a quarter to a half of the draws are
        # thrown away and drawn again)
        for n in (1, 2, 3, 10, 1000, 34567, 2**16, 2**31, 2**31 + 1, 3 * 2**30, 2**32 - 2, 2**32 - 1, 2**32, 2**32 + 1, 2**40 + 3,
                  2**62, 3 * 2**61, 2**63 - 1):
            rng = np.random.default_rng(seed)
            count = 40 if seed != 42 else 400
            cases.append({"op": "np_integers", "seed": str(seed), "n": str(n), "out": [str(int(rng.integers(0, n))) for _ in range(count)]})
    return cases


def probe_cases() -> list[dict]:
    cases = []
    asked: list[list[str]] = []
    for text in ["24000/1001\n", "30000/1001,\n", "25/1\n", "", "N/A\n", "0/0\n", "0/1\n", "30000/1001\n30000/1001\n", " 25/1 \n",
                 "29.97\n", "1e3/1\n", "25/1/1\n", "2997/100\n", "+25/1\n", "25 / 2\n", "abc/def\n", "-24/1\n", ".5\n", "12/\n",
                 "/12\n", "24000/1001,\n", "60000/1001\n", "50/1\n", "24/1\n", "1/0\n", "25,\n", ",\n", "25/1\r\n", "\n\n", "1001\n"]:
        def answered(cmd, **kwargs):
            asked.append(cmd)
            return types.SimpleNamespace(stdout=text)

        videodiff.subprocess.run = answered
        cases.append({"op": "probe_fps", "text": text, "command": None, "out": [bits(videodiff._probe_fps("/a folder/video 1.mkv")), None]})
        cases[-1]["out"][1] = asked[-1]
    return cases


def main() -> None:
    rng = random.Random(20261116)
    cases = integer_cases() + dhash_cases() + match_cases() + analyze_cases(rng) + probe_cases()
    stable_sort(False)
    out = ROOT / "tests" / "data" / "videodiff.json"
    out.write_text(json.dumps({"videodiff": "tests/reference/gen_videodiff.py", "numpy": np.__version__, "cases": cases},
                              separators=(",", ":"), ensure_ascii=False) + "\n", encoding="utf-8")
    print(out, out.stat().st_size, "bytes;", dict(Counter(c["op"] for c in cases)))
    for op in ("match", "analyze"):
        print(op, dict(Counter(c["python"] for c in cases if c["op"] == op)))
    analyzed = [c["out"] for c in cases if c["op"] == "analyze"]
    print("errors:", sum("error" in o for o in analyzed), "| confidence:", dict(Counter(o["result"][6] for o in analyzed if "result" in o)),
          "| drift:", sum(o["result"][9] for o in analyzed if "result" in o))


if __name__ == "__main__":
    main()
