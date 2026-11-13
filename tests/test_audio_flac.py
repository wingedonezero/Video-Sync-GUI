"""The FLAC finisher (src/audio/flac_encode.h, flac_verify.h, finisher.h)
against the Python app.

tests/data/audio_flac.json holds what the Python app's code does (written by
tests/reference/gen_audio_flac.py): the source format read from ffprobe's
answer, the filter graph and ffmpeg command for a plan, the scan of a decoded
source (lengths and the SHA-256 the output must have), what a FLAC file's
first block says, the bytes FLAC's MD5 is taken over, the log and error of a
failed tool, and whole finisher runs against stand-in ffmpeg and ffprobe
programs with everything that can go wrong. vsg-unit runs the native code on
the same inputs."""

import json
import re
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "audio_flac.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]

AUDIO_PLAN_INVALID, AUDIO_FINISH_FAILED = 600, 606
# Where the Python app stops with an exception that is not its own error.
STOPS = ("KeyError", "ValueError", "TypeError", "AttributeError", "IndexError", "ZeroDivisionError", "JSONDecodeError",
         "struct.error")


def test_same_as_python(tmp_path):
    out = subprocess.run([str(VSG_UNIT), "audio", str(DATA), str(tmp_path)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        theirs = case["out"]
        if isinstance(mine, dict) and "msg" in mine:
            assert mine["msg"] == AUDIO_FINISH_FAILED, (case, mine)
            # an error for an error; where Python stops with another exception, any error of ours
            same = theirs in STOPS or theirs == {"error": mine["error"]}
        else:
            same = mine == theirs
        if not same:
            what = {k: (v if len(str(v)) < 160 else str(v)[:160] + "...") for k, v in case.items() if k != "out"}
            wrong.append(f"{what}:\n    ours   {str(mine)[:600]}\n    Python {str(theirs)[:600]}")
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:8])


def test_every_rule_has_cases():
    by_op = Counter(c["op"] for c in CASES)
    assert set(by_op) == {"layout", "native", "source_format", "command", "scan", "streaminfo", "canonical", "stream_failure",
                          "finish"}
    finishes = {c["label"]: c["out"] for c in CASES if c["op"] == "finish"}
    good = [out for label, out in finishes.items() if label.startswith("good")]
    assert len(good) >= 30 and sum(1 for out in good if out[4]) >= 25  # ok is true
    errors = {re.sub(r"\d+", "N", out["error"]).split(": ")[0] for out in finishes.values() if isinstance(out, dict)}
    assert errors >= {"cannot read the source format", "source does not decode cleanly",
                      "the FLAC output does not decode cleanly", "N-bit uN audio cannot be stored in FLAC here (N/N/N-bit only)"}
    problems = {re.sub(r"\d+", "N", p) for out in finishes.values() if isinstance(out, list) and out[3] for p in out[3][1]}
    for text in ("the plan leaves no audio (source has N samples per channel)", "decoded N samples, plan says N",
                 "decoded samples differ from the source/edit plan", "STREAMINFO says N samples, decoded N",
                 "STREAMINFO MDN does not match the decoded audio", "format N Hz/N ch/N-bit, expected N Hz/N ch/N-bit",
                 "channel layout reads back as None, expected 'stereo'",
                 "channel layout reads back as 'N channels', expected 'stereo'",
                 "channel layout reads back as \"it's\", expected 'stereo'"):
        assert text in problems, text
    # an encode that failed: no check at all, and nothing left behind
    assert finishes["encode fails"][3] is None and finishes["encode fails"][5] is False
    assert finishes["output differs"][4] is False and finishes["output differs"][5] is False
    assert finishes["as it should be"][4] is True and finishes["as it should be"][5] is True
    assert finishes["4.0 is not FLAC's own order"][6] is False and finishes["as it should be"][6] is True

    scans = [c for c in CASES if c["op"] == "scan"]
    assert sum(1 for c in scans if isinstance(c["out"], dict)) > 20                         # ended inside a sample frame
    assert sum(1 for c in scans if isinstance(c["out"], list) and c["out"][1] == 0) > 10    # nothing produced
    assert sum(1 for c in scans if c["sample_fmt"].startswith(("flt", "dbl")) or c["bits"] > 24) > 100  # requantized
    assert sum(1 for c in CASES if c["op"] == "command" and isinstance(c["out"], dict)) > 10
