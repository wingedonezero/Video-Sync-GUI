"""The place to cut a stepped source, found in its own audio
(src/stepping/boundary.h, decode.h) against the Python app.

tests/data/stepping_cuts.json holds inputs and what the Python app gave for
each (written by tests/reference/gen_stepping_cuts.py): stretches of silence
in made tracks, sudden loud moments, the nearest zero crossing, the keyframe
a time is moved to, the labels of a file's audio tracks, the other tracks'
loudness at a place, ffmpeg's and ffprobe's arguments, and the whole choice
(refine_boundaries) on made tracks. vsg-unit runs the native code on the
same inputs; the audio is made by whole-number sums on both sides.

Then the command (`vsg stepping cuts`) on files made with our ffmpeg, and
the check that owes nothing to Python: a made source with 50 ms taken out
inside a silence, the place found by the command, the edits made from it,
and the result held against the track the source was made from."""

import json
import struct
import subprocess
import sys
import wave
from array import array
from collections import Counter

import pytest

from helpers import FFMPEG, ROOT, VSG, VSG_UNIT, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

DATA = ROOT / "tests" / "data" / "stepping_cuts.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]

DATA_UNREADABLE = 750  # message numbers (src/base/msg.h)
REQUEST_INVALID = 753
AUDIO_UNREADABLE = 754
CUTS_NOT_WRITTEN = 755


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


@pytest.fixture(scope="module")
def ours():
    out = subprocess.run([str(VSG_UNIT), "stepping-cuts", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def same(case: dict, mine) -> bool:
    op = case["op"]
    if op == "keyframes":
        return mine == {"asks": [a["out"] for a in case["asks"]], "command": case["command"]}
    if op == "properties":
        refused = case["out"] is None
        return (mine["out"] == case["out"] and mine["command"] == case["command"]
                and mine["msg"] == (AUDIO_UNREADABLE if refused else None))
    if op == "pcm":
        want, log = case["out"]["samples"], case["out"]["log"]
        # Python's lines: bytes over a whole sample are said to be trimmed; no bytes at all is a failed decode
        trimmed = int(log[0].split()[3]) if log and log[0].startswith("[BUFFER ALIGNMENT] Trimmed ") else 0
        if want is None:
            assert log == ["[ERROR] Failed to decode stream 3 from the file.mkv"] and mine["bytes"] == 0
        return (mine["samples"] == (want or []) and mine["dropped"] == trimmed and mine["command"] == case["command"]
                and mine["bytes"] == len(case["bytes"]) // 2)
    if op == "refine":
        assert all(p.pop("same_zone") for p in mine["points"])
        return mine == case["out"]
    return mine == case["out"]


def test_same_as_python(ours):
    assert len(ours) == len(CASES)
    wrong = [(n, case, mine) for n, (case, mine) in enumerate(zip(CASES, ours)) if not same(case, mine)]
    shown = [f'case {n} ({c["op"]}, {c.get("note", "")}): ours {json.dumps(mine)[:700]}\n  Python {json.dumps(c.get("out", c.get("asks")))[:700]}'
             for n, c, mine in wrong[:8]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {"silence", "transients", "crossing", "keyframes", "tracks", "window", "levels", "properties", "pcm", "refine"}
    silences = [c for c in CASES if c["op"] == "silence"]
    assert sum(not c["out"] for c in silences) >= 15 and sum(len(c["out"]) >= 2 for c in silences) >= 15
    assert sum(bool(c["out"]) for c in CASES if c["op"] == "transients") >= 20
    crossings = [c for c in CASES if c["op"] == "crossing"]
    assert sum(c["out"] == c["target"] for c in crossings) >= 10 and sum(c["out"] != c["target"] for c in crossings) >= 30
    asks = [a for c in CASES if c["op"] == "keyframes" for a in c["asks"]]
    assert sum(a["out"] is None for a in asks) >= 60 and sum(a["out"] is not None for a in asks) >= 25
    assert any(len(c["out"]) == 4 for c in CASES if c["op"] == "tracks") and any(not c["out"] for c in CASES if c["op"] == "tracks")
    assert sum(c["out"] is None for c in CASES if c["op"] == "properties") >= 4
    # the choice: every line it can write, and what each is about
    refines = [c for c in CASES if c["op"] == "refine"]
    lines = [line for c in refines for line in c["out"]["log"]]
    for part, least in (("✓ FITS", 100), ("(relaxed)", 10), ("retrying at -50dB", 10), ("[Audio] No silence zones found", 10),
                        ("fallback midpoint", 10), ("[⚠ QUALITY] Silence zone too small", 15), ("(at silence zone start)", 100),
                        ("| INSERT ", 50), ("| TRIM ", 50), ("[Transient] ⚠ Transient detected near edit", 5),
                        ("[Snap] Zero-crossing: already aligned (zone avg", 50), ("[Snap] Zero-crossing: already aligned (no zone)", 3),
                        ("ms, zone avg", 50), ("ms, no zone)", 1), ("[Snap] Video keyframe: ", 20), ("[Snap] Video keyframe rejected", 20),
                        ("[Multi-track ⚠ RESIDUAL]", 20), ("No Source 2 video path", 100), ("Source 2 is MPEG-2 or interlaced", 10),
                        ("[Overlap] Video skipped", 100), ("[Tracks] Silero VAD not available", 150)):
        assert sum(part in line for line in lines) >= least, part
    points = [p for c in refines for p in c["out"]["points"]]
    assert sum(p["zone"] is None for p in points) >= 10 and sum(p["near_transient"] for p in points) >= 5
    assert sum(p["snapped"] for p in points) >= 20 and sum(p["residual"] is not None for p in points) >= 20
    assert sum(number(p["overflow"]) > 0 for p in points) >= 15
    assert any(len(c["out"]["points"]) == 3 for c in refines) and any(not c["out"]["points"] for c in refines)


# ---------------------------------------------------------------- the command, and the truth

RATE = 8000


def write_wav(path, samples: list[int]) -> None:
    data = array("h", samples)
    if sys.byteorder == "big":
        data.byteswap()
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(data.tobytes())


def data_text(groups) -> str:
    return json.dumps({"source_key": "Source 2", "track_id": 0, "windows": [], "noise_points": [],
                       "clusters": [{"cluster_id": i, "mean_delay_ms": delay, "std_delay_ms": 0.0, "chunk_count": 0, "chunk_numbers": [],
                                     "raw_delays": [], "time_range": [start, end], "mean_match_pct": 100.0, "min_match_pct": 100.0}
                                    for i, (delay, start, end) in enumerate(groups)]})


@pytest.fixture(scope="module")
def made(tmp_path_factory):
    """Twenty seconds of noise with half a second of nothing at 10 s (the "first" track), and a source made of it:
    100 ms later up to 10.3 s of its own time, 50 ms later from there on, as when 50 ms were taken out of it inside
    the silence. The source's file has that track, a second one that is loud all the way through, and no video. Two
    small videos stand for Source 1's: one with a keyframe every second, one where every frame is one."""
    folder = tmp_path_factory.mktemp("stepping_cuts")
    base = gpu_signals.noise("stepping cuts", 20 * RATE)
    base[10 * RATE: 10 * RATE + RATE // 2] = [0] * (RATE // 2)
    at = 10 * RATE + 2400  # 10.3 s of the source
    source = gpu_signals.shifted(base, 800)[:at] + gpu_signals.shifted(base, 400)[at:]
    write_wav(folder / "source.wav", source)
    write_wav(folder / "loud.wav", gpu_signals.noise("the other track", 20 * RATE))
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(folder / "source.wav"), "-i", str(folder / "loud.wav"), "-map", "0:a", "-map", "1:a",
                    "-c:a", "flac", "-metadata:s:a:0", "language=jpn", "-metadata:s:a:1", "language=eng", str(folder / "source.mka")], check=True)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=d=20:s=160x120:r=10", "-c:v", "mpeg4", "-g", "10",
                    str(folder / "ref.mkv")], check=True)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=d=20:s=160x120:r=30", "-c:v", "mpeg4", "-g", "1",
                    str(folder / "ref_dense.mkv")], check=True)
    (folder / "data.json").write_text(data_text([(-100.0, 1.0, 8.0), (-50.0, 11.0, 18.0)]), encoding="utf-8")
    (folder / "one.json").write_text(data_text([(-100.0, 1.0, 18.0)]), encoding="utf-8")
    return folder, base, source


def unit_render(pcm: list[int], ops: list, folder) -> list[int]:
    asked = folder / "render.json"
    asked.write_text(json.dumps({"cases": [{"op": "render", "pcm": pcm, "channels": 1, "ops": ops}]}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "stepping", str(asked), str(folder / "work")], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    return json.loads(out.stdout)


def texts(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


def test_the_place_is_found_and_the_source_put_right(config, made, tmp_path):
    folder, base, source = made
    cuts = tmp_path / "cuts.json"
    run = vsg(config, "stepping", "cuts", str(folder / "data.json"), str(folder / "source.mka"), str(cuts))
    assert run.status == "ok", run.events
    event = run.one("stepping_cuts")
    assert (event["track"], event["sample_rate"], event["samples"], event["tracks"]) == (0, RATE, 20 * RATE, ["jpn_FLAC", "eng_FLAC"])
    assert event["zones"] == [{"ref_start_s": 8.0, "ref_end_s": 11.0, "delay_before_ms": -100.0, "delay_after_ms": -50.0, "correction_ms": 50.0}]
    (point,) = event["points"]
    # The source's silence is the first track's, 100 ms later and 50 ms shorter: 10.1 s to 10.55 s. What is found
    # of it is what whole 20 ms windows cover, on a grid that starts where the search starts (5 s before the
    # stretch: sample 24,799, since 3.1 * 8000 is a hair under 24,800): 10.119875 s to 10.539875 s.
    silence = point["silence"]
    assert (silence["start_s"], silence["end_s"], silence["avg_db"]) == (80959 / RATE, 84319 / RATE, -96.0)
    assert silence["duration_ms"] == pytest.approx(420.0, abs=1e-9) and point["score"] == silence["duration_ms"]
    # the cut: the start of the silence found (nothing but zeros around it: no crossing to move to)
    assert point["src2_time_s"] == 80959 / RATE and point["ref_time_s"] == pytest.approx(80959 / RATE - 0.1, abs=1e-12)
    assert (point["zone_overflow_ms"], point["video_snapped"], point["near_transient"]) == (0.0, False, False)
    # the second track is loud there, and nowhere in the silence quieter
    residual = point["multitrack_residual"]
    assert residual["loudest_track"] == "eng_FLAC" and -20.0 < residual["loudest_db"] < -15.0
    assert [label for label, _db in residual["per_track_db_at_splice"]] == ["jpn_FLAC", "eng_FLAC"]
    said = texts(run)
    for line in ("  [Transition 1] +50ms (-100ms → -50ms)", "    Gap (ref): 8.0s - 11.0s", "    Gap (src2): 8.1s - 11.1s",
                 "    [Audio] Silence: 10.120s - 10.540s (420ms, -96dB) ✓ FITS", "    [Overlap] Video skipped — using audio silence only",
                 "    [Edit] Position: 10.120s src2 | INSERT 50.0ms (at silence zone start)", "    [Edit] In silence: 10.120s - 10.540s (420ms)",
                 "    [Snap] Zero-crossing: already aligned (zone avg -96dB)"):
        assert line in said, line
    assert any(line.startswith("    [Multi-track ⚠ RESIDUAL] eng_FLAC at -1") for line in said)

    # the file of the places is what `edits` reads
    written = json.loads(cuts.read_text(encoding="utf-8"))["cuts"]
    assert [(c["src2_time_s"], c["delay_after_ms"]) for c in written] == [(80959 / RATE, -50.0)] and event["cuts_file"] == str(cuts)
    edits = vsg(config, "stepping", "edits", str(folder / "data.json"), str(cuts), str(RATE)).one("stepping_edits")
    assert edits["ops"] == [["T", 800, 80959], ["S", 400], ["T", 80959, None]]

    # carried out on the source, the edits give the first track back, sample for sample: the 50 ms the source
    # does not have are silence in the first track too
    fixed = unit_render(source, edits["ops"], tmp_path)
    assert len(fixed) == len(base) - 400 and fixed == base[: len(fixed)]
    # and without them the source is not that track
    assert sum(source[i] == base[i] for i in range(len(base))) < len(base) // 10


def test_a_keyframe_of_source_1_moves_the_cut(config, made, tmp_path):
    """The cut falls at 10.02 s of Source 1. A video whose keyframes are a second apart has its nearest one at
    10 s, which is 10.1 s of the source: before the silence found, so the cut stays. A video where every frame is
    a keyframe has one at 10.033 s, inside the silence: the cut is moved there, and the edits still give the first
    track back sample for sample."""
    folder, base, source = made
    cuts = tmp_path / "cuts.json"
    run = vsg(config, "--snap-to", str(folder / "ref.mkv"), "stepping", "cuts", str(folder / "data.json"), str(folder / "source.mka"), str(cuts))
    assert run.status == "ok", run.events
    (point,) = run.one("stepping_cuts")["points"]
    assert point["video_snapped"] is False and point["src2_time_s"] == 80959 / RATE
    assert "    [Snap] Video keyframe rejected: 10.100s outside silence zone" in texts(run)

    run = vsg(config, "--snap-to", str(folder / "ref_dense.mkv"), "stepping", "cuts", str(folder / "data.json"), str(folder / "source.mka"),
              str(cuts))
    assert run.status == "ok", run.events
    (point,) = run.one("stepping_cuts")["points"]
    assert point["video_snapped"] is True and point["src2_time_s"] == pytest.approx(10.1333, abs=1e-3)
    assert point["silence"]["start_s"] < point["src2_time_s"] < point["silence"]["end_s"]
    assert point["video_snap_offset_s"] == pytest.approx(point["src2_time_s"] - 80959 / RATE, abs=1e-9)
    assert "    [Snap] Video keyframe: 10.020s → 10.033s" in texts(run)
    edits = vsg(config, "stepping", "edits", str(folder / "data.json"), str(cuts), str(RATE)).one("stepping_edits")
    at = round(point["src2_time_s"] * RATE)
    assert edits["ops"] == [["T", 800, at], ["S", 400], ["T", at, None]] and 80959 < at < 84319
    fixed = unit_render(source, edits["ops"], tmp_path)
    assert len(fixed) == len(base) - 400 and fixed == base[: len(fixed)]


def test_cuts_command_other_ways(config, made, tmp_path):
    folder, _base, _source = made
    data, media = str(folder / "data.json"), str(folder / "source.mka")
    # the other track has no silence: the middle of the stretch (9.5 s of Source 1 is 9.6 s of the source)
    run = vsg(config, "--tgt-track", "1", "stepping", "cuts", data, media)
    assert run.status == "ok"
    event = run.one("stepping_cuts")
    (point,) = event["points"]
    assert event["track"] == 1 and point["silence"] is None and point["multitrack_residual"] is None and event["cuts_file"] is None
    assert abs(point["src2_time_s"] - 9.6) <= 0.002 and point["score"] == 0.0
    said = texts(run)
    assert "    [Audio] No silence at -70dB; retrying at -50dB (small correction +50.0ms)" in said
    assert "    [Audio] No silence zones found" in said and "    [Edit] ⚠ No silence — fallback midpoint: 9.600s src2" in said
    # one group: nothing to cut
    run = vsg(config, "stepping", "cuts", str(folder / "one.json"), media)
    assert run.status == "ok" and run.one("stepping_cuts")["points"] == [] and run.one("stepping_cuts")["zones"] == []
    assert "[SteppingCorrection] No transitions found. Audio delay appears uniform." in texts(run)
    run = vsg(config, "--groups", "1", "stepping", "cuts", data, media)
    assert run.status == "ok" and run.one("stepping_cuts")["points"] == []

    # what cannot be done
    run = vsg(config, "--tgt-track", "5", "stepping", "cuts", data, media)
    assert run.status == "failed" and len(run.log(AUDIO_UNREADABLE)) == 1 and not run.of("stepping_cuts")
    run = vsg(config, "stepping", "cuts", data, str(folder / "not there.mka"))
    assert run.status == "failed" and not run.of("stepping_cuts")
    run = vsg(config, "stepping", "cuts", str(folder / "not there.json"), media)
    assert run.status == "failed" and len(run.log(DATA_UNREADABLE)) == 1
    run = vsg(config, "--groups", "0,7", "stepping", "cuts", data, media)
    assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1
    run = vsg(config, "stepping", "cuts", data, media, str(tmp_path / "no folder" / "cuts.json"))
    assert run.status == "failed" and len(run.log(CUTS_NOT_WRITTEN)) == 1
    # a video that is not there: no keyframes, the cut stays (as when ffprobe gives the Python app nothing)
    run = vsg(config, "--snap-to", str(folder / "not there.mkv"), "stepping", "cuts", data, media)
    assert run.status == "ok" and run.one("stepping_cuts")["points"][0]["video_snapped"] is False
    for args in (["stepping", "cuts"], ["stepping", "cuts", "a"], ["stepping", "cuts", "a", "b", "c", "d"]):
        out = subprocess.run([str(VSG), "--config", str(config), *args], capture_output=True, text=True, timeout=60)
        assert out.returncode == 2, args
