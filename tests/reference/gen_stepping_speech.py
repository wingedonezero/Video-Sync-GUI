"""Writes tests/data/stepping_speech.json: what the Python app's stepping
correction gives for the speech detector
(vsg_core/correction/stepping/silero_vad.py: detect_speech_regions;
boundary_refiner.py: _validate_tracks_silero and its place in
refine_boundaries), for src/stepping/speech, src/gpu/vad and boundary.

Run it with a Python that can import the Python app (and torch), from the
repo root:

    python tests/reference/gen_stepping_speech.py [<silero_vad.jit>]

The cases:

  regions   the model's numbers made into stretches of speech
            (detect_speech_regions with a stand-in for the model that gives
            the case's own numbers)
  validate  every track asked at a place (_validate_tracks_silero): ffmpeg's
            decode replaced by made audio, the model by made numbers
  speech_refine  refine_boundaries with the speech detector on
  model     the real model's numbers for made audio (only when the model
            file is given, or is where the Python app keeps it): its SHA-256
            is recorded, and the test runs only on that file

The audio is made as in gen_stepping_cuts.py. A float is written as the 16
hex digits of its 8 bytes; one of the model's numbers as the 8 hex digits of
its 4.
"""

from __future__ import annotations

import hashlib
import json
import random
import struct
import subprocess
import sys
from pathlib import Path

import numpy as np
import torch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import gen_stepping_cuts as audio  # noqa: E402
from vsg_core.correction.stepping import boundary_refiner as br  # noqa: E402
from vsg_core.correction.stepping import silero_vad  # noqa: E402
from vsg_core.correction.stepping.types import TransitionZone  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

OUT = ROOT / "tests" / "data" / "stepping_speech.json"
bits = audio.bits
REAL_LOAD, REAL_RUN = torch.jit.load, subprocess.run


def bits32(x: float) -> str:
    return struct.pack(">f", x).hex()


class Model:
    """Stands in for the Silero model: gives the numbers it was made with, one a call."""

    def __init__(self, numbers: list[float]) -> None:
        self.numbers = list(numbers)
        self.at = 0
        self.resets = 0

    def eval(self):
        return self

    def reset_states(self):
        self.resets += 1

    def __call__(self, chunk, sr):
        assert sr == 16000 and tuple(chunk.shape) == (512,) and self.resets == 1
        value = self.numbers[self.at]
        self.at += 1
        return torch.tensor(value, dtype=torch.float32)


def pieces(samples: int) -> int:
    return len(range(0, samples - 512, 512))


# ---------------------------------------------------------------- stretches of speech

def region_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(numbers, samples, threshold=0.5, min_speech=50.0, min_silence=50.0, note="random"):
        assert len(numbers) == pieces(samples), (len(numbers), samples)
        model = Model(numbers)
        torch.jit.load = lambda _path: model
        regions = silero_vad.detect_speech_regions(np.zeros(samples, dtype=np.float32), 16000, "model.jit", threshold, min_speech, min_silence)
        assert model.at == len(numbers)
        cases.append({"op": "regions", "note": note, "numbers": [bits32(v) for v in numbers], "samples": samples, "threshold": bits(threshold),
                      "min_speech": bits(min_speech), "min_silence": bits(min_silence), "out": [[bits(a), bits(b)] for a, b in regions]})

    def run(pattern: str, high=0.9, low=0.1) -> list[float]:
        return [high if c == "S" else low for c in pattern]

    two_s = 32000  # 62 numbers
    add(run("." * 62), two_s, note="no speech")
    add(run("S" * 62), two_s, note="speech all the way: to the end of the audio")
    add(run("." * 20 + "S" * 10 + "." * 32), two_s, note="one stretch: it ends a piece after the last one that is speech")
    add(run("." * 20 + "S" + "." * 41), two_s, note="a single piece of speech counts as 64 ms: kept")
    add(run("." * 20 + "S" + "." * 41), two_s, min_speech=64.0, note="exactly the least length")
    add(run("." * 20 + "S" + "." * 41), two_s, min_speech=64.1, note="a little under the least length: dropped")
    add(run("S" * 5 + "." + "S" * 5 + "." * 51), two_s, note="one piece of silence between two stretches: no gap at all, one stretch")
    add(run("S" * 5 + ".." + "S" * 5 + "." * 50), two_s, note="two pieces: a gap of 32 ms, one stretch")
    add(run("S" * 5 + "..." + "S" * 5 + "." * 49), two_s, note="three pieces: a gap of 64 ms, two stretches")
    add(run("S" * 5 + ".." + "S" * 5 + "." * 50), two_s, min_silence=32.0, note="a gap of exactly the least silence is not small")
    add(run("S" * 5 + "..." + "S" * 5 + "..." + "S" * 5 + "." * 41), two_s, min_silence=70.0, note="three stretches made one")
    add(run("." * 55 + "S" * 7), two_s, note="speech at the end: closed at the audio's end")
    add(run("." * 61 + "S"), two_s, note="only the last piece")
    add(run("." * 61 + "S"), 32100, note="the same with samples left over after the last piece")
    add([0.5] * 62, two_s, note="exactly the threshold is speech")
    add([0.4999999701976776] * 62, two_s, note="the next number under it is not")
    add([0.3] * 62, two_s, threshold=0.3, note="another threshold")
    add([0.30000001192092896] * 62, two_s, threshold=0.3, note="the number as the model holds it is a hair above the threshold as written")
    add([], 512, note="512 samples: no piece is asked")
    add([], 100, note="fewer")
    add([], 0, note="none")
    add([0.9], 513, note="513 samples: one piece")
    add([0.9], 1024, note="1,024: still one (the last whole piece is left out)")
    add([0.9, 0.9], 1025, note="1,025: two")
    for _ in range(80):
        samples = rng.choice([32000, 32000, 31990, 16000, 48000, rng.randrange(0, 40000)])
        style = rng.random()
        numbers, level = [], rng.random()
        for _ in range(pieces(samples)):
            if rng.random() < (0.15 if style < 0.6 else 0.5):
                level = rng.random()
            numbers.append(float(np.float32(min(1.0, max(0.0, level + rng.uniform(-0.05, 0.05))))))
        add(numbers, samples, rng.choice([0.5, 0.5, 0.5, 0.3, 0.8]), rng.choice([50.0, 50.0, 0.0, 100.0, 250.0]), rng.choice([50.0, 50.0, 0.0, 100.0, 300.0]))
    return cases


# ---------------------------------------------------------------- every track at a place

class Decode:
    """Stands in for ffmpeg's two seconds of a track: a slice of made 16 kHz tracks. Records what was asked."""

    def __init__(self, tracks: list, failing=(), odd=()) -> None:
        self.tracks = tracks
        self.failing, self.odd = set(failing), set(odd)
        self.asked: list = []

    def run(self, cmd, **more):
        assert more == {"capture_output": True, "check": True}, more
        self.asked.append(list(cmd))
        stream = int(cmd[cmd.index("-map") + 1].split(":")[-1])
        if stream in self.failing:
            raise subprocess.CalledProcessError(1, cmd)
        start = float(cmd[cmd.index("-ss") + 1])
        a = int(round(start * 16000))
        data = self.tracks[stream][a : a + 32000].tobytes()
        return subprocess.CompletedProcess(cmd, 0, stdout=data + (b"\x00" if stream in self.odd else b""), stderr=b"")


def speech_track(spec: list) -> np.ndarray:
    return audio.as_float(audio.signal(spec))


def validation_out(validations) -> list:
    return [[v.track_name, bits(float(v.db)), bool(v.is_speech), v.status] for v in validations]


def validate_cases(rng: random.Random) -> list[dict]:
    cases = []
    sr = 16000

    def add(specs, streams, numbers, edit, threshold=0.5, failing=(), odd=(), note="random"):
        decode = Decode([speech_track(s) for s in specs], failing, odd)
        models = [Model(n) for n in numbers]
        loads = iter(models)
        torch.jit.load = lambda _path: next(loads)
        subprocess.run = decode.run
        lines: list[str] = []
        out = br._validate_tracks_silero("the file.mkv", dict(streams), edit, 48000, "model.jit", threshold, lines.append)
        subprocess.run = REAL_RUN
        assert all(m.at == len(m.numbers) for m in models)
        cases.append({"op": "validate", "note": note, "tracks": specs, "streams": streams, "numbers": [[bits32(v) for v in n] for n in numbers],
                      "edit": bits(edit), "threshold": bits(threshold), "failing": list(failing), "odd": list(odd),
                      "out": {"tracks": validation_out(out), "log": lines, "commands": decode.asked}})

    def level(db: float, seconds=200.0, number=5) -> list:
        return [["noise", int(seconds * sr), audio.db_level(db), number]]

    def said(pattern: str) -> list[float]:
        return [0.9 if c == "S" else 0.1 for c in pattern]

    quiet62, mid = "." * 62, "." * 25 + "S" * 12 + "." * 25  # (speech from 0.8 s to 1.216 s of the two seconds: around their middle)
    five = [["jpn_DTS", 0], ["eng_DTS", 1], ["eng_AC-3", 2], ["fre_AC-3", 3], ["und_PCM", 4]]
    add([[["zero", 200 * sr, 0, 0]], level(-80.0), level(-50.0), level(-20.0), level(-20.0)], five,
        [said(quiet62), said(quiet62), said(quiet62), said(quiet62), said(mid)], 100.0,
        note="nothing, under -70 dB, quiet without speech, loud without speech, speech")
    add([level(-150.0), level(-100.5), level(-99.5), level(-70.5), level(-69.5)], five, [said(mid)] * 5, 100.0,
        note="the levels around -100 dB and -70 dB: under them a track is silence whatever the model says")
    add([level(-40.5), level(-39.5), level(-40.5), level(-39.5)], five[:4], [said(quiet62), said(quiet62), said(mid), said(mid)], 100.0,
        note="the levels around -40 dB, without and with speech")
    add([level(-20.0)] * 4, five[:4], [said("." * 31 + "S" * 5 + "." * 26), said("S" * 30 + "." * 32), said("." * 33 + "S" * 29), said("." * 30 + "S" + "." * 31)],
        100.0, note="speech that begins after the place, ends before it, begins after it, and one piece that reaches it by a hair")
    add([level(-20.0)] * 3, five[:3], [said("." * 20 + "S" * 11 + "." * 31), said("." * 20 + "S" * 10 + "." * 32), said("." * 32 + "S" * 10 + "." * 20)], 100.0,
        note="a stretch that ends exactly at the place (counted), one that ends a piece earlier, one that begins after")
    add([level(-20.0)] * 2, five[:2], [said("S" * 20 + "." * 42), said("." * 20 + "S" * 42)], 0.4, note="a place under one second into the file: the piece begins at 0")
    # (in the file's first second the place is a time of the piece itself, so it can sit exactly on a stretch's edge)
    ends_here = 19 * 512 / 16000 + 512 / 16000  # where a stretch of pieces 0 to 18 ends
    add([level(-20.0)] * 3, five[:3], [said("S" * 19 + "." * 43), said("S" * 18 + "." * 44), said("." * 20 + "S" * 10 + "." * 32)], ends_here,
        note="a stretch that ends exactly at the place counts; one that ends a piece earlier does not; one that begins exactly there counts")
    add([level(-20.0)] * 2, five[:2], [said("S" * 20 + "." * 42), said("." * 20 + "S" * 42)], 0.0, note="the very start")
    add([level(-20.0)] * 2, five[:2], [said("." * 28 + "S" * 8 + "." * 26), said(quiet62)], 1.0, note="exactly one second in")
    add([level(-20.0)] * 2, five[:2], [said(mid), said(mid)], 1.0000001, note="a hair over one second: the time is written with its fraction")
    add([level(-20.0)] * 3, five[:3], [said(mid), said(mid)], 100.0, failing=(1,), note="a track that does not decode: named so, without a line")
    add([level(-20.0)] * 3, five[:3], [said(mid), said(mid)], 100.0, odd=(0,), note="bytes that make no whole samples: the same")
    add([level(-20.0)] * 2, five[:2], [], 100.0, failing=(0, 1), note="no track decodes")
    add([level(-20.0)] * 2, [], [], 100.0, note="no tracks")
    add([level(-20.0), level(-20.0)], [["a", 1], ["b", 0], ["c", 1]], [said(mid), said(quiet62), said(mid)], 100.0, note="three labels, two of one stream")
    add([level(-20.0)] * 2, [["日本語_PCM", 0], ["a_very_long_label_for_a_track", 1]], [said(mid), said(quiet62)], 100.0, note="labels wider and of other letters than the column")
    add([level(-20.0)], five[:1], [[0.5] * 62], 100.0, note="every piece exactly at the threshold")
    add([level(-20.0)], five[:1], [[0.6] * 62], 100.0, threshold=0.7, note="a higher threshold")
    # pieces shorter than two seconds: the file ends there
    # (the place is at 100 s, so the piece begins at 99 s: a file of 99.05 s gives 800 samples of it)
    for seconds in (99.5, 99.05, 99.2, 99.09375, 99.0, 99.1, 100.1, 100.09375):
        count = pieces(int(round((seconds - 99.0) * sr)))
        add([level(-20.0, seconds)], five[:1], [[0.9] * count], 100.0, note="the file ends inside the two seconds: the level is taken from what there is")
    for _ in range(40):
        n = rng.randrange(1, 5)
        specs = [[[rng.choice(["noise", "noise", "zero", "saw"]), rng.randrange(1000, 60000), audio.db_level(rng.choice([-20.0, -45.0, -75.0, -110.0])),
                   rng.randrange(2, 500)] for _ in range(rng.randrange(1, 5))] for _ in range(n)]
        edit = rng.choice([rng.uniform(0.0, 3.0), rng.uniform(0.0, 1.0), 1.0])
        failing = [k for k in range(n) if rng.random() < 0.1]
        numbers = []
        for k, spec in enumerate(specs):
            if k in failing:
                continue
            total = sum(p[1] for p in spec)
            a = int(round(max(0.0, edit - 1) * 16000))
            got = max(0, min(total - a, 32000))
            numbers.append([float(np.float32(rng.random())) for _ in range(pieces(got))])
        add(specs, [[f"t{k}", k] for k in range(n)], numbers, edit, rng.choice([0.5, 0.5, 0.3]), failing)
    return cases


# ---------------------------------------------------------------- the choice with the speech detector

def refine_cases(rng: random.Random) -> list[dict]:
    cases = []
    sr = 8000
    track = audio.base_track(sr)  # nothing from 10 s to 10.5 s
    plain = [(9.0, 12.0, 0.0, 200.0)]
    both = [["jpn_PCM", 0], ["eng_DTS", 1]]
    loud16 = [["noise", 30 * 16000, audio.db_level(-20.0), 3]]
    still16 = [["noise", 10 * 16000, audio.db_level(-20.0), 1], ["zero", 8000, 0, 0], ["noise", 20 * 16000, audio.db_level(-20.0), 2]]

    def add(zones, numbers, changes=None, streams=both, failing=(), model=True, note="random", spec=None, levels=None):
        spec = spec or track
        lines: list[str] = []
        settings = AppSettings().model_copy(update=changes or {})
        made = [TransitionZone(ref_start_s=a, ref_end_s=b, delay_before_ms=before, delay_after_ms=after, correction_ms=after - before)
                for a, b, before, after in zones]
        speech_specs = [still16, loud16]
        decode = Decode([speech_track(s) for s in speech_specs], failing)
        models = [Model(n) for n in numbers]
        loads = iter(models)
        torch.jit.load = lambda _path: next(loads)
        subprocess.run = decode.run
        # (the other look at the tracks, at the very place, has its own decode: made tracks at the source's rate)
        other = levels or [track, [["noise", 20 * sr, audio.db_level(-80.0), 9]]]
        br._decode_mono_window_ffmpeg = audio.Tracks(other).decode
        br.can_detect_scenes = lambda *_a: False
        points = br.refine_boundaries(made, audio.signal(spec), sr, settings, lines.append, ref_video_path=None, tool_paths={"ffprobe": "ffprobe"},
                                      runner=audio.Runner(None), src2_video_path=None, silero_model_path="model.jit" if model else None,
                                      src2_track_streams=dict(streams) if streams else None, src2_file_path="src2.mkv" if streams else None)
        subprocess.run = REAL_RUN
        assert all(m.at == len(m.numbers) for m in models), [(m.at, len(m.numbers)) for m in models]
        out = []
        for p in points:
            b = p.boundary_result
            assert set(p.snap_metadata) <= {"multitrack_residual"}
            out.append({"times": [bits(p.ref_time_s), bits(p.src2_time_s)], "zone": audio.zone_out(p.silence_zone), "tracks": validation_out(b.track_validations),
                        "overlaps_speech": bool(b.overlaps_speech), "residual": p.snap_metadata.get("multitrack_residual") is not None})
        cases.append({"op": "speech_refine", "note": note, "pcm": spec, "sr": sr, "zones": [[bits(v) for v in z] for z in zones], "settings": changes or {},
                      "streams": streams, "failing": list(failing), "model": model, "speech_tracks": speech_specs, "level_tracks": other,
                      "numbers": [[bits32(v) for v in n] for n in numbers], "out": {"points": out, "log": lines, "commands": decode.asked}})

    def said(pattern: str) -> list[float]:
        return [0.9 if c == "S" else 0.1 for c in pattern]

    quiet, mid = said("." * 62), said("." * 25 + "S" * 12 + "." * 25)
    add(plain, [quiet, quiet], note="no one speaks on either track")
    add(plain, [quiet, mid], note="speech on the second track at the cut: said, and the cut stays")
    add(plain, [mid, mid], note="speech on both")
    add(plain, [quiet], failing=(1,), note="a track that does not decode")
    add(plain, [], changes={"stepping_silero_vad_enabled": False}, note="the detector off: its line, and the tracks' levels are still looked at")
    add(plain, [], model=False, note="no model: the same")
    add(plain, [], streams=None, note="no tracks: the same, and no look at the tracks' levels")
    add(plain, [mid, quiet], changes={"stepping_silero_vad_threshold": 0.95}, note="a threshold the speech does not reach")
    add([(9.0, 12.0, 0.0, 200.0), (1.0, 3.0, 200.0, 500.0)], [quiet, mid, mid, quiet], note="two zones: each asks every track")
    add([(1.0, 3.0, 0.0, 500.0)], [mid, quiet], note="no silence: the place is the zone's middle, and the tracks are asked there")
    add(plain, [quiet, mid], levels=[track, [["noise", 20 * sr, audio.db_level(-20.0), 9]]],
        note="speech at the cut, and the track loud at the very place: both are said")
    for _ in range(25):
        zones = []
        for _ in range(rng.choice([1, 1, 2, 3])):
            start = rng.uniform(1.0, 14.0)
            zones.append((start, start + rng.uniform(0.5, 3.0), 0.0, rng.choice([200.0, -150.0, 83.4, 900.0])))
        failing = [1] if rng.random() < 0.15 else []
        numbers = [[float(np.float32(rng.choice([0.05, 0.2, 0.6, 0.95]))) for _ in range(62)] for _ in zones for k in range(2) if k not in failing]
        add(zones, numbers, changes={"stepping_silero_vad_threshold": rng.choice([0.5, 0.5, 0.3, 0.7])}, failing=failing)
    return cases


# ---------------------------------------------------------------- the real model

def model_cases(model_path: Path, rng: random.Random) -> tuple[list[dict], dict]:
    torch.jit.load = REAL_LOAD
    sr = 16000
    loud = audio.db_level(-20.0)

    def bursts(seed: int) -> list:
        # noise that comes and goes four times a second, as the loudness of speech does
        spec = []
        for k in range(16):
            spec.append(["noise", 2000, loud if k % 2 == 0 else audio.db_level(-60.0), seed + k])
        return spec

    def buzz(period: int) -> list:
        # a ramp at a voice's pitch, in bursts
        return [piece for k in range(8) for piece in (["saw", 3000, loud, period], ["zero", 1000, 0, 0])]

    specs = [("nothing", [["zero", 2 * sr, 0, 0]]), ("noise", [["noise", 2 * sr, loud, 1]]), ("quiet noise", [["noise", 2 * sr, audio.db_level(-60.0), 2]]),
             ("noise in bursts", bursts(10)), ("a buzz at 150 Hz in bursts", buzz(107)), ("a buzz at 220 Hz in bursts", buzz(73)),
             ("a buzz at 100 Hz, steady", [["saw", 2 * sr, loud, 160]]), ("noise, then nothing, then a buzz", [["noise", sr, loud, 3], ["zero", sr // 2, 0, 0], ["saw", sr, loud, 107]]),
             ("under a piece", [["noise", 400, loud, 4]]), ("513 samples", [["noise", 513, loud, 5]]), ("a little under two seconds", [["noise", 31990, loud, 6]]),
             ("three seconds", [["noise", sr, loud, 7], ["saw", 2 * sr, loud, 130]])]
    for n in range(12):
        specs.append((f"mixed {n}", [[rng.choice(["noise", "saw", "zero"]), rng.randrange(500, 9000), audio.db_level(rng.choice([-15.0, -30.0, -50.0])),
                                      rng.randrange(60, 200)] for _ in range(rng.randrange(2, 9))]))
    cases = []
    for note, spec in specs:
        pcm = audio.as_float(audio.signal(spec))[: 3 * sr]
        model = torch.jit.load(str(model_path))
        model.eval()
        model.reset_states()
        tensor = torch.from_numpy(pcm.copy()).float()
        numbers = []
        with torch.no_grad():
            for i in range(0, len(tensor) - 512, 512):
                numbers.append(model(tensor[i : i + 512], 16000).item())
        regions = silero_vad.detect_speech_regions(pcm, 16000, model_path, 0.5)
        cases.append({"op": "model", "note": note, "pcm": spec, "numbers": [bits32(v) for v in numbers], "regions": [[bits(a), bits(b)] for a, b in regions]})
    made_on = {"torch": torch.__version__, "model_file": model_path.name, "model_bytes": model_path.stat().st_size,
               "model_sha256": hashlib.sha256(model_path.read_bytes()).hexdigest()}
    return cases, made_on


def main() -> None:
    rng = random.Random(20261207)
    real_decode, real_can = br._decode_mono_window_ffmpeg, br.can_detect_scenes
    cases = [*region_cases(rng), *validate_cases(rng), *refine_cases(rng)]
    br._decode_mono_window_ffmpeg, br.can_detect_scenes = real_decode, real_can
    torch.jit.load = REAL_LOAD
    model_path = Path(sys.argv[1]) if len(sys.argv) > 1 else silero_vad.get_silero_model_path()
    made_on = None
    if model_path.is_file():
        real, made_on = model_cases(model_path, rng)
        cases += real
    counts: dict[str, int] = {}
    for case in cases:
        counts[case["op"]] = counts.get(case["op"], 0) + 1
    OUT.write_text(json.dumps({"python": sys.version.split()[0], "numpy": np.__version__, "made_on": made_on, "cases": cases}, ensure_ascii=False) + "\n",
                   encoding="utf-8")
    words = {}
    for c in cases:
        if c["op"] == "validate":
            for t in c["out"]["tracks"]:
                words[t[3]] = words.get(t[3], 0) + 1
    spoken = [(c["note"], sum(1 for v in c["numbers"] if struct.unpack(">f", bytes.fromhex(v))[0] >= 0.5), len(c["numbers"])) for c in cases if c["op"] == "model"]
    print(f"{OUT.relative_to(ROOT)}: {len(cases)} cases {counts}; {OUT.stat().st_size} bytes\n  words: {words}\n  the real model ({made_on}): pieces at or over 0.5: {spoken}")


if __name__ == "__main__":
    main()
