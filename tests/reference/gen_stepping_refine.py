"""Writes tests/data/stepping_refine.json: what the Python app's stepping
correction gives for frame refinement
(vsg_core/correction/stepping/frame_refinement.py), for
src/stepping/frame_refine.

Run it with a Python that can import the Python app (and torch and
VapourSynth, which the pass imports before it starts), from the repo root:

    python tests/reference/gen_stepping_refine.py

The pass is run as the Python app runs it, in this process
(stepping_frame_refinement_run_in_subprocess off: the other way starts the
same function in a process of its own), with two things replaced:

  - the videos: a "clip" is a list of frames, each a picture's number (its
    content) and how many of its bits are turned over. A clip is written as
    pieces: ["seq", first, count, flips] (pictures first, first + 1, ...),
    ["hold", content, count, flips] (one picture held);
  - the pHash backend: a picture's descriptor is made from its number by
    whole-number sums (bits() below, the test's runner makes the same):
    1,024 values of +1/32 or -1/32, as the real backend's are. Two frames
    of one picture are alike 1.0, of two pictures about 0, and a picture
    with k bits turned over is alike 1 - 2k/1024 to itself.

The cases:

  pair    the gate: which pairs of videos are refined
  slide   one window slid over another (_confirm_offset_via_sliding)
  edges   the frames between the windows sorted into before and after
          (_find_seam_edges), on made likenesses
  refine  refine_splice_points on made clips: a seam the pictures find, and
          every way the pass leaves the audio's place

A float is written as the 16 hex digits of its 8 bytes; a likeness as the 8
of its 4.
"""

from __future__ import annotations

import json
import random
import struct
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import gen_run_analysis as ra  # noqa: E402
import vsg_core.subtitles.sync_mode_plugins.video_verified.backends.phash as phash_module  # noqa: E402
import vsg_core.subtitles.sync_mode_plugins.video_verified.sliding_core as sliding_core  # noqa: E402
from vsg_core.correction.stepping import frame_refinement as fr  # noqa: E402
from vsg_core.correction.stepping.types import SilenceZone, SplicePoint  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

OUT = ROOT / "tests" / "data" / "stepping_refine.json"
bits = ra.bits
DIM = 1024


def bits32(x: float) -> str:
    return struct.pack(">f", x).hex()


_PICTURES: dict[tuple[int, int], np.ndarray] = {}


def descriptor(content: int, flips: int) -> np.ndarray:
    """A picture's 1,024 values. Bit i of picture c: a mix of c and i, whole numbers of 32 bits."""
    key = (content, flips)
    if key not in _PICTURES:
        i = np.arange(DIM, dtype=np.uint64)
        h = (np.uint64(content % (1 << 32)) * np.uint64(2654435761) + i * np.uint64(40503)) & np.uint64(0xFFFFFFFF)
        h ^= h >> np.uint64(15)
        h = (h * np.uint64(2246822519)) & np.uint64(0xFFFFFFFF)
        h ^= h >> np.uint64(13)
        on = (h & np.uint64(1)).astype(bool)
        on[:flips] = ~on[:flips]
        _PICTURES[key] = np.where(on, np.float32(1.0 / 32.0), np.float32(-1.0 / 32.0)).astype(np.float32)
    return _PICTURES[key]


def frames_of(pieces: list) -> list[tuple[int, int]]:
    out = []
    for kind, first, count, flips in pieces:
        out += [(first + (n if kind == "seq" else 0), flips) for n in range(count)]
    return out


class Clip:
    def __init__(self, pieces: list) -> None:
        self.frames = frames_of(pieces)
        self.num_frames = len(self.frames)


class Backend:
    """Stands in for the pHash backend: a frame's descriptor is its picture's."""

    asked: list = []

    def load(self, device, settings) -> None:
        assert settings.video_verified_hash_size == 32

    def _extract_descriptors(self, clip, frame_nums, device, batch_size):
        assert batch_size == 32 and frame_nums == list(range(frame_nums[0], frame_nums[-1] + 1))
        Backend.asked.append([clip.name, frame_nums[0], frame_nums[-1]])
        return np.stack([descriptor(*clip.frames[n]) for n in frame_nums])


CLIPS: dict[str, Clip] = {}


def fake_open_clip(path, vs, temp_dir):
    return None, CLIPS[path], None


# ---------------------------------------------------------------- the gate

def pair_cases() -> list[dict]:
    good = {"codec_name": "h264", "content_type": "progressive", "fps": 23.976}
    pairs = [(good, good), (good, {**good, "codec_name": "hevc", "fps": 23.976023976}), (None, good), (good, None), ({}, good),
             ({**good, "codec_name": "mpeg2video"}, good), (good, {**good, "codec_name": "MPEG1VIDEO"}), ({**good, "codec_name": None}, good),
             ({**good, "content_type": "interlaced"}, good), (good, {**good, "content_type": "soft_telecine"}), (good, {**good, "content_type": "Progressive"}),
             (good, {**good, "content_type": None}), ({**good, "content_type": "unknown"}, {**good, "content_type": "interlaced"}),
             ({**good, "fps": 0}, good), (good, {**good, "fps": None}), ({**good, "fps": -5.0}, good),
             ({**good, "fps": 24.0}, good), ({**good, "fps": 23.976}, {**good, "fps": 23.9999}), ({**good, "fps": 25.0}, good),
             ({**good, "fps": 1000.0}, {**good, "fps": 999.0}), ({**good, "fps": 1000.0}, {**good, "fps": 998.999}), ({**good, "fps": 999.0}, {**good, "fps": 1000.0}),
             ({**good, "fps": 29.97}, {**good, "fps": 30000 / 1001}), ({"codec_name": "vc1", "content_type": "progressive", "fps": 23.976}, good),
             ({**good, "codec_name": "mpeg2video", "content_type": "interlaced", "fps": 0}, good)]
    cases = []
    for one, two in pairs:
        ok, reason = fr._is_progressive_pair(one, two)
        cases.append({"op": "pair", "src1": one, "src2": two, "out": [bool(ok), reason]})
    return cases


# ---------------------------------------------------------------- the two rules by themselves

def slide_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(src2: list, src1: list, note="random"):
        pos, score = fr._confirm_offset_via_sliding(np.stack([descriptor(*f) for f in frames_of(src2)]) if src2 else np.zeros((0, DIM), np.float32),
                                                    np.stack([descriptor(*f) for f in frames_of(src1)]) if src1 else np.zeros((0, DIM), np.float32))
        cases.append({"op": "slide", "note": note, "src2": src2, "src1": src1, "out": [int(pos), bits(float(score))]})

    add([["seq", 50, 20, 0]], [["seq", 0, 100, 0]], "the window is in there: found at its place, a likeness of 1")
    add([["seq", 0, 20, 0]], [["seq", 0, 100, 0]], "at the very start")
    add([["seq", 80, 20, 0]], [["seq", 0, 100, 0]], "at the very end")
    add([["seq", 50, 20, 0]], [["seq", 50, 20, 0]], "windows of one length: one place")
    add([["seq", 50, 21, 0]], [["seq", 50, 20, 0]], "the second window is the shorter: nothing")
    add([["seq", 500, 20, 0]], [["seq", 0, 100, 0]], "not in there: the best of nothing")
    add([["seq", 50, 20, 100]], [["seq", 0, 100, 0]], "found, less alike: 100 bits of every picture turned over")
    add([["seq", 50, 10, 0], ["seq", 300, 10, 0]], [["seq", 0, 100, 0]], "half the window is in there")
    add([["hold", 7, 20, 0]], [["seq", 0, 30, 0], ["hold", 7, 40, 0], ["seq", 100, 30, 0]], "a still picture: many places as good, the first")
    add([["seq", 50, 20, 0]], [["seq", 0, 100, 0], ["seq", 0, 100, 0]], "in there twice: the first")
    add([["seq", 50, 1, 0]], [["seq", 0, 100, 0]], "a window of one frame")
    add([["seq", 50, 119, 0]], [["seq", 0, 300, 0]], "the pass's own sizes: 119 frames over 239 places")
    for _ in range(30):
        n1 = rng.randrange(20, 160)
        s = rng.randrange(1, 60)
        start = rng.randrange(-20, n1)
        src2 = [["seq", start, s, rng.choice([0, 0, 30, 120, 300])]]
        if rng.random() < 0.3:
            src2 = [["seq", start, max(1, s // 2), 0], ["hold", 9999, rng.randrange(1, 10), 0], ["seq", start + s, rng.randrange(1, 20), rng.choice([0, 60])]]
        add(src2, [["seq", 0, n1, rng.choice([0, 0, 40])]])
    return cases


def edge_cases(rng: random.Random) -> list[dict]:
    cases = []
    hit, miss, mid = np.float32(1.0), np.float32(0.0), np.float32(0.7)

    def add(sim: np.ndarray, before: int, after: int, note="random", match=None, reject=None):
        more = {}
        if match is not None:
            more = {"match_threshold": match, "reject_threshold": reject}
        last_before, first_after = fr._find_seam_edges(sim, offset_before=before, offset_after=after, **more)
        cases.append({"op": "edges", "note": note, "rows": sim.shape[0], "cols": sim.shape[1], "sim": [bits32(float(v)) for v in sim.reshape(-1)],
                      "before": before, "after": after, "match": None if match is None else bits(match), "reject": None if reject is None else bits(reject),
                      "out": [int(last_before), int(first_after)]})

    def walk(kinds: str, before=2, after=6, cols=None) -> np.ndarray:
        """A row a frame: B matches at the before distance, A at the after one, X at both, - at neither, m half-way at both."""
        rows = len(kinds)
        sim = np.full((rows, cols or rows + 8), miss, dtype=np.float32)
        for i, kind in enumerate(kinds):
            for offset, on in ((before, kind in "BX"), (after, kind in "AX")):
                if 0 <= i + offset < sim.shape[1]:
                    sim[i, i + offset] = hit if on else (mid if kind == "m" else miss)
        return sim

    add(walk("BBBBAAAA"), 2, 6, "a clean seam")
    add(walk("BBBB--AAAA"), 2, 6, "frames that match neither between them")
    add(walk("BBXXXAAA"), 2, 6, "frames that match both (black) are passed over")
    add(walk("BBmmmAAA"), 2, 6, "half-way likenesses are no match")
    add(walk("AAAAAAAA"), 2, 6, "all after: no frame before")
    add(walk("BBBBBBBB"), 2, 6, "all before: no first after, and the last before is the last frame")
    add(walk("XXXXXXXX"), 2, 6, "all both")
    add(walk("--------"), 2, 6, "nothing matches")
    add(walk("ABBBAAAA"), 2, 6, "an after frame first: the seam is there, with nothing before it")
    add(walk("BBABBAAA"), 2, 6, "an after frame in the middle of the before ones: the first counts")
    add(walk("BBBBAAAA", 6, 2), 6, 2, "the distances the other way round")
    add(walk("BBBBAAAA", 3, 3), 3, 3, "one distance for both: every frame matches both")
    add(walk("BBBBAAAA", -3, 2), -3, 2, "a distance below 0: the first frames have no partner")
    add(walk("BBBBAAAA", 2, 6, cols=9), 2, 6, "too few Source 1 frames: the last have no partner")
    add(np.zeros((0, 5), np.float32), 1, 2, "no frames")
    add(np.zeros((4, 0), np.float32), 1, 2, "no Source 1 frames")
    # the limits themselves, as 32-bit likenesses
    for value, note in ((0.85, "a likeness of 0.85 as it is held (a hair above): a match"), (0.8499999642372131, "the next one under: no match"),
                        (0.55, "0.55 as it is held is a hair above the limit: not under it"), (0.5499999523162842, "the next one under is")):
        sim = np.full((6, 12), miss, dtype=np.float32)
        for i in range(6):
            sim[i, i + 2] = np.float32(value) if i < 3 else miss
            sim[i, i + 5] = hit if i >= 3 else miss
        add(sim, 2, 5, note)
        sim2 = np.full((6, 12), miss, dtype=np.float32)
        for i in range(6):
            sim2[i, i + 2] = hit if i < 3 else np.float32(value)
            sim2[i, i + 5] = hit if i >= 3 else np.float32(value)
        add(sim2, 2, 5, note + " (as the other side's likeness)")
    add(walk("BBmmAAAA"), 2, 6, "other limits: 0.7 is a match", match=0.7, reject=0.3)
    # limits a 32-bit likeness can be exactly: at the lower one a frame is not "under" it, at the upper one it matches
    for other in (0.5, 0.4990234375, 0.75, 0.7490234375):
        sim = np.full((6, 12), miss, dtype=np.float32)
        for i in range(6):
            sim[i, i + 2] = hit if i < 3 else np.float32(other)
            sim[i, i + 5] = hit if i >= 3 else np.float32(other)
        add(sim, 2, 5, "limits of 0.75 and 0.5, and a likeness exactly on one or a step under it", match=0.75, reject=0.5)
    for _ in range(40):
        rows, cols = rng.randrange(1, 30), rng.randrange(1, 40)
        sim = np.array([[rng.choice([0.0, 0.0, 0.3, 0.6, 0.86, 1.0, 0.85, 0.55]) for _ in range(cols)] for _ in range(rows)], dtype=np.float32)
        add(sim, rng.randrange(-3, 10), rng.randrange(-3, 10))
    return cases


# ---------------------------------------------------------------- the pass

def fr_out(result) -> dict | None:
    if result is None:
        return None
    return {"mode": result.mode, "reason": result.reason, "offsets": [result.before_anchor_offset_frames, result.after_anchor_offset_frames],
            "scores": [bits(float(result.before_anchor_score)), bits(float(result.after_anchor_score))],
            "jumps": [result.audio_expected_jump_frames, result.measured_jump_frames, bool(result.jump_confirmed)],
            "frames": [result.last_before_frame, result.first_after_frame], "audio_t": bits(float(result.audio_src2_time_s)),
            "video_t": None if result.video_src2_time_s is None else bits(float(result.video_src2_time_s)),
            "drift": bits(float(result.frame_drift_ms)), "fps": None if result.target_fps is None else bits(float(result.target_fps))}


def refine_out(src1: list, src2: list, fps: float, points: list, changes=None, props=None, paths=(True, True), note="random") -> dict:
    """points: (src2 time, delay before, delay after, silence or None)."""
    CLIPS["src1.mkv"], CLIPS["src2.mkv"] = Clip(src1), Clip(src2)
    CLIPS["src1.mkv"].name, CLIPS["src2.mkv"].name = "src1", "src2"
    Backend.asked = []
    settings = AppSettings().model_copy(update={"stepping_frame_refinement_run_in_subprocess": False, **(changes or {})})
    good = {"codec_name": "h264", "content_type": "progressive", "fps": fps}
    props1, props2 = props if props is not None else (good, good)
    made = [SplicePoint(ref_time_s=t + before / 1000.0, src2_time_s=t, delay_before_ms=before, delay_after_ms=after, correction_ms=after - before,
                        silence_zone=None if silence is None else SilenceZone(start_s=silence[0], end_s=silence[1], center_s=(silence[0] + silence[1]) / 2,
                                                                             avg_db=-90.0, duration_ms=(silence[1] - silence[0]) * 1000.0, source="rms"))
            for t, before, after, silence in points]
    lines: list[str] = []
    out = fr.refine_splice_points(made, src1_video_path="src1.mkv" if paths[0] else None, src2_video_path="src2.mkv" if paths[1] else None,
                                  src1_props=props1, src2_props=props2, settings=settings, temp_dir=None, log=lines.append)
    assert len(out) == len(made)
    return {"op": "refine", "note": note, "src1": src1, "src2": src2, "fps": bits(fps), "settings": changes or {}, "props": [props1, props2],
            "paths": list(paths), "points": [[bits(t), bits(before), bits(after), None if s is None else [bits(s[0]), bits(s[1])]] for t, before, after, s in points],
            "out": {"points": [{"src2_time_s": bits(p.src2_time_s), "ref_time_s": bits(p.ref_time_s), "refinement": fr_out(p.frame_refinement)} for p in out],
                    "log": lines, "asked": Backend.asked}}


def stepped(n1: int, seam: int, off_before: int, off_after: int, length: int, flips=0) -> list:
    """The source's frames: before the seam frame g shows Source 1's picture g + off_before, from it on g + off_after."""
    return [["seq", off_before, seam, flips], ["seq", seam + off_after, length - seam, flips]]


def refine_cases(rng: random.Random) -> list[dict]:
    cases = []
    fps = 23.976
    period = 1000.0 / fps
    n1 = 1400
    src1 = [["seq", 0, n1, 0]]

    def add(src2, points, src1_=None, fps_=fps, **more):
        cases.append(refine_out(src1_ or src1, src2, fps_, points, **more))

    def point(seam: int, off_before: int, off_after: int, away=0.0, silence=(-1.0, 1.0), fps_=fps):
        """A place `away` seconds from the seam frame's time, in a silence around it (or none)."""
        t = seam / fps_ + away
        zone = None if silence is None else (seam / fps_ + silence[0], seam / fps_ + silence[1])
        return (t, off_before * 1000.0 / fps_, off_after * 1000.0 / fps_, zone)

    seam, a, b = 600, -8, 28  # (the audio: -334 ms before, +1168 ms after: 36 frames more)
    plain = stepped(n1, seam, a, b, 1200)
    add(plain, [point(seam, a, b)], note="the audio's place is the seam's own time: the pictures say the same frame")
    add(plain, [point(seam, a, b, away=0.4)], note="the audio's place 0.4 s late, in the silence: moved to the seam")
    add(plain, [point(seam, a, b, away=-0.7)], note="0.7 s early")
    add(plain, [point(seam, a, b, away=0.4, silence=(0.1, 1.0))], note="the seam is before the silence: the audio's place stays")
    add(plain, [point(seam, a, b, away=-0.4, silence=(-1.0, -0.1))], note="the seam is after the silence")
    add(plain, [point(seam, a, b, away=0.4, silence=(0.0, 1.0))], note="the seam at the silence's very start")
    add(plain, [point(seam, a, b, away=-0.4, silence=(-1.0, 0.0))], note="at its very end")
    add(plain, [point(seam, a, b, away=0.4, silence=None)], note="no silence was found for the place: nothing to hold the seam against")
    add(plain, [point(seam, a, b, away=2.9)], note="the place 2.9 s off: the seam is still between the windows")
    add(plain, [point(seam, a, b, away=3.2)], note="3.2 s off: the seam lies in a window, which is then less sure")
    add(plain, [point(seam, a, b, away=-3.2)], note="3.2 s off the other way")
    add(plain, [point(seam, a, b, away=6.0)], note="6 s off: the windows straddle nothing")
    add(stepped(n1, seam, b, a, 1200), [point(seam, b, a)], note="a jump down: the source has frames Source 1 has not")
    add(stepped(n1, seam, 0, 2, 1200), [point(seam, 0, 2)], note="a jump of two frames")
    add(stepped(n1, seam, 0, 1, 1200), [point(seam, 0, 1)], note="a jump of one frame")
    add(stepped(n1, seam, 5, 5, 1200), [point(seam, 5, 5)], note="no jump at all: every frame matches both, no seam is found")
    # what the audio says against what the pictures show
    add(plain, [point(seam, a, b + 1)], note="the audio says 37 frames, the pictures 36: within a frame")
    add(plain, [point(seam, a, b - 1)], note="the audio says 35")
    add(plain, [point(seam, a, b + 2)], note="the audio says 38: two frames apart, not trusted")
    add(plain, [point(seam, a - 2, b)], note="the audio's delay before is two frames off")
    add(plain, [(seam / fps, a * period + 20.0, b * period - 20.0, (seam / fps - 1, seam / fps + 1))], note="delays between two frames: rounded to the nearer")
    add(plain, [(seam / fps, (a + 0.5) * period, (b + 0.5) * period, (seam / fps - 1, seam / fps + 1))], note="delays exactly half way between two frames")
    # (at 25 frames a second a frame is 40 ms, so a delay can be exactly half way: -300 ms is 7.5 frames, 1140 ms is 28.5)
    add(stepped(n1, seam, a, b, 1200), [(seam / 25.0, -300.0, 1140.0, (seam / 25.0 - 1, seam / 25.0 + 1))], fps_=25.0,
        note="delays exactly half way between two frames, at a rate where that is exact: to the even frame")
    add(stepped(n1, seam, a, b, 1200), [(seam / 25.0, -340.0, 1100.0, (seam / 25.0 - 1, seam / 25.0 + 1))], fps_=25.0,
        note="the other halves: 8.5 and 27.5 frames")
    add(stepped(n1, seam, a, a + 2, 1200), [(seam / 25.0, -320.0, -220.0, None)], fps_=25.0, note="a correction of exactly 2.5 frames: taken as 2")
    add(plain, [point(seam, a + 50, b + 50)], note="delays 50 frames off, both: still inside the 60 frames searched")
    add(plain, [point(seam, a + 70, b + 70)], note="70 frames off: outside it")
    # how sure the windows are
    for flips, note in ((76, "every picture of the source 76 bits off: a likeness of 0.8516, enough"), (77, "77 bits off: 0.8496, not enough"),
                        (300, "300 bits off")):
        add(stepped(n1, seam, a, b, 1200, flips), [point(seam, a, b)], note=note)
    add([["seq", a, seam, 0], ["seq", seam + b, 600, 200]], [point(seam, a, b)], note="only the part after the seam is unsure")
    add([["seq", 5000, 1200, 0]], [point(seam, a, b)], note="another video altogether")
    # what stands at the seam
    add([["seq", a, seam - 10, 0], ["hold", 90000, 20, 0], ["seq", seam + 10 + b, 590, 0]], [point(seam, a, b)],
        src1_=[["seq", 0, seam - 10 + a, 0], ["hold", 90000, 20 + (b - a), 0], ["seq", seam + 10 + b, 800, 0]],
        note="black on both sides of the seam in both videos: its frames match both ways, the seam is the first picture after it")
    add([["seq", a, seam, 0], ["seq", 70000, 12, 0], ["seq", seam + 12 + b, 588, 0]], [point(seam, a, b)],
        note="twelve frames of the source that Source 1 has nowhere: they match neither way")
    add([["seq", a, seam, 0], ["seq", seam + b, 30, 400], ["seq", seam + 30 + b, 570, 0]], [point(seam, a, b)],
        note="the first second after the seam is a poor copy: the seam is put where the good frames begin")
    add([["seq", a, seam - 71, 0], ["hold", 90001, 143, 0], ["seq", seam + 72 + b, 528, 0]], [point(seam, a, b)],
        src1_=[["seq", 0, seam - 71 + a, 0], ["hold", 90001, 143 + (b - a), 0], ["seq", seam + 72 + b, 800, 0]],
        note="black all the way between the windows: no first frame after the seam")
    # the place too near the video's start or end, and Source 1 too short
    add(plain, [point(150, a, a, silence=None)], note="under eight seconds from the start: no room for the first window")
    add(plain, [(191 / fps, a * period, a * period, None)], note="just enough room")
    add(plain, [point(1100, b, b, silence=None)], note="under eight seconds from the end")
    add(plain, [(1009 / fps, b * period, b * period, None)], note="just enough room at the end")
    add(plain, [point(seam, a, b)], src1_=[["seq", 0, 500, 0]], note="Source 1 ends before the place")
    add(plain, [point(seam, a, b)], src1_=[["seq", 0, 760, 0]], note="Source 1 ends inside the second window's search")
    add(plain, [point(seam, a - 700, b)], note="a delay that puts the first window before Source 1's start")
    # several places, and the gates
    two = [["seq", a, 400, 0], ["seq", 400 + b, 500, 0], ["seq", 900 + b + 2, 400, 0]]
    add(two, [point(400, a, b, away=0.3), point(900, b, b + 2, away=-0.2), point(100, a, a)], src1_=[["seq", 0, 1500, 0]],
        note="three places: two refined, one too near the start")
    add(plain, [], note="no place")
    add(plain, [point(seam, a, b)], changes={"stepping_frame_refinement_enabled": False}, note="the setting off")
    add(plain, [point(seam, a, b)], paths=(False, True), note="no Source 1 video")
    add(plain, [point(seam, a, b)], paths=(True, False), note="no video of the source")
    good = {"codec_name": "h264", "content_type": "progressive", "fps": fps}
    add(plain, [point(seam, a, b), point(900, b, b)], props=(None, good), note="a video's properties are not known")
    add(plain, [point(seam, a, b)], props=({**good, "codec_name": "mpeg2video"}, good), note="an MPEG-2 video")
    add(plain, [point(seam, a, b)], props=(good, {**good, "content_type": "interlaced"}), note="an interlaced video")
    add(plain, [point(seam, a, b)], props=({**good, "fps": 25.0}, good), note="two frame rates")
    for rate in (24.0, 25.0, 29.97, 59.94):
        add(stepped(n1 * 3, seam * 2, a, b, 1200 * 3), [point(seam * 2, a, b, away=0.3, fps_=rate)], src1_=[["seq", 0, n1 * 3, 0]], fps_=rate,
            note="another frame rate")

    for _ in range(45):
        rate = rng.choice([23.976, 23.976, 24.0, 25.0])
        total1 = rng.randrange(900, 2000)
        s = rng.randrange(150, total1 - 250)
        before, jump = rng.randrange(-40, 40), rng.choice([36, -36, 2, -2, 1, 12, 48, 0])
        after = before + jump
        flips = rng.choice([0, 0, 0, 40, 76, 90])
        src2 = [["seq", before, s, flips]]
        if rng.random() < 0.3:
            black = rng.randrange(1, 30)
            src2 = [["seq", before, s - black, flips], ["hold", 80000 + s, black, 0]]
        src2.append(["seq", s + after, max(1, total1 - s - max(after, 0) - rng.randrange(0, 60)), flips])
        away = rng.choice([0.0, rng.uniform(-1.5, 1.5), rng.uniform(-3.5, 3.5)])
        silence = rng.choice([None, (-1.0, 1.0), (-0.3, 0.3), (0.05, 0.9), (-0.9, -0.05)])
        audio_jump = jump + rng.choice([0, 0, 0, 1, -1, 2])
        t = s / rate + away
        zone = None if silence is None else (s / rate + silence[0], s / rate + silence[1])
        add(src2, [(t, before * 1000.0 / rate + rng.uniform(-15.0, 15.0), (before + audio_jump) * 1000.0 / rate + rng.uniform(-15.0, 15.0), zone)],
            src1_=[["seq", 0, total1, 0]], fps_=rate)
    return cases


def main() -> None:
    rng = random.Random(20261208)
    real_backend, real_open = phash_module.PHashBackend, sliding_core.open_clip
    phash_module.PHashBackend, sliding_core.open_clip = Backend, fake_open_clip
    cases = [*pair_cases(), *slide_cases(rng), *edge_cases(rng), *refine_cases(rng)]
    phash_module.PHashBackend, sliding_core.open_clip = real_backend, real_open
    counts: dict[str, int] = {}
    for case in cases:
        counts[case["op"]] = counts.get(case["op"], 0) + 1
    OUT.write_text(json.dumps({"python": sys.version.split()[0], "numpy": np.__version__, "cases": cases}, ensure_ascii=False) + "\n", encoding="utf-8")
    modes: dict[str, int] = {}
    for c in cases:
        if c["op"] == "refine":
            for p in c["out"]["points"]:
                key = p["refinement"]["mode"] + (": " + p["refinement"]["reason"].split(" (")[0].split(" [")[0][:40] if p["refinement"]["mode"] == "skipped_gate" else "")
                modes[key] = modes.get(key, 0) + 1
    print(f"{OUT.relative_to(ROOT)}: {len(cases)} cases {counts}; {OUT.stat().st_size} bytes\n  how the places ended: {modes}")


if __name__ == "__main__":
    main()
