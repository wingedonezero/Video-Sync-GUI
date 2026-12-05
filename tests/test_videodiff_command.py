"""`vsg videodiff`: the delay between two videos from their pictures, through
the engine, reading the frames of real files with ffmpeg.

The video is made here: six seconds of frames that each look different (a
16 x 16 grid of random grey blocks), and copies of it that start a known
number of frames later. What follows the reading of the frames is compared
with the Python app in test_videodiff.py; here the answer is known because
the cut is. No GPU is needed."""

import subprocess

import pytest

from helpers import FFMPEG, VSG, vsg

FRAME_MS = 1001 / 24  # at 24000/1001 frames per second
NO_FRAMES, TOO_FEW = 720, 721  # message numbers (src/base/msg.h)


@pytest.fixture(scope="module")
def clips(tmp_path_factory):
    folder = tmp_path_factory.mktemp("videodiff")

    def ffmpeg(*args: str) -> None:
        subprocess.run([str(FFMPEG), "-v", "error", "-y", *args], check=True, timeout=120)

    # a keyframe every 6 frames, so a copy can start on frame 6 or 12 without encoding again
    ffmpeg("-f", "lavfi", "-i", "nullsrc=s=16x16:r=24000/1001:d=6,geq=lum='random(1)*255':cb=128:cr=128,scale=320:240:flags=neighbor",
           "-c:v", "mpeg4", "-g", "6", "-q:v", "3", str(folder / "whole.mkv"))
    ffmpeg("-ss", "0.26", "-i", str(folder / "whole.mkv"), "-c", "copy", str(folder / "from_frame_6.mkv"))
    ffmpeg("-ss", "0.51", "-i", str(folder / "whole.mkv"), "-c", "copy", str(folder / "from_frame_12.mkv"))
    ffmpeg("-f", "lavfi", "-i", "sine=d=2", str(folder / "sound_only.wav"))
    return folder


def test_a_known_cut_is_found(config, clips):
    run = vsg(config, "videodiff", str(clips / "whole.mkv"), str(clips / "from_frame_6.mkv"))
    assert run.code == 0 and run.status == "ok", run.events[-3:]
    found = run.one("videodiff")
    assert found["ref"] == {"path": str(clips / "whole.mkv"), "fps": 24000 / 1001, "frames": 144}
    assert found["tgt"] == {"path": str(clips / "from_frame_6.mkv"), "fps": 24000 / 1001, "frames": 138}
    # the copy's frame j is the whole clip's frame j + 6: its pictures come six frames early
    assert found["offset_ms"] == 250 and abs(found["raw_offset_ms"] - 6 * FRAME_MS) < 1e-9
    assert found["matched_frames"] == 138 and found["inlier_count"] > 124 and found["confidence"] == "HIGH"
    assert found["mean_residual_ms"] < 1e-9 and found["speed_drift_detected"] is False
    texts = [e["text"] for e in run.of("log")]
    for line in ("[VideoDiff] Starting native frame-based analysis", "\n[VideoDiff] Step 1: Frame extraction (sample rate: native)",
                 "[VideoDiff] Extracting at native rate (23.976fps) from: whole.mkv", "[VideoDiff] Extracted 144 frames (6.0s)",
                 "[VideoDiff] Extracting at native rate (23.976fps) from: from_frame_6.mkv", "[VideoDiff] Extracted 138 frames (5.8s)",
                 "\n[VideoDiff] Step 2: Frame matching (max hamming distance: 5)", "[VideoDiff] Matched 138 frame pairs (threshold ≤5 bits)",
                 "\n[VideoDiff] Step 3: RANSAC offset estimation (inlier threshold: 100ms)", "  Offset: 250ms (raw: 250.250ms)",
                 "  Matched frames: 138 / 138 (100.0%)", "  Confidence: HIGH"):
        assert line in texts, line
    # for each video in turn: ffprobe for its frame rate, the "Extracting" line, ffmpeg, the "Extracted" line
    steps = [t for t in texts if t.startswith(("[VideoDiff] Extract", "$ "))]
    kinds = ["ffprobe" if "/ffprobe " in t else "ffmpeg" if "/ffmpeg " in t else t[:20] for t in steps]
    assert kinds == ["ffprobe", "[VideoDiff] Extracti", "ffmpeg", "[VideoDiff] Extracte"] * 2
    assert "-select_streams v:0 -show_entries stream=r_frame_rate -of csv=p=0" in steps[0]
    assert "fps=23.976023976023978,scale=32:32:flags=area,format=gray" in steps[2]


def test_the_other_direction_and_a_longer_cut(config, clips):
    late = vsg(config, "videodiff", str(clips / "from_frame_12.mkv"), str(clips / "whole.mkv")).one("videodiff")
    assert late["offset_ms"] == -500 and abs(late["raw_offset_ms"] + 12 * FRAME_MS) < 1e-9 and late["matched_frames"] == 132
    between = vsg(config, "videodiff", str(clips / "from_frame_6.mkv"), str(clips / "from_frame_12.mkv")).one("videodiff")
    assert between["offset_ms"] == 250 and between["tgt"]["frames"] == 132


def test_sampling_fewer_frames(config, clips):
    """Four frames a second in place of every frame: 24 frames of each clip.
    Too few for the default of 50 matches; with fewer asked for, the whole
    clip against itself gives no delay."""
    few = vsg(config, "--set", "analysis.videodiff_sample_fps=4", "videodiff", str(clips / "whole.mkv"), str(clips / "whole.mkv"))
    assert few.code == 1 and few.status == "failed" and not few.of("videodiff")
    assert len(few.log(TOO_FEW)) == 1 and "Insufficient frame matches: 24 (minimum: 50)" in few.log(TOO_FEW)[0]["text"]
    assert "\n[VideoDiff] Step 1: Frame extraction (sample rate: 4.0fps)" in [e["text"] for e in few.of("log")]
    run = vsg(config, "--set", "analysis.videodiff_sample_fps=4", "--set", "analysis.videodiff_min_matches=20", "videodiff",
              str(clips / "whole.mkv"), str(clips / "whole.mkv"))
    found = run.one("videodiff")
    assert run.status == "ok" and found["ref"]["fps"] == 4.0 and found["ref"]["frames"] == 24
    assert found["offset_ms"] == 0 and found["matched_frames"] == 24 and found["confidence"] == "LOW"
    assert "[VideoDiff] Extracting frames at 4.0fps from: whole.mkv" in [e["text"] for e in run.of("log")]


def test_a_file_without_video_fails(config, clips, tmp_path):
    for other in (clips / "sound_only.wav", tmp_path / "missing.mkv"):
        run = vsg(config, "videodiff", str(clips / "whole.mkv"), str(other))
        assert run.code == 1 and run.status == "failed" and not run.of("videodiff")
        assert len(run.log(NO_FRAMES)) == 1 and "No frames extracted from target" in run.log(NO_FRAMES)[0]["text"]
    run = vsg(config, "videodiff", str(clips / "sound_only.wav"), str(clips / "whole.mkv"))
    assert "No frames extracted from reference" in run.log(NO_FRAMES)[0]["text"]


def test_usage(config):
    done = subprocess.run([str(VSG), "--config", str(config), "videodiff", "one.mkv"], capture_output=True, text=True, timeout=60)
    assert done.returncode == 2
