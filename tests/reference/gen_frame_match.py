"""Reference for src/analysis/frame_match (the frame matcher of video-verified
sync, everything but decoding frames and describing them): the Python app's
own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_frame_match.py

Writes tests/data/frame_match.json. The native code is run on the same cases
by `vsg-unit frame-match`, which prints every float as its 8 bytes in hex;
the test compares them with the floats here bit for bit, and the log lines
and the report as text.

No video and no GPU are used. A case describes two made-up videos by rule
(frame count, rate, the time of every frame, holes in the timeline, which
picture each frame shows) and both sides build the same frame descriptors
from the same small formula (unit(), below): whole-number arithmetic turned
into 32-bit floats that are exact, so numpy and C++ hold the same bits. The
Python matcher runs with its own cosine_slide on them; only the two things
that need a video are stood in for (open_clip, and a backend whose score()
looks the descriptors up).

The clock is stood in for too (every reading 0.25 s after the last), so the
times in the log are the same on both sides.
"""

import json
import math
import os
import random
import struct
import sys
import types
from fractions import Fraction
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")

import numpy as np  # noqa: E402

from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.video_verified import preprocessing, sliding_matcher  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.video_verified.backends.base import BackendResult  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.video_verified.sliding_core import (  # noqa: E402
    compute_gradient, cosine_slide, probe_timeline_integrity)

RNG = random.Random(20261114)
WORK = ROOT / "build" / "reference-tmp" / "frame_match"
MASK = (1 << 64) - 1


def bits(x) -> str:
    x = float(x)
    return "nan" if math.isnan(x) else struct.pack(">d", x).hex()


def enc(x):
    """A value of an answer: every float as its bits, the rest as it is."""
    if isinstance(x, (bool, np.bool_)):
        return bool(x)
    if isinstance(x, (int, np.integer)):
        return int(x)
    if isinstance(x, (float, np.floating)):
        return bits(x)
    if isinstance(x, dict):
        return {k: enc(v) for k, v in x.items()}
    if isinstance(x, (list, tuple)):
        return [enc(v) for v in x]
    return x


# ---- the made-up descriptors: the same numbers on both sides ----


def splitmix(x: int) -> int:
    x = (x + 0x9E3779B97F4A7C15) & MASK
    z = ((x ^ (x >> 30)) * 0xBF58476D1CE4E5B9) & MASK
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK
    return z ^ (z >> 31)


def unit(seed: int, a: int, b: int) -> float:
    """A number in [-1, 1) with 24 bits: exact as a 32-bit float."""
    v = splitmix(splitmix(splitmix(seed) ^ (a & MASK)) ^ b) >> 40
    return (v - (1 << 23)) / (1 << 23)


def row(seed: int, a: int, dim: int) -> np.ndarray:
    return np.array([unit(seed, a, b) for b in range(dim)], dtype=np.float32)


# ---- a made-up video ----


def slot_of(clip: dict, n: int) -> int:
    """The time slot of frame n: its number, plus one for every hole at or before it."""
    return n + sum(1 for h in clip.get("holes", []) if h <= n) * clip.get("hole_size", 1)


def time_of(clip: dict, n: int):
    """Frame n's time in seconds, or None where the case says it cannot be read."""
    for lo, hi in clip.get("no_time", []):
        if lo <= n < hi:
            return None
    num, den = clip["fps"]
    t = clip.get("start", 0.0) + (slot_of(clip, n) * den) / num
    if clip.get("whole_ms"):
        t = round(t * 1000) / 1000.0
    return t


def content_of(clip: dict, n: int) -> int:
    """Which picture frame n shows: the picture of its time slot, moved by the case's shifts.
    Inside a "freeze" every frame shows one and the same picture."""
    for lo, hi in clip.get("freeze", []):
        if lo <= n < hi:
            return -1000 - lo
    c = slot_of(clip, n) - clip.get("shift", 0)
    for start, extra in clip.get("breaks", []):
        if n >= start:
            c -= extra
    return c


class FakeFrame:
    def __init__(self, t):
        self.props = {} if t is None else {"_AbsoluteTime": t}


class FakeClip:
    def __init__(self, clip: dict, which: int):
        self.spec = clip
        self.which = which
        self.fps = types.SimpleNamespace(numerator=clip["fps"][0], denominator=clip["fps"][1])
        self.num_frames = clip["frames"]
        self.width = clip.get("width", 1920)
        self.height = clip.get("height", 1080)

    def get_frame(self, n):
        return FakeFrame(time_of(self.spec, n))


def fake_open(case):
    def open_clip(video_path, vs, temp_dir=None):
        if case.get("open_error"):
            raise RuntimeError(case["open_error"])
        spec = case["source"] if video_path == case["source_video"] else case["target"]
        clip = FakeClip(spec, 0 if spec is case["source"] else 1)
        # as the real open_clip: frame 0's time, 0.0 when it cannot be read
        try:
            start = float(clip.get_frame(0).props.get("_AbsoluteTime", 0.0))
        except Exception:
            start = 0.0
        return clip, clip, start
    return open_clip


class FakeBackend:
    needs_subprocess = False
    weights_filename = None

    def __init__(self, case, name):
        self.case = case
        self.name = name
        self.display_name = {"sscd_mixup": "SSCD disc_mixup", "phash": "pHash (GPU)"}.get(name, name)
        self.calls = 0
        self.cache = {}

    def load(self, device, settings):
        err = self.case.get("load_error")
        if err:
            raise (FileNotFoundError if err["kind"] == "missing" else RuntimeError)(err["text"])

    def describe(self, clip, frames):
        frames[0]  # as the real backends begin (frame_nums[0]): a window of no frames is an IndexError
        d = self.case["descriptors"]
        dim, seed, scale = d["dim"], d["seed"], np.float32(d["noise"][clip.which])
        rows = []
        for n in frames:
            key = (clip.which, n)
            if key not in self.cache:
                base = row(seed, content_of(clip.spec, n) + (1 << 40), dim)
                noise = row(seed ^ (0x5555 + clip.which), n, dim)
                self.cache[key] = base + noise * scale
            rows.append(self.cache[key])
        return np.stack(rows)

    def score(self, src_rgb, src_frames, tgt_rgb, tgt_frames, device, batch_size, settings):
        call = self.calls
        self.calls += 1
        for failing in self.case.get("fail_scored", []):
            if failing["call"] == call:
                raise RuntimeError(failing["text"])
        scores, counts = cosine_slide(self.describe(src_rgb, src_frames), self.describe(tgt_rgb, tgt_frames))
        return BackendResult(scores=scores, match_counts=counts, descriptor_dim=self.case["descriptors"]["dim"], extract_time_s=0.0, score_time_s=0.0)

    def cleanup(self):
        pass


class FakeTime:
    def __init__(self):
        self.calls = 0

    def time(self):
        self.calls += 1
        return self.calls * 0.25


class Runner:
    def __init__(self):
        self.lines = []

    def _log_message(self, msg):
        self.lines.append(msg)


def settings_of(case):
    s = case.get("settings", {})
    return AppSettings(
        video_verified_window_seconds=s.get("window", 2),
        video_verified_slide_range_seconds=s.get("slide", 1),
        video_verified_num_positions=s.get("positions", 9),
        video_verified_batch_size=s.get("batch", 32),
    )


def run_match(case: dict) -> dict:
    folder = WORK / case["name"]
    folder.mkdir(parents=True, exist_ok=True)
    for old in folder.glob("report/*"):
        old.unlink()
    here = os.getcwd()
    os.chdir(folder)
    runner = Runner()
    backend = FakeBackend(case, case.get("backend", "sscd_mixup"))
    try:
        with mock.patch.object(sliding_matcher, "open_clip", fake_open(case)), \
                mock.patch.object(sliding_matcher, "get_backend", lambda name: backend), \
                mock.patch.object(sliding_matcher, "time", FakeTime()):
            final, details = sliding_matcher.calculate_sliding_offset(
                source_video=case["source_video"],
                target_video=case["target_video"],
                total_delay_ms=case.get("total_delay_ms", 0.0),
                global_shift_ms=case.get("global_shift_ms", 0.0),
                settings=settings_of(case),
                runner=runner,
                debug_output_dir=Path("report") if case.get("report") else None,
                source_key=case.get("source_key", ""),
                backend_name=backend.name,
            )
        reports = {p.name: p.read_text(encoding="utf-8") for p in sorted(Path("report").glob("*"))} if case.get("report") else {}
    finally:
        os.chdir(here)
    return {"final_offset_ms": bits(final), "details": enc(details), "log": runner.lines, "reports": reports}


def clip(frames, fps=(24000, 1001), **more):
    return {"frames": frames, "fps": list(fps), **more}


def match_case(name, source, target, **more):
    case = {"name": name, "source_video": f"/videos/Source 2/{name}.mkv", "target_video": f"/videos/Source 1/{name} target.mkv",
            "source": source, "target": target, "descriptors": {"dim": 32, "seed": RNG.randrange(1 << 32), "noise": [0.0, 0.0]}}
    for key, value in more.items():
        if key in ("dim", "noise"):
            case["descriptors"][key] = value
        else:
            case[key] = value
    return case


def match_cases() -> list[dict]:
    film = (24000, 1001)
    cases = [
        # ---- plain matches ----
        match_case("same", clip(1500), clip(1500)),
        match_case("target_later_3", clip(1500), clip(1500, shift=3), total_delay_ms=125.0),
        match_case("target_earlier_7", clip(1500), clip(1500, shift=-7), total_delay_ms=-292.0),
        match_case("with_global_shift", clip(1500), clip(1500, shift=2), total_delay_ms=583.4, global_shift_ms=500.0),
        match_case("negative_global_shift", clip(1500), clip(1500, shift=-2), total_delay_ms=-83.4, global_shift_ms=-0.5),
        match_case("far_24_frames", clip(1500), clip(1500, shift=24), settings={"window": 2, "slide": 2}, total_delay_ms=1001.0),
        match_case("beyond_the_slide", clip(1500), clip(1500, shift=40)),
        match_case("dim_512", clip(800), clip(800, shift=1), dim=512, settings={"positions": 3}),
        match_case("dim_1024_phash", clip(600), clip(600, shift=-1), dim=1024, settings={"positions": 2, "window": 1}, backend="phash"),
        match_case("dim_1", clip(600), clip(600), dim=1, settings={"positions": 3}),
        match_case("dim_9", clip(600), clip(600, shift=2), dim=9, settings={"positions": 3}),
        # ---- noise: where the confidence levels part ----
        match_case("noise_small", clip(1500), clip(1500, shift=1), noise=[0.0, 0.0625]),
        match_case("noise_eighth", clip(1500), clip(1500, shift=1), noise=[0.0, 0.125]),
        match_case("noise_quarter", clip(1500), clip(1500, shift=1), noise=[0.0, 0.25]),
        match_case("noise_half", clip(1500), clip(1500, shift=1), noise=[0.0, 0.5]),
        match_case("noise_both", clip(1500), clip(1500, shift=1), noise=[0.125, 0.125]),
        match_case("noise_loud", clip(1500), clip(1500, shift=1), noise=[2.0, 4.0]),
        match_case("unrelated", clip(1500), clip(1500, shift=100000)),
        # ---- places that disagree ----
        match_case("one_place_off", clip(1800), clip(1800, shift=2, breaks=[[1500, 3]])),
        match_case("two_places_off", clip(1800), clip(1800, shift=2, breaks=[[1300, 3]])),
        match_case("three_places_off", clip(1800), clip(1800, shift=2, breaks=[[1150, -4]])),
        match_case("half_and_half", clip(1800), clip(1800, shift=0, breaks=[[900, 5]]), settings={"positions": 8}),
        match_case("tie_first_wins", clip(1800), clip(1800, shift=1, breaks=[[900, -2]]), settings={"positions": 2}),
        match_case("three_answers", clip(2400), clip(2400, shift=0, breaks=[[800, 2], [1600, 3]]), settings={"positions": 9}),
        match_case("seven_of_ten", clip(2400), clip(2400, shift=0, breaks=[[1720, 2]]), settings={"positions": 10}),
        match_case("nine_of_ten", clip(2400), clip(2400, shift=0, breaks=[[2100, 2]]), settings={"positions": 10}),
        # exactly seven and nine places of ten (the break lies between two windows)
        match_case("exactly_seven_of_ten", clip(2400), clip(2400, shift=0, breaks=[[1600, 2]]), settings={"positions": 10}),
        match_case("exactly_nine_of_ten", clip(2400), clip(2400, shift=0, breaks=[[2000, 2]]), settings={"positions": 10}),
        match_case("exactly_six_of_ten", clip(2400), clip(2400, shift=0, breaks=[[1400, 2]]), settings={"positions": 10}),
        match_case("exactly_eight_of_ten", clip(2400), clip(2400, shift=0, breaks=[[1800, 2]]), settings={"positions": 10}),
        # a still picture: every shift scores the same, and the first one is taken
        match_case("all_one_picture", clip(900, freeze=[[0, 900]]), clip(900, freeze=[[0, 900]]), settings={"positions": 4}),
        match_case("a_still_stretch", clip(1500, freeze=[[600, 900]]), clip(1500, freeze=[[600, 900]], shift=0), settings={"positions": 9}),
        match_case("still_with_noise", clip(900, freeze=[[0, 900]]), clip(900, freeze=[[0, 900]]), settings={"positions": 4}, noise=[0.0, 0.125]),
        # many places with scores that are not round numbers (how their mean is added up)
        match_case("twelve_noisy", clip(2400), clip(2400, shift=1), settings={"positions": 12, "window": 1}, noise=[0.0625, 0.25]),
        match_case("sixteen_noisy", clip(2400), clip(2400, shift=-1), settings={"positions": 16, "window": 1}, noise=[0.125, 0.125]),
        match_case("twenty_noisy", clip(3000), clip(3000, shift=2), settings={"positions": 20, "window": 1}, noise=[0.25, 0.0625]),
        match_case("thirty_noisy", clip(3000), clip(3000), settings={"positions": 30, "window": 1}, noise=[0.125, 0.25]),
        match_case("nine_of_ten_noisy", clip(2400), clip(2400, shift=0, breaks=[[2100, 2]]), settings={"positions": 10}, noise=[0.0, 0.25]),
        # ---- the settings ----
        match_case("one_position", clip(1200), clip(1200, shift=1), settings={"positions": 1}),
        match_case("no_positions", clip(1200), clip(1200), settings={"positions": 0}),
        match_case("twenty_positions", clip(3000), clip(3000, shift=-3), settings={"positions": 20, "window": 1, "slide": 1}),
        match_case("wide_slide", clip(1500), clip(1500, shift=5), settings={"window": 1, "slide": 5, "positions": 4}),
        match_case("no_slide", clip(1500), clip(1500), settings={"window": 2, "slide": 0, "positions": 4}),
        match_case("no_window", clip(600), clip(600), settings={"window": 0, "slide": 1, "positions": 3}),
        match_case("batch_named", clip(900), clip(900), settings={"batch": 7, "positions": 2}),
        # ---- rates ----
        match_case("pal", clip(1500, (25, 1)), clip(1500, (25, 1), shift=2)),
        match_case("ntsc", clip(1800, (30000, 1001)), clip(1800, (30000, 1001), shift=-2)),
        match_case("rate_60", clip(3000, (60000, 1001)), clip(3000, (60000, 1001), shift=4), settings={"window": 1, "slide": 1, "positions": 5}),
        match_case("rates_a_hair_apart", clip(1500, (24000, 1001)), clip(1500, (24, 1), shift=1)),
        match_case("hair_apart_late_start", clip(1500, (24000, 1001), start=30.0), clip(1500, (24, 1), shift=-719)),
        match_case("rates_just_within", clip(1500, (10000, 1000)), clip(1500, (10100, 1000))),
        match_case("rates_just_beyond", clip(1500, (100000, 10000)), clip(1500, (101001, 10000))),
        match_case("film_against_pal", clip(1500, film), clip(1500, (25, 1))),
        match_case("pal_against_film", clip(1500, (25, 1)), clip(1500, film), total_delay_ms=40.0, global_shift_ms=10.0),
        match_case("odd_rate", clip(1200, (1000000, 41373)), clip(1200, (1000000, 41373), shift=1)),
        # ---- the ends of the videos ----
        match_case("target_short", clip(1500), clip(900, shift=0)),
        match_case("target_very_short", clip(1500), clip(200)),
        match_case("source_short", clip(300), clip(1500, shift=2), settings={"window": 2, "slide": 1, "positions": 5}),
        match_case("window_longer_than_video", clip(40), clip(400), settings={"window": 2, "slide": 1, "positions": 3}),
        match_case("target_ends_in_window", clip(1000), clip(960), settings={"positions": 9}),
        match_case("tiny_videos", clip(30), clip(30), settings={"window": 1, "slide": 1, "positions": 3}),
        match_case("two_frames", clip(2), clip(2)),
        match_case("one_frame", clip(1), clip(1)),
        # ---- the two files start at different times ----
        match_case("source_starts_late", clip(1500, start=0.5), clip(1500, shift=-12)),
        match_case("target_starts_late", clip(1500), clip(1500, start=1.001, shift=24)),
        match_case("both_start_late", clip(1500, start=2.0), clip(1500, start=2.0, shift=1)),
        match_case("start_half_a_frame", clip(1500, start=0.5 * 1001 / 24000), clip(1500)),
        match_case("start_a_frame_and_a_half", clip(1500, start=1.5 * 1001 / 24000), clip(1500, shift=-2)),
        match_case("start_two_and_a_half", clip(1500, start=2.5 * 1001 / 24000), clip(1500, shift=-2)),
        match_case("start_under_half", clip(1500, start=0.02), clip(1500)),
        match_case("start_late_whole_ms", clip(1500, start=0.083, whole_ms=True), clip(1500, whole_ms=True, shift=-2)),
        match_case("start_late_and_global", clip(1500, start=0.5), clip(1500, shift=-12), total_delay_ms=1300.0, global_shift_ms=800.0),
        # ---- times in whole milliseconds (Matroska) ----
        match_case("whole_ms", clip(1500, whole_ms=True), clip(1500, whole_ms=True, shift=3)),
        match_case("whole_ms_one_side", clip(1500, whole_ms=True), clip(1500, shift=-1)),
        # ---- holes in a timeline ----
        match_case("source_hole", clip(1500, holes=[700]), clip(1500)),
        match_case("target_hole", clip(1500), clip(1500, holes=[700])),
        match_case("target_hole_early", clip(1500), clip(1500, holes=[50], whole_ms=True)),
        match_case("both_holes_same", clip(1500, holes=[600]), clip(1500, holes=[600])),
        match_case("both_holes_apart", clip(1500, holes=[400]), clip(1500, holes=[1000])),
        match_case("two_holes", clip(1500, holes=[300, 900]), clip(1500, shift=1)),
        match_case("wide_hole", clip(1500, holes=[500], hole_size=3), clip(1500)),
        match_case("hole_at_frame_1", clip(1500, holes=[1]), clip(1500)),
        match_case("hole_at_last_frame", clip(1500, holes=[1499]), clip(1500)),
        match_case("hole_and_start", clip(1500, holes=[700], start=0.25), clip(1500, shift=-6)),
        match_case("hole_with_report", clip(1500, holes=[700]), clip(1500, shift=1), report=True, source_key="Source 2"),
        # ---- times that cannot be read ----
        match_case("no_times_source", clip(1500, no_time=[[0, 1500]]), clip(1500, shift=2)),
        match_case("no_times_target", clip(1500), clip(1500, no_time=[[0, 1500]], shift=2)),
        match_case("no_time_last_frame", clip(1500, no_time=[[1499, 1500]]), clip(1500)),
        match_case("no_time_some_places", clip(1500, no_time=[[400, 800]]), clip(1500, shift=1)),
        match_case("no_time_first_frame", clip(1500, start=0.5, no_time=[[0, 1]]), clip(1500, shift=-12)),
        match_case("no_time_in_search", clip(1500, holes=[900], no_time=[[700, 800]]), clip(1500)),
        match_case("hole_and_no_times_mixed", clip(1500, holes=[700], no_time=[[1000, 1500]]), clip(1500)),
        # ---- the report ----
        match_case("report", clip(1500), clip(1500, shift=3), report=True, source_key="Source 2", noise=[0.0, 0.125]),
        match_case("report_no_key", clip(900), clip(900), report=True, settings={"positions": 2}),
        match_case("report_start_late", clip(1500, start=0.5), clip(1500, shift=-12), report=True, source_key="Source 3 "),
        match_case("report_no_times", clip(900, no_time=[[0, 900]]), clip(900), report=True, source_key="S 2", settings={"positions": 4}),
        match_case("report_low_scores", clip(900), clip(900, shift=100000), report=True, source_key="Source 2", settings={"positions": 2}),
        match_case("report_phash", clip(900), clip(900, shift=2), report=True, source_key="Source 2", backend="phash", settings={"positions": 3}),
        # ---- what can go wrong ----
        match_case("open_fails", clip(1500), clip(1500), open_error="Source: Could not open the video"),
        match_case("weights_missing", clip(1500), clip(1500), load_error={"kind": "missing", "text": "SSCD weights not found at models/sscd"}),
        match_case("load_fails", clip(1500), clip(1500), load_error={"kind": "other", "text": "out of memory"}),
        match_case("one_place_fails", clip(1500), clip(1500, shift=1), fail_scored=[{"call": 2, "text": "Resize error 3074"}]),
        match_case("most_places_fail", clip(1500), clip(1500, shift=1),
                   fail_scored=[{"call": c, "text": "the worker stopped"} for c in (0, 1, 2, 4, 5, 6, 7)]),
        match_case("every_place_fails", clip(1500), clip(1500), fail_scored=[{"call": c, "text": "the worker stopped"} for c in range(9)]),
    ]
    # ---- seeded ones ----
    for i in range(30):
        rate = RNG.choice([film, (25, 1), (30000, 1001), (24, 1), (60000, 1001)])
        frames = RNG.randrange(200, 2500)
        source = clip(frames, rate)
        target = clip(frames + RNG.randrange(-100, 100), rate, shift=RNG.randrange(-20, 21))
        if RNG.random() < 0.3:
            source["start"] = RNG.choice([0.5, 1.001, 0.042, 2.0, 0.0417])
        if RNG.random() < 0.3:
            target["start"] = RNG.choice([0.5, 1.001, 0.042, 2.0])
        if RNG.random() < 0.3:
            source["holes"] = sorted(RNG.sample(range(1, frames), RNG.randrange(1, 3)))
        if RNG.random() < 0.3:
            target["holes"] = sorted(RNG.sample(range(1, target["frames"]), RNG.randrange(1, 3)))
        if RNG.random() < 0.5:
            source["whole_ms"] = target["whole_ms"] = True
        if RNG.random() < 0.3:
            target["breaks"] = [[RNG.randrange(100, target["frames"]), RNG.randrange(-4, 5)]]
        if RNG.random() < 0.15:
            lo = RNG.randrange(0, frames)
            source["no_time"] = [[lo, min(frames, lo + RNG.randrange(1, 400))]]
        cases.append(match_case(
            f"seeded_{i}", source, target,
            noise=[RNG.choice([0.0, 0.0625, 0.125]), RNG.choice([0.0, 0.125, 0.25, 0.5])],
            settings={"window": RNG.choice([1, 2, 3]), "slide": RNG.choice([1, 2]), "positions": RNG.choice([3, 5, 9, 12])},
            total_delay_ms=RNG.choice([0.0, 41.7, -1001.0, 250.25]), global_shift_ms=RNG.choice([0.0, 0.0, 500.0, 1001.0]),
            report=RNG.random() < 0.2, source_key=RNG.choice(["Source 2", "Source 3", ""])))
    return cases


# ---- the three small functions on their own ----


def probe_cases() -> list[dict]:
    out = []

    def add(name, spec, fps=None, start=None):
        num, den = spec["fps"]
        fps_value = num / den if fps is None else fps
        start_value = (time_of(spec, 0) or 0.0) if start is None else start
        probe = probe_timeline_integrity(spec["frames"], fps_value, start_value, lambda n: time_of(spec, n))
        out.append({"name": name, "clip": spec, "fps": bits(fps_value), "start": bits(start_value),
                    "expected": enc([probe.ok, probe.num_frames, probe.missing_slots, probe.first_divergence_index, probe.first_divergence_time_s])})

    add("clean", clip(500))
    add("clean_whole_ms", clip(500, whole_ms=True))
    add("one_frame", clip(1))
    add("one_frame_no_time", clip(1, no_time=[[0, 1]]))
    add("no_times_at_all", clip(300, no_time=[[0, 300]]))
    add("no_frames", clip(0))
    add("two_frames", clip(2))
    add("two_frames_hole", clip(2, holes=[1]))
    add("zero_rate", clip(500), fps=0.0)
    add("negative_rate", clip(500), fps=-24.0)
    add("hole_middle", clip(500, holes=[250]))
    add("hole_first", clip(500, holes=[1]))
    add("hole_last", clip(500, holes=[499]))
    add("hole_second_last", clip(500, holes=[498]))
    add("two_holes", clip(500, holes=[100, 400]))
    add("wide_hole", clip(500, holes=[300], hole_size=5))
    add("start_late", clip(500, start=1.5))
    add("start_late_hole", clip(500, start=1.5, holes=[77]))
    add("wrong_start", clip(500), start=0.5)
    add("wrong_rate_slow", clip(500), fps=23.0)
    add("wrong_rate_fast", clip(500), fps=25.0)
    add("half_slot", clip(500, (2, 1)), fps=1.0)  # every other frame lands on an exact half: rounded to the even slot
    add("no_time_last", clip(500, no_time=[[499, 500]]))
    add("no_time_mid", clip(500, holes=[400], no_time=[[249, 250]]))
    add("no_time_later_mid", clip(500, holes=[100], no_time=[[124, 125]]))
    add("no_time_first", clip(500, holes=[100], no_time=[[0, 1]]))
    add("no_time_at_answer", clip(500, holes=[300], no_time=[[300, 301]]))
    for i in range(40):
        frames = RNG.randrange(2, 3000)
        spec = clip(frames, RNG.choice([(24000, 1001), (25, 1), (30000, 1001), (60000, 1001)]), whole_ms=RNG.random() < 0.5)
        if RNG.random() < 0.7:
            spec["holes"] = sorted(RNG.sample(range(1, frames), min(frames - 1, RNG.randrange(1, 4))))
        if RNG.random() < 0.3:
            spec["start"] = RNG.choice([0.5, 0.042, 10.0])
        if RNG.random() < 0.2:
            lo = RNG.randrange(0, frames)
            spec["no_time"] = [[lo, lo + 1]]
        add(f"seeded_{i}", spec)
    return out


def slide_arrays(spec: dict) -> tuple[np.ndarray, np.ndarray]:
    if "source" in spec:  # the rows written out
        return np.array(spec["source"], dtype=np.float32).reshape(-1, spec["dim"]), np.array(spec["target"], dtype=np.float32).reshape(-1, spec["dim"])

    def make(rows, which):
        out = np.zeros((rows, spec["dim"]), dtype=np.float32)
        for r in range(rows):
            if spec.get("zero_rows") and (r + which) % spec["zero_rows"] == 0:
                continue
            base_row = r + spec.get("shift", 0) if which == 0 else r
            values = row(spec["seed"], base_row, spec["dim"])
            if spec.get("noise"):
                values = values + row(spec["seed"] + 1 + which, r, spec["dim"]) * np.float32(spec["noise"])
            if spec.get("scale_rows"):
                values = values * np.float32(2.0 ** ((r % 7) - 3))
            out[r] = values
        return out
    return make(spec["source_rows"], 0), make(spec["target_rows"], 1)


def slide_cases() -> list[dict]:
    specs = []
    for dim in (1, 2, 3, 7, 8, 9, 15, 16, 17, 64, 127, 128, 129, 130, 255, 256, 257, 512, 1024):
        specs.append({"dim": dim, "source_rows": 5, "target_rows": 9, "shift": 2})
        specs.append({"dim": dim, "source_rows": 9, "target_rows": 20, "shift": 4, "noise": 0.25, "scale_rows": True})
    for rows in (1, 2, 7, 8, 9, 127, 128, 129, 240, 257):
        specs.append({"dim": 16, "source_rows": rows, "target_rows": rows + 6, "shift": 3, "noise": 0.5})
    specs += [
        {"dim": 32, "source_rows": 10, "target_rows": 10},
        {"dim": 32, "source_rows": 10, "target_rows": 9},
        {"dim": 32, "source_rows": 10, "target_rows": 0},
        {"dim": 32, "source_rows": 10, "target_rows": 30, "zero_rows": 3},
        {"dim": 32, "source_rows": 10, "target_rows": 30, "zero_rows": 1},
        {"dim": 32, "source_rows": 12, "target_rows": 40, "shift": 100000},
        {"dim": 4, "source_rows": 30, "target_rows": 90, "noise": 1.0},
        {"dim": 2, "source_rows": 50, "target_rows": 120, "noise": 2.0},
        {"dim": 1, "source_rows": 50, "target_rows": 120},
        {"dim": 512, "source_rows": 48, "target_rows": 96, "shift": 24, "noise": 0.125},
        {"dim": 1024, "source_rows": 24, "target_rows": 48, "shift": 12, "noise": 0.25},
        # pairs exactly at the threshold of 0.5 (which does not count as a match), just above it and far from it
        {"dim": 4, "source": [[1, 0, 0, 0]], "target": [[1, 1, 1, 1], [1, 0, 0, 0], [0, 1, 0, 0], [3, 1, 1, 1], [-1, -1, -1, -1], [2, 2, 2, 2]]},
        {"dim": 4, "source": [[1, 0, 0, 0], [0, 2, 0, 0]], "target": [[1, 1, 1, 1], [1, 1, 1, 1], [0, 1, 0, 0], [1, 1, 1, 1], [5, 5, 5, 5]]},
        {"dim": 2, "source": [[0.5, 0], [0, 0.25], [3, 4]], "target": [[1, 0], [0, 1], [3, 4], [4, 3], [0, 0], [-3, -4], [1, 1]]},
    ]
    out = []
    for i, spec in enumerate(specs):
        spec = {"seed": RNG.randrange(1 << 32), **spec}
        src, tgt = slide_arrays(spec)
        scores, counts = cosine_slide(src, tgt)
        out.append({"name": f"slide_{i}", **spec, "expected": {"scores": [bits(s) for s in scores], "match_counts": [int(c) for c in counts]}})
    return out


def gradient_cases() -> list[dict]:
    out = []

    def add(scores, best):
        out.append({"scores": [bits(s) for s in scores], "best": best, "expected": bits(compute_gradient(np.array(scores, dtype=np.float64), best))})

    add([], 0)
    add([0.5], 0)
    add([0.5, 0.9], 1)
    add([0.5, 0.9, 0.4], 1)
    add([0.9, 0.5, 0.4], 0)
    add([0.1, 0.5, 0.95], 2)
    for _ in range(60):
        n = RNG.randrange(3, 40)
        scores = [RNG.random() for _ in range(n)]
        add(scores, RNG.randrange(0, n))
        add(scores, int(np.argmax(scores)))
    return out


# ---- the cross-check of two backends, and which sources are matched ----


def cross_cases() -> list[dict]:
    out = []

    def add(name, primary, cross, primary_name="sscd_mixup", cross_name="phash", tolerance=0):
        calls = []

        def run_sliding(backend_name, **kwargs):
            calls.append(backend_name)
            offset, details = primary if len(calls) == 1 else cross
            return offset, dict(details)

        runner = Runner()
        ctx = types.SimpleNamespace(settings=AppSettings(video_verified_backend=primary_name, video_verified_cross_check_backend=cross_name,
                                                         video_verified_cross_check_tolerance_frames=tolerance))
        with mock.patch.object(preprocessing, "_run_sliding", run_sliding):
            offset, details = preprocessing._calculate_offset_for_method("s.mkv", "t.mkv", 0.0, 0.0, ctx, runner, "Source 2")
        check = details.get("cross_check")
        out.append({
            "name": name,
            "primary": {"offset": bits(primary[0]), "reason": primary[1].get("reason", ""), "source_fps": enc(primary[1].get("source_fps", "absent"))},
            "cross": {"offset": bits(cross[0]), "reason": cross[1].get("reason", "")},
            "primary_name": primary_name, "cross_name": cross_name, "tolerance": tolerance,
            "expected": {
                "runs": len(calls),
                "offset": bits(offset),
                "log": runner.lines,
                "check": None if check is None else enc({k: check[k] for k in ("backend", "offset_ms", "agreed", "failed", "failed_reason", "diff_frames",
                                                                                 "tolerance_frames")}),
            },
        })

    ok = {"reason": "sliding-matched", "source_fps": 24000 / 1001}
    frame = 1001 / 24
    add("agree", (125.125, ok), (125.125, ok))
    add("one_frame_apart_strict", (125.125, ok), (125.125 + frame, ok))
    add("one_frame_apart_allowed", (125.125, ok), (125.125 + frame, ok), tolerance=1)
    add("just_over_one", (0.0, ok), (frame * 1.0000001, ok), tolerance=1)
    add("just_under_one", (0.0, ok), (frame * 0.9999999, ok), tolerance=1)
    add("two_apart_one_allowed", (-500.0, ok), (-500.0 - 2 * frame, ok), tolerance=1)
    add("negative_side", (-41.7, ok), (0.0, ok), tolerance=1)
    add("cross_fell_back", (125.125, ok), (83.0, {"reason": "fallback-no-valid-positions"}))
    add("cross_fell_back_fps", (125.125, ok), (83.0, {"reason": "fallback-cross-fps"}), tolerance=3)
    add("primary_fell_back", (83.0, {"reason": "fallback-no-valid-positions"}), (125.125, ok))
    add("primary_fell_back_open", (83.0, {"reason": "fallback-video-open-failed"}), (125.125, ok))
    add("no_second", (125.125, ok), (125.125, ok), cross_name="none")
    add("same_backend", (125.125, ok), (125.125, ok), primary_name="phash", cross_name="phash")
    add("pal", (80.0, {"reason": "sliding-matched", "source_fps": 25.0}), (120.0, {"reason": "sliding-matched", "source_fps": 25.0}), tolerance=1)
    add("pal_two", (80.0, {"reason": "sliding-matched", "source_fps": 25.0}), (160.0, {"reason": "sliding-matched", "source_fps": 25.0}), tolerance=2)
    add("no_rate_known", (0.0, {"reason": "sliding-matched"}), (41.0, {"reason": "sliding-matched"}), tolerance=1)
    add("no_rate_known_far", (0.0, {"reason": "sliding-matched"}), (42.0, {"reason": "sliding-matched"}), tolerance=1)
    add("rate_zero", (0.0, {"reason": "sliding-matched", "source_fps": 0.0}), (41.0, {"reason": "sliding-matched"}), tolerance=1)
    add("names_swapped", (10.0, ok), (500.0, ok), primary_name="phash", cross_name="sscd_mixup")
    add("whole_number_delay", (10.0, ok), (-1000.0, ok))
    return out


def skip_cases() -> list[dict]:
    out = []
    for codec in ("h264", "hevc", "mpeg2video", "mpeg1video", "vc1", "av1", "mpeg4", "", "MPEG2VIDEO"):
        for content in ("progressive", "interlaced", "soft_telecine", "unknown", "", "Interlaced"):
            runner = Runner()
            item = types.SimpleNamespace(track=types.SimpleNamespace(type="subtitles", source="Source 2"), sync_to=None)
            ctx = types.SimpleNamespace(
                extracted_items=[item], sources={"Source 2": "/v/s2.mkv"}, settings=AppSettings(), video_properties={}, video_verified_sources={},
                subtitle_delays_ms={}, temp_dir=None,
                delays=types.SimpleNamespace(raw_source_delays_ms={"Source 2": 100.0}, raw_global_shift_ms=0.0))
            props = {"codec_name": codec, "content_type": content}
            with mock.patch("vsg_core.subtitles.frame_utils.detect_video_properties", lambda path, runner: props), \
                    mock.patch.object(preprocessing, "_calculate_offset_for_method", lambda **kw: (100.0, {"reason": "sliding-matched"})), \
                    mock.patch.object(preprocessing, "_run_visual_verify_if_enabled", lambda **kw: None):
                preprocessing.run_per_source_preprocessing(ctx, runner, Path("/v/s1.mkv"))
            reason = ctx.video_verified_sources["Source 2"]["details"]["reason"]
            out.append({"codec": codec, "content": content, "expected": reason[len("skipped-"):-len("-content")] if reason.startswith("skipped-") else ""})
    return out


def main() -> None:
    WORK.mkdir(parents=True, exist_ok=True)
    matches = match_cases()
    for case in matches:
        case["expected"] = run_match(case)
    data = {"match": matches, "probe": probe_cases(), "slide": slide_cases(), "gradient": gradient_cases(), "cross": cross_cases(), "skip": skip_cases()}
    target = ROOT / "tests" / "data" / "frame_match.json"
    target.write_text(json.dumps(data, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(", ".join(f"{len(v)} {k}" for k, v in data.items()), f"-> {target} ({target.stat().st_size // 1024} KiB)")
    reasons = {}
    for case in matches:
        d = case["expected"]["details"]
        key = d["reason"] + (" " + d["confidence"] if "confidence" in d else "")
        reasons[key] = reasons.get(key, 0) + 1
    for key in sorted(reasons):
        print(f"  {reasons[key]:3} {key}")
    print("  reports:", sum(len(c["expected"]["reports"]) for c in matches))


if __name__ == "__main__":
    main()
