"""Writes tests/data/stepping_verify.json: what the Python app's stepping
correction gives for its two checks against Source 1
(vsg_core/correction/stepping/verify_splices.py and the lines run.py writes
for its result; qa_check.py's verdict; audio_assembly.py's
assemble_check_track), for src/stepping/verify.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_stepping_verify.py

The audio is made as in gen_stepping_cuts.py: whole numbers, small enough
that every sum of products in a window is exact. That matters here: the
Python code takes a window's match through a Fourier transform (scipy),
which is right to about twelve digits, and the native code adds the products
up plainly, which for such audio is right to the last. So for each window
the script records two things: what the Python code gave (the lag, the
lines, the verdict: these must be the native code's), and the match worked
out exactly in whole numbers (which must be the native code's to the bit,
and which the Python code's figure is checked here to be within a part in
a thousand million of).

The cases:

  xcorr     one window against another (_xcorr_lag)
  verify    every cut of made stepped audio checked (verify_splice_points),
            and what run.py says of the result
  job       run.py's _run_splice_verification whole, at 48 kHz, with the
            decode replaced: the lines around the check
  assemble  the trial track made of an edit list (assemble_check_track),
            ffmpeg replaced by a stand-in that keeps what it was handed
  qa        the verdict on the trial track's windows (verify_correction,
            with the decode and the correlation replaced by made windows)

A float is written as the 16 hex digits of its 8 bytes.
"""

from __future__ import annotations

import hashlib
import json
import random
import sys
from pathlib import Path
from types import SimpleNamespace

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import gen_stepping_cuts as audio  # noqa: E402
import vsg_core.analysis.correlation as correlation  # noqa: E402
import vsg_core.analysis.correlation.dense_launcher as dense_launcher  # noqa: E402
from vsg_core.analysis.types import ChunkResult  # noqa: E402
from vsg_core.correction.stepping import audio_assembly, qa_check, verify_splices  # noqa: E402
from vsg_core.correction.stepping import run as stepping_run  # noqa: E402
from vsg_core.correction.stepping.types import AudioSegment, SplicePoint  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

OUT = ROOT / "tests" / "data" / "stepping_verify.json"
WORK = ROOT / "build" / "reference-work" / "stepping_verify"
bits = audio.bits
LOUD = 20000  # (16-bit audio: the sums of a second of it are exact)


def exact_match(w1: np.ndarray, w2: np.ndarray, sample_rate: int, radius_s: float = 0.05) -> tuple[float, float]:
    """The lag and the match of two windows of whole numbers, every sum exact (whole-number arithmetic)."""
    if len(w1) == 0 or len(w2) == 0:
        return 0.0, 0.0
    a, b = w1.astype(np.int64), w2.astype(np.int64)
    search = int(radius_s * sample_rate)
    corr = np.correlate(a, b, mode="full")
    center = len(b) - 1
    ss, se = max(0, center - search), min(len(corr), center + search)
    if ss >= se:
        return 0.0, 0.0
    peak = ss + int(np.argmax(np.abs(corr[ss:se])))
    e1, e2 = float(int(np.sum(a * a))), float(int(np.sum(b * b)))
    conf = abs(float(int(corr[peak]))) / (float(np.sqrt(e1 * e2)) + 1e-10) * 100.0
    return (peak - center) / sample_rate * 1000.0, conf


def close(a: float, b: float) -> bool:
    return abs(a - b) <= 1e-9 * max(1.0, abs(a), abs(b))


# ---------------------------------------------------------------- one window against another

def window(pieces: list, start: int = 0, count: int | None = None) -> dict:
    """A window: `count` samples of the made audio `pieces` from sample `start` on."""
    return {"base": pieces, "from": start, "count": sum(p[1] for p in pieces) - start if count is None else count}


def samples_of(w: dict) -> np.ndarray:
    return audio.signal(w["base"])[w["from"] : w["from"] + w["count"]]


def xcorr_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(one: dict, two: dict, sr=8000, note="random"):
        w1, w2 = samples_of(one), samples_of(two)
        lag, conf = verify_splices._xcorr_lag(w1.astype(np.float32), w2, sr)
        exact_lag, exact_conf = exact_match(w1, w2, sr)
        assert float(lag) == exact_lag and close(float(conf), exact_conf), (note, lag, conf, exact_lag, exact_conf)
        cases.append({"op": "xcorr", "note": note, "w1": one, "w2": two, "sr": sr, "out": [bits(exact_lag), bits(exact_conf)],
                      "python_conf": bits(float(conf))})

    def shifted(n: int, shift: int, seed: int, level=LOUD) -> tuple[dict, dict]:
        """Two windows of n samples of one stretch of noise, the second `shift` samples later in it."""
        base = [["noise", n + 2000, level, seed]]
        return window(base, 1000, n), window(base, 1000 + shift, n)

    for shift in (0, 1, -1, 5, -5, 40, -40, 399, -399, 400, -400, 401, 600):
        add(*shifted(8000, shift, 11),
            note="the same second of noise, one window shifted: the lag is the shift, while it is inside the 400 samples looked through")
    add(window([["noise", 8000, LOUD, 3]]), window([["noise", 8000, LOUD, 3]]), note="the same window: no lag, 100")
    add(window([["noise", 8000, LOUD, 3]]), window([["noise", 8000, LOUD, 4]]), note="two noises: some lag, a match of a few percent")
    add(window([["noise", 8000, LOUD, 3]]), window([["noise", 8000, 200, 3]]), note="one a hundredth as loud")
    add(window([["zero", 8000, 0, 0]]), window([["noise", 8000, LOUD, 3]]), note="nothing against noise: no match")
    add(window([["zero", 8000, 0, 0]]), window([["zero", 8000, 0, 0]]), note="nothing against nothing")
    add(window([]), window([]), note="no samples")
    add(window([["noise", 4800, LOUD, 5]]), window([["noise", 4800, LOUD, 5]]), sr=48000,
        note="a tenth of a second at 48 kHz: 2,400 lags either way of 4,800 samples")
    add(window([["noise", 300, LOUD, 5]]), window([["noise", 300, LOUD, 5]]), note="a window shorter than the reach")
    add(window([["noise", 1, LOUD, 5]]), window([["noise", 1, LOUD, 5]]), note="one sample")
    for _ in range(40):
        n = rng.choice([8000, 8000, 4000, 1500])
        add(*shifted(n, rng.randrange(-450, 450), rng.randrange(2, 9000), rng.choice([LOUD, 3000, 30])))
    return cases


# ---------------------------------------------------------------- every cut checked

def stepped(base: np.ndarray, parts: list[tuple[int, float]], sr: int) -> np.ndarray:
    """The source made of Source 1's audio: from each sample on (of the source), the delay in ms of that part.
    The source's sample t then holds Source 1's sample t + delay."""
    out = np.zeros(len(base), dtype=np.int32)
    for k, (start, delay_ms) in enumerate(parts):
        end = parts[k + 1][0] if k + 1 < len(parts) else len(base)
        shift = int(round(delay_ms / 1000.0 * sr))
        lo, hi = max(start, -shift), min(end, len(base) - shift)
        if hi > lo:
            out[lo:hi] = base[lo + shift : hi + shift]
    return out


def issues_out(issues: list) -> list:
    return [{"transition_index": i["transition_index"], "src2_time_s": bits(float(i["src2_time_s"])), "before_failures": i["before_failures"],
             "after_failures": i["after_failures"], "details": i["details"]} for i in issues]


def report(issues: list) -> dict:
    """What run.py writes and notes for the result (the lines of _run_splice_verification after the check)."""
    lines: list[str] = []
    notes = []
    if not issues:
        lines.append("  [Verify] All transitions match Source 1 timeline ✓")
    for issue in issues:
        before_n, after_n = issue["before_failures"], issue["after_failures"]
        severity = "high" if (before_n + after_n) >= 3 else "medium"
        message = (f"Transition {issue['transition_index']} @ {issue['src2_time_s']:.3f}s: {before_n} BEFORE window(s) and {after_n} AFTER window(s) "
                   f"failed Source 1 match (see [Verify] log lines)")
        lines.append(f"  [Verify] ⚠ {message}")
        lines += [f"    - {d}" for d in issue["details"]]
        notes.append(["boundary_mismatch", severity, message, int(issue["transition_index"]), bits(float(issue["src2_time_s"]))])
    return {"lines": lines, "notes": notes}


def verify_cases(rng: random.Random) -> list[dict]:
    cases = []
    sr = 8000

    def add(base_spec, parts, points, note="random", more=None):
        base = audio.signal(base_spec)
        source = stepped(base, parts, sr)
        made = [SplicePoint(ref_time_s=t + before / 1000.0, src2_time_s=t, delay_before_ms=before, delay_after_ms=after, correction_ms=after - before,
                            silence_zone=None) for t, before, after in points]
        lines: list[str] = []
        issues = verify_splices.verify_splice_points(base.astype(np.float32), source, sr, made, lines.append, **(more or {}))
        cases.append({"op": "verify", "note": note, "base": base_spec, "parts": [[start, bits(delay)] for start, delay in parts], "sr": sr,
                      "points": [[bits(t), bits(before), bits(after)] for t, before, after in points], "more": more or {},
                      "out": {"issues": issues_out(issues), "log": lines, "report": report(issues)}})

    noise = [["noise", 40 * sr, LOUD, 21]]
    step = [(0, -100.0), (20 * sr, -50.0)]  # (100 ms later up to 20 s, 50 ms later after)
    add(noise, step, [(20.0, -100.0, -50.0)], "the cut where the delay changes, both delays right: every window lines up")
    add(noise, step, [(20.0, -105.0, -50.0)], "the delay before 5 ms off: its three windows are 5 ms off")
    add(noise, step, [(20.0, -100.0, -45.0)], "the delay after 5 ms off")
    add(noise, step, [(20.0, -102.0, -52.0)], "both 2 ms off: inside the 3 ms that count as lined up")
    add(noise, step, [(20.0, -103.0, -53.0)], "both 3 ms off: not inside")
    add(noise, step, [(20.0, -97.125, -50.0)], "a delay between two samples")
    add(noise, step, [(20.0, -170.0, -50.0)], "70 ms off: past the 50 ms looked through, so no good match is found")
    add(noise, step, [(22.5, -100.0, -50.0)], "the cut 2.5 s late: the windows 1 and 3 s before it lie after the change")
    add(noise, step, [(17.5, -100.0, -50.0)], "the cut 2.5 s early: the window a second after it lies before the change")
    add(noise, step, [(20.0, -50.0, -100.0)], "the two delays the wrong way round: every window is 50 ms off, at the reach's edge")
    add(noise, step, [(3.0, -100.0, -100.0)], "a cut 3 s from the start: the window 5 s before it is not there")
    add(noise, step, [(0.5, -100.0, -100.0)], "half a second from the start: no window before it")
    add(noise, step, [(38.0, -50.0, -50.0)], "2 s from the end: only one window after it fits")
    add(noise, step, [(39.9, -50.0, -50.0)], "at the very end: none after it")
    add(noise, step, [(20.0, 900.0, -50.0)], "a delay before that puts Source 1's windows at their places plus 0.9 s")
    add(noise, step, [(2.0, -4000.0, -50.0)], "a delay that puts them before Source 1's start")
    add(noise, [(0, 0.0)], [(10.0, 0.0, 0.0), (20.0, 0.0, 0.0), (30.0, 0.0, 0.0)], "no step at all, three cuts: all line up")
    add(noise, [(0, -100.0), (12 * sr, -50.0), (26 * sr, 150.0)], [(12.0, -100.0, -50.0), (26.0, -50.0, 150.0)], "three parts, two cuts, both right")
    add(noise, [(0, -100.0), (12 * sr, -50.0), (26 * sr, 150.0)], [(12.0, -100.0, -50.0), (26.0, -50.0, 110.0), (33.0, 150.0, 150.0)],
        "three cuts, the second wrong after it")
    quiet = [["noise", 15 * sr, LOUD, 5], ["zero", 10 * sr, 0, 0], ["noise", 15 * sr, LOUD, 6]]
    add(quiet, [(0, 0.0)], [(20.0, 0.0, 0.0)], "ten seconds of nothing around the cut: the windows in it say nothing either way")
    add(quiet, [(0, 0.0)], [(16.5, 0.0, 0.0)], "sound before the cut, nothing after it")
    faint = [["noise", 20 * sr, LOUD, 5], ["noise", 20 * sr, 2, 6]]
    add(faint, [(0, 0.0), (20 * sr, 30.0)], [(20.0, 0.0, 30.0)], "a part two steps of loudness above nothing")
    add(noise, step, [(20.0, -105.0, -50.0)], "other limits: 5 ms off is inside 6", more={"lag_tolerance_ms": 6.0})
    add(noise, step, [(20.0, -100.0, -50.0)], "windows of half a second at 2 and 4 s", more={"check_offsets_s": (-4.0, -2.0, 2.0, 4.0), "window_s": 0.5})
    add(noise, step, [(20.0, -100.0, -50.0)], "a match must be over 99.9 %: a shifted window is not", more={"conf_threshold": 99.9})
    add(noise, step, [], "no cut")
    for _ in range(40):
        seed = rng.randrange(2, 9000)
        total = rng.randrange(25, 45)
        base_spec = [["noise", total * sr, rng.choice([LOUD, LOUD, 500]), seed]]
        if rng.random() < 0.25:
            base_spec = [["noise", 10 * sr, LOUD, seed], ["zero", rng.randrange(1, 4) * sr, 0, 0], ["noise", (total - 13) * sr, LOUD, seed + 1]]
            total = sum(p[1] for p in base_spec) // sr
        cut = rng.randrange(8, total - 8)
        before, after = float(rng.randrange(-300, 300)), float(rng.randrange(-300, 300))
        said_before = before + rng.choice([0.0, 0.0, 0.0, 1.0, -2.0, 4.0, -8.0, 30.0, 0.4])
        said_after = after + rng.choice([0.0, 0.0, 0.0, 1.0, -2.0, 4.0, -8.0, 30.0, 0.4])
        add(base_spec, [(0, before), (cut * sr, after)], [(cut + rng.choice([0.0, 0.0, 0.3, -0.6, 1.4, -2.2]), said_before, said_after)])
    return cases


# ---------------------------------------------------------------- the job's lines around the check

def job_cases() -> list[dict]:
    cases = []
    sr = 48000

    def add(base_spec, parts, points, src2_sr=sr, stream=0, decode_fails=False, note=""):
        base = audio.signal(base_spec)
        source = stepped(base, parts, sr)
        made = [SplicePoint(ref_time_s=t + before / 1000.0, src2_time_s=t, delay_before_ms=before, delay_after_ms=after, correction_ms=after - before,
                            silence_zone=None) for t, before, after in points]
        lines: list[str] = []
        ctx = SimpleNamespace(stepping_quality_issues=[])

        def fake_decode(*_a, **_k):
            if decode_fails:
                raise RuntimeError("ffmpeg decode failed for source1.mkv")
            return base.astype(np.float32)

        correlation.get_audio_stream_info = lambda *_a, **_k: (stream, None)
        correlation.decode_audio = fake_decode
        correlation.normalize_lang = lambda lang: lang
        stepping_run._run_splice_verification(ref_file_path="folder/source1.mkv", src2_pcm=source, src2_sr=src2_sr, splice_points=made,
                                              source_key="Source 2", settings=AppSettings(), runner=audio.Runner(None), tool_paths={}, ctx=ctx,
                                              log=lines.append)
        cases.append({"op": "job", "note": note, "base": base_spec, "parts": [[start, bits(delay)] for start, delay in parts], "sr": sr,
                      "src2_sr": src2_sr, "has_stream": stream is not None, "decode_fails": decode_fails,
                      "points": [[bits(t), bits(before), bits(after)] for t, before, after in points],
                      "out": {"log": lines, "notes": [[q["issue_type"], q["severity"], q["message"], q["details"]["segment_index"],
                                                       bits(float(q["details"]["expected_silence_at"]))] for q in ctx.stepping_quality_issues]}})

    noise = [["noise", 14 * sr, LOUD, 31]]
    step = [(0, -100.0), (7 * sr, -50.0)]
    add(noise, step, [(7.0, -100.0, -50.0)], note="a second of 48 kHz audio a window, as in a job: every window lines up")
    add(noise, step, [(7.0, -110.0, -42.0)], note="both delays off: six windows fail, a grave note")
    add(noise, step, [(7.0, -100.0, -42.0)], note="one side off, and only two of its windows fit the file: a lesser note")
    add(noise, step, [(7.0, -100.0, -50.0)], src2_sr=44100, note="the source's audio at another rate: not checked, and said")
    add(noise, step, [(7.0, -100.0, -50.0)], stream=None, note="Source 1 has no audio stream")
    add(noise, step, [(7.0, -100.0, -50.0)], decode_fails=True, note="Source 1 does not decode")
    return cases


# ---------------------------------------------------------------- the trial track

class Encoder:
    """Stands in for the tool runner when the trial track is encoded: keeps the arguments and the samples handed over."""

    def __init__(self, works: bool) -> None:
        self.works = works
        self.cmd: list | None = None
        self.data: bytes | None = None

    def run(self, cmd, tool_paths, is_binary=False, input_data=None):
        self.cmd, self.data = list(cmd), input_data
        return b"" if self.works else None


def assemble_cases(rng: random.Random) -> list[dict]:
    cases = []
    WORK.mkdir(parents=True, exist_ok=True)

    def add(edl: list[tuple[float, float]], pcm_spec, sr=8000, works=True, note="random"):
        pcm = audio.signal(pcm_spec)
        encoder = Encoder(works)
        lines: list[str] = []
        segments = [AudioSegment(start_s=t, end_s=t, delay_ms=int(round(d)), delay_raw=d) for t, d in edl]
        ok = audio_assembly.assemble_check_track(edl=segments, pcm=pcm, channels=1, channel_layout="mono", sample_rate=sr, output_path=WORK / "qa_Source_2.flac",
                                                 runner=encoder, tool_paths={}, log=lines.append)
        handed = None if encoder.data is None else np.frombuffer(encoder.data, dtype=np.int32)
        cases.append({"op": "assemble", "note": note, "edl": [[bits(t), bits(d)] for t, d in edl], "pcm": pcm_spec, "sr": sr, "encode_works": works,
                      "out": {"ok": bool(ok), "log": lines, "command": encoder.cmd, "samples": None if handed is None else len(handed),
                              "sha256": None if handed is None else hashlib.sha256(handed.tobytes()).hexdigest()}})

    track = [["noise", 30 * 8000, LOUD, 41]]
    add([(0.0, -100.0), (10.0, -50.0), (20.0, 150.0)], track, note="a cut at the start, then silence put in twice")
    add([(0.0, 100.0), (10.0, 20.0)], track, note="silence at the start, then a cut")
    add([(0.0, 0.0)], track, note="one piece: the track as it is")
    add([(0.0, -100.0), (10.0, -50.0)], track, works=False, note="the encoder fails")
    add([], track, note="an empty list: no edits, said as an error")
    add([(0.0, 500.0), (10.0, -9600.0), (20.0, 0.0)], track, note="a cut longer than its piece: said as an error")
    add([(0.0, -100.0), (10.0, -50.0)], [["noise", 5 * 8000, LOUD, 41]], note="the track ends before the second piece")
    add([(0.0, -100.0), (10.0, -50.0)], [["noise", 30 * 48000, LOUD, 42]], sr=48000, note="at 48 kHz")
    for _ in range(12):
        t, delay, edl = 0.0, rng.uniform(-300.0, 300.0), []
        for _ in range(rng.randrange(1, 5)):
            edl.append((t, delay))
            t += rng.uniform(2.0, 8.0)
            delay += rng.choice([rng.uniform(-200.0, 200.0), 5.0, 83.4])
        add(edl, [["noise", rng.randrange(5, 30) * 8000, LOUD, rng.randrange(2, 900)]])
    return cases


def qa_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(delays: list, accepted: list, base=0, threshold=85.0, need=90.0, skip=False, note="random"):
        results = [ChunkResult(delay_ms=int(d), raw_delay_ms=float(d), match_pct=95.0 if ok else 3.0, start_s=5.0 + 2.0 * i, accepted=ok)
                   for i, (d, ok) in enumerate(zip(delays, accepted))]
        seen = {}

        def fake_dense(ref_pcm, tgt_pcm, sr, settings, **more):
            seen.update(more)
            return results

        correlation.get_audio_stream_info = lambda *_a, **_k: (0, None)
        correlation.decode_audio = lambda *_a, **_k: np.zeros(48000, dtype=np.float32)
        correlation.normalize_lang = lambda lang: lang
        dense_launcher.run_dense_correlation_subprocess = fake_dense
        lines: list[str] = []
        settings = AppSettings().model_copy(update={"stepping_qa_threshold": threshold, "stepping_qa_min_accepted_pct": need, "filtering_method": "None",
                                                    "correlation_run_in_subprocess": True})
        passed, meta = qa_check.verify_correction(corrected_path=str(WORK / "qa_Source_2.flac"), ref_file_path="source1.mkv", base_delay_ms=base,
                                                  settings=settings, runner=audio.Runner(None), tool_paths={}, log=lines.append, temp_dir=WORK,
                                                  skip_mode=skip)
        assert seen["min_match"] == threshold and (seen["start_pct"], seen["end_pct"]) == (5.0, 95.0) and not seen["multi_corr"] and not seen["use_source_separated"]
        assert lines[:2] == ["  [QA] Running dense correlation on corrected audio...", "  [QA] Running dense correlation in subprocess (GPU isolation)..."]
        cases.append({"op": "qa", "note": note, "delays": [int(d) for d in delays], "accepted": [bool(a) for a in accepted], "base": base, "need": bits(need),
                      "skip": skip, "out": {"passed": bool(passed), "reason": meta.get("reason", ""), "log": lines[2:],
                                            "median": bits(float(meta["median_delay"])) if passed else (bits(float(meta["median"])) if "median" in meta else None),
                                            "std": bits(float(meta["std_dev"])) if "std_dev" in meta else None,
                                            "count": meta.get("accepted_count", meta.get("count"))}})

    def all_good(n: int, delay=0) -> tuple[list, list]:
        return [delay] * n, [True] * n

    add(*all_good(700), note="every window at 0: passes")
    add([0] * 700, [True] * 630 + [False] * 70, note="exactly nine in ten match")
    add([0] * 700, [True] * 629 + [False] * 71, note="one fewer")
    add([0] * 700, [True] * 350 + [False] * 350, need=50.0, note="half are enough when half are asked for")
    add([0] * 12, [True] * 10 + [False] * 2, note="a short file: ten windows are the least whatever the share")
    add([0] * 12, [True] * 9 + [False] * 3, note="nine are not")
    add([0] * 10, [True] * 9 + [False] * 1, note="ten windows in all, nine match: nine tenths, and still under the ten that are the least")
    add([0] * 11, [True] * 10 + [False] * 1, note="eleven in all, ten match: enough")
    add([0] * 10, [True] * 10, need=50.0, note="half asked for of ten windows: all ten match, enough")
    add([0] * 12, [True] * 9 + [False] * 3, need=50.0, note="half asked for of twelve: nine match, under the ten that are the least")
    add([0] * 5, [True] * 5, note="five windows in all")
    add([], [], note="no windows at all")
    add([0] * 700, [False] * 700, note="none matches")
    add(*all_good(700, 20), note="every window 20 ms off: still inside")
    add(*all_good(700, 21), note="21 ms off: not")
    add(*all_good(700, -20), note="-20 ms")
    add(*all_good(700, -21), note="-21 ms")
    add([0] * 350 + [41] * 350, [True] * 700, note="half at 0 and half at 41 ms: the median is 20.5")
    add([0] * 350 + [40] * 350, [True] * 700, note="half at 40 ms: the median is 20, the spread 20")
    add([0] * 350 + [30] * 350, [True] * 700, note="half at 30 ms: the spread is exactly 15")
    add([0] * 349 + [30] * 351, [True] * 700, note="a window more at 30 ms: the median is 30")
    add([0] * 350 + [31] * 350, [True] * 700, note="half at 31 ms: a spread of 15.5, too unsteady")
    add([0] * 690 + [300] * 10, [True] * 700, note="ten windows far off among 700: the spread is over the limit")
    add([0] * 698 + [300] * 2, [True] * 700, note="two far off: under it")
    add([1506] * 300 + [0] * 400, [True] * 700, note="a correction that did nothing: the first part still 1.5 s off")
    add(*all_good(700, 100), base=100, note="held against a delay of 100 ms")
    add(*all_good(700, 60), skip=True, note="a trial of a correction with pieces left out: 100 ms and a spread of 500 are allowed")
    add([0] * 350 + [400] * 350, [True] * 700, skip=True, note="such a trial 200 ms off in the middle")
    add([0] * 500 + [150] * 200, [True] * 700, skip=True, note="such a trial with a third 150 ms off")
    for _ in range(40):
        n = rng.choice([0, 8, 15, 120, 700])
        centre = rng.choice([0, 0, 0, 12, -19, 22, 100])
        delays = [centre + rng.choice([0, 0, 0, 0, 1, -1, rng.randrange(-40, 40)]) for _ in range(n)]
        accepted = [rng.random() < rng.choice([1.0, 0.95, 0.9, 0.5]) for _ in range(n)]
        add(delays, accepted, need=rng.choice([90.0, 90.0, 60.0, 99.5]), skip=rng.random() < 0.2)
    return cases


def main() -> None:
    rng = random.Random(20261209)
    real = (correlation.get_audio_stream_info, correlation.decode_audio, correlation.normalize_lang, dense_launcher.run_dense_correlation_subprocess)
    cases = [*xcorr_cases(rng), *verify_cases(rng), *job_cases(), *assemble_cases(rng), *qa_cases(rng)]
    correlation.get_audio_stream_info, correlation.decode_audio, correlation.normalize_lang, dense_launcher.run_dense_correlation_subprocess = real
    counts: dict[str, int] = {}
    for case in cases:
        counts[case["op"]] = counts.get(case["op"], 0) + 1
    OUT.write_text(json.dumps({"python": sys.version.split()[0], "numpy": np.__version__, "cases": cases}, ensure_ascii=False) + "\n", encoding="utf-8")
    lines = [line for c in cases if c["op"] in ("verify", "job") for line in c["out"]["log"]]
    marks = {key: sum(key in line for line in lines) for key in ("% ✓", "% ✗", "~ low conf", "All transitions match", "[Verify] ⚠", "sample rate mismatch")}
    reasons: dict[str, int] = {}
    for c in cases:
        if c["op"] == "qa":
            reasons[c["out"]["reason"] or "passed"] = reasons.get(c["out"]["reason"] or "passed", 0) + 1
    print(f"{OUT.relative_to(ROOT)}: {len(cases)} cases {counts}; {OUT.stat().st_size} bytes\n  window marks: {marks}\n  the verdicts: {reasons}")


if __name__ == "__main__":
    main()
