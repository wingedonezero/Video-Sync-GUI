"""`vsg video-verify` (video-verified sync's measurement, whole: frames read by
src/media/frames, described by vsg-gpu kept running for a backend's pass,
matched by src/analysis/frame_match) against the Python app run for real.

tests/data/video_verify.json is written by tests/reference/gen_video_verify.py:
pairs of small videos made by our ffmpeg, put through the Python app's own
matcher with its real backends on the GPU. Here the same videos are made
again and the command must give the same: the delay, every field of the
match and of the cross-check to the last bit of every score, the log and the
report. Only the times a run took are left out.

Needs the worker, a usable GPU and the SSCD model the reference was made
with (see tests/test_gpu_frame_descriptors.py); skipped without them.
"""

import hashlib
import json
import re
import subprocess

import pytest

from helpers import FFMPEG, ROOT, vsg
from test_gpu_correlate import needs_gpu
from test_gpu_frame_descriptors import sscd_model

DATA = json.loads((ROOT / "tests" / "data" / "video_verify.json").read_text(encoding="utf-8"))
CASES = DATA["cases"]
TIMED = {"total_time_s", "time_s"}  # how long a run took: never the same twice


@pytest.fixture(scope="module")
def videos(tmp_path_factory):
    folder = tmp_path_factory.mktemp("verify_videos")
    made = {}
    for video in DATA["videos"]:
        path = folder / video["name"]
        subprocess.run([str(FFMPEG), *video["args"], str(path)], check=True)
        assert hashlib.sha256(path.read_bytes()).hexdigest() == video["file_sha256"], (
            "our ffmpeg no longer writes this video as it did when the reference was made: run tests/reference/gen_video_verify.py again")
        made[video["name"]] = path
    return made


def untimed(text: str, folders: list[str]) -> str:
    """A log line or a report without what differs from run to run: the seconds things took, and where the files are."""
    text = re.sub(r"\(\d+\.\d+s(/position)?\)", "(Ts)", text)
    text = re.sub(r"(Backend load time|Total time): \d+\.\d+s", r"\1: Ts", text)
    for folder in folders:
        text = text.replace(folder, "<folder>")
    return text


def same_match(got: dict, want: dict) -> None:
    for key, value in want.items():
        if key in TIMED or key in ("cross_check", "error"):
            continue
        if key == "per_position_results":
            assert len(got[key]) == len(value)
            for place_got, place_want in zip(got[key], value):
                assert {k: v for k, v in place_got.items() if k not in TIMED} == {k: v for k, v in place_want.items() if k not in TIMED}
        else:
            assert got.get(key) == value, key
    assert ("error" in got) == ("error" in want)


def test_the_reference_is_whole():
    assert len(DATA["videos"]) == 12 and len(CASES) == 20
    reasons = [c["expected"]["details"]["reason"] for c in CASES]
    assert reasons.count("sliding-matched") == 19 and reasons.count("fallback-cross-fps") == 1
    assert sum("cross_check" in c["expected"]["details"] for c in CASES) == 15
    assert {c["expected"]["details"].get("confidence") for c in CASES} == {"HIGH", "MEDIUM", "LOW", None}
    assert sum(c["expected"]["details"].get("timeline_correction_applied", False) for c in CASES) >= 1
    assert sum(c["expected"]["details"].get("pts_correction_applied", False) for c in CASES) >= 1


@needs_gpu
@pytest.mark.parametrize("case", CASES, ids=[c["name"] for c in CASES])
def test_a_match_is_the_python_apps(case, videos, config, tmp_path):
    model = sscd_model()
    if model is None and "sscd_mixup" in (case["backend"], case["cross"]):
        pytest.skip("the SSCD model the reference was made with is not on this machine")
    want = case["expected"]
    settings = {"backend": case["backend"], "cross_check_backend": case["cross"], "cross_check_tolerance_frames": case.get("tolerance", 0),
                "window_seconds": case.get("window", 2), "slide_range_seconds": 1, "num_positions": case.get("positions", 5),
                "batch_size": case.get("batch", 32), "hash_size": case.get("hash_size", 32), "model_dir": str(model.parent) if model else ""}
    args = [x for name, value in settings.items() for x in ("--set", f"video_verified.{name}={value}")]
    args += ["--delay", repr(case.get("total_delay_ms", 0.0)), "--global-shift", repr(case.get("global_shift_ms", 0.0))]
    if case.get("source_key"):
        args += ["--role", case["source_key"]]
    if case.get("report"):
        args += ["--report-folder", str(tmp_path / "report")]
    run = vsg(config, *args, "video-verify", str(videos[case["source"]]), str(videos[case["target"]]), str(tmp_path))
    event = run.one("frame_match")

    details = want["details"]
    assert run.status == ("ok" if details["reason"] == "sliding-matched" else "failed")
    assert event["match"]["final_offset_ms"] == want["final_offset_ms"]
    same_match(event["match"], details)
    if "cross_check" in details:
        check = details["cross_check"]
        assert event["cross_check"] == {k: check[k] for k in ("backend", "offset_ms", "agreed", "failed", "failed_reason", "diff_frames", "tolerance_frames")}
        same_match(event["cross_match"], check["details"])
    else:
        assert event["cross_check"] is None and event["cross_match"] is None

    folders = [str(videos[case["source"]].parent), DATA["made_on"]["videos_folder"], str(tmp_path / "report"),
               str(ROOT / "build" / "reference-tmp" / "video_verify" / "runs" / case["name"] / "report")]
    said = [e["text"] for e in run.of("log") if e["text"].startswith(("[SlidingVerified]", "[VideoVerified]"))]
    assert [untimed(line, folders) for line in said] == [untimed(line, folders) for line in want["log"]]

    written = {p.name: p.read_text(encoding="utf-8") for p in sorted((tmp_path / "report").glob("*"))} if case.get("report") else {}
    assert {name: untimed(text, folders) for name, text in written.items()} == {name: untimed(text, folders) for name, text in want["reports"].items()}


@needs_gpu
def test_a_missing_model_is_a_fallback(videos, config, tmp_path):
    run = vsg(config, "--set", "video_verified.backend=sscd_mixup", "--set", f"video_verified.model_dir={tmp_path}", "--set", "video_verified.window_seconds=2",
              "--set", "video_verified.slide_range_seconds=1", "--delay", "83.5", "video-verify", str(videos["fractal.mkv"]),
              str(videos["fractal_from_3.mkv"]), str(tmp_path))
    match = run.one("frame_match")["match"]
    assert run.status == "failed"
    assert (match["reason"], match["final_offset_ms"], match["video_offset_ms"]) == ("fallback-backend-weights-missing", 83.5, 83.5)
    assert [e["code"] for e in run.of("log") if e["code"] == 740]  # FrameMatchFallback


def test_a_video_that_is_not_there_is_a_fallback(config, tmp_path):
    run = vsg(config, "--set", "video_verified.backend=phash", "video-verify", str(tmp_path / "none.mkv"), str(tmp_path / "none.mkv"), str(tmp_path))
    match = run.one("frame_match")["match"]
    assert run.status == "failed" and match["reason"] == "fallback-video-open-failed"
