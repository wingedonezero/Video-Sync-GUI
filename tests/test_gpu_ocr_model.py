"""The ocr task of vsg-gpu (src/gpu/paddle_ocr.cpp: PaddleOCR-VL 1.5 reading
subtitle pictures) against the Python app's own backend.

tests/data/ocr_model.json is written by tests/reference/gen_ocr_model.py:
full frames with text on them, of every size class the image processor
treats differently, each put through the app's "paddleocr-vl-native" backend
(with attention from plain matrix products and kernel tuning off, as the
worker runs the model). Here the same frames go through `vsg-gpu ocr`, and
for every frame the same must come out: the picture as it enters the model,
the resized picture, the model's input numbers, the projector's output and
the first step's scores (byte for byte, by SHA-256), the prompt's token ids,
the answer's token ids and its text. Token lists are also turned into text
by the worker's decoder and compared with the Python tokenizer's.

These tests need the worker, a usable GPU and the model's folder (1.9 GB,
not in the repo): the folder named by VSG_OCR_MODEL, or
.config/models/ocr/PaddleOCR-VL-1.5-transformers beside the programs, or the
deployed Python app's; they are skipped without them. The numbers depend on
torch and on the card's own libraries: on another card a difference need
not be a fault of the port.
"""

import base64
import hashlib
import json
import os
import subprocess
import zlib
from pathlib import Path

import pytest

from helpers import DIST, ROOT, VSG_GPU
from test_gpu_correlate import needs_gpu

DATA = json.loads((ROOT / "tests" / "data" / "ocr_model.json").read_text(encoding="utf-8"))
CASES = DATA["cases"]
FOLDER_NAME = "PaddleOCR-VL-1.5-transformers"


def model_folder() -> Path | None:
    """The model's folder the reference was made with, where this machine has it."""
    places = [Path(os.environ["VSG_OCR_MODEL"])] if os.environ.get("VSG_OCR_MODEL") else []
    places += [DIST / ".config" / "models" / "ocr" / FOLDER_NAME,
               Path.home() / "Applications" / "Media Tools" / "My Programs" / "Video-Sync-GUI" / "models" / "ocr" / FOLDER_NAME]
    for place in places:
        tokenizer, weights = place / "tokenizer.json", place / "model.safetensors"
        if (tokenizer.is_file() and weights.is_file() and weights.stat().st_size == DATA["model"]["weights_bytes"]
                and hashlib.sha256(tokenizer.read_bytes()).hexdigest() == DATA["model"]["tokenizer_sha256"]):
            return place
    return None


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    """Every frame of the reference through one run of the worker: its result and the folder of stage files."""
    model = model_folder()
    if model is None:
        pytest.skip("the PaddleOCR-VL model the reference was made with is not on this machine")
    folder = tmp_path_factory.mktemp("ocr_model")
    stages = folder / "stages"
    stages.mkdir()
    with open(folder / "frames.rgba", "wb") as frames:
        for case in CASES:
            rgba = zlib.decompress(base64.b64decode(case["rgba"]))
            assert len(rgba) == case["width"] * case["height"] * 4
            frames.write(rgba)
    request = {"model": str(model / "model.safetensors"), "tokenizer": str(model / "tokenizer.json"),
               "frames": {"path": str(folder / "frames.rgba"), "items": [{"width": c["width"], "height": c["height"], "task": c["task"]} for c in CASES]},
               "stages": str(stages), "decode": [ids for ids, _ in DATA["decoded"]], "memory_share": 0.75}
    (folder / "request.json").write_text(json.dumps(request), encoding="utf-8")
    done = subprocess.run([str(VSG_GPU), "ocr", str(folder / "request.json")], capture_output=True, text=True, timeout=1800,
                          env=dict(os.environ, HIP_VISIBLE_DEVICES=os.environ.get("HIP_VISIBLE_DEVICES", "0"), PYTORCH_TUNABLEOP_ENABLED="0"))
    messages = [json.loads(line) for line in done.stdout.split("\n") if line.startswith("{")]
    assert messages and messages[-1]["type"] == "result", (messages[-1:] or done.stderr[-2000:])
    return messages[-1], stages


def test_the_reference_is_whole():
    assert len(CASES) == 21 and len(DATA["decoded"]) == 20
    assert {c["task"] for c in CASES} == {"spotting", "ocr"}
    # every way the image processor sizes a frame: kept, to the nearest multiples of 28, shrunk under the upper
    # limit, grown over the lower one, and the two cases of a side under 28
    sizes = {c["name"]: (c["height"], c["width"], *c["expected"]["resized"][0]) for c in CASES}
    assert sizes["exact_grid"] == (476, 728, 476, 728) and sizes["dvd_one_line"] == (480, 720, 476, 728)
    assert sizes["hd_two_lines"] == (1080, 1920, 728, 1316) and sizes["small"] == (60, 200, 196, 616)
    assert sizes["flat"] == (20, 400, 84, 1512) and sizes["narrow"] == (300, 24, 1204, 112)
    # an answer with nothing in it, a long one, one with letters outside ASCII
    lengths = [len(c["expected"]["ids"]) for c in CASES]
    assert min(lengths) == 1 and max(lengths) > 400
    assert any("♪" in c["expected"]["text"] or "é" in c["expected"]["text"] for c in CASES)


@needs_gpu
@pytest.mark.parametrize("index", range(len(CASES)), ids=[c["name"] for c in CASES])
def test_a_frame_is_read_as_the_python_backend_reads_it(native, index):
    result, stages = native
    got, want = result["items"][index], CASES[index]["expected"]
    assert got["prefix"] == want["prefix"] and got["suffix"] == want["suffix"] and got["image_tokens"] == want["image_tokens"]
    assert got["resized"] == want["resized"][0] and got["grid"] == want["grid"]
    stem = f"{index:04d}"
    assert sha(stages / f"{stem}_rgb.bin") == want["rgb"], "the picture laid on black"
    assert sha(stages / f"{stem}_resized.bin") == want["resized"][1], "the resized picture"
    assert sha(stages / f"{stem}_pixels.bin") == want["pixels"], "the model's input numbers"
    assert sha(stages / f"{stem}_projector.bin") == want["projector"], "the projector's output"
    assert sha(stages / f"{stem}_logits0.bin") == want["logits0"], "the first step's scores"
    assert got["ids"] == want["ids"]
    assert got["text"] == want["text"]


@needs_gpu
def test_token_lists_become_the_python_tokenizers_text(native):
    result, _ = native
    wrong = [(ids[:12], ours, theirs) for (ids, theirs), ours in zip(DATA["decoded"], result["decoded"]) if ours != theirs]
    assert not wrong, wrong[:3]
