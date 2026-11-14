"""The weights file reader of the GPU worker (src/gpu/checkpoint.h) through
`vsg-gpu weights`, against a small file written by PyTorch's own torch.save.

tests/data/checkpoint_small.pt and .json come from
tests/reference/gen_checkpoint.py. The real model files (every tensor of the
seven installed separation models against torch.load) are compared outside
the suite. The worker is needed, a GPU is not."""

import json
import subprocess
import zipfile

import pytest

from helpers import ROOT, VSG_GPU

FILE = ROOT / "tests" / "data" / "checkpoint_small.pt"
EXPECTED = json.loads((ROOT / "tests" / "data" / "checkpoint_small.json").read_text(encoding="utf-8"))
pytestmark = pytest.mark.skipif(not VSG_GPU.exists(), reason="vsg-gpu is not built (torch is not installed)")


def weights(path) -> tuple[int, dict]:
    done = subprocess.run([str(VSG_GPU), "weights", str(path)], capture_output=True, text=True, timeout=120)
    return done.returncode, json.loads(done.stdout.strip().split("\n")[-1])


def test_same_as_torch():
    code, result = weights(FILE)
    assert code == 0 and result["type"] == "result"
    assert result["tensors"] == EXPECTED["tensors"]
    content = {k: v for k, v in result["content"].items() if k != "metrics"}
    assert content == EXPECTED["content"]
    # the numpy number is got past, as a record of how Python would build it
    assert result["content"]["metrics"]["score"]["call"] == "numpy.core.multiarray scalar" or \
        result["content"]["metrics"]["score"]["call"] == "numpy._core.multiarray scalar"


def test_the_file_covers_what_model_files_hold():
    tensors = {t["name"]: t for t in EXPECTED["tensors"]}
    assert len(tensors) == 13
    assert {t["dtype"] for t in tensors.values()} == {"Float", "Half", "Double", "Long", "Int", "Short", "Char", "Byte", "Bool"}
    assert tensors["state.empty"]["shape"] == [0, 3] and tensors["state.count"]["shape"] == []
    assert tensors["state.view.stepped"]["shape"] == [3, 4] and tensors["state.view.turned"]["shape"] == [12, 5]
    kwargs = EXPECTED["content"]["kwargs"]
    assert kwargs["segment"] == {"call": "fractions Fraction", "args": [39, 5]} and kwargs["norm"] is None
    assert kwargs["nested"] == {"a": [1, 2.5, "x"], "big": 2**40, "negative": -70000}
    # the views share one entry of the archive, at different places in it
    names = zipfile.ZipFile(FILE).namelist()
    assert sum("/data/" in n for n in names) == 11  # 13 tensors, three of them views of one block


def test_what_is_not_a_weights_file_is_an_error(tmp_path):
    def error_of(path) -> str:
        code, result = weights(path)
        assert code != 0 and result["type"] == "error", result
        return result["text"]

    raw = FILE.read_bytes()
    (tmp_path / "text.pt").write_text("this is no archive at all, only some words that go on for a while\n")
    assert "no zip directory" in error_of(tmp_path / "text.pt")
    (tmp_path / "short.pt").write_bytes(b"PK")
    assert "too short" in error_of(tmp_path / "short.pt")
    (tmp_path / "cut.pt").write_bytes(raw[: len(raw) // 2])
    assert "not a PyTorch weights file" in error_of(tmp_path / "cut.pt")
    assert "cannot open" in error_of(tmp_path / "missing.pt")
    # an archive of the right shape whose entries are compressed, and one without the pickle
    with zipfile.ZipFile(FILE) as original, zipfile.ZipFile(tmp_path / "packed.pt", "w", zipfile.ZIP_DEFLATED) as packed:
        for name in original.namelist():
            packed.writestr(name, original.read(name))
    assert "is compressed" in error_of(tmp_path / "packed.pt")
    with zipfile.ZipFile(tmp_path / "other.pt", "w") as other:
        other.writestr("archive/readme.txt", "nothing here")
    assert "no data.pkl" in error_of(tmp_path / "other.pt")
    # a pickle that asks for something PyTorch never writes (here: an instruction of the text protocol)
    with zipfile.ZipFile(tmp_path / "odd.pt", "w") as odd:
        odd.writestr("archive/data.pkl", b"\x80\x02I42\n.")
    assert "pickle instruction 73" in error_of(tmp_path / "odd.pt")
    # a tensor whose numbers are not all there
    with zipfile.ZipFile(FILE) as original, zipfile.ZipFile(tmp_path / "starved.pt", "w") as starved:
        for name in original.namelist():
            data = original.read(name)
            starved.writestr(name, data[:-4] if name.endswith("/data/0") else data)
    assert "reaches past its numbers" in error_of(tmp_path / "starved.pt")
