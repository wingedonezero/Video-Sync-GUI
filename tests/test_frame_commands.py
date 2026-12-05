"""`vsg frame-table` and `vsg video-props`: a video's real frame times and
what the video is, through the engine, on files made here by our ffmpeg.

The rules behind them are compared with the Python app in
test_frame_timing.py and test_video_properties.py, and the index's times
with the files' own packets in test_frame_index.py; here the commands are
run on real files and the answers are known from how the files were made."""

import os
import stat
import subprocess

import pytest

from helpers import FFMPEG, vsg

FILE_UNREADABLE, FRAME_INDEX_FAILED = 120, 304  # src/base/msg.h


@pytest.fixture(scope="module")
def videos(tmp_path_factory):
    folder = tmp_path_factory.mktemp("Source 1")

    def make(name: str, rate: str, *encode: str, seconds: int = 3) -> None:
        subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc=d={seconds}:s=160x120:r={rate}", *encode, str(folder / name)],
                       check=True, timeout=120)

    make("film.mkv", "24000/1001", "-c:v", "mpeg4")
    make("pal.mkv", "25", "-c:v", "mpeg4")
    make("dvd.mkv", "30000/1001", "-s", "720x480", "-vf", "setfield=tff", "-c:v", "mpeg2video", "-flags", "+ilme+ildct")
    make("film.ts", "24000/1001", "-c:v", "mpeg2video")
    # five frames taken out of the middle, the others keeping their times
    hole = ("-vf", "select='not(between(n,30,34))'", "-fps_mode", "passthrough", "-c:v", "mpeg4")
    make("hole.mkv", "24000/1001", *hole, seconds=10)
    make("hole_short.mkv", "24000/1001", *hole)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=1", "-c:a", "ac3", str(folder / "sound.mkv")], check=True)
    return folder


def texts(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


def test_frame_times_of_a_constant_rate_video(config, videos, tmp_path):
    video = videos / "film.mkv"
    run = vsg(config, "frame-table", str(video), str(tmp_path))
    assert run.code == 0 and run.status == "ok", run.events[-3:]
    found = run.one("frame_table")
    assert (found["frames"], found["built"], found["rebuilt"]) == (72, True, False)
    # (the rate in the label is from the average of the 71 frame lengths, which are 41 or 42 ms: 2961 / 71)
    assert found["label"] == "real timestamps (72 frames, ~23.978 fps, ffms2 index)"
    # 71 frames after the first: the last starts at round(71 * 1001 / 24) ms
    assert (found["first_ms"], found["last_ms"], found["regular_max_ms"], found["gaps"]) == (0.0, 2961.0, 42.0, [])
    assert found["clock"] == [24000, 1001]
    assert found["notes"] == [{"severity": "info", "message": "24000/1001 CFR formula matches the real timestamps on all 72 frames - output identical to "
                                                             "formula rounding"}]
    # the index is kept in the folder under the video's own name for it, and read the next time
    info = os.stat(video)
    assert found["index_file"] == str(tmp_path / f"{videos.name}_film_{info.st_size}_{int(info.st_mtime)}.ffindex")
    assert os.path.getsize(found["index_file"]) > 0
    lines = texts(run)
    assert "[FrameGrid] Reading frame timestamps of film.mkv (ffms2 index)..." in lines
    assert "[FrameGrid] film.mkv: real timestamps (72 frames, ~23.978 fps, ffms2 index)" in lines
    again = vsg(config, "frame-table", str(video), str(tmp_path)).one("frame_table")
    assert (again["built"], again["rebuilt"]) == (False, False)
    assert {k: v for k, v in again.items() if k != "built"} == {k: v for k, v in found.items() if k != "built"}


def test_what_a_timeline_shows(config, videos, tmp_path):
    # a hole: frames 30 to 34 are not there, so frame 30 comes six frame lengths after frame 29
    found = vsg(config, "frame-table", str(videos / "hole.mkv"), str(tmp_path)).one("frame_table")
    assert found["frames"] == 235 and found["gaps"] == [{"frame": 30, "before_ms": 1210.0, "after_ms": 1460.0}]
    assert [n["severity"] for n in found["notes"]] == ["warning", "warning"]
    assert found["notes"][0]["message"] == ("Source 1 video timeline jumps 250 ms at 0:00:01.210 (frame 30; regular frame period <= 42 ms) - a hole in the "
                                            "stream; check subtitles around it")
    assert found["notes"][1]["message"].startswith("24000/1001 CFR formula disagrees with the real timestamps on 205 of 235 frames (first: frame 30 real 1460 "
                                                   "ms vs formula 1251 ms)")
    # The same hole in a three-second clip is not called one: a frame length counts as regular when 1 % of the
    # frames have it, and of fewer than 200 frames that is a single frame. (The Python app's rule, kept; the
    # formula's disagreement still shows the hole.)
    found = vsg(config, "frame-table", str(videos / "hole_short.mkv"), str(tmp_path)).one("frame_table")
    assert (found["frames"], found["gaps"], found["regular_max_ms"]) == (67, [], 250.0)
    assert [n["severity"] for n in found["notes"]] == ["warning"] and "disagrees with the real timestamps on 37 of 67 frames" in found["notes"][0]["message"]
    # a transport stream: the first frame is not at 0, and MPEG-2 has no constant-rate formula
    found = vsg(config, "frame-table", str(videos / "film.ts"), str(tmp_path)).one("frame_table")
    assert found["first_ms"] > 1000 and found["clock"] is None
    assert [n["severity"] for n in found["notes"]] == ["info", "info"]
    assert found["notes"][0]["message"] == f"Source 1 first video frame is at {found['first_ms']:.0f} ms (not 0) - real timestamps account for it"
    assert found["notes"][1]["message"].startswith("Source 1 has no CFR frame formula")
    # a rate the formula has, declared by the file itself
    found = vsg(config, "frame-table", str(videos / "pal.mkv"), str(tmp_path)).one("frame_table")
    assert (found["frames"], found["clock"], found["last_ms"]) == (75, [25, 1], 2960.0)


def test_frame_times_that_cannot_be_read(config, videos, tmp_path):
    def failed(code, *args):
        run = vsg(config, "frame-table", *args)
        assert run.code == 1 and run.status == "failed" and not run.of("frame_table")
        (error,) = run.log(code)
        return error["text"]

    assert "has no video track" in failed(FRAME_INDEX_FAILED, str(videos / "sound.mkv"), str(tmp_path))
    assert failed(FILE_UNREADABLE, str(videos / "none.mkv"), str(tmp_path))
    # where the index folder should be there is a file
    (tmp_path / "taken").write_text("not a folder")
    assert "cannot be written" in failed(FRAME_INDEX_FAILED, str(videos / "film.mkv"), str(tmp_path / "taken"))
    # a folder that is not there yet is made
    made = vsg(config, "frame-table", str(videos / "film.mkv"), str(tmp_path / "no" / "folder"))
    assert made.status == "ok" and list((tmp_path / "no" / "folder").glob("*.ffindex"))
    for args in (("frame-table",), ("frame-table", "a"), ("frame-table", "a", "b", "c"), ("video-props",), ("video-props", "a", "b", "c")):
        assert vsg(config, *args).code == 2, args


def stand_in(path, printed: str, code: int = 0) -> str:
    """A program that prints what a test says, in place of mediainfo."""
    path.write_text(f"#!/bin/sh\ncat <<'END'\n{printed}END\nexit {code}\n")
    path.chmod(path.stat().st_mode | stat.S_IEXEC)
    return str(path)


def with_mediainfo(config, program: str) -> None:
    config.write_text(f'[tools]\nmediainfo = "{program}"\n')


def test_what_a_video_is(config, videos, tmp_path):
    # mediainfo not installed: the app says so and goes by ffprobe
    with_mediainfo(config, str(tmp_path / "no-such-program"))
    run = vsg(config, "video-props", str(videos / "film.mkv"))
    assert run.code == 0 and run.status == "ok"
    found = run.one("video_properties")
    assert (found["codec_name"], found["width"], found["height"], found["fps_fraction"], found["fps"]) == ("mpeg4", 160, 120, [24000, 1001], 24000 / 1001)
    assert (found["content_type"], found["detection_confidence"], found["detection_source"], found["clock"]) == ("progressive", "high", "ffprobe", [24000, 1001])
    assert (found["is_vfr"], found["interlaced"], found["is_dvd"], found["is_sd"], found["mediainfo"]) == (False, False, False, True, None)
    assert found["duration_ms"] == 3003.0 and found["frame_count"] == 72
    lines = texts(run)
    assert "[MediaInfo] mediainfo not found – skipping" in lines and "[VideoProps] Content type: progressive (SD) [confidence: high]" in lines
    assert sum(line.startswith("$ ") for line in lines) == 1  # ffprobe alone was run

    # an interlaced DVD-sized MPEG-2 video, without mediainfo: interlaced, but not sure
    found = vsg(config, "video-props", str(videos / "dvd.mkv")).one("video_properties")
    assert (found["codec_name"], found["field_order"], found["interlaced"], found["is_dvd"]) == ("mpeg2video", "tff", True, True)
    assert (found["content_type"], found["detection_confidence"], found["clock"]) == ("interlaced", "low", None)

    # the same video with a mediainfo that reads soft telecine from its picture headers
    with_mediainfo(config, stand_in(tmp_path / "mediainfo-telecine", "mi_fps=23.976\nmi_fps_mode=VFR\nmi_scan_type=Progressive\nmi_scan_order=2:3 Pulldown\n"
                                                                     "mi_original_fps=29.970\nmi_codec=MPEG Video\n"))
    run = vsg(config, "video-props", str(videos / "dvd.mkv"))
    found = run.one("video_properties")
    # (The confidence is "high" though ffprobe calls the video interlaced: the Python app's cross-check looks at
    # a flag it has just set from mediainfo's own answer, so it never objects. Kept.)
    assert (found["content_type"], found["detection_confidence"], found["detection_source"]) == ("soft_telecine", "high", "ffprobe+mediainfo")
    assert (found["is_vfr"], found["is_soft_telecine"], found["original_fps"], found["original_fps_fraction"]) == (True, True, 29.97, [30000, 1001])
    assert found["mediainfo"] == {"fps": 23.976, "fps_mode": "VFR", "scan_type": "Progressive", "scan_order": "2:3 Pulldown", "original_fps": 29.97,
                                  "codec": "MPEG Video"}
    lines = texts(run)
    assert "[ContentType] Soft telecine detected (MediaInfo: VFR, 2:3 Pulldown)" in lines and not any("NOTE" in line for line in lines)
    assert sum(line.startswith("$ ") for line in lines) == 2 and "--Inform=Video;mi_fps=%FrameRate%\\nmi_fps_mode=" in "".join(lines)

    # a mediainfo that fails
    with_mediainfo(config, stand_in(tmp_path / "mediainfo-broken", "", code=3))
    run = vsg(config, "video-props", str(videos / "dvd.mkv"))
    assert run.one("video_properties")["detection_source"] == "ffprobe" and "[MediaInfo] WARNING: mediainfo returned non-zero" in texts(run)


def test_a_file_that_is_no_video(config, videos, tmp_path):
    """The Python app goes on with its stand-in values (23.976, 1920x1080); the command says nothing was read."""
    with_mediainfo(config, str(tmp_path / "no-such-program"))
    run = vsg(config, "video-props", str(videos / "sound.mkv"))
    assert run.code == 1 and run.status == "failed"
    found = run.one("video_properties")
    assert (found["detection_source"], found["fps_fraction"], found["width"], found["codec_name"]) == ("fallback", [24000, 1001], 1920, None)
    assert "[VideoProps] WARNING: No video streams found" in texts(run)
    assert sum(line.startswith("$ ") for line in texts(run)) == 1  # (mediainfo is not asked about a file ffprobe found no video in)
    run = vsg(config, "video-props", str(videos / "none.mkv"))
    assert run.status == "failed" and "[VideoProps] WARNING: ffprobe failed, using defaults" in texts(run)


def test_two_videos_compared(config, videos, tmp_path):
    with_mediainfo(config, str(tmp_path / "no-such-program"))
    run = vsg(config, "video-props", str(videos / "pal.mkv"), str(videos / "film.mkv"))
    assert run.status == "ok" and len(run.of("video_properties")) == 2
    found = run.one("video_comparison")
    assert (found["source"], found["target"]) == (str(videos / "pal.mkv"), str(videos / "film.mkv"))
    assert (found["pair_type"], found["strategy"], found["fps_match"], found["needs_scaling"]) == ("progressive+progressive", "scale", False, True)
    assert found["fps_ratio"] == 25 / (24000 / 1001) and found["scale_factor"] == (24000 / 1001) / 25
    assert found["warnings"] == ["PAL speedup detected (ratio=1.0427)"] and found["detection_confidence"] == "high"
    assert "[VideoProps] Strategy: scale (pair: progressive+progressive, confidence: high)" in texts(run)
    same = vsg(config, "video-props", str(videos / "film.mkv"), str(videos / "film.mkv")).one("video_comparison")
    assert (same["strategy"], same["fps_match"], same["content_type_match"], same["warnings"]) == ("frame-based", True, True, [])
    mixed = vsg(config, "video-props", str(videos / "dvd.mkv"), str(videos / "film.mkv")).one("video_comparison")
    assert (mixed["pair_type"], mixed["strategy"], mixed["detection_confidence"]) == ("interlaced+progressive", "cross-fps", "low")
