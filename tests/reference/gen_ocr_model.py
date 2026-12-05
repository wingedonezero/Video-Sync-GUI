"""Reference for src/gpu/paddle_ocr (the OCR model in the GPU worker): the
Python app's own backend (vlm_backends/paddleocr_vl_torch.py, engine
"paddleocr-vl-native") gives the answers.

    cd tests/reference && <the deployed Python app's own .venv/bin/python> gen_ocr_model.py

Run it with the environment the Python app really runs in, not with a copy
that has drifted. The first reference was made with transformers 5.17.0 (a
test environment) while the app runs 5.12.1, and the two do not compute the
model alike: 5.17 stretches the vision position table with the corners
aligned, the model's own code and 5.12.1 with the cells' centres aligned.
Every box came out a little small, and on a real Blu-ray track the pixel
check called 25 of 26 subtitles "bleed" where the Python app calls none
(found 2026-12-05). APP_TRANSFORMERS below is checked.

Needs the GPU and the model's folder (PaddleOCR-VL-1.5-transformers: the
deployed app's, or VSG_OCR_MODEL). Writes tests/data/ocr_model.json: full
frames with text drawn on them, of every size class the image processor
treats differently, each with what the backend made of it: the picture as
it enters the model, the resized picture, the model's input numbers, the
projector's output, the first step's scores (all by SHA-256), the prompt's
token ids, the generated token ids and the text. Also token lists turned
into text, for the tokenizer's decoder.

Two things differ from how the app runs the model, on purpose, so that the
numbers do not depend on the torch build or on a tuning file:
  * attention is computed from plain matrix products (transformers'
    "eager"), not by the GPU library's fused kernel. One line of that
    function is changed: the 32-bit softmax is taken of the scores made
    32-bit first. torch 2.12's own path for "softmax of 16-bit numbers as
    32-bit ones" gives other last digits on long rows; from 2.14 on the two
    are the same thing;
  * torch's kernel auto-tuning is off.
`vsg-gpu ocr` does the same and must give the same bytes, whichever torch
(2.12.1 or 2.14.1) either side runs on.
"""

import base64
import functools
import hashlib
import json
import os
import sys
import zlib
from pathlib import Path

os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")
os.environ["PYTORCH_TUNABLEOP_ENABLED"] = "0"

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

import numpy as np  # noqa: E402
import torch  # noqa: E402
import torch.nn.functional as F  # noqa: E402
import torchvision.transforms.v2.functional as tvF  # noqa: E402
import transformers  # noqa: E402
from PIL import Image, ImageDraw, ImageFont  # noqa: E402

from torch import nn  # noqa: E402
from transformers.integrations.sdpa_attention import repeat_kv  # noqa: E402
from transformers.models.paddleocr_vl import modeling_paddleocr_vl  # noqa: E402

from vsg_core.subtitles.ocr.vlm_backends import paddleocr_vl_torch as backend_mod  # noqa: E402

MODEL_DIR = Path(os.environ.get("VSG_OCR_MODEL", Path.home() / "Applications/Media Tools/My Programs/Video-Sync-GUI/models/ocr/PaddleOCR-VL-1.5-transformers"))
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
WHITE, YELLOW, BLACK = (255, 255, 255, 255), (240, 220, 40, 255), (0, 0, 0, 255)


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def frame(width: int, height: int, items: list) -> np.ndarray:
    """A see-through frame with lines of text: (x or None for centred, y, text, size, colour)."""
    image = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    for x, y, text, size, colour in items:
        font = ImageFont.truetype(FONT, size)
        if x is None:
            x = (width - draw.textlength(text, font=font)) / 2
        draw.text((x, y), text, font=font, fill=colour, stroke_width=max(1, size // 14), stroke_fill=BLACK)
    return np.asarray(image).copy()


def frames() -> list[tuple[str, str, np.ndarray]]:
    wall = [(40, 30 + 62 * i, f"Line {i + 1}: the quick brown fox jumps over the lazy dog, {1000 + 37 * i} times.", 44, WHITE) for i in range(16)]
    half = frame(720, 480, [(None, 400, "Half as solid as the rest", 30, (200, 180, 90, 128))])
    out = [
        ("dvd_one_line", "spotting", frame(720, 480, [(None, 410, "Hello there, how are you?", 30, WHITE)])),
        ("dvd_two_lines", "spotting", frame(720, 480, [(None, 380, "I told you before,", 30, WHITE), (None, 420, "we leave at dawn.", 30, WHITE)])),
        ("dvd_top_and_bottom", "spotting", frame(720, 480, [(None, 30, "Three days later", 28, WHITE), (None, 415, "Where did everyone go?", 30, YELLOW)])),
        ("dvd_sign", "spotting", frame(720, 480, [(90, 200, "Tanaka Clinic", 22, WHITE), (None, 415, "Is this the place?", 30, WHITE)])),
        ("dvd_empty", "spotting", np.zeros((480, 720, 4), np.uint8)),
        ("dvd_dots", "spotting", frame(720, 480, [(None, 420, "...", 26, WHITE)])),
        ("dvd_dots_text_only", "ocr", frame(720, 480, [(None, 420, "...", 26, WHITE)])),
        ("dvd_half_alpha", "spotting", half),
        ("dvd_one_line_text_only", "ocr", frame(720, 480, [(None, 410, "Hello there, how are you?", 30, WHITE)])),
        ("dvd_odd_letters", "spotting", frame(720, 480, [(None, 380, "♪ La la la ♪", 30, WHITE), (None, 420, "Café déjà vu — “quoted”", 30, WHITE)])),
        ("pal_one_line", "spotting", frame(720, 576, [(None, 500, "This one is a PAL frame.", 30, WHITE)])),
        ("hd_two_lines", "spotting", frame(1920, 1080, [(None, 900, "It was never about the money,", 64, WHITE), (None, 980, "and you know it.", 64, WHITE)])),
        ("hd_sign_and_line", "spotting", frame(1920, 1080, [(1300, 240, "CLOSED ON SUNDAYS", 40, YELLOW), (None, 960, "Looks like we came for nothing.", 64, WHITE)])),
        ("hd_wall_of_text", "spotting", frame(1920, 1080, wall)),
        ("hd720_one_line", "spotting", frame(1280, 720, [(None, 620, "A line on a 720p frame", 44, WHITE)])),
        ("exact_grid", "spotting", frame(728, 476, [(None, 410, "No resize needed here", 30, WHITE)])),
        ("small", "spotting", frame(200, 60, [(None, 16, "Tiny frame", 24, WHITE)])),
        ("flat", "spotting", frame(400, 20, [(None, 1, "Flat frame", 15, WHITE)])),
        ("narrow", "spotting", frame(24, 300, [(2, 140, "I", 20, WHITE)])),
        ("wide", "spotting", frame(3000, 60, [(None, 10, "A very wide and very low frame with one line of text on it", 34, WHITE)])),
        ("odd_size", "spotting", frame(853, 481, [(None, 410, "Odd numbers on both sides", 30, WHITE)])),
    ]
    return out


def plain_attention(module, query, key, value, attention_mask, scaling, dropout=0.0, **kwargs):
    """transformers' eager_attention_forward (modeling_paddleocr_vl.py), its softmax line changed as the module text says."""
    key_states = repeat_kv(key, module.num_key_value_groups)
    value_states = repeat_kv(value, module.num_key_value_groups)
    attn_weights = torch.matmul(query, key_states.transpose(2, 3)) * scaling
    if attention_mask is not None:
        attn_weights = attn_weights + attention_mask
    attn_weights = nn.functional.softmax(attn_weights.to(torch.float32), dim=-1).to(query.dtype)
    attn_weights = nn.functional.dropout(attn_weights, p=dropout, training=module.training)
    attn_output = torch.matmul(attn_weights, value_states)
    return attn_output.transpose(1, 2).contiguous(), attn_weights


APP_TRANSFORMERS = "5.12.1"  # what the deployed Python app runs


def main() -> None:
    assert transformers.__version__ == APP_TRANSFORMERS, (
        f"this is transformers {transformers.__version__}; the Python app runs {APP_TRANSFORMERS}: use its own environment")
    modeling_paddleocr_vl.eager_attention_forward = plain_attention
    # the app's backend, with the one change the module text names: attention by plain matrix products
    real_load = transformers.AutoModelForImageTextToText.from_pretrained

    @functools.wraps(real_load)
    def eager_load(*args, **kwargs):
        kwargs["attn_implementation"] = "eager"
        return real_load(*args, **kwargs)

    transformers.AutoModelForImageTextToText.from_pretrained = eager_load
    # 12 GiB of the card for a test script
    backend_mod._apply_torch_gpu_limits = lambda: torch.cuda.set_per_process_memory_fraction(0.75, 0)
    backend = backend_mod.PaddleOCRVLTorchNative()
    backend.model_dir = MODEL_DIR
    backend.load()
    model, processor = backend.model, backend.processor
    tokenizer = processor.tokenizer

    cap: dict = {}
    real_generate = model.generate

    def generate_spy(**kw):
        cap["inputs"] = {k: v.detach().cpu() for k, v in kw.items() if torch.is_tensor(v)}
        cap["out"] = real_generate(**kw).detach().cpu()
        return cap["out"].to("cuda")

    model.generate = generate_spy
    real_resize = tvF.resize

    def resize_spy(image, size, **kw):
        out = real_resize(image, size, **kw)
        cap["resized"] = out.detach().cpu().clone()
        return out

    tvF.resize = resize_spy
    fused_calls = [0]
    real_fused = F.scaled_dot_product_attention

    def fused_spy(*a, **kw):
        fused_calls[0] += 1
        return real_fused(*a, **kw)

    F.scaled_dot_product_attention = fused_spy
    torch.nn.functional.scaled_dot_product_attention = fused_spy

    def first(name: str):
        def hook(_module, _inputs, output) -> None:
            cap.setdefault(name, output.detach().cpu().clone())
        return hook

    model.model.projector.register_forward_hook(first("projector"))
    model.lm_head.register_forward_hook(first("logits0"))

    image_token = model.config.image_token_id
    cases = []
    for name, task, rgba in frames():
        cap.clear()
        answer = backend.spotting_direct(rgba) if task == "spotting" else backend.ocr_single(rgba)
        rgb = backend._to_rgb(rgba)
        ids = cap["inputs"]["input_ids"][0].tolist()
        first_image, last_image = ids.index(image_token), len(ids) - 1 - ids[::-1].index(image_token)
        assert all(i == image_token for i in ids[first_image:last_image + 1])
        generated = cap["out"][0, len(ids):].tolist()
        resized = cap["resized"]
        grid = cap["inputs"]["image_grid_thw"][0].tolist()
        height, width = rgba.shape[:2]
        expected = {
            "rgb": sha(np.ascontiguousarray(rgb).tobytes()),
            "resized": [list(resized.shape[-2:]), sha(np.ascontiguousarray(resized.numpy()).tobytes())],
            "pixels": sha(np.ascontiguousarray(cap["inputs"]["pixel_values"].float().numpy()).tobytes()),
            "grid": grid[1:],
            "prefix": ids[:first_image], "image_tokens": last_image + 1 - first_image, "suffix": ids[last_image + 1:],
            "projector": sha(np.ascontiguousarray(cap["projector"].numpy()).tobytes()),
            "logits0": sha(np.ascontiguousarray(cap["logits0"].numpy()).tobytes()),
            "ids": generated,
            "text": processor.decode(cap["out"][0][len(ids):], skip_special_tokens=False),
            "answer": answer if task == "ocr" else [[line["text"], list(line["bbox"]) if line["bbox"] else None] for line in answer],
        }
        cases.append({"name": name, "task": task, "width": width, "height": height,
                      "rgba": base64.b64encode(zlib.compress(np.ascontiguousarray(rgba).tobytes(), 9)).decode(), "expected": expected})
        print(f"{name:26s} {width}x{height} grid {grid[1:]} resized {list(resized.shape[-2:])} in {len(ids)} out {len(generated)} "
              f"{expected['text'][:70]!r}", flush=True)
    assert fused_calls[0] == 0, "the fused attention function was used"

    # token lists as text: what the model could say, and what only a broken answer would hold
    byte = lambda b: tokenizer.convert_tokens_to_ids(f"<0x{b:02X}>")  # noqa: E731
    word = lambda text: tokenizer(text, add_special_tokens=False).input_ids  # noqa: E731
    lists = [
        word("Hello there, how are you?"), word("  two spaces, then\ttab and\nnew line "), word("Café déjà vu — “quoted” ♪"),
        word("日本語の字幕 \U0001f600 Жизнь"), word("▁ the mark itself"),
        [byte(0xE2), byte(0x99), byte(0xAA)], [byte(0xE2), byte(0x99)], [byte(0xE2)] + word("a") + [byte(0x99), byte(0xAA)],
        [byte(0xFF), byte(0xFE)] + word("after"), word("before") + [byte(0xC3)], [byte(0xC3), byte(0xA9), byte(0xC3)],
        [byte(0xF0), byte(0x9F), byte(0x98), byte(0x80), byte(0x41)], [byte(0x00), byte(0x41), byte(0x0A)],
        [0, 1, 2, 100273, 100295, 100297, 101297, 101300, 101305, 101306], word("text") + [100297 + 12, 100297 + 999] + [2],
        [], [2], list(range(3, 40)), list(range(100200, 100300)), list(range(101290, 101316)),
    ]
    decoded = [[ids, tokenizer.decode(ids, skip_special_tokens=False)] for ids in lists]

    target = ROOT / "tests" / "data" / "ocr_model.json"
    target.write_text(json.dumps({
        "model": {"tokenizer_sha256": sha((MODEL_DIR / "tokenizer.json").read_bytes()), "weights_bytes": (MODEL_DIR / "model.safetensors").stat().st_size,
                  "image_token_id": image_token, "eos_token_id": model.generation_config.eos_token_id, "vocab_size": len(tokenizer)},
        "made_with": {"torch": torch.__version__, "transformers": transformers.__version__},
        "cases": cases, "decoded": decoded}, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} frames, {len(decoded)} token lists -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
