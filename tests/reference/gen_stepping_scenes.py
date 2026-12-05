"""Writes tests/data/stepping_scenes.json: what the Python app's stepping
correction gives for scene cuts and black frames of a source's video
(vsg_core/correction/stepping/scene_detect.py) and for the place to cut when
there is such a video (the video half of boundary_refiner.py), for
src/stepping/scene and boundary.

Run it with a Python that can import the Python app and VapourSynth with its
ffms2 plugin, from the repo root, after ./build.sh (the videos are made by
the native app's own ffmpeg, dist/debug/ffmpeg):

    python tests/reference/gen_stepping_scenes.py

The cases:

  probe   ffprobe's answer for a video's codec and field order, and whether
          the detection reads such a video
  scenes  small videos made here from the recipe in the case (lossless, so
          the same file comes out wherever it is made), each looked through
          by detect_scenes between several pairs of times.
          tests/test_stepping_scenes.py makes the same videos from the same
          recipes
  refine  refine_boundaries with a video: the detection replaced by made
          results (cuts and black zones at chosen times), the audio made as
          in gen_stepping_cuts.py; every way a scene cut can meet a silence

A float is written as the 16 hex digits of its 8 bytes.
"""

from __future__ import annotations

import json
import random
import shutil
import subprocess
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import vapoursynth as vs  # noqa: E402

import gen_stepping_cuts as audio  # noqa: E402
from vsg_core.correction.stepping import boundary_refiner as br  # noqa: E402
from vsg_core.correction.stepping import scene_detect  # noqa: E402
from vsg_core.correction.stepping.types import BlackZone, SceneCut, SceneDetectResult, TransitionZone  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

FFMPEG = ROOT / "dist" / "debug" / "ffmpeg"
WORK = ROOT / "build" / "reference-tmp" / "stepping_scenes"
OUT = ROOT / "tests" / "data" / "stepping_scenes.json"
bits = audio.bits


# ---------------------------------------------------------------- the probe

def probe_cases() -> list[dict]:
    def stream(**fields) -> str:
        return json.dumps({"programs": [], "streams": [fields]})

    texts = [stream(codec_name="h264", field_order="progressive"), stream(codec_name="hevc", field_order="progressive"),
             stream(codec_name="h265"), stream(codec_name="av1", field_order="unknown"), stream(codec_name="vp9"),
             stream(codec_name="h264"), stream(codec_name="h264", field_order="tt"), stream(codec_name="h264", field_order="bb"),
             stream(codec_name="h264", field_order="tb"), stream(codec_name="hevc", field_order="bt"),
             stream(codec_name="mpeg2video", field_order="progressive"), stream(codec_name="mpeg1video"), stream(codec_name="vc1", field_order="progressive"),
             stream(codec_name="mpeg4", field_order="progressive"), stream(codec_name="H264", field_order="progressive"), stream(field_order="progressive"),
             stream(codec_name="h264", field_order="Progressive"), stream(codec_name=5, field_order="progressive"), stream(codec_name="h264", field_order=None),
             stream(codec_name=None), stream(), '{"streams": []}', '{"streams": null}', '{"streams": "ab"}', '{"streams": [5]}', "{}", "[]", "not json", "",
             '{"streams": [{"codec_name": "mpeg2video"}, {"codec_name": "h264"}]}', '{"streams": [{"codec_name": "h264"}, {"codec_name": "mpeg2video"}]}']
    cases = []
    for text in texts:
        runner = audio.Runner(text if text else None)
        out = scene_detect.can_detect_scenes("the video.mkv", runner)
        cases.append({"op": "probe", "text": text, "out": bool(out), "command": runner.asked[-1]})
    return cases


# ---------------------------------------------------------------- the videos

def piece(source: str, seconds: float, more: str = "") -> tuple[str, float, str]:
    return source, seconds, more


def recipe(name: str, pieces: list, size="96x64", rate="24", pix="yuv420p") -> dict:
    """One video: pieces shown one after the other. The ffmpeg arguments after the program's name, less the output."""
    chains, labels = [], []
    for n, (source, seconds, more) in enumerate(pieces):
        if source.startswith("level:"):
            # (a flat picture of one brightness, set after the conversion so that it is exactly that)
            made = f"color=c=gray:s={size}:r={rate}:d={seconds},format={pix},lutyuv=y={source[6:]}"
        elif source.startswith("split:"):
            # (a flat picture whose lowest rows are of another brightness: "split:<rows>:<level>:<level of the rows>")
            rows, level, other = (int(x) for x in source[6:].split(":"))
            width, height = (int(x) for x in size.split("x"))
            made = (f"color=c=gray:s={width}x{height - rows}:r={rate}:d={seconds},format={pix},lutyuv=y={level}[t{n}];"
                    f"color=c=gray:s={width}x{rows}:r={rate}:d={seconds},format={pix},lutyuv=y={other}[u{n}];[t{n}][u{n}]vstack")
        else:
            made = f"{source}{':' if '=' in source else '='}s={size}:r={rate}:d={seconds},format={pix}"
        chains.append(f"{made}{',' + more if more else ''}[p{n}]")
        labels.append(f"[p{n}]")
    graph = ";".join(chains) + ";" + "".join(labels) + f"concat=n={len(pieces)}:v=1:a=0[v]"
    return {"name": f"{name}.mkv",
            "args": ["-v", "error", "-y", "-nostdin", "-filter_complex", graph, "-map", "[v]", "-sws_flags", "bitexact+accurate_rnd+full_chroma_int",
                     "-c:v", "ffv1", "-threads", "1", "-bitexact", "-map_metadata", "-1"]}


BLACK = "color=c=black"
RECIPES = [
    (recipe("cuts", [piece("testsrc2", 1), piece("smptebars", 1), piece(BLACK, 0.5), piece("testsrc", 1), piece(BLACK, 1 / 24), piece("rgbtestsrc", 1),
                     piece(BLACK, 0.5)]), 5.1),
    (recipe("ntsc", [piece("testsrc2", 1.001), piece(BLACK, 1.001), piece("smptebars", 1.001), piece(BLACK, 0.5005), piece("testsrc", 1.001)],
            rate="24000/1001"), 4.6),
    (recipe("fades", [piece("testsrc2", 2, "fade=t=out:st=1:d=1"), piece(BLACK, 0.4), piece("smptebars", 2, "fade=t=in:st=0:d=1")], rate="25"), 4.5),
    (recipe("ten_bit", [piece("testsrc2", 1), piece(BLACK, 0.5), piece("smptebars", 1), piece("level:64", 0.5), piece("level:700", 0.5), piece("level:256", 0.25),
                        piece("level:257", 0.25), piece("level:19", 0.25)], pix="yuv420p10le"), 4.3),
    (recipe("moving", [piece("testsrc2", 3)]), 3.1),
    (recipe("still", [piece("smptebars", 2)]), 2.1),
    (recipe("levels", [piece("level:19", 0.5), piece("level:20", 0.5), piece("level:21", 0.5), piece("level:19", 0.5), piece("level:0", 0.25),
                       piece("level:255", 0.25), piece("level:19", 0.5)]), 3.1),
    # a sixth of the picture changes; then 900 of 6,000 samples: exactly the 15 % that is not yet a cut; then 1,000
    (recipe("exact", [piece("level:100", 0.5), piece("split:9:100:200", 0.5), piece("level:100", 0.5), piece("split:10:100:200", 0.5), piece("level:100", 0.5),
                      piece("split:8:100:200", 0.5)], size="100x60", pix="yuv444p"), 3.1),
    (recipe("odd", [piece("testsrc2", 1.001), piece(BLACK, 0.3003), piece("smptebars", 1.001)], size="98x66", rate="30000/1001", pix="yuv444p"), 2.4),
    (recipe("all_black", [piece(BLACK, 1.5)]), 1.6),
    (recipe("one_frame", [piece("testsrc2", 1 / 24)]), 0.2),
    (recipe("grey", [piece("testsrc2", 1), piece(BLACK, 0.5), piece("smptebars", 1)], pix="gray"), 2.6),
]


def scene_out(result, lines: list[str]) -> dict:
    return {"cuts": [[bits(float(c.time_s)), c.frame, bits(float(c.diff)), bits(float(c.mean)), c.cut_type] for c in result.cuts],
            "black": [[bits(float(z.start_s)), bits(float(z.end_s)), bits(float(z.dur_ms))] for z in result.black_zones], "log": lines}


def scene_cases(rng: random.Random) -> list[dict]:
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    cases = []
    for made, length in RECIPES:
        path = WORK / made["name"]
        subprocess.run([str(FFMPEG), *made["args"], str(path)], check=True)
        clip = vs.core.ffms2.Source(source=str(path), threads=1)
        fps = clip.fps.numerator / clip.fps.denominator
        ranges = [(0.0, length), (0.0, 1.5), (0.9, 2.2), (1.2, 2.4), (2.25, 2.3), (-3.0, 0.4), (2.0, 1.0), (length - 0.4, length + 9.0), (0.0, 0.0),
                  (3 / fps, 30 / fps), (1.0, 2.0), (99.0, 120.0)]
        ranges += [tuple(sorted((rng.uniform(-0.5, length), rng.uniform(0.0, length + 0.5)))) for _ in range(8)]
        asks = []
        for start, end in ranges:
            lines: list[str] = []
            asks.append({"start": bits(start), "end": bits(end), "out": scene_out(scene_detect.detect_scenes(str(path), start, end, lines.append), lines)})
        cases.append({"op": "scenes", "recipe": made, "clip": {"fps": [clip.fps.numerator, clip.fps.denominator], "frames": clip.num_frames,
                                                               "format": clip.format.name}, "asks": asks})
    # a file that is no video
    lines = []
    out = scene_detect.detect_scenes(str(WORK / "not there.mkv"), 0.0, 5.0, lines.append)
    assert not out.cuts and not out.black_zones and len(lines) == 1 and lines[0].startswith("[Scene Detect] Failed to open video: ")
    cases.append({"op": "no_video", "out": {"cuts": [], "black": [], "log_starts": "[Scene Detect] Failed to open video: "}})
    return cases


# ---------------------------------------------------------------- the choice with a video

def made_scene(cuts=(), black=()) -> SceneDetectResult:
    return SceneDetectResult(
        cuts=[SceneCut(time_s=t, frame=int(round(t * 24)), diff=diff, mean=mean, cut_type="BLACK" if mean < 20.0 else "HARD_CUT")
              for t, diff, mean in cuts],
        black_zones=[BlackZone(start_s=a, end_s=b, dur_ms=(b - a) * 1000.0) for a, b in black])


def refine_out(spec, sr, zones, changes, scenes, usable, note) -> dict:
    lines: list[str] = []
    settings = AppSettings().model_copy(update=changes)
    made = [TransitionZone(ref_start_s=a, ref_end_s=b, delay_before_ms=before, delay_after_ms=after, correction_ms=after - before)
            for a, b, before, after in zones]
    asked: list = []
    results = [made_scene(*scene) for scene in scenes]

    def fake_detect(video_path, scan_start, scan_end, log):
        assert video_path == "src2.mkv"
        asked.append([bits(scan_start), bits(scan_end)])
        return results[len(asked) - 1]

    br.detect_scenes = fake_detect
    br.can_detect_scenes = lambda *_a: usable
    points = br.refine_boundaries(made, audio.signal(spec), sr, settings, lines.append, ref_video_path=None, tool_paths={"ffprobe": "ffprobe"},
                                  runner=audio.Runner(None), src2_video_path="src2.mkv", silero_model_path=None, src2_track_streams=None,
                                  src2_file_path=None)
    out = []
    for p in points:
        b = p.boundary_result
        assert not p.snap_metadata and b.zone == p.silence_zone
        out.append({
            "times": [bits(p.ref_time_s), bits(p.src2_time_s)], "delays": [bits(p.delay_before_ms), bits(p.delay_after_ms), bits(p.correction_ms)],
            "zone": audio.zone_out(p.silence_zone), "score": bits(float(b.score)), "near_transient": bool(b.near_transient),
            "overflow": bits(float(b.zone_overflow_ms)), "snapped": False, "snap_offset": bits(0.0), "residual": None,
            "video": None if b.video_scene is None else [len(b.video_scene.cuts), len(b.video_scene.black_zones)],
            "overlap": [None if b.overlap_start_s is None else bits(float(b.overlap_start_s)),
                        None if b.overlap_end_s is None else bits(float(b.overlap_end_s)), bits(float(b.overlap_dur_ms))]})
    return {"op": "refine", "note": note, "pcm": spec, "sr": sr, "zones": [[bits(v) for v in z] for z in zones], "settings": changes,
            "video": True, "usable": usable, "packets": None, "tracks": None, "streams": None, "failing": [], "snap_ref": False,
            "scenes": [{"cuts": [[bits(t), int(round(t * 24)), bits(diff), bits(mean)] for t, diff, mean in cuts],
                        "black": [[bits(a), bits(b)] for a, b in black]} for cuts, black in scenes],
            "out": {"points": out, "log": lines, "asked": asked}}


def refine_cases(rng: random.Random) -> list[dict]:
    cases = []
    sr = 8000
    track = audio.base_track(sr)  # nothing from 10 s to 10.5 s; a quiet stretch from 14 s to 15 s
    plain = [(9.0, 12.0, 0.0, 200.0)]

    def add(scenes, zones=None, changes=None, usable=True, spec=None, note="random"):
        cases.append(refine_out(spec or track, sr, zones or plain, changes or {}, scenes, usable, note))

    hard, dark = 120.0, 16.0
    add([([(10.2, 0.6, hard)], [])], note="a scene cut inside the silence: the cut goes there")
    add([([(10.0, 0.6, hard)], [])], note="a scene cut at the silence's very start")
    add([([(10.5, 0.6, hard)], [])], note="a scene cut at the silence's very end: nothing left of the silence after it")
    add([([(9.7, 0.6, hard)], [])], note="a scene cut 300 ms before the silence: counted from the silence's start")
    add([([(9.5, 0.6, hard)], [])], note="exactly half a second before")
    add([([(9.4990234375, 0.6, hard)], [])], note="a little over half a second before: the two do not meet")
    add([([(10.54, 0.6, hard)], [])], note="40 ms past the silence's end: counted, with no length, and outside the silence")
    add([([(10.55, 0.6, hard)], [])], note="50 ms past: not counted")
    add([([(10.9, 0.6, hard)], [])], note="well past the end, though within half a second of it")
    add([([(10.1, 0.9, dark)], [(10.1, 10.3)])], note="a cut to black inside the silence: up to the black's end")
    add([([(10.1, 0.9, dark), (10.3, 0.9, hard)], [(10.1, 10.3)])], note="in and out of black: the first cut is the one")
    add([([(10.2, 0.9, hard)], [(9.0, 9.8)])], note="black that ended 400 ms before the cut still ends the stretch: nothing left, the next silence none")
    add([([(10.2, 0.9, hard)], [(9.0, 9.6)])], note="black that ended over half a second before does not")
    add([([(10.2, 0.9, hard)], [(10.25, 10.4)])], note="black that begins after the cut does not")
    add([([(10.1, 0.9, dark)], [(10.1, 10.3), (10.05, 10.2)])], note="two blacks the cut belongs to: the earlier end")
    add([([(5.0, 0.5, hard), (10.2, 0.5, hard), (10.3, 0.5, hard)], [])], note="the first cut that meets a silence, not the first cut")
    add([([(4.5 + 0.3 * k, 0.4, hard) for k in range(9)], [])], note="nine cuts: five are written, four counted")
    add([([(2.0, 0.4, hard), (10.2, 0.5, hard), (30.0, 0.4, hard)], [])], note="cuts outside the stretch looked through are not written, yet count")
    add([([], [])], note="no scene change at all")
    add([([], [(10.0, 10.4)])], note="black without a cut: written, no meeting")
    add([([(14.2, 0.5, hard)], [])], changes={"stepping_silence_threshold_db": -50.0},
        note="two silences, the cut in the one not chosen: the chosen silence's start")
    add([([(14.2, 0.5, hard)], [])], zones=[(9.0, 12.0, 0.0, 800.0)], changes={"stepping_silence_threshold_db": -50.0},
        note="the cut in the silence that is chosen (the longer one)")
    add([([(2.0, 0.5, hard)], [(1.5, 2.5)])], zones=[(1.0, 3.0, 0.0, 300.0)], note="a video with cuts, and no silence: the middle of the zone")
    add([([(10.2, 0.6, hard)], [])], changes={"stepping_scene_detection_enabled": False}, note="scene detection off: the video is not looked at")
    add([([(10.2, 0.6, hard)], [])], usable=False, note="a video the detection does not read: not looked at")
    add([([(10.2, 0.6, hard)], [])], zones=[(9.0 - 0.3458, 12.0 - 0.3458, -345.8, 1159.9)], note="a delay before: the stretch on the source's time")
    add([([(10.2, 0.6, hard)], []), ([(14.5, 0.6, dark)], [(14.5, 14.7)]), ([], [])],
        zones=[(9.0, 12.0, 0.0, 200.0), (13.0, 15.5, 200.0, 283.4), (1.0, 3.0, 283.4, 600.0)], changes={"stepping_silence_search_window_s": 1.0},
        note="three zones, each with its own look at the video")
    add([([(10.2, 0.6, hard)], [])], zones=[(9.0, 12.0, 0.0, -150.0)], note="a trim at the meeting")
    add([([(10.2, 0.6, hard)], [])], zones=[(9.0, 12.0, 0.0, 900.0)], note="a correction longer than the silence, at the meeting")

    for _ in range(90):
        sr2 = 8000
        spec, at, marks = [], 0, []
        for _ in range(rng.randrange(3, 8)):
            kind = rng.choice(["noise", "noise", "zero", "zero"])
            level = audio.db_level(rng.choice([-18.0, -25.0, -55.0, -74.0])) if kind != "zero" else 0
            length = rng.choice([rng.randrange(sr2 // 20, sr2 // 2), rng.randrange(sr2 // 2, 3 * sr2)])
            if kind == "zero" or level < audio.db_level(-60.0):
                marks.append((at / sr2, (at + length) / sr2))
            spec.append([kind, length, max(level, 1) if kind != "zero" else 0, rng.randrange(2, 5000)])
            at += length
        total = at / sr2
        zones, scenes = [], []
        for _ in range(rng.choice([1, 1, 2])):
            before = rng.choice([0.0, rng.uniform(-500.0, 500.0)])
            a, b = rng.choice(marks) if marks else (rng.uniform(0.0, total), total)
            start = a + before / 1000.0 - rng.uniform(0.0, 2.0)
            zones.append((start, start + rng.uniform(0.0, 4.0), before, before + rng.choice([rng.uniform(-300.0, 300.0), rng.uniform(-1500.0, 1500.0)])))
            cuts = sorted(rng.choice([rng.uniform(a - 0.7, b + 0.7), rng.uniform(0.0, total), a, b, a - 0.5, b + 0.5, b + 0.04]) for _ in range(rng.randrange(0, 8)))
            black = [(t - rng.uniform(0.0, 0.6), t + rng.uniform(-0.6, 0.6)) for t in cuts if rng.random() < 0.35]
            black = [(lo, hi) for lo, hi in black if hi > lo]
            scenes.append(([(t, rng.uniform(0.16, 1.0), rng.choice([16.0, 16.0, 90.0, 140.0])) for t in cuts], black))
        changes = {}
        if rng.random() < 0.3:
            changes["stepping_silence_threshold_db"] = rng.choice([-60.0, -50.0])
        if rng.random() < 0.2:
            changes["stepping_silence_search_window_s"] = rng.choice([0.5, 1.0, 10.0])
        cases.append(refine_out(spec, sr2, zones, changes, scenes, True, "random"))
    return cases


def main() -> None:
    rng = random.Random(20261206)
    real_detect, real_can = br.detect_scenes, br.can_detect_scenes
    cases = [*probe_cases(), *scene_cases(rng), *refine_cases(rng)]
    br.detect_scenes, br.can_detect_scenes = real_detect, real_can
    counts: dict[str, int] = {}
    for case in cases:
        counts[case["op"]] = counts.get(case["op"], 0) + 1
    OUT.write_text(json.dumps({"python": sys.version.split()[0], "numpy": np.__version__, "vapoursynth": str(vs.core.core_version), "cases": cases},
                              ensure_ascii=False) + "\n", encoding="utf-8")
    found = {c["recipe"]["name"]: (c["clip"]["format"], c["clip"]["frames"], len(c["asks"][0]["out"]["cuts"]), len(c["asks"][0]["out"]["black"]))
             for c in cases if c["op"] == "scenes"}
    lines = [line for c in cases if c["op"] == "refine" for line in c["out"]["log"]]
    kinds = {key: sum(key in line for line in lines) for key in ("Video + Audio", "No direct overlap", "Video skipped", "at video+audio overlap",
             "at silence zone start", "[Video] BLACK", "[Video] HARD_CUT", "and ", "No scene changes")}
    print(f"{OUT.relative_to(ROOT)}: {len(cases)} cases {counts}; {OUT.stat().st_size} bytes\n  videos (format, frames, cuts, black zones over the whole): {found}"
          f"\n  refine lines: {kinds}")


if __name__ == "__main__":
    main()
