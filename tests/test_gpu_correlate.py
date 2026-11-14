"""The GPU correlation (vsg-gpu correlate, src/gpu/correlate.cpp) against the
Python app.

tests/data/gpu_correlate.json (written by tests/reference/gen_gpu_correlate.py)
holds, for made-up signals, the delay and the confidence the Python app's own
methods give for every window, on the GPU. The worker must give the same
64-bit values. The signals are built again here (tests/reference/gpu_signals.py).

These tests need the worker and a usable GPU and are skipped without them.
The values depend on the card's own libraries: the file records the card it
was made on, and on another card a difference need not be a fault of the port.
"""

import functools
import json
import math
import subprocess
import sys

import pytest

from helpers import ROOT, VSG_GPU

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

DATA = json.loads((ROOT / "tests" / "data" / "gpu_correlate.json").read_text(encoding="utf-8"))
REQUESTS = DATA["requests"]
PHASE = ["gcc_phat", "scc", "gcc_scot", "gcc_whiten"]  # correlate the sound itself
FEATURE = ["onset", "spectrogram"]  # correlate a curve made of it, one value per 512 samples


def worker(*args: str) -> tuple[int, list[dict]]:
    """Runs vsg-gpu on device 0; its exit code and its messages."""
    import os

    done = subprocess.run([str(VSG_GPU), *args], capture_output=True, text=True, timeout=300,
                          env=dict(os.environ, HIP_VISIBLE_DEVICES=os.environ.get("HIP_VISIBLE_DEVICES", "0")))
    return done.returncode, [json.loads(line) for line in done.stdout.split("\n") if line.startswith("{")]


@functools.cache
def gpu_usable() -> bool:
    if not VSG_GPU.exists():
        return False
    code, messages = worker("info")
    return code == 0 and bool(messages) and messages[-1].get("available") is True


needs_gpu = pytest.mark.skipif(not gpu_usable(), reason="vsg-gpu is not built or there is no usable GPU")


def write_request(folder, fields: dict, ref, tgt) -> str:
    (folder / "ref.f32").write_bytes(ref.tobytes())
    (folder / "tgt.f32").write_bytes(tgt.tobytes())
    request = {"ref": {"path": str(folder / "ref.f32"), "samples": len(ref)},
               "tgt": {"path": str(folder / "tgt.f32"), "samples": len(tgt)}, **fields}
    (folder / "request.json").write_text(json.dumps(request), encoding="utf-8")
    return str(folder / "request.json")


def as_hex(value) -> str:
    """A number of the result the way the reference holds it; null is "not a number"."""
    return "nan" if value is None else float(value).hex()


@needs_gpu
@pytest.mark.parametrize("case", REQUESTS, ids=lambda c: f"w{c['window']}-r{c['rate']}-fit{int(c['scc_peak_fit'])}")
def test_same_as_python(case, tmp_path):
    ref, tgt = gpu_signals.build(case["seed"], case["window"], case["kinds"])
    assert case["starts"] == gpu_signals.window_starts(case["window"], len(case["kinds"]))
    fields = {"rate": case["rate"], "window": case["window"], "starts": case["starts"], "scc_peak_fit": case["scc_peak_fit"],
              "memory_share": 0.75}
    code, messages = worker("correlate", write_request(tmp_path, {**fields, "methods": list(case["runs"])}, ref, tgt))
    assert code == 0, messages[-1:]
    result = messages[-1]
    assert result["type"] == "result" and result["device"] == "cuda"
    assert [run["method"] for run in result["runs"]] == list(case["runs"])
    # where the Python app's method raises (a window too short for its slices), the worker fails
    for method in case["raises"]:
        code, failed = worker("correlate", write_request(tmp_path, {**fields, "methods": [method]}, ref, tgt))
        assert code != 0 and failed[-1]["type"] == "error", (method, failed[-1:])
    assert any(m["type"] == "progress" for m in messages)
    wrong = []
    for run in result["runs"]:
        for what in ("delay_ms", "confidence"):
            mine, theirs = [as_hex(v) for v in run[what]], case["runs"][run["method"]][what]
            assert len(mine) == len(theirs) == len(case["starts"])
            wrong += [f"{run['method']} {what} window {i}: ours {float.fromhex(a)!r} Python {float.fromhex(b)!r}"
                      for i, (a, b) in enumerate(zip(mine, theirs)) if a != b]
    assert not wrong, f"{len(wrong)} values differ (reference made on {DATA['device']}, torch {DATA['torch']}):\n" + "\n".join(wrong[:10])


def test_every_rule_has_cases():
    def values(method, what):
        return [float.fromhex(v) for case in REQUESTS if method in case["runs"] for v in case["runs"][method][what]]

    assert sum(len(c["starts"]) for c in REQUESTS) == 545
    assert {c["window"] for c in REQUESTS} == {1000, 4096, 48000, 480000} and {c["rate"] for c in REQUESTS} == {44100, 48000}
    # every method on every request, but for the two that need a window of more than half a slice
    assert all(list(c["runs"]) + c["raises"] == PHASE + FEATURE for c in REQUESTS)
    assert [c["raises"] for c in REQUESTS] == [FEATURE, FEATURE, [], [], [], [], []]
    assert all(len(values(m, "delay_ms")) == (545 if m in PHASE else 379) for m in PHASE + FEATURE)
    # the three phase methods' confidence: noise (0), certain (100), the stretch between, and not a number
    for method in ("gcc_phat", "gcc_scot", "gcc_whiten"):
        found = values(method, "confidence")
        assert sum(v == 0 for v in found) == 258 and sum(v == 100 for v in found) == 228
        assert sum(0 < v < 100 for v in found) == 35 and sum(math.isnan(v) for v in found) == 24
    # GCC-SCOT and the whitened one are GCC-PHAT in other words: the same delay everywhere, and a confidence
    # that differs only where it is neither 0 nor 100, in its far digits. Those windows tell the three apart.
    for method, apart in (("gcc_scot", 20), ("gcc_whiten", 18)):
        assert values(method, "delay_ms") == values("gcc_phat", "delay_ms")
        pairs = [(a, b) for a, b in zip(values(method, "confidence"), values("gcc_phat", "confidence")) if a != b and a == a]
        assert len(pairs) == apart and all(abs(a - b) < 1e-4 for a, b in pairs)
    # the other three are never "not a number", reach 0, and are mostly in between
    for method, zero, between, full in (("scc", 84, 461, 0), ("onset", 56, 301, 22), ("spectrogram", 56, 289, 34)):
        found = values(method, "confidence")
        assert (sum(v == 0 for v in found), sum(0 < v < 100 for v in found), sum(v == 100 for v in found)) == (zero, between, full)
    # delays to both sides and none; the feature methods' are whole slices of 512 samples
    for method in PHASE + FEATURE:
        delays = values(method, "delay_ms")
        assert sum(v > 0 for v in delays) > 20 and sum(v < 0 for v in delays) > 50 and sum(v == 0 for v in delays) > 100
    for case in REQUESTS:
        for method in FEATURE:
            for v in case["runs"].get(method, {}).get("delay_ms", []):
                slices = float.fromhex(v) * case["rate"] / 512 / 1000
                assert abs(slices - round(slices)) < 1e-9
    # a second peak close to the first (an echo), inside and outside the stretch the feature methods leave out
    assert sum(kind.startswith("echo/") for kind in REQUESTS[-1]["kinds"]) == 6
    # the peak fit moving SCC's delay between two samples
    # (a delay is lag / rate * 1000: back in samples it is a whole number but for the last digits)
    def between_samples(case) -> int:
        lags = [float.fromhex(v) * case["rate"] / 1000.0 for v in case["runs"]["scc"]["delay_ms"]]
        return sum(abs(lag - round(lag)) > 1e-6 for lag in lags)

    assert all(between_samples(c) == 0 for c in REQUESTS if not c["scc_peak_fit"])
    assert sum(between_samples(c) for c in REQUESTS if c["scc_peak_fit"]) > 100


@needs_gpu
def test_the_64_bit_switch(tmp_path):
    """Every step in 64-bit floats, for measurements (the app never asks for
    it). No reference from the Python app is kept for it (that comparison is
    made outside the suite); here: wherever the 32-bit run is certain of its
    answer, the 64-bit run finds the same delay and is as certain."""
    case = next(c for c in REQUESTS if c["window"] == 48000 and not c["scc_peak_fit"])
    ref, tgt = gpu_signals.build(case["seed"], case["window"], case["kinds"])
    fields = {"rate": case["rate"], "window": case["window"], "starts": case["starts"], "methods": PHASE + FEATURE}
    code, messages = worker("correlate", write_request(tmp_path, {**fields, "float64": True}, ref, tgt))
    assert code == 0, messages[-1:]
    runs = {run["method"]: run for run in messages[-1]["runs"]}
    assert list(runs) == PHASE + FEATURE and all(run["seconds"] > 0 for run in runs.values())
    certain = 0
    for method in ("gcc_phat", "gcc_scot", "gcc_whiten"):
        for i, confidence in enumerate(case["runs"][method]["confidence"]):
            if float.fromhex(confidence) == 100.0:
                certain += 1
                assert runs[method]["delay_ms"][i] == float.fromhex(case["runs"][method]["delay_ms"][i]), (method, i)
                assert runs[method]["confidence"][i] == 100.0, (method, i)
    assert certain == 111
    # and it is another calculation: SCC's confidence is not the 32-bit one to the last digit
    scc = [float.fromhex(v) for v in case["runs"]["scc"]["confidence"]]
    apart = [abs(a - b) for a, b in zip(runs["scc"]["confidence"], scc) if a != b]
    assert len(apart) > 40 and max(apart) < 1e-3


@needs_gpu
def test_a_bad_request_is_an_error(tmp_path):
    ref, tgt = gpu_signals.build("bad", 1000, ["later"])
    good = {"rate": 48000, "window": 1000, "starts": [0, 1000], "methods": ["gcc_phat"]}

    def error_of(fields: dict, cut_file: bool = False) -> str:
        request = write_request(tmp_path, {**good, **fields}, ref, tgt)
        if cut_file:
            (tmp_path / "tgt.f32").write_bytes(tgt.tobytes()[:-4])
        code, messages = worker("correlate", request)
        assert code != 0 and messages[-1]["type"] == "error", messages[-1:]
        return messages[-1]["text"]

    assert worker("correlate", write_request(tmp_path, good, ref, tgt))[0] == 0
    assert "unknown correlation method" in error_of({"methods": ["gcc_phat", "nothing"]})
    assert "names no method" in error_of({"methods": []})
    assert "does not fit the audio" in error_of({"starts": [0, 1001]})
    assert "does not fit the audio" in error_of({"starts": [-1]})
    assert "not valid" in error_of({"window": 0})
    assert "memory_share" in error_of({"memory_share": 0})
    assert "holds fewer than" in error_of({}, cut_file=True)
    code, messages = worker("correlate", str(tmp_path / "missing.json"))
    assert code != 0 and "cannot read the request" in messages[-1]["text"]


@needs_gpu
def test_the_memory_share_limits_the_worker(tmp_path):
    """A share far too small for the windows: torch refuses, the worker reports it."""
    import os

    if os.environ.get("PYTORCH_ALLOC_CONF"):
        pytest.skip("PYTORCH_ALLOC_CONF is set: the environment decides, not the request")
    ref, tgt = gpu_signals.build("share", 480000, ["later"])
    fields = {"rate": 48000, "window": 480000, "starts": [0], "methods": ["gcc_phat"]}
    code, messages = worker("correlate", write_request(tmp_path, {**fields, "memory_share": 0.0005}, ref, tgt))
    assert code != 0 and messages[-1]["type"] == "error" and "out of memory" in messages[-1]["text"]
    assert worker("correlate", write_request(tmp_path, {**fields, "memory_share": 0.75}, ref, tgt))[0] == 0
