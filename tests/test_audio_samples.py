"""The exact sample arithmetic and the edit plan (src/audio/samples.h,
edit_plan.h) against the Python app.

tests/data/audio_samples.json holds inputs and what the Python app gave for
each (written by tests/reference/gen_audio_samples.py): a delay in ms to
nanoseconds, nanoseconds to the nearest sample, the delay as silence or a
cut, the end cap, which plans are accepted and why the others are refused,
the length of a plan's output, and the tags written into a finished file.
vsg-unit runs the native code on the same inputs."""

import json
import struct
import subprocess
from collections import Counter

import pytest

from helpers import ROOT, VSG, VSG_UNIT, vsg

DATA = ROOT / "tests" / "data" / "audio_samples.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
CASES = LOADED["cases"]
COMMAND_CASES = LOADED["command_cases"]

AUDIO_PLAN_INVALID = 600
AUDIO_VALUE_INVALID = 601


def ours():
    out = subprocess.run([str(VSG_UNIT), "audio", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_python():
    results = ours()
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        number = mine.pop("msg", None) if isinstance(mine, dict) else None
        if case["op"] in ("edit_tags", "delay_tags") and isinstance(mine, list):
            # the tags in the order they are written into the file: the Python app's
            mine = {"in order": mine}
            case = dict(case, out={"in order": [[k, v] for k, v in case["out"].items()]})
        if mine != case["out"]:
            wrong.append((case, mine))
        elif number is not None:
            # a refusal carries the message number of its kind
            assert number == (AUDIO_VALUE_INVALID if case["op"] == "end_cap" else AUDIO_PLAN_INVALID), case
    shown = [f'{ {k: v for k, v in c.items() if k != "out"} }: ours {mine!r}, Python {c["out"]!r}' for c, mine in wrong[:12]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {"ms_to_ns", "ns_to_samples", "bake", "end_cap", "plan", "plan_for_delay", "output",
                           "edit_tags", "delay_tags", "format"}
    refused = Counter(c["out"]["error"].split(",")[0].split(" (")[0].split(" 0")[0].split(" -")[0]
                      for c in CASES if isinstance(c["out"], dict) and "error" in c["out"])
    for reason in ("edit plan has no operations", "silence must be positive", "a take follows an open-ended take",
                   "takes must be ascending and non-overlapping", "end trim leaves no audio",
                   "plan does not match the delay bake", "video end must be positive"):
        assert any(text.startswith(reason) for text in refused), reason
    assert any(text.startswith("empty or inverted take") for text in refused)

    # exact halves between two samples are there, in both directions
    halves = [c for c in CASES if c["op"] == "ns_to_samples" and (2 * abs(c["ns"]) * c["rate"]) % 2_000_000_000 == 1_000_000_000]
    assert len(halves) > 100 and any(c["ns"] < 0 for c in halves) and any(c["ns"] > 0 for c in halves)
    # and delays long enough that samples times 10**9 no longer fits a float exactly
    assert sum(1 for c in CASES if c["op"] == "bake" and abs(c["out"]["samples"]) * 10**9 > 2**53) > 100


def bits(x):
    return struct.pack(">d", x).hex()


def test_the_command_reports_what_python_computes(config):
    """vsg audio-delay: the delay as typed, through every function in turn."""
    assert len(COMMAND_CASES) >= 30
    for case in COMMAND_CASES:
        args = [case["ms"], str(case["rate"])] + ([str(case["video_end"])] if case["video_end"] is not None else [])
        run = vsg(config, "audio-delay", *args)
        assert run.code == 0 and run.status == "ok", (case, run.events)
        event = run.one("audio_delay")
        del event["event"]
        event["delay_ms"], event["residual_ns"] = bits(float(event["delay_ms"])), bits(float(event["residual_ns"]))
        assert event == case["out"], case


def test_the_command_refuses_what_is_not_a_delay(config):
    for args in (["5", "0"], ["5", "-48000"], ["1e300", "48000"], ["nan", "48000"], ["inf", "48000"], ["5", "48000", "0"],
                 ["5", "48000", "-3"]):
        run = vsg(config, "audio-delay", *args)
        assert run.code == 1 and run.status == "failed" and run.log(AUDIO_VALUE_INVALID), (args, run.events)
        assert not run.of("audio_delay")
    # a video end before the first sample's middle leaves nothing: the plan is refused, as in Python
    run = vsg(config, "audio-delay", "5", "48000", "10416")
    assert run.code == 1 and run.log(AUDIO_PLAN_INVALID) and not run.of("audio_delay")


@pytest.mark.parametrize("args", [["audio-delay"], ["audio-delay", "5"], ["audio-delay", "x", "48000"],
                                  ["audio-delay", "5", "48k"], ["audio-delay", "5", "48000", "end"],
                                  ["audio-delay", "5", "48000", "1", "2"], ["audio-delay", "5ms", "48000"]])
def test_the_command_with_wrong_arguments_is_exit_code_2(args):
    out = subprocess.run([str(VSG), *args], capture_output=True, text=True)
    assert out.returncode == 2 and out.stdout == "" and "vsg:" in out.stderr
