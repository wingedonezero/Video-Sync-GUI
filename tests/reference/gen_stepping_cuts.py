"""Writes tests/data/stepping_cuts.json: what the Python app's stepping
correction gives for the place to cut by the audio
(vsg_core/correction/stepping/boundary_refiner.py without its video layer and
its speech detector, the two decode helpers of audio_assembly.py, and
run.py's map of a file's audio tracks), for src/stepping/boundary and decode.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_stepping_cuts.py

The audio is made, never read: a track is a list of pieces, each [kind,
samples, level, number], which this script and the test's runner turn into
the same 32-bit samples by whole-number sums (signal() below):

    zero   nothing
    noise  level * a pseudo-random number in -1..1 (number: where the series starts)
    saw    a ramp from -level to level, number samples long, over and over
    const  level, every sample

The cases:

  silence    find_silence_zones_rms on made tracks
  transients detect_transients
  crossing   _snap_to_zero_crossing
  keyframes  ffprobe's packets and the keyframe a time is moved to
  tracks     mkvmerge's track list and the labels of its audio tracks
  window     ffmpeg's arguments for a short piece of a track
  levels     the other tracks' loudness at a place, and the quietest place of
             a silence (the decode replaced by a slice of made tracks)
  properties ffprobe's answer for a stream's rate and channels
  pcm        ffmpeg's arguments for the whole track, and its bytes as samples
  refine     refine_boundaries: zones on made tracks, every way the choice
             can go

A float is written as the 16 hex digits of its 8 bytes.
"""

from __future__ import annotations

import json
import random
import subprocess
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import fixed_here  # noqa: E402
import gen_run_analysis as ra  # noqa: E402
from vsg_core.correction.stepping import audio_assembly  # noqa: E402
from vsg_core.correction.stepping import boundary_refiner as br  # noqa: E402
from vsg_core.correction.stepping import run as stepping_run  # noqa: E402
from vsg_core.correction.stepping.types import TransitionZone  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

fixed_here.apply()  # (the zero-crossing snap as it is fixed in the native app; also for the scripts that import this one)

OUT = ROOT / "tests" / "data" / "stepping_cuts.json"
bits = ra.bits
FULL = 2147483648


def db_level(db: float) -> int:
    """The level a noise piece needs to sit at about db dB."""
    return int(FULL * 10 ** (db / 20.0) * 1.7320508)


_MADE: dict[str, np.ndarray] = {}


def signal(pieces: list) -> np.ndarray:
    key = json.dumps(pieces)
    if key not in _MADE:
        _MADE[key] = _signal(pieces)
    return _MADE[key]


def _signal(pieces: list) -> np.ndarray:
    out = np.zeros(sum(p[1] for p in pieces), dtype=np.int32)
    at = 0
    for kind, n, level, number in pieces:
        if kind == "noise":
            x = number
            for i in range(n):
                x = (x * 1103515245 + 12345) & 0x7FFFFFFF
                out[at + i] = ((x >> 4) % (2 * level + 1)) - level
        elif kind == "saw":
            for i in range(n):
                out[at + i] = ((i % number) * 2 * level) // number - level
        elif kind == "const":
            out[at : at + n] = level
        else:
            assert kind == "zero", kind
        at += n
    return out


def as_float(pcm: np.ndarray) -> np.ndarray:
    return (pcm.astype(np.float64) / 2147483648.0).astype(np.float32)


class Tracks:
    """Stands in for the decode of a short piece of a track: a slice of made tracks."""

    def __init__(self, specs: list, failing=()) -> None:
        self.tracks = [as_float(signal(spec)) for spec in specs]
        self.failing = set(failing)

    def decode(self, src_path, stream_idx, start_s, duration_s, sample_rate):
        if stream_idx in self.failing:
            raise RuntimeError("no such stream")
        a = int(round(max(0.0, start_s) * sample_rate))
        n = int(round(max(0.001, duration_s) * sample_rate))
        return self.tracks[stream_idx][a : a + n].copy()


class Runner:
    """What the refiner asks of the tool runner: ffprobe's packets, mkvmerge's track list."""

    def __init__(self, says) -> None:
        self.says = says
        self.asked: list = []

    def run(self, cmd, tool_paths, **_more):
        self.asked.append(list(cmd))
        return self.says

    def _log_message(self, message: str) -> None:
        pass


def zone_out(z) -> list | None:
    return None if z is None else [bits(z.start_s), bits(z.end_s), bits(z.center_s), bits(z.avg_db), bits(z.duration_ms), z.source]


def levels_out(levels: dict) -> list:
    return [[label, bits(float(db))] for label, db in levels.items()]


# ---------------------------------------------------------------- the single rules

def base_track(sr: int, quiet_db=None) -> list:
    """Twenty seconds: loud, half a second of nothing at 10 s, loud, a quiet stretch at 14 s, loud."""
    loud = db_level(-20.0)
    quiet = ["zero", sr // 2, 0, 0] if quiet_db is None else ["noise", sr // 2, db_level(quiet_db), 7]
    return [["noise", 10 * sr, loud, 1], quiet, ["noise", 7 * sr // 2, loud, 2], ["noise", sr, db_level(-58.0), 3],
            ["noise", 5 * sr, loud, 4]]


def silence_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(spec, sr, start, end, threshold, min_ms, note="random"):
        zones = br.find_silence_zones_rms(signal(spec), sr, start, end, threshold, min_ms)
        cases.append({"op": "silence", "note": note, "pcm": spec, "sr": sr, "start": bits(start), "end": bits(end), "threshold": bits(threshold),
                      "min_ms": bits(min_ms), "out": [zone_out(z) for z in zones]})

    for sr in (8000, 44100, 48000):
        add(base_track(sr), sr, 5.0, 17.0, -70.0, 30.0, "half a second of nothing")
        add(base_track(sr), sr, 5.0, 17.0, -50.0, 30.0, "at -50 dB the quiet stretch counts too")
        add(base_track(sr), sr, 5.0, 17.0, -70.0, 600.0, "too short for the least length")
        add(base_track(sr), sr, 5.0, 17.0, -70.0, 500.0, "exactly the least length")
        add(base_track(sr, -75.0), sr, 5.0, 17.0, -70.0, 30.0, "under the threshold without being nothing")
        add(base_track(sr), sr, 5.0, 17.0, 0.0, 30.0, "everything is under 0 dB: one run to the end")
        add(base_track(sr), sr, 10.1, 10.4, -70.0, 30.0, "the stretch looked through lies inside the silence")
        add(base_track(sr), sr, 10.25, 30.0, -70.0, 30.0, "a silence that has begun, and an end past the track's")
        add(base_track(sr), sr, -3.0, 10.26, -70.0, 30.0, "a start before 0, an end inside the silence")
    sr = 8000
    add(base_track(sr), sr, 12.0, 11.0, -70.0, 30.0, "an end before the start")
    add(base_track(sr), sr, 25.0, 30.0, -70.0, 30.0, "past the track")
    add([], sr, 0.0, 5.0, -70.0, 30.0, "no samples")
    add([["zero", 100, 0, 0]], sr, 0.0, 5.0, -70.0, 30.0, "fewer samples than a window")
    add([["zero", 160, 0, 0]], sr, 0.0, 5.0, -70.0, 0.0, "exactly one window: it is not looked at")
    add([["zero", 161, 0, 0]], sr, 0.0, 5.0, -70.0, 0.0, "a sample more than one window")
    add([["zero", sr, 0, 0]], sr, 0.0, 5.0, -70.0, 30.0, "nothing but silence")
    add([["zero", sr, 0, 0]], sr, 0.0, 5.0, -96.0, 30.0, "nothing is not under -96 dB")
    add([["const", sr, 1, 0]], sr, 0.0, 5.0, -70.0, 30.0, "the smallest sample there is")
    add([["const", sr, FULL - 1, 0]], sr, 0.0, 5.0, -70.0, 30.0, "full scale")
    add([["zero", sr, 0, 0], ["noise", sr, db_level(-20.0), 5], ["zero", sr, 0, 0], ["noise", 100, db_level(-20.0), 6], ["zero", sr, 0, 0]],
        sr, 0.0, 9.0, -70.0, 30.0, "three silences, a burst shorter than a window between two")
    add([["noise", 8040, db_level(-20.0), 5], ["zero", 800, 0, 0], ["noise", 8000, db_level(-20.0), 6]], sr, 0.0, 9.0, -70.0, 30.0,
        "a silence that does not begin on the window grid")
    add([["noise", 8040, db_level(-20.0), 5], ["zero", 800, 0, 0], ["noise", 8000, db_level(-20.0), 6]], sr, 0.013, 9.0, -70.0, 30.0,
        "the grid starts where the stretch starts")
    for _ in range(70):
        sr = rng.choice([8000, 8000, 11025, 22050])
        spec = []
        for _ in range(rng.randrange(2, 9)):
            kind = rng.choice(["noise", "noise", "noise", "zero", "saw", "const"])
            level = db_level(rng.choice([-20.0, -45.0, -55.0, -65.0, -72.0, -80.0, -95.0])) if kind != "zero" else 0
            spec.append([kind, rng.randrange(1, 3 * sr), max(level, 1) if kind != "zero" else 0, rng.randrange(2, 5000)])
        length = sum(p[1] for p in spec) / sr
        start = rng.choice([0.0, rng.uniform(-1.0, length)])
        add(spec, sr, start, start + rng.uniform(0.0, length + 1.0), rng.choice([-70.0, -70.0, -50.0, -60.0, -40.0]), rng.choice([30.0, 30.0, 0.0, 100.0, 250.0]))
    return cases


def transient_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(spec, sr, start, end, threshold=8.0, window=10.0, note="random"):
        times = br.detect_transients(signal(spec), sr, start, end, threshold_db=threshold, window_ms=window)
        cases.append({"op": "transients", "note": note, "pcm": spec, "sr": sr, "start": bits(start), "end": bits(end), "threshold": bits(threshold),
                      "window": bits(window), "out": [bits(float(t)) for t in times]})

    for sr in (8000, 48000):
        add(base_track(sr), sr, 5.0, 17.0, note="out of nothing, out of a quiet stretch")
        add(base_track(sr), sr, 5.0, 17.0, 40.0, note="only the jump out of nothing is 40 dB")
        add(base_track(sr), sr, 5.0, 17.0, 100.0, note="none is 100 dB")
        add(base_track(sr), sr, 5.0, 17.0, 8.0, 50.0, note="longer windows")
    sr = 8000
    add([["noise", sr, db_level(-40.0), 1], ["noise", sr, db_level(-32.0), 2], ["noise", sr, db_level(-25.0), 3]], sr, 0.0, 3.0,
        note="a step of about 8 dB, and one of about 7")
    add([["const", sr, 1000, 0], ["const", sr, 2512, 0], ["const", sr, 2511, 0], ["const", sr, 6308, 0]], sr, 0.0, 4.0,
        note="steps a hair over and a hair under 8 dB")
    add([], sr, 0.0, 4.0, note="no samples")
    add(base_track(sr), sr, 12.0, 11.0, note="an end before the start")
    for _ in range(40):
        sr = rng.choice([8000, 11025, 22050])
        spec = [[rng.choice(["noise", "noise", "zero", "const"]), rng.randrange(1, 2 * sr), db_level(rng.choice([-20.0, -30.0, -38.0, -46.0, -60.0])),
                 rng.randrange(2, 5000)] for _ in range(rng.randrange(2, 9))]
        length = sum(p[1] for p in spec) / sr
        add(spec, sr, rng.uniform(-1.0, length / 2), rng.uniform(length / 2, length + 1.0), rng.choice([8.0, 8.0, 6.0, 12.0, 0.0]),
            rng.choice([10.0, 10.0, 5.0, 20.0]))
    return cases


def crossing_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(spec, sr, target, radius=2.0, note="random"):
        out = br._snap_to_zero_crossing(signal(spec), sr, target, radius)
        cases.append({"op": "crossing", "note": note, "pcm": spec, "sr": sr, "target": bits(target), "radius": bits(radius), "out": bits(float(out))})

    sr = 8000
    saw = [["saw", 2 * sr, 100000, 400]]  # a crossing every 400 samples, at 200, 600, ...
    for target in (0.025, 0.02, 0.03, 0.0251, 0.0749, 0.075, 0.05, 0.0, 1.9999, 2.0, 2.5, -0.5):
        add(saw, sr, target, note="a ramp: its crossings are 50 ms apart, further than the reach")
    for target in (0.025, 0.0235, 0.0265, 0.02, 0.03):
        add(saw, sr, target, 30.0, note="a longer reach")
    add([["zero", sr, 0, 0]], sr, 0.5, note="nothing: no crossing")
    add([["const", sr, 5, 0]], sr, 0.5, note="never crosses")
    add([["zero", 4000, 0, 0], ["const", 4000, 5, 0]], sr, 0.5, note="from nothing to something is a crossing")
    add([["const", 4000, 5, 0], ["zero", 10, 0, 0], ["const", 4000, -5, 0]], sr, 0.5005, note="two as near: the earlier")
    add([["const", 4000, 5, 0], ["const", 4000, -5, 0]], sr, 0.5, 0.01, note="a reach under a sample is one sample")
    add([], sr, 0.5, note="no samples")
    add([["const", 1, 5, 0]], sr, 0.0, note="one sample")
    for _ in range(60):
        sr = rng.choice([8000, 44100, 48000])
        spec = [[rng.choice(["noise", "saw", "zero", "const"]), rng.randrange(1, sr // 4), rng.randrange(1, 10**6), rng.randrange(2, 300)]
                for _ in range(rng.randrange(1, 6))]
        length = sum(p[1] for p in spec) / sr
        add(spec, sr, rng.uniform(-0.01, length + 0.01), rng.choice([2.0, 2.0, 0.5, 10.0]))
    return cases


def keyframe_cases(rng: random.Random) -> list[dict]:
    def packets(*listed) -> str:
        return json.dumps({"packets": [{"pts_time": t, "flags": f} for t, f in listed]})

    usual = packets(("0.000000", "K__"), ("0.041708", "___"), ("1.001000", "K__"), ("2.002000", "K_D"), ("2.502500", "__D"), ("5.005000", "K__"))
    texts = [usual, packets(), "", "not json", "[]", '{"packets": null}', '{"packets": {"a": 1}}', '{"other": 1}',
             packets(("1.0", "___"), ("2.0", "_")), packets((1.5, "K__"), (3, "K")), packets(("abc", "K__")), packets((None, "K__")),
             packets(("1.0", None)), packets(("1.0", 5)), packets(("1.0", ["K"])), packets(("1.0", ["x"])), packets(("1.0", {"K": 1})),
             '{"packets": [{"pts_time": "1.0"}, {"flags": "K__"}, {"pts_time": "4.0", "flags": "K__"}]}', '{"packets": [5]}',
             '{"packets": ["K"]}', packets(("3.0", "K__"), ("1.0", "K__"), ("1.0", "K__"), ("5.0", "K__")), packets((" 2.5 ", "K__"))]
    cases = []
    for text in texts:
        asks = []
        for boundary, limit in ((1.2, 2.0), (1.5015, 2.0), (3.5035, 2.0), (3.6, 2.0), (9.0, 2.0), (7.005, 2.0), (7.0051, 2.0), (2.0, 0.0),
                                (2.002, 0.0), (-4.0, 4.0), (rng.uniform(0.0, 8.0), rng.choice([0.5, 2.0]))):
            settings = AppSettings().model_copy(update={"stepping_video_snap_max_offset_s": limit})
            runner = Runner(text if text else None)
            out = br._snap_to_video_frame(boundary, "ref.mkv", settings, {"ffprobe": "ffprobe"}, runner, lambda _line: None)
            asks.append({"boundary": bits(boundary), "limit": bits(limit), "out": None if out is None else bits(float(out))})
        cases.append({"op": "keyframes", "text": text, "asks": asks, "command": runner.asked[-1]})
    return cases


def track_map_cases() -> list[dict]:
    def listed(*tracks) -> str:
        made = []
        for n, (kind, codec, language) in enumerate(tracks):
            entry = {"id": n, "type": kind, "codec": codec, "properties": {"codec_id": "X", "number": n + 1}}
            if language is not None:
                entry["properties"]["language"] = language
            made.append(entry)
        return json.dumps({"container": {"type": "Matroska"}, "tracks": made})

    texts = [
        listed(("video", "AVC/H.264/MPEG-4p10", "und"), ("audio", "DTS-HD Master Audio", "eng"), ("audio", "DTS", "eng"), ("audio", "DTS-HD Master Audio", "jpn"),
               ("audio", "DTS", "jpn"), ("subtitles", "HDMV PGS", "eng")),
        listed(("audio", "PCM", "jpn")), listed(("video", "AVC/H.264/MPEG-4p10", "und")), listed(),
        listed(("audio", "AC-3", "eng"), ("audio", "AC-3", "eng"), ("audio", "AC-3", "eng")),
        listed(("audio", "AC-3", "ENG"), ("audio", "E-AC-3", None), ("audio", "A/B C  D", "jpn"), ("audio", "", "fre")),
        listed(("audio", "FLAC", "eng"), ("audio", "FLAC_1", "eng"), ("audio", "FLAC", "eng")),
        listed(("audio", "Opus", "ÄÖ"), ("audio", "Vorbis", "")),
    ]
    cases = []
    for text in texts:
        runner = Runner(text)
        out = stepping_run._build_audio_track_map("file.mkv", runner, {})
        cases.append({"op": "tracks", "text": text, "out": [[label, index] for label, index in (out or {}).items()]})
    return cases


def window_cases(rng: random.Random, monkey) -> list[dict]:
    cases = []
    asks = [(0, 601.345, 0.02, 48000), (3, 0.005, 0.02, 44100), (1, -0.01, 0.02, 48000), (2, 0.0, 0.0, 8000), (0, 1e-7, 1e-5, 48000),
            (0, 1316.84, 0.6000000000001, 48000), (12, 1e22, 1.0, 96000), (0, 5.0, 0.001, 48000), (0, 5.0, 0.0010000000000000002, 48000)]
    asks += [(rng.randrange(0, 5), rng.uniform(-1.0, 3000.0), rng.uniform(0.0, 3.0), rng.choice([44100, 48000])) for _ in range(20)]
    for stream, start, duration, rate in asks:
        seen: list = []
        monkey(seen)
        br._decode_mono_window_ffmpeg("the file.mkv", stream, start, duration, rate)
        cases.append({"op": "window", "stream": stream, "start": bits(start), "duration": bits(duration), "rate": rate, "out": seen[0]})
    return cases


def level_cases(rng: random.Random) -> list[dict]:
    cases = []
    sr = 8000
    quiet, loud = db_level(-80.0), db_level(-20.0)

    def add(specs, streams, failing, splice, zone, note="random"):
        tracks = Tracks(specs, failing)
        br._decode_mono_window_ffmpeg = tracks.decode
        at = br._measure_multitrack_rms_at("file.mkv", dict(streams), splice, sr)
        best_t, worst, per = br._find_best_multitrack_position("file.mkv", dict(streams), zone[0], zone[1], sr)
        cases.append({"op": "levels", "note": note, "tracks": specs, "streams": streams, "failing": list(failing), "sr": sr, "splice": bits(splice),
                      "zone": [bits(zone[0]), bits(zone[1])],
                      "out": {"at": levels_out(at), "best": [bits(float(best_t)), bits(float(worst)), levels_out(per)]}})

    one = [["noise", 4 * sr, loud, 1], ["zero", sr, 0, 0], ["noise", 4 * sr, loud, 2]]
    other = [["noise", 4 * sr + 2000, loud, 3], ["noise", 3000, quiet, 4], ["zero", 1000, 0, 0], ["noise", 4 * sr, loud, 5]]
    two = [["jpn_PCM", 0], ["eng_DTS", 1]]
    add([one, other], two, (), 4.0, (4.0, 5.0), "one track is silent, the other still loud for a quarter second")
    add([one, other], two, (), 4.3, (4.0, 5.0), "both quiet")
    add([one, other], two, (), 4.7, (4.0, 5.0), "both nothing")
    add([one, other], two, (1,), 4.0, (4.0, 5.0), "a track that does not decode is left out")
    add([one, other], two, (0, 1), 4.0, (4.0, 5.0), "no track decodes")
    add([one, other], [], (), 4.0, (4.0, 5.0), "no tracks")
    add([one, other], two, (), 4.0, (5.0, 4.0), "a silence that ends before it starts")
    add([one, other], two, (), 4.0, (4.0, 4.015), "a silence shorter than a window")
    add([one, other], two, (), 4.0, (4.0, 4.02), "exactly a window")
    add([one, other], two, (), 0.004, (0.0, 0.5), "at the very start")
    add([one, other], two, (), 8.99, (8.5, 12.0), "past the end")
    add([one, other], [["b", 1], ["a", 0], ["c", 1]], (), 4.1, (4.0, 5.0), "three labels, two of one stream")
    for _ in range(40):
        specs = [[[rng.choice(["noise", "noise", "zero", "const"]), rng.randrange(100, 2 * sr), db_level(rng.choice([-20.0, -44.0, -46.0, -70.0, -100.0])),
                   rng.randrange(2, 5000)] for _ in range(rng.randrange(1, 7))] for _ in range(rng.randrange(1, 4))]
        streams = [[f"t{n}", n] for n in range(len(specs))]
        length = min(sum(p[1] for p in spec) for spec in specs) / sr
        start = rng.uniform(0.0, length)
        add(specs, streams, [0] if rng.random() < 0.15 else [], rng.uniform(0.0, length), (start, start + rng.uniform(0.0, 1.5)))
    return cases


def decode_cases(rng: random.Random) -> list[dict]:
    cases = []
    answers = [
        '{"programs": [], "streams": [{"sample_rate": "48000", "channels": 6, "channel_layout": "5.1(side)"}]}',
        '{"streams": [{"sample_rate": "44100", "channels": 2}]}', '{"streams": [{"sample_rate": "96000", "channels": 1}]}',
        '{"streams": [{"channels": 6}]}', '{"streams": [{"channels": 8}]}', '{"streams": [{"channels": 3}]}', '{"streams": [{}]}',
        '{"streams": [{"sample_rate": 22050, "channels": "2", "channel_layout": "stereo"}]}',
        '{"streams": [{"sample_rate": " 48_000 ", "channels": 2.9}]}', '{"streams": [{"sample_rate": "48000"}, {"sample_rate": "8000"}]}',
        '{"streams": []}', "{}", "not json", "",
    ]
    for text in answers:
        runner = Runner(text if text else None)
        try:
            channels, layout, rate = audio_assembly.get_audio_properties("the file.mkv", 2, runner, {})
            out = [channels, layout, rate]
        except RuntimeError:
            out = None
        cases.append({"op": "properties", "text": text, "out": out, "command": runner.asked[-1]})

    for total in (0, 1, 3, 4, 5, 8, 4001, 4002, 4003, 4096):
        data = bytes(rng.randrange(256) for _ in range(total))
        runner = Runner(data)
        lines: list[str] = []
        pcm = audio_assembly.decode_to_memory("folder/the file.mkv", 3, 44100, runner, {}, channels=1, log=lines.append)
        cases.append({"op": "pcm", "bytes": data.hex(), "pieces": sorted(rng.randrange(0, total + 1) for _ in range(rng.randrange(0, 6))),
                      "out": {"samples": None if pcm is None else [int(v) for v in pcm], "log": lines}, "command": runner.asked[-1]})
    return cases


# ---------------------------------------------------------------- the choice

def refine_out(spec, sr, zones, changes, video, packets, tracks, streams, failing, snap_ref, note) -> dict:
    lines: list[str] = []
    settings = AppSettings().model_copy(update=changes)
    made = [TransitionZone(ref_start_s=a, ref_end_s=b, delay_before_ms=before, delay_after_ms=after, correction_ms=after - before)
            for a, b, before, after in zones]
    if tracks is not None:
        br._decode_mono_window_ffmpeg = Tracks(tracks, failing).decode
    br.can_detect_scenes = lambda *_a: False  # (the video layer has its own part: here a video is one it cannot read)
    points = br.refine_boundaries(
        made, signal(spec), sr, settings, lines.append, ref_video_path="ref.mkv" if snap_ref else None, tool_paths={"ffprobe": "ffprobe"},
        runner=Runner(packets), src2_video_path="src2.mkv" if video else None, silero_model_path=None,
        src2_track_streams=dict(streams) if streams else None, src2_file_path="src2.mkv" if streams else None)
    out = []
    for p in points:
        b = p.boundary_result
        assert b.zone == p.silence_zone and not b.overlaps_speech and b.video_scene is None and b.overlap_start_s is None
        assert set(p.snap_metadata) <= {"video_snapped", "video_snap_offset_s", "multitrack_residual"}
        residual = p.snap_metadata.get("multitrack_residual")
        out.append({
            "times": [bits(p.ref_time_s), bits(p.src2_time_s)],
            "delays": [bits(p.delay_before_ms), bits(p.delay_after_ms), bits(p.correction_ms)],
            "zone": zone_out(p.silence_zone), "score": bits(float(b.score)), "near_transient": bool(b.near_transient),
            "overflow": bits(float(b.zone_overflow_ms)), "snapped": bool(p.snap_metadata.get("video_snapped", False)),
            "snap_offset": bits(float(p.snap_metadata.get("video_snap_offset_s", 0.0))),
            "residual": None if residual is None else {
                "loudest": [residual["loudest_track"], bits(float(residual["loudest_db"]))],
                "at": levels_out(residual["per_track_db_at_splice"]),
                "best": [bits(float(residual["best_alternative_t_s"])), bits(float(residual["best_alternative_worst_db"])),
                         levels_out(residual["best_alternative_per_track_db"])],
                "would": [bits(float(residual["shift_ms_would_be"])), bits(float(residual["improvement_db_would_be"]))]}})
    return {"op": "refine", "note": note, "pcm": spec, "sr": sr, "zones": [[bits(v) for v in z] for z in zones], "settings": changes,
            "video": video, "packets": packets, "tracks": tracks, "streams": streams, "failing": list(failing), "snap_ref": snap_ref,
            "out": {"points": out, "log": lines}}


def refine_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(spec, sr, zones, changes=None, video=False, packets=None, tracks=None, streams=None, failing=(), snap_ref=False, note="random"):
        cases.append(refine_out(spec, sr, zones, changes or {}, video, packets, tracks, streams, failing, snap_ref, note))

    def keyframes(*times) -> str:
        return json.dumps({"packets": [{"pts_time": f"{t:.6f}", "flags": "K__"} for t in times]
                           + [{"pts_time": "0.500000", "flags": "___"}]})

    sr = 8000
    loud = db_level(-20.0)
    track = base_track(sr)
    for delay in (0.0, -345.8, 1159.9):
        # (the zone is given on Source 1's time: where the source's 9 s to 12 s are with this delay)
        zone = (9.0 + delay / 1000.0, 12.0 + delay / 1000.0, delay)
        add(track, sr, [(*zone, delay + 200.0)], note="a silence that takes the correction: the cut at its start")
        add(track, sr, [(*zone, delay + 500.0)], note="a correction of exactly the silence's length")
        add(track, sr, [(*zone, delay + 500.5)], note="a correction a little longer: the overflow is said")
        add(track, sr, [(*zone, delay + 1506.0)], note="a correction three times the silence")
        add(track, sr, [(*zone, delay - 200.0)], note="a correction below 0: a trim")
        add(track, sr, [(*zone, delay - 83.4)], note="a small trim")
    add(track, sr, [(1.0, 3.0, 0.0, 300.0)], note="no silence, a large correction: the middle of the zone")
    add(track, sr, [(1.0, 3.0, 0.0, 199.9)], note="no silence, a small correction: looked for again at -50 dB, still none")
    add(track, sr, [(1.0, 3.0, 0.0, 200.0)], note="200 ms is not small")
    add(track, sr, [(1.0, 3.0, 0.0, -150.0)], note="a small trim without silence")
    add(track, sr, [(1.0, 2.0, -900.0, -700.0)], note="a zone at the start: the stretch looked through begins at 0")
    quiet_only = [["noise", 10 * sr, loud, 1], ["noise", sr, db_level(-58.0), 3], ["noise", 9 * sr, loud, 4]]
    add(quiet_only, sr, [(9.0, 12.0, 0.0, 83.4)], note="a small correction finds the quiet stretch at -50 dB")
    add(quiet_only, sr, [(9.0, 12.0, 0.0, -83.4)], note="and a small trim does")
    add(quiet_only, sr, [(9.0, 12.0, 0.0, 400.0)], note="a large one does not look again")
    add(quiet_only, sr, [(9.0, 12.0, 0.0, 83.4)], {"stepping_silence_threshold_db": -50.0}, note="-50 dB set: found at once, not said to be relaxed")
    two = [["noise", 8 * sr, loud, 1], ["zero", 2400, 0, 0], ["noise", 2 * sr, loud, 2], ["zero", 4800, 0, 0], ["noise", 8 * sr, loud, 3]]
    add(two, sr, [(8.0, 11.0, 0.0, 100.0)], note="two silences that fit: the longer")
    add(two, sr, [(8.0, 11.0, 0.0, 400.0)], note="only the longer fits")
    add(two, sr, [(8.0, 11.0, 0.0, 700.0)], note="none fits: the longer, with its overflow")
    # (half a second each, at 8 s and at 16 s: on the window grid, and lengths that come out the same to the last digit)
    same = [["noise", 8 * sr, loud, 1], ["zero", 4000, 0, 0], ["noise", 60000, loud, 2], ["zero", 4000, 0, 0], ["noise", 4 * sr, loud, 3]]
    add(same, sr, [(8.0, 12.0, 0.0, 100.0)], note="two of one length: the first")
    add(same, sr, [(8.0, 12.0, 0.0, 900.0)], note="two of one length, neither fits: the first")
    short = [["noise", 10 * sr, loud, 1], ["zero", 320, 0, 0], ["noise", 10 * sr, loud, 2]]
    add(short, sr, [(9.0, 12.0, 0.0, 30.0)], note="a silence of 40 ms: the sound coming back is a sudden loud moment within 50 ms")
    add(short, sr, [(9.0, 12.0, 0.0, 30.0)], {"stepping_transient_detection_enabled": False}, note="the same, not looked for")
    add(short, sr, [(9.0, 12.0, 0.0, 30.0)], {"stepping_transient_threshold": 120.0}, note="the same, with a threshold nothing reaches")
    add(short, sr, [(9.0, 12.0, 0.0, 30.0)], {"stepping_silence_min_duration_ms": 50.0}, note="40 ms is under a least length of 50")
    add(track, sr, [(9.0, 12.0, 0.0, 200.0)], {"stepping_silence_search_window_s": 0.5}, note="a short reach around the zone")
    add(track, sr, [(11.0, 12.0, 0.0, 200.0)], {"stepping_silence_search_window_s": 0.5}, note="the silence out of reach")
    saw_track = [["saw", 10 * sr, loud, 300], ["noise", 400, db_level(-80.0), 9], ["saw", 10 * sr, loud, 300]]
    add(saw_track, sr, [(9.0, 12.0, 0.0, 30.0)], note="a quiet stretch that is not nothing: the nearest crossing is some samples off")
    add([["saw", 20 * sr, loud, 300]], sr, [(9.0, 9.5, 0.0, 300.0)], note="no silence: the middle, moved to a crossing of the ramp")
    add([["const", 20 * sr, loud, 0]], sr, [(9.0, 9.5, 0.0, 300.0)], note="no silence and no crossing")
    add(track, sr, [(9.0, 12.0, 0.0, 200.0)], {"stepping_scene_detection_enabled": False}, note="scene detection off: its line is not written")
    add(track, sr, [(9.0, 12.0, 0.0, 200.0)], video=True, note="a video the scene detection cannot read")
    add(track, sr, [], note="no zone")
    add([], sr, [(9.0, 12.0, 0.0, 200.0)], note="no samples")
    three = [["noise", 5 * sr, loud, 1], ["zero", 4000, 0, 0], ["noise", 5 * sr, loud, 2], ["zero", 800, 0, 0], ["noise", 5 * sr, loud, 3],
             ["noise", 2000, db_level(-56.0), 4], ["noise", 5 * sr, loud, 5]]
    add(three, sr, [(4.0, 6.0, -345.8, 1159.9), (9.5, 11.5, 1159.9, 1243.3), (16.0, 18.0, 1243.3, 2750.3)],
        note="three zones, each on the source's time by the delay before it")
    for sr2 in (44100, 48000):
        add(base_track(sr2), sr2, [(9.0, 12.0, -345.8, 1159.9)], note="at a real sample rate")

    # ---- a keyframe of Source 1's video
    snap = {"stepping_snap_to_video_frames": True}
    zone = [(9.0, 12.0, 1000.0, 1200.0)]  # (the cut falls at 10 s of the source, 11 s of Source 1)
    add(track, sr, zone, snap, packets=keyframes(5.0, 11.2, 15.0), snap_ref=True, note="a keyframe 200 ms on, inside the silence: moved")
    add(track, sr, zone, snap, packets=keyframes(5.0, 11.5, 15.0), snap_ref=True, note="a keyframe at the silence's very end: moved")
    add(track, sr, zone, snap, packets=keyframes(5.0, 11.51, 15.0), snap_ref=True, note="a keyframe past the silence: turned down")
    add(track, sr, zone, snap, packets=keyframes(5.0, 10.9, 15.0), snap_ref=True, note="a keyframe before the silence: turned down")
    add(track, sr, zone, snap, packets=keyframes(5.0, 15.0), snap_ref=True, note="no keyframe within 2 s")
    add(track, sr, zone, {**snap, "stepping_video_snap_max_offset_s": 0.1}, packets=keyframes(5.0, 11.2, 15.0), snap_ref=True,
        note="a keyframe further than the limit set")
    add(track, sr, zone, snap, packets=keyframes(10.999875, 11.3), snap_ref=True, note="a keyframe where the cut already is: nothing to do")
    add(track, sr, zone, snap, packets=keyframes(11.2, 10.8), snap_ref=True, note="two as near: the first listed")
    add(track, sr, zone, snap, packets="not json", snap_ref=True, note="packets that cannot be read")
    add(track, sr, zone, snap, packets=None, snap_ref=True, note="ffprobe gave nothing")
    add(track, sr, zone, snap, packets=keyframes(5.0, 11.2, 15.0), snap_ref=False, note="no Source 1 video: not tried")
    add(track, sr, zone, {}, packets=keyframes(5.0, 11.2, 15.0), snap_ref=True, note="the setting off: not tried")
    add(track, sr, [(1.0, 3.0, 0.0, 300.0)], snap, packets=keyframes(2.1, 15.0), snap_ref=True, note="no silence: a keyframe moves nothing, and says nothing")

    # ---- the other audio tracks at the place
    other = [["noise", 10 * sr + 2000, loud, 3], ["noise", 1500, db_level(-80.0), 4], ["zero", 500, 0, 0], ["noise", 10 * sr, loud, 5]]
    both = [["jpn_PCM", 0], ["eng_DTS", 1]]
    plain = [(9.0, 12.0, 0.0, 200.0)]
    add(track, sr, plain, tracks=[track, other], streams=both, note="another track still loud at the cut: said, with the quietest place")
    add(track, sr, plain, tracks=[track, track], streams=both, note="every track quiet at the cut: nothing said")
    add(track, sr, plain, tracks=[track, other], streams=both, failing=(1,), note="the loud track does not decode: left out")
    add(track, sr, plain, tracks=[track, other], streams=both, failing=(0, 1), note="no track decodes")
    add(track, sr, plain, tracks=[other, other, track], streams=[["a", 0], ["b", 1], ["c", 2]], note="two as loud: the first is named")
    add(track, sr, [(1.0, 3.0, 0.0, 300.0)], tracks=[track, other], streams=both, note="no silence: the tracks are not looked at")
    add(track, sr, zone, snap, packets=keyframes(5.0, 11.2, 15.0), snap_ref=True, tracks=[track, other], streams=both,
        note="moved to a keyframe first: the tracks are looked at there")
    edge = [["noise", 10 * sr + 2000, db_level(-45.5), 3], ["zero", 2000, 0, 0], ["noise", 10 * sr, loud, 5]]
    add(track, sr, plain, tracks=[track, edge], streams=both, note="a track a little under -45 dB: nothing said")
    edge = [["noise", 10 * sr + 2000, db_level(-44.5), 3], ["zero", 2000, 0, 0], ["noise", 10 * sr, loud, 5]]
    add(track, sr, plain, tracks=[track, edge], streams=both, note="a little over -45 dB: said")

    for n in range(110):
        sr = rng.choice([8000, 8000, 8000, 11025, 22050])
        spec, at, marks = [], 0, []
        for _ in range(rng.randrange(3, 9)):
            kind = rng.choice(["noise", "noise", "noise", "zero", "zero", "saw"])
            level = db_level(rng.choice([-18.0, -25.0, -48.0, -55.0, -62.0, -74.0, -90.0])) if kind != "zero" else 0
            length = rng.choice([rng.randrange(sr // 50, sr // 4), rng.randrange(sr // 4, 2 * sr), rng.randrange(sr, 5 * sr)])
            if kind == "zero" or level < db_level(-60.0):
                marks.append(at / sr)
            spec.append([kind, length, max(level, 1) if kind != "zero" else 0, rng.randrange(2, 5000)])
            at += length
        total = at / sr
        zones = []
        for _ in range(rng.choice([1, 1, 1, 2, 3])):
            before = rng.choice([0.0, rng.uniform(-800.0, 800.0)])
            middle = rng.choice([*marks, rng.uniform(0.0, total)]) if marks else rng.uniform(0.0, total)
            start = middle + before / 1000.0 - rng.uniform(0.0, 2.0)
            zones.append((start, start + rng.uniform(0.0, 4.0), before,
                          before + rng.choice([rng.uniform(-300.0, 300.0), rng.uniform(-2000.0, 2000.0), 83.4, -41.7, 0.0])))
        changes = {}
        if rng.random() < 0.3:
            changes["stepping_silence_threshold_db"] = rng.choice([-60.0, -50.0, -80.0])
        if rng.random() < 0.2:
            changes["stepping_silence_min_duration_ms"] = rng.choice([0.0, 100.0, 300.0])
        if rng.random() < 0.2:
            changes["stepping_silence_search_window_s"] = rng.choice([0.5, 1.0, 10.0])
        if rng.random() < 0.15:
            changes["stepping_transient_threshold"] = rng.choice([3.0, 20.0])
        packets, snap_ref = None, False
        if rng.random() < 0.4:
            changes["stepping_snap_to_video_frames"] = True
            packets = keyframes(*sorted(rng.uniform(0.0, total + 1.0) for _ in range(rng.randrange(1, 40))))
            snap_ref = True
        tracks = streams = None
        if rng.random() < 0.45:
            others = [[["noise", at, db_level(rng.choice([-20.0, -40.0, -50.0, -80.0])), rng.randrange(2, 5000)]] for _ in range(rng.randrange(0, 3))]
            tracks = [spec, *others]
            streams = [[f"t{k}", k] for k in range(len(tracks))]
        add(spec, sr, zones, changes, rng.random() < 0.2, packets, tracks, streams, [1] if tracks and len(tracks) > 1 and rng.random() < 0.2 else [],
            snap_ref)
    return cases


def main() -> None:
    rng = random.Random(20261205)
    real_decode, real_run = br._decode_mono_window_ffmpeg, subprocess.run

    def monkey(seen: list) -> None:
        def fake_run(cmd, **_more):
            seen.append(list(cmd))
            return subprocess.CompletedProcess(cmd, 0, stdout=b"", stderr=b"")
        subprocess.run = fake_run

    windows = window_cases(rng, monkey)
    subprocess.run = real_run
    cases = [*silence_cases(rng), *transient_cases(rng), *crossing_cases(rng), *keyframe_cases(rng), *track_map_cases(), *windows,
             *level_cases(rng), *decode_cases(rng), *refine_cases(rng)]
    br._decode_mono_window_ffmpeg = real_decode
    counts: dict[str, int] = {}
    for case in cases:
        counts[case["op"]] = counts.get(case["op"], 0) + 1
    OUT.write_text(json.dumps({"python": sys.version.split()[0], "numpy": np.__version__, "cases": cases}, ensure_ascii=False) + "\n", encoding="utf-8")
    lines = [line for c in cases if c["op"] == "refine" for line in c["out"]["log"]]
    kinds = {key: sum(key in line for line in lines) for key in ("FITS", "(relaxed)", "fallback midpoint", "QUALITY", "Transient detected",
             "Zero-crossing: already", "shift ", "Video keyframe:", "keyframe rejected", "RESIDUAL")}
    print(f"{OUT.relative_to(ROOT)}: {len(cases)} cases {counts}; {OUT.stat().st_size} bytes\n  refine lines: {kinds}")


if __name__ == "__main__":
    main()
