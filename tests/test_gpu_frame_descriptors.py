"""The describe task of vsg-gpu (src/gpu/describe.cpp: pHash and SSCD mixup
descriptors of pictures, for the frame matcher of video-verified sync)
against the Python app's own backends.

tests/data/frame_descriptors.json is written by
tests/reference/gen_frame_descriptors.py: videos made by our ffmpeg from
recipes, opened as the Python matcher opens a video, their frames described
by the real PHashBackend and SscdMixupBackend. Here the same videos are made
again, the same frames read by the native frame reader (vsg-unit
frames-raw), handed to `vsg-gpu describe`, and every frame's descriptor must
be the same bytes.

These tests need the worker and a usable GPU and are skipped without them.
The SSCD ones also need the model (99 MB, not in the repo): the file named
by VSG_SSCD_MODEL, or .config/models/sscd/ beside the programs, or the
deployed Python app's models folder; skipped when it is not the file the
reference was made with. The numbers depend on torch and on the card's own
libraries: the file records the card it was made on, and on another card a
difference need not be a fault of the port.
"""

import hashlib
import json
import os
import subprocess
from pathlib import Path

import pytest

from helpers import DIST, FFMPEG, ROOT, VSG_GPU, VSG_UNIT
from test_gpu_correlate import needs_gpu

DATA = json.loads((ROOT / "tests" / "data" / "frame_descriptors.json").read_text(encoding="utf-8"))
VIDEOS = {v["name"].split(".")[0]: v for v in DATA["videos"]}
CALLS = DATA["calls"]


def sscd_model() -> Path | None:
    """The SSCD model file the reference was made with, where this machine has it."""
    name = DATA["made_on"]["sscd_model_file"]
    places = [Path(os.environ["VSG_SSCD_MODEL"])] if os.environ.get("VSG_SSCD_MODEL") else []
    places += [DIST / ".config" / "models" / "sscd" / name,
               Path.home() / "Applications" / "Media Tools" / "My Programs" / "Video-Sync-GUI" / "models" / "sscd" / name]
    for place in places:
        if place.is_file() and hashlib.sha256(place.read_bytes()).hexdigest() == DATA["made_on"]["sscd_model_sha256"]:
            return place
    return None


@pytest.fixture(scope="module")
def model():
    return sscd_model()


@pytest.fixture(scope="module")
def videos(tmp_path_factory):
    """Every video of the reference, made again; each must be the file the reference was taken from."""
    folder = tmp_path_factory.mktemp("descriptor_videos")
    made = {}
    for name, video in VIDEOS.items():
        path = folder / video["name"]
        subprocess.run([str(FFMPEG), *video["args"], str(path)], check=True)
        assert hashlib.sha256(path.read_bytes()).hexdigest() == video["file_sha256"], (
            "our ffmpeg no longer writes this video as it did when the reference was made: run tests/reference/gen_frame_descriptors.py again")
        made[name] = path
    return made


def describe(folder: Path, video: Path, call: dict, model: Path | None, **more) -> tuple[dict, bytes]:
    """The frames of a call read natively and described by the worker: its result and what it wrote."""
    raw = folder / "frames.rgb"
    out = subprocess.run([str(VSG_UNIT), "frames-raw", str(video), str(folder / "v.ffindex"), str(call["first"]), str(call["last"]), str(raw)],
                         capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-2000:]
    size = json.loads(out.stdout.strip().split("\n")[-1])
    assert "count" in size, size
    (folder / "out.f32").write_bytes(b"\xff" * 4 * size["count"] * call["dim"])  # not a number, until the worker writes it
    request = {"backend": call["backend"], "frames": {"path": str(raw), **size}, "batch": call["batch"], "hash_size": call["hash_size"],
               "output": str(folder / "out.f32"), "memory_share": 0.75, **({"model": str(model)} if model else {}), **more}
    (folder / "request.json").write_text(json.dumps(request), encoding="utf-8")
    done = subprocess.run([str(VSG_GPU), "describe", str(folder / "request.json")], capture_output=True, text=True, timeout=600,
                          env=dict(os.environ, HIP_VISIBLE_DEVICES=os.environ.get("HIP_VISIBLE_DEVICES", "0")))
    messages = [json.loads(line) for line in done.stdout.split("\n") if line.startswith("{")]
    return (messages[-1] if messages else {"type": "none", "stderr": done.stderr[-500:]}), (folder / "out.f32").read_bytes()


def test_the_reference_is_whole():
    assert len(VIDEOS) == 21 and len(CALLS) == 85
    assert sum(len(c["rows"]) for c in CALLS) == 2015
    assert {c["backend"] for c in CALLS} == {"sscd_mixup", "phash"}
    assert {c["dim"] for c in CALLS if c["backend"] == "sscd_mixup"} == {512}
    assert {(c["hash_size"], c["dim"]) for c in CALLS if c["backend"] == "phash"} == {(4, 16), (5, 25), (8, 64), (10, 100), (16, 256), (24, 576),
                                                                                       (32, 1024), (64, 4096)}


@needs_gpu
@pytest.mark.parametrize("call", CALLS, ids=[f"{c['video']}-{c['backend']}-{c['first']}-{c['last']}-b{c['batch']}-h{c['hash_size']}" for c in CALLS])
def test_descriptors_are_the_python_apps(call, videos, model, tmp_path):
    if call["backend"] == "sscd_mixup" and model is None:
        pytest.skip("the SSCD model the reference was made with is not on this machine")
    result, written = describe(tmp_path, videos[call["video"]], call, model)
    assert result.get("type") == "result", result
    assert (result["dim"], result["count"]) == (call["dim"], call["last"] - call["first"])
    row = 4 * call["dim"]
    found = [hashlib.sha256(written[i * row:(i + 1) * row]).hexdigest() for i in range(result["count"])]
    differing = [i for i, (a, b) in enumerate(zip(found, call["rows"])) if a != b]
    assert not differing, f"{len(differing)} of {len(found)} descriptors differ, the first at frame {call['first'] + differing[0]}"


@needs_gpu
def test_a_bad_request_is_an_error(videos, model, tmp_path):
    call = next(c for c in CALLS if c["backend"] == "phash" and c["video"] == "card_tiny")
    for change in ({"backend": "ssim"}, {"hash_size": 3}, {"batch": 0}, {"memory_share": 2.0},
                   {"frames": {"path": str(tmp_path / "frames.rgb"), "count": 99, "width": 16, "height": 16}},
                   {"frames": {"path": str(tmp_path / "none.rgb"), "count": 1, "width": 16, "height": 16}}):
        result, _ = describe(tmp_path, videos[call["video"]], call, model, **change)
        assert result.get("type") == "error", (change, result)
    sscd = {**call, "backend": "sscd_mixup", "dim": 512}
    result, _ = describe(tmp_path, videos[call["video"]], sscd, tmp_path / "no-model.pt")
    assert result.get("type") == "error", result
