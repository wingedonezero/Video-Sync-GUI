"""A video's pictures as 8-bit RGB (src/media/frames.h: ffms2, then zimg with
the settings VapourSynth's resize builds) against the Python app's own
open_clip, on the videos of tests/data/frames.json.

Each case there is a recipe for our own ffmpeg; the video is made again here
from the same recipe (and must be the same file, byte for byte, as the one
the reference was taken from), then `vsg-unit frames` must give what the
Python app gave: the clip's frame count, size and rate, and for every frame
asked for the same RGB bytes (by their SHA-256), the same time to the last
bit, and the same markings; or no frame where the Python app got none.

That the same holds on real videos (852 frames of six files) is recorded in
docs/plans/native-rewrite.md; those scripts are outside the repo."""

import hashlib
import json
import subprocess
from pathlib import Path

import pytest

from helpers import FFMPEG, VSG_UNIT

FRAME_INDEX_FAILED = 304  # src/base/msg.h
FRAME_READ_FAILED = 306

CASES = json.loads((Path(__file__).parent / "data" / "frames.json").read_text())["cases"]

# zimg picks its code by the CPU, and its AVX-512, AVX2 and plain code do not
# give the same bytes for every frame (breaking the choice on purpose changed
# 6 and 18 of these videos). The reference was taken on a CPU with AVX-512,
# as the Python app's VapourSynth ran there; elsewhere the hashes cannot hold.
AVX512 = "avx512f" in Path("/proc/cpuinfo").read_text()
needs_avx512 = pytest.mark.skipif(not AVX512, reason="the reference frames were made by zimg's AVX-512 code; this CPU has none")


def frames(video: Path, index_file: Path, numbers: list[int]) -> list[dict]:
    wanted = index_file.with_suffix(".numbers")
    wanted.write_text("\n".join(str(n) for n in numbers) + "\n")
    out = subprocess.run([str(VSG_UNIT), "frames", str(video), str(index_file), str(wanted)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-2000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_the_reference_is_whole():
    answers = [a for c in CASES for a in c["answers"]]
    assert len(CASES) == 104
    assert sum("sha256" in a for a in answers) == 2536
    assert sum("error" in a for a in answers) == 376
    # the refusals are not all "no such frame": seven videos carry markings zimg will not convert
    refused_whole = [c["name"] for c in CASES if all("error" in a for a in c["answers"])]
    assert refused_whole == ["matrix_bt2020c.mkv", "matrix_ictcp.mkv", "matrix_chroma_derived_nc.mkv", "matrix_rgb_on_yuv.mkv", "ictcp_primaries_alone.mkv",
                             "chroma_derived_c_primaries_alone.mkv", "gbrp_tagged_bt709.mkv"]


@needs_avx512
@pytest.mark.parametrize("case", CASES, ids=[c["name"] for c in CASES])
def test_frames_are_the_python_apps(tmp_path, case):
    video = tmp_path / case["name"]
    subprocess.run([str(FFMPEG), *case["args"], str(video)], check=True)
    assert hashlib.sha256(video.read_bytes()).hexdigest() == case["file_sha256"], (
        "our ffmpeg no longer writes this video as it did when the reference was made: run tests/reference/gen_frames.py again")
    clip, *found = frames(video, tmp_path / "v.ffindex", case["order"])
    expected_clip = case["clip"]
    assert (clip["frames"], clip["width"], clip["height"], clip["fps"]) == (
        expected_clip["frames"], expected_clip["width"], expected_clip["height"], expected_clip["fps"])
    assert len(found) == len(case["answers"])
    for got, want in zip(found, case["answers"]):
        assert got["n"] == want["n"]
        if "error" in want:
            assert got.get("fails") == FRAME_READ_FAILED, (case["name"], want, got)
        else:
            assert (got.get("sha256"), got.get("time"), got.get("marks")) == (want["sha256"], want["time"], want["marks"]), (case["name"], want["n"])


@needs_avx512
def test_the_index_file_is_used_again(tmp_path):
    case = next(c for c in CASES if c["name"] == "b_frames.mkv")
    video = tmp_path / case["name"]
    subprocess.run([str(FFMPEG), *case["args"], str(video)], check=True)
    index_file = tmp_path / "v.ffindex"
    first = frames(video, index_file, [7, 3])
    written = index_file.read_bytes()
    again = frames(video, index_file, [7, 3])
    assert index_file.read_bytes() == written
    assert first == again
    by_n = {a["n"]: a["sha256"] for a in case["answers"] if "sha256" in a}
    assert [f["sha256"] for f in first[1:]] == [by_n[7], by_n[3]]


def test_a_file_without_video_does_not_open(tmp_path):
    audio = tmp_path / "a.mka"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=1", "-c:a", "pcm_s16le", str(audio)], check=True)
    found = frames(audio, tmp_path / "a.ffindex", [0])
    assert [f.get("fails") for f in found] == [FRAME_INDEX_FAILED]
    missing = frames(tmp_path / "none.mkv", tmp_path / "n.ffindex", [0])
    assert [f.get("fails") for f in missing] == [FRAME_INDEX_FAILED]
