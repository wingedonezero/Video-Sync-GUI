"""Frame refinement on real videos, through `vsg stepping refine`: the two
videos read by the native frame reader, their pictures described by the
worker's pHash, the seam found.

The videos are made here: every frame a grid of grey blocks of its own
(drawn from the frame's number, so no two frames are alike), written
lossless by our ffmpeg. "Source 1" has 528 frames at 24 a second; the
"source" is the same without frames 240 to 275 (a second and a half taken
out at 10 s), so before its frame 240 it is 0 frames from Source 1 and from
there on 36. The audio's place is given 0.3 s late; the pictures put it at
frame 240.

Needs the worker and a usable GPU; skipped without them."""

import hashlib
import json
import subprocess

import pytest

from helpers import FFMPEG, VSG, vsg
from test_gpu_correlate import needs_gpu

WIDTH, HEIGHT, RATE = 96, 64, 24
REQUEST_INVALID = 753


def picture(n: int) -> bytes:
    """Frame n as 8-bit grey: 12 x 8 blocks of 8 x 8, each block's brightness from the frame's number."""
    levels = hashlib.shake_256(f"frame {n}".encode()).digest(12 * 8)
    rows = []
    for by in range(8):
        row = b"".join(bytes([16 + levels[by * 12 + bx] % 220]) * 8 for bx in range(12))
        rows.append(row * 8)
    return b"".join(rows)


def write_video(path, frames: list[int], rate: int = RATE) -> None:
    raw = b"".join(picture(n) for n in frames)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "gray", "-s", f"{WIDTH}x{HEIGHT}", "-r", str(rate), "-i", "-",
                    "-pix_fmt", "yuv420p", "-c:v", "ffv1", "-threads", "1", str(path)], input=raw, check=True)


@pytest.fixture(scope="module")
def made(tmp_path_factory):
    folder = tmp_path_factory.mktemp("stepping_refine")
    write_video(folder / "source1.mkv", list(range(528)))
    write_video(folder / "source2.mkv", [*range(240), *range(276, 528)])
    write_video(folder / "source2_25.mkv", [*range(240), *range(276, 528)], rate=25)

    def cuts(name: str, t: float, silence, after=1500.0) -> str:
        zone = None if silence is None else {"start_s": silence[0], "end_s": silence[1]}
        (folder / name).write_text(json.dumps({"cuts": [{"src2_time_s": t, "delay_before_ms": 0.0, "delay_after_ms": after, "silence": zone}]}),
                                   encoding="utf-8")
        return str(folder / name)

    return folder, cuts


def texts(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


@needs_gpu
def test_the_pictures_find_the_seam(config, made, tmp_path):
    folder, cuts = made
    one, two = str(folder / "source1.mkv"), str(folder / "source2.mkv")
    out = tmp_path / "refined.json"
    run = vsg(config, "stepping", "refine", cuts("late.json", 10.3, (9.9, 10.9)), one, two, str(out))
    assert run.status == "ok", run.events
    (point,) = run.one("stepping_refine")["points"]
    found = point["frame_refinement"]
    assert found["mode"] == "refined" and (found["last_before_frame"], found["first_after_frame"]) == (239, 240)
    assert (found["before_anchor_offset_frames"], found["after_anchor_offset_frames"]) == (0, 36)
    assert (found["before_anchor_score"], found["after_anchor_score"]) == (1.0, 1.0)  # (lossless: the same pictures)
    assert (found["audio_expected_jump_frames"], found["measured_jump_frames"], found["jump_confirmed"]) == (36, 36, True)
    assert point["src2_time_s"] == 10.0 == found["video_src2_time_s"] and found["audio_src2_time_s"] == 10.3
    assert found["frame_drift_ms"] == pytest.approx(-300.0, abs=1e-9) and found["target_fps"] == 24.0
    said = texts(run)
    assert "[FrameRefine] T1 @ src2_t=10.300s — BEFORE ++0f (score 1.000), AFTER ++36f (score 1.000), jump +36f (audio +36f)" in said
    assert "[FrameRefine] T1 → refined splice src2_time: 10.300s → 10.000s (drift -300.0 ms, first-AFTER frame 240)" in said
    # the file written is what `edits` and the next parts read: the place is the pictures'
    written = json.loads(out.read_text(encoding="utf-8"))["cuts"][0]
    assert written["src2_time_s"] == 10.0 and written["frame_refinement"]["mode"] == "refined" and written["silence"]["start_s"] == 9.9

    # a silence the seam is not in: the audio's place stays
    run = vsg(config, "stepping", "refine", cuts("outside.json", 10.3, (10.1, 10.9)), one, two)
    (point,) = run.one("stepping_refine")["points"]
    assert point["frame_refinement"]["mode"] == "fallback_outside_silence" and point["src2_time_s"] == 10.3
    assert point["frame_refinement"]["first_after_frame"] == 240 and run.one("stepping_refine")["written"] is None
    # the audio says a jump the pictures do not show
    run = vsg(config, "stepping", "refine", cuts("jump.json", 10.3, (9.9, 10.9), after=1000.0), one, two)
    (point,) = run.one("stepping_refine")["points"]
    assert point["frame_refinement"]["mode"] == "skipped_jump_mismatch" and point["frame_refinement"]["jump_confirmed"] is False
    assert (point["frame_refinement"]["audio_expected_jump_frames"], point["frame_refinement"]["measured_jump_frames"]) == (24, 36)
    # a place too near the start for the first window
    run = vsg(config, "stepping", "refine", cuts("early.json", 4.0, None), one, two)
    (point,) = run.one("stepping_refine")["points"]
    assert (point["frame_refinement"]["mode"], point["frame_refinement"]["reason"]) == ("skipped_gate", "BEFORE anchor below frame 0")


def test_what_is_not_refined(config, made, tmp_path):
    """The gates need no worker: two frame rates; and what the command is given that it cannot use."""
    folder, cuts = made
    one = str(folder / "source1.mkv")
    run = vsg(config, "stepping", "refine", cuts("late.json", 10.3, (9.9, 10.9)), one, str(folder / "source2_25.mkv"))
    assert run.status == "ok", run.events
    (point,) = run.one("stepping_refine")["points"]
    assert (point["frame_refinement"]["mode"], point["frame_refinement"]["reason"]) == ("skipped_gate", "fps mismatch (s1=24.000, s2=25.000)")
    assert "[FrameRefine] gated — fps mismatch (s1=24.000, s2=25.000)" in texts(run) and point["src2_time_s"] == 10.3

    run = vsg(config, "stepping", "refine", str(folder / "not there.json"), one, one)
    assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1
    (tmp_path / "bad.json").write_text('{"cuts": [{"src2_time_s": "x"}]}', encoding="utf-8")
    run = vsg(config, "stepping", "refine", str(tmp_path / "bad.json"), one, one)
    assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1
    for args in (["stepping", "refine"], ["stepping", "refine", "a", "b"], ["stepping", "refine", "a", "b", "c", "d", "e"]):
        done = subprocess.run([str(VSG), "--config", str(config), *args], capture_output=True, text=True, timeout=60)
        assert done.returncode == 2, args
