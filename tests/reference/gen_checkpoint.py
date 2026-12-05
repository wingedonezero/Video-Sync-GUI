"""Writes tests/data/checkpoint_small.pt, a small weights file made by
PyTorch's own torch.save, and tests/data/checkpoint_small.json, what the
app's reader (src/gpu/checkpoint.h, `vsg-gpu weights`) must make of it.

Run it with a Python that has torch and numpy:

    python tests/reference/gen_checkpoint.py

The file holds what the separation models' files hold, in small: a dict of
named tensors of several types (one of them half precision, as the Demucs
weights are), tensors that are views into one block of numbers (cut, stepped
over, turned round), an empty tensor and one of a single number, a model's
settings (numbers, text, lists, a fraction, nothing), a class named by
reference, and a numpy number (which the reader has to get past, though no
model setting is one).
"""

import collections
import fractions
import json
import zlib
from pathlib import Path

import numpy as np
import torch

ROOT = Path(__file__).resolve().parents[2]
NAMES = {torch.float16: "Half", torch.float32: "Float", torch.float64: "Double", torch.int64: "Long", torch.int32: "Int",
         torch.int16: "Short", torch.int8: "Char", torch.uint8: "Byte", torch.bool: "Bool"}

torch.manual_seed(7)
block = torch.arange(60, dtype=torch.float32).reshape(5, 12) * 0.5
state = collections.OrderedDict()
state["encoder.0.weight"] = torch.randn(4, 3, 2, 1)
state["encoder.0.bias"] = torch.randn(4).to(torch.float16)
state["wide"] = torch.randn(3, 5).to(torch.float64)
state["count"] = torch.tensor(123456789012, dtype=torch.int64)
state["steps"] = torch.arange(-3, 4, dtype=torch.int32)
state["small"] = torch.tensor([[1, -2], [3, -4]], dtype=torch.int16)
state["tiny"] = torch.tensor([-128, 0, 127], dtype=torch.int8)
state["bytes"] = torch.tensor([0, 1, 254, 255], dtype=torch.uint8)
state["flags"] = torch.tensor([True, False, True])
state["empty"] = torch.zeros(0, 3)
state["view.rows"] = block[1:4]           # the same block of numbers, from its 13th on
state["view.stepped"] = block[::2, 1::3]  # every other row, every third column
state["view.turned"] = block.t()          # rows and columns swapped
state._metadata = collections.OrderedDict([("", {"version": 2})])  # as a module's state dict carries
package = {
    "klass": collections.OrderedDict,  # any class: it is saved as its name
    "args": (),
    "kwargs": {"channels": 48, "depth": 4, "rescale": 0.1, "cac": True, "norm": None, "sources": ["drums", "bass", "other", "vocals"],
               "segment": fractions.Fraction(39, 5), "name": "small", "window": (4096, 1024), "nested": {"a": [1, 2.5, "x"], "big": 2**40,
                                                                                                         "negative": -70000}},
    "state": state,
    "metrics": {"score": np.float64(7.25)},
}
path = ROOT / "tests" / "data" / "checkpoint_small.pt"
torch.save(package, path)


def tensors_of(value, where, out):
    if isinstance(value, torch.Tensor):
        out.append({"name": where, "dtype": NAMES[value.dtype], "shape": list(value.shape),
                    "checksum": f"{zlib.crc32(value.contiguous().numpy().tobytes()):08x}"})
    elif isinstance(value, dict):
        for k, v in value.items():
            tensors_of(v, f"{where}.{k}" if where else str(k), out)
    elif isinstance(value, (list, tuple)):
        for i, v in enumerate(value):
            tensors_of(v, f"{where}.{i}", out)


def plain(value, where=""):
    if isinstance(value, torch.Tensor):
        return {"tensor": where}
    if isinstance(value, fractions.Fraction):
        # (as this Python pickles a fraction: its two whole numbers. Older ones wrote the text "39/5", which is
        # what the Demucs weights file holds; a reader of the settings has to take both.)
        return {"call": "fractions Fraction", "args": list(value.__reduce__()[1])}
    if isinstance(value, type):
        return {"global": f"{value.__module__} {value.__name__}"}
    if isinstance(value, dict):
        return {str(k): plain(v, f"{where}.{k}" if where else str(k)) for k, v in value.items()}
    if isinstance(value, (list, tuple)):
        return [plain(v, f"{where}.{i}") for i, v in enumerate(value)]
    return value


expected: list[dict] = []
tensors_of(package, "", expected)
content = plain({k: v for k, v in package.items() if k != "metrics"})  # (the numpy number's own record is not compared)
(ROOT / "tests" / "data" / "checkpoint_small.json").write_text(
    json.dumps({"torch": torch.__version__, "tensors": expected, "content": content}, indent=1) + "\n", encoding="utf-8")
print(path, path.stat().st_size, "bytes;", len(expected), "tensors")
