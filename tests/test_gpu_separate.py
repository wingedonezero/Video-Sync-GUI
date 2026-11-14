"""Source separation with an HTDemucs model (vsg-gpu separate:
src/gpu/separate.cpp, src/gpu/htdemucs.cpp; the windows:
src/analysis/separation.cpp) against the Python app and the audio-separator
library it uses.

tests/data/separation.json and separation_plan.json are written by
tests/reference/gen_separation.py, which also made the small model in
tests/data/separation_tiny/ (the installed models are far too large to
commit). The whole separation with the installed model, on real audio, is
compared outside the suite (docs/plans/native-rewrite.md, "Piece 5g").

The runs with the model need a usable GPU and are skipped without one. Their
values depend on the card's own libraries: the file records the card it was
made on, and on another card a difference need not be a fault of the port.
"""

import base64
import hashlib
import json
import os
import struct
import subprocess
import sys
from collections import Counter

import pytest

from helpers import ROOT, VSG_GPU, VSG_UNIT
from test_gpu_correlate import needs_gpu

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import separation_signal  # noqa: E402

DATA = json.loads((ROOT / "tests" / "data" / "separation.json").read_text(encoding="utf-8"))
PLAN = ROOT / "tests" / "data" / "separation_plan.json"
WEIGHTS = ROOT / "tests" / "data" / DATA["weights"]
needs_worker = pytest.mark.skipif(not VSG_GPU.exists(), reason="vsg-gpu is not built")
# what the worker says where the Python app's separation fails in that way
FAILS = {"silent": "silent_input", "flat": "flat_input"}


def separate(folder, samples: int, signal: bytes, target: str, windows: list[list[int]], **more) -> tuple[dict, bytes]:
    """Runs vsg-gpu separate; its result and what it wrote."""
    (folder / "in.f32").write_bytes(signal)
    (folder / "out.f32").write_bytes(b"\xff" * 4 * samples)  # not a number, until the worker writes it
    request = {"input": {"path": str(folder / "in.f32"), "samples": samples}, "output": str(folder / "out.f32"), "target": target,
               "windows": [dict(zip(("start", "end", "from", "to"), w)) for w in windows], "memory_share": 0.75, **more}
    (folder / "request.json").write_text(json.dumps(request), encoding="utf-8")
    done = subprocess.run([str(VSG_GPU), "separate", str(folder / "request.json")], capture_output=True, text=True, timeout=600,
                          env=dict(os.environ, HIP_VISIBLE_DEVICES=os.environ.get("HIP_VISIBLE_DEVICES", "0")))
    messages = [json.loads(line) for line in done.stdout.split("\n") if line.startswith("{")]
    assert done.returncode == 0 and messages and messages[-1]["type"] == "result", (done.returncode, messages[-1:], done.stderr[-500:])
    return messages[-1], (folder / "out.f32").read_bytes()


@needs_worker
@pytest.mark.parametrize("case", DATA["finish"], ids=lambda c: c["name"])
@pytest.mark.parametrize("target", ["instrumental", "vocals"])
def test_stems_become_the_answer_as_in_python(case, target, tmp_path):
    """From the model's stems to the signal that is correlated: the peak
    rule, the cut to 16 bits, the two channels averaged, the stems added."""
    samples, expected = case["samples"], case["targets"][target]
    (tmp_path / "stems.f32").write_bytes(base64.b64decode(case["stems"]))
    result, written = separate(tmp_path, samples, b"\0" * 4 * samples, target, [[0, samples, 0, samples]], stems=str(tmp_path / "stems.f32"))
    if "native" in expected:  # refused on purpose where Python goes on
        assert "answer" in expected["python"] and result["failed"]["reason"] == expected["native"]
    elif "fails" in expected:
        wanted = {"vocals"} if target == "vocals" else {"bass", "drums", "other"}
        assert result["failed"]["reason"] == "silent_stem" and result["failed"]["stem"] in wanted
    else:
        assert result["failed"] is None
        assert written == base64.b64decode(expected["answer"])


@needs_gpu
@pytest.mark.parametrize("case", DATA["runs"], ids=lambda c: c["name"])
@pytest.mark.parametrize("target", ["instrumental", "vocals"])
def test_whole_separation_as_in_python(case, target, tmp_path):
    """The small model over a made-up signal, window by window, on the GPU."""
    samples, expected = case["samples"], case["targets"][target]
    signal = separation_signal.build(case["name"], samples).tobytes()
    result, written = separate(tmp_path, samples, signal, target, case["windows"], weights=str(WEIGHTS), stems_dir=str(tmp_path))
    assert result["device"] == "cuda" and result["sources"] == ["drums", "bass", "other", "vocals"]
    if "fails" in expected:
        assert result["failed"] == {"window": 0, "reason": FAILS[case["name"]]}
        return
    assert result["failed"] is None and len(result["windows"]) == len(case["windows"])
    # the model's own numbers for every window, as 32-bit floats: what the cut to 16 bits would hide shows here
    stems = [hashlib.sha256((tmp_path / f"window{i}.f32").read_bytes()).hexdigest() for i in range(len(case["windows"]))]
    assert stems == expected["stems_sha256"]
    answer = struct.unpack(f"<{samples}f", written)
    assert [v.hex() for v in answer[:6]] == expected["first"]
    assert max(abs(v) for v in answer).hex() == expected["largest"]
    assert hashlib.sha256(written).hexdigest() == expected["sha256"]


@needs_gpu
def test_same_answer_every_time(tmp_path):
    """The Python app's answer changes from run to run (the library draws
    its two shifts at random); this one does not."""
    case = next(c for c in DATA["runs"] if c["name"] == "one_pass")
    signal = separation_signal.build(case["name"], case["samples"]).tobytes()
    answers = set()
    for attempt in range(3):
        folder = tmp_path / str(attempt)
        folder.mkdir()
        answers.add(separate(folder, case["samples"], signal, "instrumental", case["windows"], weights=str(WEIGHTS))[1])
    assert len(answers) == 1


@needs_gpu
def test_a_window_is_done_with_its_context(tmp_path):
    """Only a window's own part is written; what is outside every window is
    left as it was, and a window's answer depends on the audio around it."""
    case = next(c for c in DATA["runs"] if c["name"] == "three_windows")
    samples = case["samples"]
    signal = separation_signal.build(case["name"], samples).tobytes()
    whole = separate(tmp_path, samples, signal, "vocals", case["windows"], weights=str(WEIGHTS))[1]
    middle = case["windows"][1]
    (tmp_path / "alone").mkdir()
    alone = separate(tmp_path / "alone", samples, signal, "vocals", [middle], weights=str(WEIGHTS))[1]
    start, end = 4 * middle[0], 4 * middle[1]
    assert alone[start:end] == whole[start:end]
    assert alone[:start] == b"\xff" * start and alone[end:] == b"\xff" * (len(alone) - end)
    (tmp_path / "bare").mkdir()
    bare = separate(tmp_path / "bare", samples, signal, "vocals", [[middle[0], middle[1], middle[0], middle[1]]], weights=str(WEIGHTS))[1]
    assert bare[start:end] != whole[start:end]


@needs_worker
def test_bad_requests_are_refused(tmp_path):
    samples = 100
    base = {"input": {"path": str(tmp_path / "in.f32"), "samples": samples}, "output": str(tmp_path / "out.f32"), "target": "vocals",
            "windows": [{"start": 0, "end": samples, "from": 0, "to": samples}], "weights": str(WEIGHTS)}
    (tmp_path / "in.f32").write_bytes(b"\0" * 4 * samples)
    (tmp_path / "out.f32").write_bytes(b"\0" * 4 * samples)
    for change in ({"target": "drums"}, {"windows": [{"start": 0, "end": samples + 1, "from": 0, "to": samples + 1}]},
                   {"windows": [{"start": 10, "end": 20, "from": 12, "to": 30}]}, {"windows": [{"start": 10, "end": 10, "from": 0, "to": 30}]},
                   {"weights": str(tmp_path / "none.th")}, {"output": str(tmp_path / "none.f32")}):
        (tmp_path / "request.json").write_text(json.dumps({**base, **change}), encoding="utf-8")
        done = subprocess.run([str(VSG_GPU), "separate", str(tmp_path / "request.json")], capture_output=True, text=True, timeout=300)
        last = json.loads(done.stdout.strip().split("\n")[-1])
        assert done.returncode == 1 and last["type"] == "error", (change, last)


def test_windows_as_in_python():
    cases = json.loads(PLAN.read_text(encoding="utf-8"))["cases"]
    out = subprocess.run([str(VSG_UNIT), "analysis", str(PLAN)], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(cases)
    wrong = [f"{ {k: v for k, v in c.items() if k != 'out'} }: ours {mine}, Python {c['out']}"
             for c, mine in zip(cases, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} of {len(cases)} differ:\n" + "\n".join(wrong[:6])


def test_every_rule_has_cases():
    def kind(result: dict) -> str:
        return "refused natively" if "native" in result else "fails" if "fails" in result else "answer"

    finish = Counter(kind(c["targets"][t]) for c in DATA["finish"] for t in c["targets"])
    assert finish == {"answer": 28, "fails": 8, "refused natively": 4}
    runs = Counter(kind(c["targets"][t]) for c in DATA["runs"] for t in c["targets"])
    assert runs == {"answer": 8, "fails": 4}
    assert max(len(c["windows"]) for c in DATA["runs"]) == 3
    # the windows: tracks done in one pass (too short to cut, or cutting turned off), in two windows, in many;
    # a context longer than the window
    cases = json.loads(PLAN.read_text(encoding="utf-8"))["cases"]
    plans = [c for c in cases if c["op"] == "windows"]
    assert len(plans) == 74 and sum(len(c["out"]) == 1 for c in plans) == 39 and max(len(c["out"]) for c in plans) == 500
    assert sum(c["window"] == 0 for c in plans) == 8 and sum(c["context"] > c["window"] for c in plans) == 26
    assert {(c["samples"], len(c["out"])) for c in plans if (c["window"], c["context"]) == (2400, 120)} >= {(2520, 1), (2521, 2)}
    # the time limit: the setting used as it is, multiplied by the track's length, capped at two hours, and two hours for 0 or less
    limits = [c for c in cases if c["op"] == "timeout"]
    assert len(limits) == 96 and len(cases) == 170
    assert Counter(len(c["out"]["log"]) for c in limits) == {1: 72, 0: 24}
    assert sum(c["out"]["seconds"] == 7200 for c in limits) == 59 and sum(c["out"]["seconds"] == c["timeout"] for c in limits) == 28
