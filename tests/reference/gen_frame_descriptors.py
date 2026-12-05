"""Reference for the describe task of vsg-gpu (src/gpu/describe.cpp: the frame
descriptors of video-verified sync): the Python app's own backends give the
answers.

    cd tests/reference && HIP_VISIBLE_DEVICES=0 <python with the app's packages> gen_frame_descriptors.py

Writes tests/data/frame_descriptors.json. Each video is made here by the
native app's own ffmpeg from a recipe (as in gen_frames.py), opened as the
matcher opens a video (open_clip), and its frames are described by the real
PHashBackend and SscdMixupBackend, called as the matcher calls them: a list
of frames in a row, a batch size. Recorded per call: the SHA-256 of every
frame's descriptor (its 32-bit floats as bytes).

tests/test_gpu_frame_descriptors.py makes the same videos, reads the same
frames with the native frame reader (vsg-unit frames-raw), hands them to
`vsg-gpu describe` and requires the same bytes.

The SSCD model is far too large to commit (99 MB): the file names it by its
SHA-256, and the test is skipped where that file is not found. The numbers
depend on torch and on the card's own libraries: the file records what it
was made with, and on another card a difference need not be a fault of the
port.
"""

import hashlib
import json
import os
import sys
import types
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")

import numpy as np  # noqa: E402
import torch  # noqa: E402
import vapoursynth as vs  # noqa: E402

from gen_frames import FFMPEG, recipe  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.video_verified.backends import phash, sscd_mixup  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.video_verified.sliding_core import open_clip  # noqa: E402

torch.cuda.set_per_process_memory_fraction(0.75, 0)  # this machine: 12 GiB of 16
DEVICE = torch.device("cuda")
WORK = ROOT / "build" / "reference-tmp" / "frame_descriptors"
# where this machine keeps the model (the deployed Python app's folder)
SSCD_DIR = Path.home() / "Applications" / "Media Tools" / "My Programs" / "Video-Sync-GUI" / "models" / "sscd"
SSCD_FILE = SSCD_DIR / "sscd_disc_mixup.torchscript.pt"


def video(name, source, size, frames, **more):
    """A recipe of gen_frames.py with another picture source in place of its test card."""
    made = recipe(name, size=size, frames=frames, **more)
    joined = f"{source}:s={size}" if "=" in source else f"{source}=s={size}"
    made["args"] = [a.replace(f"testsrc2=s={size}", joined) for a in made["args"]]
    return made


VIDEOS = [
    video("card_small", "testsrc2", "96x64", 70),
    video("card_sd", "testsrc2", "720x480", 40, matrix="smpte170m"),
    video("card_hd", "testsrc2", "1920x1080", 6, matrix="bt709"),
    video("card_wide", "testsrc2", "854x358", 34),
    video("card_tall", "testsrc2", "240x426", 12),
    video("card_square_320", "testsrc2", "320x320", 5),
    video("card_square_128", "testsrc2", "128x128", 5),
    video("card_tiny", "testsrc2", "16x16", 5),
    video("card_10bit", "testsrc2", "640x360", 8, pix="yuv420p10le", matrix="bt709"),
    video("fractal", "mandelbrot", "640x360", 40),
    video("fractal_hd", "mandelbrot", "1280x720", 9),
    video("bars", "smptebars", "640x480", 4),
    video("rgb_card", "rgbtestsrc", "320x240", 4),
    video("yuv_card", "yuvtestsrc", "320x240", 4),
    video("life", "life=seed=7:ratio=0.3", "320x240", 20),
    video("noise", "testsrc2", "480x270", 12, filters="noise=alls=60:allf=t:all_seed=7"),
    video("black", "color=c=black", "320x240", 3),
    video("white", "color=c=white", "320x240", 3),
    video("grey", "color=c=gray", "320x240", 3),
    video("red", "color=c=red", "320x240", 3),
    video("interlaced", "testsrc2", "720x480", 6, filters="setfield=tff", extra=["-field_order", "tt"]),
]

# (video, backend, frames from..to, batch, hash size)
CALLS = []
for name, last in (("card_small", 70), ("card_sd", 40), ("fractal", 40), ("card_wide", 34)):
    for backend in ("sscd_mixup", "phash"):
        CALLS.append((name, backend, 0, last, 32, 32))
for name, last in (("card_hd", 6), ("card_tall", 12), ("card_square_320", 5), ("card_square_128", 5), ("card_tiny", 5), ("card_10bit", 8), ("fractal_hd", 9),
                   ("bars", 4), ("rgb_card", 4), ("yuv_card", 4), ("life", 20), ("noise", 12), ("black", 3), ("white", 3), ("grey", 3), ("red", 3),
                   ("interlaced", 6)):
    for backend in ("sscd_mixup", "phash"):
        CALLS.append((name, backend, 0, last, 32, 32))
# the batch: how many pictures go through the network together
for batch in (1, 2, 7, 16, 33, 64):
    CALLS.append(("card_small", "sscd_mixup", 0, 70, batch, 32))
    CALLS.append(("card_small", "phash", 0, 70, batch, 32))
# a window in the middle, a single frame, the last frames
for first, last in ((17, 50), (69, 70), (38, 70), (0, 1), (5, 37)):
    CALLS.append(("card_small", "sscd_mixup", first, last, 32, 32))
    CALLS.append(("card_small", "phash", first, last, 32, 32))
# pHash's size
for hash_size in (4, 5, 8, 10, 16, 24, 64):
    CALLS.append(("fractal", "phash", 0, 40, 32, hash_size))
    CALLS.append(("card_sd", "phash", 0, 12, 32, hash_size))
    CALLS.append(("black", "phash", 0, 3, 32, hash_size))


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> None:
    WORK.mkdir(parents=True, exist_ok=True)
    (WORK / "index").mkdir(exist_ok=True)
    clips = {}
    videos = []
    for v in VIDEOS:
        path = WORK / v["name"]
        import subprocess
        subprocess.run([str(FFMPEG), *v["args"], str(path)], check=True)
        _yuv, rgb, _start = open_clip(str(path), vs, WORK / "index")
        clips[v["name"].split(".")[0]] = rgb
        videos.append({**v, "file_sha256": sha(path.read_bytes()), "frames": rgb.num_frames, "width": rgb.width, "height": rgb.height})

    backends = {}

    def backend_for(name, hash_size):
        key = (name, hash_size)
        if key not in backends:
            if name == "phash":
                made = phash.PHashBackend()
                made.load(DEVICE, types.SimpleNamespace(video_verified_hash_size=hash_size))
            else:
                made = sscd_mixup.SscdMixupBackend()
                with mock.patch.object(sscd_mixup, "get_backend_model_dir", lambda sub: SSCD_DIR):
                    made.load(DEVICE, None)
            backends[key] = made
        return backends[key]

    calls = []
    for name, backend, first, last, batch, hash_size in CALLS:
        made = backend_for(backend, hash_size)
        frames = list(range(first, last))
        extract = made._extract_descriptors if backend == "phash" else made._extract_features
        values = extract(clips[name], frames, DEVICE, batch)
        assert values.dtype == np.float32 and values.shape[0] == len(frames), (values.dtype, values.shape)
        (WORK / f"{name}_{backend}_{first}_{last}_{batch}_{hash_size}.f32").write_bytes(values.tobytes())
        calls.append({"video": name, "backend": backend, "first": first, "last": last, "batch": batch, "hash_size": hash_size, "dim": int(values.shape[1]),
                      "rows": [sha(values[i].tobytes()) for i in range(len(frames))]})

    made_on = {"card": torch.cuda.get_device_name(0), "torch": torch.__version__, "sscd_model_sha256": sha(SSCD_FILE.read_bytes()),
               "sscd_model_file": SSCD_FILE.name}
    target = ROOT / "tests" / "data" / "frame_descriptors.json"
    target.write_text(json.dumps({"made_on": made_on, "videos": videos, "calls": calls}, indent=1) + "\n")
    print(f"{len(videos)} videos, {len(calls)} calls, {sum(len(c['rows']) for c in calls)} descriptors -> {target} ({target.stat().st_size // 1024} KiB)")
    print(made_on)


if __name__ == "__main__":
    main()
