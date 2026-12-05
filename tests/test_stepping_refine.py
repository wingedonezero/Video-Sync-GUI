"""Frame refinement of stepping correction (src/stepping/frame_refine.h)
against the Python app.

tests/data/stepping_refine.json holds inputs and what the Python app gave for
each (written by tests/reference/gen_stepping_refine.py): which pairs of
videos are refined; one window of frames slid over another; the frames
between the windows sorted into before and after the seam; and the whole
pass on made clips, a clip being a list of pictures and a picture's
descriptor made from its number by whole-number sums on both sides (as the
pHash backend's are: 1,024 values of +1/32 or -1/32). vsg-unit runs the
native code on the same inputs.

The pass on real videos, with the worker's pHash, is in
tests/test_gpu_stepping_refine.py."""

import json
import struct
import subprocess
from collections import Counter

import pytest

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "stepping_refine.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


def unit(cases: list, folder) -> list:
    asked = folder / "cases.json"
    asked.write_text(json.dumps({"cases": cases}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "stepping-refine", str(asked)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


@pytest.fixture(scope="module")
def ours():
    out = subprocess.run([str(VSG_UNIT), "stepping-refine", str(DATA)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_python(ours):
    assert len(ours) == len(CASES)
    wrong = [(n, case, mine) for n, (case, mine) in enumerate(zip(CASES, ours)) if mine != case["out"]]
    shown = [f'case {n} ({c["op"]}, {c.get("note", "")}): ours {json.dumps(mine, ensure_ascii=False)[:800]}\n'
             f'  Python {json.dumps(c["out"], ensure_ascii=False)[:800]}' for n, c, mine in wrong[:8]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {"pair", "slide", "edges", "refine"}
    reasons = Counter(c["out"][1].split(" (")[0] for c in CASES if c["op"] == "pair")
    assert set(reasons) == {"", "video properties not available", "MPEG-2 source", "non-progressive", "missing fps", "fps mismatch"}
    assert reasons[""] >= 4 and min(reasons.values()) >= 2
    edges = [c["out"] for c in CASES if c["op"] == "edges"]
    assert sum(e == [-1, -1] for e in edges) >= 5 and sum(e[0] >= 0 and e[1] >= 0 for e in edges) >= 15
    assert sum(e[0] >= 0 and e[1] < 0 for e in edges) >= 3 and sum(e[0] < 0 and e[1] >= 0 for e in edges) >= 3
    # the pass: every way a place can end, and every line it writes
    points = [p["refinement"] for c in CASES if c["op"] == "refine" for p in c["out"]["points"]]
    modes = Counter(p["mode"] for p in points)
    assert set(modes) == {"refined", "skipped_disabled", "skipped_no_video", "skipped_gate", "skipped_low_confidence", "skipped_jump_mismatch",
                          "fallback_no_first_after", "fallback_outside_silence"}
    assert modes["refined"] >= 30 and modes["fallback_outside_silence"] >= 10 and modes["skipped_low_confidence"] >= 5
    gates = Counter(p["reason"].split(" (")[0] for p in points if p["mode"] == "skipped_gate")
    assert set(gates) >= {"BEFORE anchor below frame 0", "AFTER anchor past clip end", "BEFORE src1 window too small", "AFTER src1 window too small",
                          "video properties not available", "MPEG-2 source", "non-progressive", "fps mismatch"}
    refined = [p for p in points if p["mode"] == "refined"]
    assert any(number(p["drift"]) > 100 for p in refined) and any(number(p["drift"]) < -100 for p in refined)
    assert any(p["jumps"][1] < 0 for p in refined) and any(abs(p["jumps"][0] - p["jumps"][1]) == 1 for p in refined)
    assert any(p["frames"][0] is None for p in points if p["frames"][1] is not None)  # (a seam with no frame strictly before it)
    lines = [line for c in CASES if c["op"] == "refine" for line in c["out"]["log"]]
    for part, least in (("[FrameRefine] gated — ", 4), (" — BEFORE +", 60), ("→ refined splice src2_time: ", 30), ("AFTER +-", 3), ("jump -", 5)):
        assert sum(part in line for line in lines) >= least, part


def test_what_the_pass_does_when_the_videos_or_the_worker_fail(tmp_path):
    """Not in the Python reference (there the pass is another process, and such a failure is that process's): the
    videos that do not open, and a descriptor the worker does not give. Every place keeps the audio's time."""
    case = next(c for c in CASES if c["op"] == "refine" and c["out"]["points"] and c["out"]["points"][0]["refinement"]["mode"] == "refined")
    closed, gave_up = unit([{**case, "open_fails": True}, {**case, "describe_fails": True}], tmp_path)
    assert closed["log"] == ["[FrameRefine] failed to open clips (the made video does not open) — skipping all transitions"]
    assert [(p["refinement"]["mode"], p["refinement"]["reason"]) for p in closed["points"]] == [
        ("skipped_no_video", "open_clip failed: the made video does not open")] * len(case["points"])
    assert gave_up["log"] == ["[FrameRefine] ERROR: the made worker gave up — keeping audio-derived splice points"]
    assert [(p["refinement"]["mode"], p["refinement"]["reason"]) for p in gave_up["points"]] == [
        ("skipped_no_video", "subprocess failed: the made worker gave up")] * len(case["points"])
    for said in (closed, gave_up):
        assert [p["src2_time_s"] for p in said["points"]] == [p[0] for p in case["points"]]
