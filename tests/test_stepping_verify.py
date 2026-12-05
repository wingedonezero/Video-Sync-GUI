"""The two checks of a stepping correction against Source 1
(src/stepping/verify.h) against the Python app.

tests/data/stepping_verify.json holds inputs and what the Python app gave for
each (written by tests/reference/gen_stepping_verify.py): one window matched
against another; every cut of made stepped audio checked, with what the job
says of the result; the job's lines around the check; the trial track made of
an edit list; and the verdict on the trial track's windows.

A window's match is where the two programs go different ways: the Python
code takes it through a Fourier transform, right to about twelve digits, the
native code adds the products up. The made audio is whole numbers small
enough that the plain sums are exact, so the file holds the exact match
(worked out in whole numbers by the script, which also checks the Python
figure against it), and the native figure must be that one to the bit. The
lags, the lines and the verdicts must be the Python code's.

Then `vsg stepping verify` on audio made here at 48 kHz, the rate Source 1's
audio is decoded at. The trial track's command needs the worker:
tests/test_gpu_stepping_trial.py."""

import json
import struct
import subprocess
import sys
import wave
from array import array
from collections import Counter

import pytest

from helpers import ROOT, VSG, VSG_UNIT, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

DATA = ROOT / "tests" / "data" / "stepping_verify.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]
REQUEST_INVALID = 753
AUDIO_UNREADABLE = 754


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


@pytest.fixture(scope="module")
def ours():
    out = subprocess.run([str(VSG_UNIT), "stepping-verify", str(DATA)], capture_output=True, text=True, timeout=900)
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
    assert set(counts) == {"xcorr", "verify", "job", "assemble", "qa"}
    # a window's match: the Python figure is the exact one to a part in a thousand million, and not always to the bit
    xcorr = [c for c in CASES if c["op"] == "xcorr"]
    for c in xcorr:
        exact, python = number(c["out"][1]), number(c["python_conf"])
        assert abs(exact - python) <= 1e-9 * max(1.0, abs(exact)), c["note"]
    assert sum(c["out"][1] != c["python_conf"] for c in xcorr) >= 5 and sum(number(c["out"][0]) != 0 for c in xcorr) >= 30
    lines = [line for c in CASES if c["op"] in ("verify", "job") for line in c["out"]["log"]]
    for part, least in (("% ✓", 150), ("% ✗ +", 20), ("% ✗ -", 20), ("% ~ low conf", 15), ("    BEFORE edit (offset ", 60), ("    AFTER edit (offset ", 60)):
        assert sum(part in line for line in lines) >= least, part
    verify = [c for c in CASES if c["op"] == "verify"]
    assert sum(not c["out"]["issues"] for c in verify) >= 15 and sum(bool(c["out"]["issues"]) for c in verify) >= 20
    severities = Counter(note[1] for c in verify for note in c["out"]["report"]["notes"])
    assert severities["high"] >= 5 and severities["medium"] >= 5
    job_lines = [line for c in CASES if c["op"] == "job" for line in c["out"]["log"]]
    for start in ("[SteppingCorrection] Verifying each splice against Source 1 (decoding source1.mkv)...", "  [Verify] All transitions match Source 1 timeline ✓",
                  "  [Verify] ⚠ Transition 1 @ 7.000s: ", "    - BEFORE ", "  [Verify] sample rate mismatch (44100 vs 48000) — skipping verification",
                  "  [Verify] Source 1 audio stream not found — skipping verification", "  [Verify] Source 1 decode failed: "):
        assert any(line.startswith(start) for line in job_lines), start
    said = [line for c in CASES if c["op"] == "assemble" for line in c["out"]["log"]]
    for part in ("  [Assembly] QA track from 3 segment(s) -> qa_Source_2.flac", "  [Assembly] ✓ qa_Source_2.flac", "  [Assembly] ERROR: FLAC encode failed",
                 "  [Assembly] ERROR: empty EDL", "  [Assembly] ERROR: segment at "):
        assert any(line.startswith(part) for line in said), part
    verdicts = Counter(c["out"]["reason"] or "passed" for c in CASES if c["op"] == "qa")
    assert set(verdicts) == {"passed", "insufficient_accepted", "median_mismatch", "unstable"} and min(verdicts.values()) >= 4


# ---------------------------------------------------------------- the command

RATE = 48000


def write_wav(path, samples: list[int]) -> None:
    data = array("h", samples)
    if sys.byteorder == "big":
        data.byteswap()
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(data.tobytes())


@pytest.fixture(scope="module")
def made(tmp_path_factory):
    """Fourteen seconds of noise at 48 kHz, and a source made of it: 100 ms later for its first seven seconds, 50 ms
    later after that. The delays the analysis would report: -100 ms, then -50 ms."""
    folder = tmp_path_factory.mktemp("stepping_verify")
    base = gpu_signals.noise("stepping verify", 14 * RATE)
    write_wav(folder / "source1.wav", base)
    write_wav(folder / "source2.wav", gpu_signals.shifted(base, 4800)[: 7 * RATE] + gpu_signals.shifted(base, 2400)[7 * RATE:])

    def cuts(name: str, t: float, before: float, after: float) -> str:
        (folder / name).write_text(json.dumps({"cuts": [{"src2_time_s": t, "delay_before_ms": before, "delay_after_ms": after}]}), encoding="utf-8")
        return str(folder / name)

    return folder, cuts


def texts(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


def test_verify_command(config, made, tmp_path):
    folder, cuts = made
    one, two = str(folder / "source1.wav"), str(folder / "source2.wav")
    # the cut where the delay changes, both delays right
    run = vsg(config, "stepping", "verify", cuts("right.json", 7.0, -100.0, -50.0), one, two)
    assert run.status == "ok", run.events
    event = run.one("stepping_verify")
    assert (event["checked"], event["cuts"], event["issues"], event["notes"], event["sample_rate"]) == (True, 1, [], [], RATE)
    said = texts(run)
    assert "[SteppingCorrection] Verifying each splice against Source 1 (decoding source1.wav)..." in said
    for line in ("  [Verify] Transition 1 @ 7.000s:", "    BEFORE edit (offset -100ms):", "      2.0s: lag=  +0.0ms conf= 100% ✓",
                 "      6.0s: lag=  +0.0ms conf= 100% ✓", "    AFTER edit (offset -50ms):", "      8.0s: lag=  +0.0ms conf= 100% ✓",
                 "      12.0s: lag=  +0.0ms conf= 100% ✓", "  [Verify] All transitions match Source 1 timeline ✓"):
        assert line in said, line

    # the delay after the cut 8 ms off: the three windows after it are 8 ms off, and that is said
    run = vsg(config, "stepping", "verify", cuts("off.json", 7.0, -100.0, -42.0), one, two)
    assert run.status == "ok", run.events
    event = run.one("stepping_verify")
    (issue,) = event["issues"]
    assert (issue["transition_index"], issue["src2_time_s"], issue["before_failures"], issue["after_failures"]) == (1, 7.0, 0, 3)
    # (a window 8 ms off shares all but 8 ms of its second with Source 1's: a match of 99 %)
    assert issue["details"] == ["AFTER 8.0s: lag -8ms (conf 99%)", "AFTER 10.0s: lag -8ms (conf 99%)", "AFTER 12.0s: lag -8ms (conf 99%)"]
    assert [(n["issue_type"], n["severity"]) for n in event["notes"]] == [("boundary_mismatch", "high")]
    said = texts(run)
    assert "      8.0s: lag=  -8.0ms conf=  99% ✗ -8ms" in said
    assert "  [Verify] ⚠ Transition 1 @ 7.000s: 0 BEFORE window(s) and 3 AFTER window(s) failed Source 1 match (see [Verify] log lines)" in said

    # what cannot be done
    run = vsg(config, "stepping", "verify", str(folder / "not there.json"), one, two)
    assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1
    run = vsg(config, "--tgt-track", "3", "stepping", "verify", cuts("right.json", 7.0, -100.0, -50.0), one, two)
    assert run.status == "failed" and len(run.log(AUDIO_UNREADABLE)) == 1
    for args in (["stepping", "verify"], ["stepping", "verify", "a", "b"], ["stepping", "verify", "a", "b", "c", "d"]):
        done = subprocess.run([str(VSG), "--config", str(config), *args], capture_output=True, text=True, timeout=60)
        assert done.returncode == 2, args


def test_a_source_at_another_rate_is_not_checked(config, made, tmp_path):
    folder, cuts = made
    low = tmp_path / "source2_44.wav"
    with wave.open(str(folder / "source2.wav"), "rb") as held:
        frames = held.readframes(held.getnframes())
    with wave.open(str(low), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(44100)
        out.writeframes(frames)
    run = vsg(config, "stepping", "verify", cuts("right.json", 7.0, -100.0, -50.0), str(folder / "source1.wav"), str(low))
    assert run.status == "ok", run.events
    event = run.one("stepping_verify")
    assert (event["checked"], event["sample_rate"], event["issues"]) == (False, 44100, [])
    assert "  [Verify] sample rate mismatch (44100 vs 48000) — skipping verification" in texts(run)
