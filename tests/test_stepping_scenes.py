"""Scene cuts and black frames of a stepped source's video, and the place to
cut where one meets a silence (src/stepping/scene.h, the video half of
boundary.h), against the Python app.

tests/data/stepping_scenes.json holds inputs and what the Python app gave for
each (written by tests/reference/gen_stepping_scenes.py): which videos the
detection reads; small videos made from a recipe and looked through between
many pairs of times (the Python app through VapourSynth's ffms2 plugin, the
native code through ffms2 itself); and the whole choice of the place with a
video, the detection's results being the case's own.

The videos are made here from the same recipes by our ffmpeg: lossless, so
they are the files the reference was made from.

Then the command (`vsg stepping cuts`) on a source with H.264 video
(tests/data/stepping_video/scenes_h264.mkv, a few KB, made once with the
machine's ffmpeg and libx264, which our ffmpeg does not have:

    ffmpeg -filter_complex "smptebars=s=96x64:r=10:d=10.2,format=yuv420p[a];
        color=c=black:s=96x64:r=10:d=0.3,format=yuv420p[b];
        rgbtestsrc=s=96x64:r=10:d=9.5,format=yuv420p[c];[a][b][c]concat=n=3:v=1:a=0[v]"
        -map "[v]" -c:v libx264 -preset veryslow -crf 14 -g 600 -threads 1 -bitexact

colour bars, black from 10.2 s to 10.5 s, a colour chart: still pictures, so
that the only scene cuts are the two real ones. Two things showed while it
was made, both the Python app's rule, kept: a moving picture's brightness
counts change from frame to frame, and the rule takes many of its frames for
cuts; and in a coarse encode (crf 32, a keyframe every 5 s) each keyframe of
a still picture counted as a cut. The first "cut" within half a second of a
silence is the one that counts, real or not), and the truth: the source's
audio put right with the cut at the scene cut."""

import json
import struct
import subprocess
import sys
import wave
from array import array
from collections import Counter

import pytest

from helpers import FFMPEG, ROOT, VSG_UNIT, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

DATA = ROOT / "tests" / "data" / "stepping_scenes.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]
H264 = ROOT / "tests" / "data" / "stepping_video" / "scenes_h264.mkv"


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


@pytest.fixture(scope="module")
def ours(tmp_path_factory):
    folder = tmp_path_factory.mktemp("stepping_scenes")
    for case in CASES:
        if case["op"] == "scenes":
            subprocess.run([str(FFMPEG), *case["recipe"]["args"], str(folder / case["recipe"]["name"])], check=True)
    out = subprocess.run([str(VSG_UNIT), "stepping-cuts", str(DATA), str(folder)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def is_grey(case: dict) -> bool:
    return case["op"] == "scenes" and case["clip"]["format"].startswith("Gray")


def same(case: dict, mine) -> bool:
    op = case["op"]
    if op == "probe":
        return mine == {"out": case["out"], "command": case["command"]}
    if op == "no_video":
        return mine["cuts"] == [] and mine["black"] == [] and len(mine["log"]) == 1 and mine["log"][0].startswith(case["out"]["log_starts"])
    if op == "scenes":
        if is_grey(case):
            # On purpose (the plan, "Differences"): the Python code brings a clip that is not YUV to YUV first;
            # here such a clip is passed over, with the line the Python code has for a clip it cannot convert.
            return mine["asks"] == [{"cuts": [], "black": [], "log": ["[Scene Detect] Cannot convert clip format — skipping"]}] * len(case["asks"])
        return mine["asks"] == [a["out"] for a in case["asks"]]
    assert all(p.pop("same_zone") for p in mine["points"])
    return mine == case["out"]


def test_same_as_python(ours):
    assert len(ours) == len(CASES)
    wrong = [(n, case, mine) for n, (case, mine) in enumerate(zip(CASES, ours)) if not same(case, mine)]
    shown = [f'case {n} ({c["op"]}, {c.get("note") or c.get("recipe", {}).get("name", "")}): ours {json.dumps(mine)[:700]}\n'
             f'  Python {json.dumps(c.get("out", c.get("asks")))[:700]}' for n, c, mine in wrong[:8]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {"probe", "scenes", "no_video", "refine"}
    probes = [c for c in CASES if c["op"] == "probe"]
    assert sum(c["out"] for c in probes) >= 5 and sum(not c["out"] for c in probes) >= 20
    videos = {c["recipe"]["name"]: c for c in CASES if c["op"] == "scenes"}
    assert {c["clip"]["format"] for c in videos.values()} >= {"YUV420P8", "YUV420P10", "YUV444P8", "Gray8"}
    assert {tuple(c["clip"]["fps"]) for c in videos.values()} >= {(24, 1), (25, 1), (24000, 1001), (30000, 1001)}
    asks = [a["out"] for c in videos.values() for a in c["asks"]]
    kinds = Counter(cut[4] for a in asks for cut in a["cuts"])
    assert kinds["BLACK"] >= 30 and kinds["HARD_CUT"] >= 100 and sum(bool(a["black"]) for a in asks) >= 40
    assert sum(not a["cuts"] and not a["black"] for a in asks) >= 30
    # the picture of which exactly 15 % changes: that change is no cut, the larger one is (in and out)
    whole = videos["exact.mkv"]["asks"][0]["out"]
    assert [cut[1] for cut in whole["cuts"]] == [36, 48] and videos["still.mkv"]["asks"][0]["out"]["cuts"] == []
    # a brightness of 19 is black, 20 is not
    levels = videos["levels.mkv"]["asks"][0]["out"]
    assert [(number(z[0]), number(z[1])) for z in levels["black"]] == [(1 / 24, 0.5), (1.5, 2.25), (2.5, 71 / 24)]
    # the choice: every line of the video half
    refines = [c for c in CASES if c["op"] == "refine"]
    lines = [line for c in refines for line in c["out"]["log"]]
    for part, least in (("[Overlap] Video + Audio: ", 50), ("[Overlap] ⚠ No direct overlap", 15), ("[Overlap] Video skipped", 2),
                        ("(at video+audio overlap)", 40), ("(at silence zone start)", 30), ("    [Video] BLACK: ", 100), ("    [Video] HARD_CUT: ", 100),
                        ("    [Video] ... and ", 5), ("[Video] No scene changes detected in zone", 10), ("Source 2 is MPEG-2 or interlaced", 1),
                        ("fallback midpoint", 3)):
        assert sum(part in line for line in lines) >= least, part
    points = [p for c in refines for p in c["out"]["points"]]
    assert sum(p["video"] is None for p in points) >= 2 and sum(p["overlap"][0] is not None for p in points) >= 50
    # a meeting with no length at all (a cut just past the silence's end), and one outside the silence chosen
    assert any(p["overlap"][0] is not None and number(p["overlap"][2]) == 0.0 for p in points)
    assert any(p["overlap"][0] is not None and p["zone"] is not None and number(p["times"][1]) != number(p["overlap"][0])
               and abs(number(p["times"][1]) - number(p["zone"][0])) < 0.003 for p in points)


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


@pytest.fixture(scope="module")
def made(tmp_path_factory):
    """The made source of tests/test_stepping_cuts.py (twenty seconds of noise with half a second of nothing at 10 s;
    100 ms later up to 10.3 s of the source, 50 ms later from there on), this time in a file with video: the H.264
    clip, and the same pictures as MPEG-4, which the scene detection does not read."""
    folder = tmp_path_factory.mktemp("stepping_scenes_command")
    base = gpu_signals.noise("stepping cuts", 20 * RATE)
    base[10 * RATE: 10 * RATE + RATE // 2] = [0] * (RATE // 2)
    at = 10 * RATE + 2400
    source = gpu_signals.shifted(base, 800)[:at] + gpu_signals.shifted(base, 400)[at:]
    write_wav(folder / "source.wav", source)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(H264), "-i", str(folder / "source.wav"), "-map", "0:v", "-map", "1:a", "-c:v", "copy",
                    "-c:a", "flac", str(folder / "source.mkv")], check=True)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(H264), "-i", str(folder / "source.wav"), "-map", "0:v", "-map", "1:a", "-c:v", "mpeg4",
                    "-c:a", "flac", str(folder / "source_mpeg4.mkv")], check=True)
    groups = [(-100.0, 1.0, 8.0), (-50.0, 11.0, 18.0)]
    (folder / "data.json").write_text(json.dumps({
        "source_key": "Source 2", "track_id": 0, "windows": [], "noise_points": [],
        "clusters": [{"cluster_id": i, "mean_delay_ms": delay, "std_delay_ms": 0.0, "chunk_count": 0, "chunk_numbers": [], "raw_delays": [],
                      "time_range": [start, end], "mean_match_pct": 100.0, "min_match_pct": 100.0} for i, (delay, start, end) in enumerate(groups)]}),
        encoding="utf-8")
    return folder, base, source


def texts(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


def test_the_cut_goes_where_the_scene_cut_meets_the_silence(config, made, tmp_path):
    folder, base, source = made
    cuts = tmp_path / "cuts.json"
    run = vsg(config, "stepping", "cuts", str(folder / "data.json"), str(folder / "source.mkv"), str(cuts))
    assert run.status == "ok", run.events
    (point,) = run.one("stepping_cuts")["points"]
    said = texts(run)
    # the video goes black at 10.2 s (frame 102 of 10 a second) and to the colour bars at 10.5 s
    assert "    [Video] BLACK: 10.200s - 10.500s (300ms)" in said
    assert any(line.startswith("    [Video] BLACK: 10.200s (diff=") and line.endswith("mean=16)") for line in said)
    # the silence found is 10.12 s to 10.54 s; the two meet from the cut to the black's end
    assert "    [Overlap] Video + Audio: 10.200s - 10.500s (300ms)" in said
    assert "    [Edit] Position: 10.200s src2 | INSERT 50.0ms (at video+audio overlap)" in said
    assert (point["overlap_start_s"], point["overlap_end_s"]) == (10.2, 10.5) and point["overlap_dur_ms"] == pytest.approx(300.0, abs=1e-9)
    assert point["src2_time_s"] == 10.2 and point["video"] == {"cuts": 2, "black_zones": 1}
    assert any(line.startswith("    [Video] HARD_CUT: 10.500s (diff=") for line in said)
    assert point["silence"]["start_s"] == 80959 / RATE and point["silence"]["end_s"] == 84319 / RATE
    assert not any("MPEG-2 or interlaced" in line or "No Source 2 video path" in line for line in said)

    # the edits for that place give the first track back, sample for sample
    edits = vsg(config, "stepping", "edits", str(folder / "data.json"), str(cuts), str(RATE)).one("stepping_edits")
    assert edits["ops"] == [["T", 800, 81600], ["S", 400], ["T", 81600, None]]
    asked = tmp_path / "render.json"
    asked.write_text(json.dumps({"cases": [{"op": "render", "pcm": source, "channels": 1, "ops": edits["ops"]}]}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "stepping", str(asked), str(tmp_path / "work")], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    fixed = json.loads(out.stdout)
    assert len(fixed) == len(base) - 400 and fixed == base[: len(fixed)]

    # the same pictures as MPEG-4: not a video the detection reads, so the audio alone decides
    run = vsg(config, "stepping", "cuts", str(folder / "data.json"), str(folder / "source_mpeg4.mkv"))
    assert run.status == "ok", run.events
    (point,) = run.one("stepping_cuts")["points"]
    said = texts(run)
    assert "  [Scene Detect] Source 2 is MPEG-2 or interlaced — skipping video layer (audio-only mode)" in said
    assert "    [Overlap] Video skipped — using audio silence only" in said and not any("[Video]" in line for line in said)
    assert point["src2_time_s"] == 80959 / RATE and point["video"] is None and point["overlap_start_s"] is None
