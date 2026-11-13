"""Writes tests/data/audio_samples.json: what the Python app's exact sample
arithmetic and edit plan give (vsg_core/audio_processing/samples.py, types.py
and the tag text of finisher.py), for src/audio/samples.h and edit_plan.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audio_samples.py

Whole numbers are written as they are. A float is written as the 16 hex digits
of its 8 bytes, so the exact value travels, not a decimal rendering of it.
An input Python refuses is recorded with the text of its error.
"""

from __future__ import annotations

import json
import random
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.audio_processing.finisher import delay_tags, edit_tags, format_edit_plan  # noqa: E402
from vsg_core.audio_processing.samples import (  # noqa: E402
    NS_PER_S,
    bake_delay,
    end_cap_samples,
    expected_output_samples,
    ms_to_ns,
    ns_to_samples,
    plan_for_delay,
    trimmed_end_samples,
)
from vsg_core.audio_processing.types import EditPlan, Silence, SourceFormat, Take  # noqa: E402
from vsg_core.audio_processing.verify import ExpectedOutput  # noqa: E402

RATES = [8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000, 768000]
ODD_RATES = [1, 2, 3, 7, 999, 44099, 48001, 999_999_999, 1_000_000_000, 1_000_000_001, 2_000_000_000]
HOUR_NS = 3600 * NS_PER_S


def bits(x: float) -> str:
    return struct.pack(">d", x).hex()


def attempt(make):
    try:
        return make()
    except ValueError as error:
        return {"error": str(error)}


def ops_json(ops) -> list:
    return [["S", op.samples] if isinstance(op, Silence) else ["T", op.start, op.end] for op in ops]


def ops_from(listed) -> tuple:
    return tuple(Silence(o[1]) if o[0] == "S" else Take(o[1], o[2]) for o in listed)


def half_points(rate: int, limit: int) -> list[int]:
    """Times (ns) that fall exactly half way between two samples at rate."""
    found = []
    k = 0
    while len(found) < limit and k < 200_000:
        top = (2 * k + 1) * NS_PER_S
        if top % (2 * rate) == 0:
            found.append(top // (2 * rate))
        k += 1
    return found


def time_cases(rng: random.Random) -> list[dict]:
    cases = []

    # ms -> ns: what the analysis reports, exact halves of a nanosecond, both
    # signs, values past the point where a float holds every whole number.
    ms_values = [0.0, -0.0, 1.0, -1.0, -10.834789, 10.834789, 0.0000005, 0.0000015, 0.0000025, -0.0000005,
                 -0.0000015, 1001.0, -1001.5, 41.708333, 0.001, 1e-9, -1e-9, 2.5e-6, 3.5e-6, 123456789.123456,
                 5e-7, 4.9999999e-7, 5.0000001e-7, 9007199254.740993, 1e12, -1e12, 9.2e12, -9.2e12, 86_400_000.0]
    ms_values += [round(rng.uniform(-20000, 20000), 6) for _ in range(150)]
    ms_values += [rng.uniform(-3_600_000, 3_600_000) for _ in range(100)]
    ms_values += [(rng.randint(-5_000_000, 5_000_000) + 0.5) / 1_000_000 for _ in range(150)]
    ms_values += [(rng.randint(-50, 50) + 0.5) / 1_000_000 for _ in range(60)]
    for ms in ms_values:
        cases.append({"op": "ms_to_ns", "ms": bits(ms), "out": ms_to_ns(ms)})

    # ns -> samples: zero, one nanosecond either side of every exact half,
    # both signs, long times (the product passes 64 bits), odd rates.
    pairs = []
    for rate in RATES + ODD_RATES:
        times = [0, 1, -1, 2, NS_PER_S, -NS_PER_S, NS_PER_S - 1, NS_PER_S + 1, HOUR_NS, 13 * HOUR_NS + 7,
                 2**62, -(2**62), 2**63 - 1, -(2**63) + 1, NS_PER_S // rate, NS_PER_S // rate + 1]
        for half in half_points(rate, 6):
            times += [half, -half, half - 1, half + 1, -half - 1, -half + 1]
        times += [rng.randint(-10 * HOUR_NS, 10 * HOUR_NS) for _ in range(12)]
        times += [rng.randint(-50_000_000, 50_000_000) for _ in range(12)]
        # the native count of samples is 64 bits: leave out what would not fit
        pairs += [(ns, rate) for ns in times if abs(ns) * rate // NS_PER_S < 2**62]
    for ns, rate in pairs:
        cases.append({"op": "ns_to_samples", "ns": ns, "rate": rate, "out": ns_to_samples(ns, rate)})
        bake = bake_delay(ns, rate)
        cases.append({"op": "bake", "ns": ns, "rate": rate,
                      "out": {"samples": bake.samples, "silence_added": bake.silence_added,
                              "trimmed_start": bake.trimmed_start, "residual_ns": bits(bake.residual_ns)}})
    for ns, rate in pairs[::3] + [(0, 48000), (-1, 48000), (-(2**62), 44100)]:
        cases.append({"op": "end_cap", "ns": ns, "rate": rate, "out": attempt(lambda: end_cap_samples(ns, rate))})
    return cases


def good_plan(rng: random.Random) -> tuple[list, int | None]:
    """A plan the Python app accepts: ascending takes with silences between."""
    ops = []
    position = rng.choice([0, 0, 0, rng.randint(0, 5000), rng.randint(0, 10**9)])
    pieces = rng.randint(1, 6)
    for index in range(pieces):
        if rng.random() < 0.5:
            ops.append(["S", rng.choice([1, 2, 520, 2400, rng.randint(1, 10**6)])])
        if rng.random() < 0.85 or not ops:
            start = position + rng.choice([0, 0, 1, rng.randint(0, 10**6)])
            if index == pieces - 1 and rng.random() < 0.7:
                ops.append(["T", start, None])
            else:
                end = start + rng.choice([1, 2, 48000, rng.randint(1, 10**7)])
                ops.append(["T", start, end])
                position = end
    if rng.random() < 0.3 and ops[-1][0] == "T" and ops[-1][2] is None:
        ops.append(["S", rng.randint(1, 5000)])  # silence after the open take: accepted
    cap = rng.choice([None, None, 1, 960000, rng.randint(1, 10**8)])
    return ops, cap


def plan_cases(rng: random.Random) -> list[dict]:
    listed: list[tuple[list, int | None]] = [
        ([], None), ([], 5),
        ([["T", 0, None]], None), ([["T", 0, None]], 0), ([["T", 0, None]], -1), ([["T", 0, None]], 1),
        ([["S", 520], ["T", 0, 48000], ["S", 2400], ["T", 48000, None]], 960000),
        ([["S", 0], ["T", 0, None]], None), ([["S", -3], ["T", 0, None]], None),
        ([["S", 5]], None), ([["S", 5], ["S", 7]], 3),
        ([["T", 0, None], ["T", 5, None]], None), ([["T", 0, None], ["T", 5, 9]], None),
        ([["T", 0, None], ["S", 5]], None), ([["T", 0, None], ["S", 0]], None),
        ([["T", 0, None], ["S", 5], ["T", 9, None]], None),
        ([["T", 10, 20], ["T", 19, 30]], None), ([["T", 10, 20], ["T", 20, 30]], None),
        ([["T", 10, 20], ["T", 5, None]], None), ([["T", -5, None]], None), ([["T", -5, 0]], None),
        ([["T", 5, 5]], None), ([["T", 5, 4]], None), ([["T", 0, 0]], None), ([["T", 0, 1]], None),
        ([["T", 7, 3], ["S", 0]], 0), ([["S", 0], ["T", 7, 3]], 0), ([["T", 7, 9], ["T", 2, 1]], None),
        ([["T", 2**60, None]], 2**60), ([["S", 2**60], ["T", 0, 2**60]], None),
    ]
    for _ in range(260):
        listed.append(good_plan(rng))
    # Good plans with one or two things broken, so every refusal is reached
    # from many places and the order of the checks shows.
    for _ in range(220):
        ops, cap = good_plan(rng)
        for _ in range(rng.randint(1, 2)):
            kind = rng.randrange(6)
            spot = rng.randrange(len(ops))
            if kind == 0:
                ops.insert(spot, ["S", rng.choice([0, -1, -2400])])
            elif kind == 1 and ops[spot][0] == "T":
                ops[spot] = ["T", ops[spot][1], ops[spot][1] - rng.choice([0, 1, 500])]
            elif kind == 2:
                ops.insert(spot, ["T", rng.randint(0, 100), None])
            elif kind == 3:
                ops.append(["T", rng.randint(0, 2000), rng.choice([None, rng.randint(1, 10**7)])])
            elif kind == 4:
                cap = rng.choice([0, -1, -960000])
            else:
                rng.shuffle(ops)
        listed.append((ops, cap))

    cases = []
    for ops, cap in listed:
        plan = attempt(lambda: EditPlan(ops=ops_from(ops), max_output_samples=cap))
        if isinstance(plan, dict):
            cases.append({"op": "plan", "ops": ops, "cap": cap, "out": plan})
            continue
        cases.append({"op": "plan", "ops": ops, "cap": cap,
                      "out": {"text": format_edit_plan(plan), "silence": plan.silence_samples}})
        ends = [o[2] for o in ops if o[0] == "T" and o[2] is not None] + [o[1] for o in ops if o[0] == "T"]
        sources = {0, 1, 48000, 10**9, rng.randint(0, 10**7)}
        sources |= {e + d for e in ends for d in (-1, 0, 1) if e + d >= 0}
        for source in sorted(sources)[:14]:
            cases.append({"op": "output", "ops": ops, "cap": cap, "source": source,
                          "out": {"expected": expected_output_samples(plan, source),
                                  "trimmed_end": trimmed_end_samples(plan, source)}})
        source = rng.choice(sorted(sources))
        ms = rng.choice([0.0, -0.0, -10.834789, 1001.0, 0.0000005, 0.0000015, 1e300, -1e-300, float("inf"),
                         float("-inf"), float("nan"), round(rng.uniform(-9000, 9000), 6), rng.uniform(-9000, 9000)])
        codec = rng.choice(["truehd", "dts", "pcm_s24le", "flac", "", "DTS-HD MA", "日本語"])
        expected = ExpectedOutput(source_samples=source, output_samples=0, sha256="")
        cases.append({"op": "edit_tags", "ms": bits(ms), "ops": ops, "cap": cap, "codec": codec, "source": source,
                      "out": edit_tags(ms, plan, codec)(expected)})
    return cases


def delay_plan_cases(rng: random.Random) -> list[dict]:
    cases = []
    delays = [0, 1, -1, 10416, 10417, -10416, -10417, 31250, -31250, 1_001_000_000, -1_001_000_000, HOUR_NS, -HOUR_NS]
    delays += [ms_to_ns(round(rng.uniform(-5000, 5000), 6)) for _ in range(80)]
    for ns in delays:
        rate = rng.choice(RATES)
        bake = bake_delay(ns, rate)
        for cap in [None, rng.choice([0, -5, 1, 960000, rng.randint(1, 10**8)])]:
            plan = attempt(lambda: plan_for_delay(bake, cap))
            cases.append({"op": "plan_for_delay", "ns": ns, "rate": rate, "cap": cap,
                          "out": plan if isinstance(plan, dict) else {"text": format_edit_plan(plan)}})
        # The tags of a plain delay: with the plan made from this delay, and
        # with one made from another (refused when the silence differs).
        source = rng.randint(0, 10**7)
        ms = ns / 1_000_000
        expected = ExpectedOutput(source_samples=source, output_samples=0, sha256="")
        other = bake_delay(rng.choice([ns, -ns, ns + 1_000_000, 0, 5_000_000]), rate)
        for made_from in (bake, other):
            plan = plan_for_delay(made_from, None)
            tags = attempt(lambda: delay_tags(ms, bake, plan, "ac3")(expected))
            cases.append({"op": "delay_tags", "ms": bits(ms), "ns": ns, "rate": rate, "ops": ops_json(plan.ops),
                          "cap": None, "codec": "ac3", "source": source, "out": tags})
    return cases


def format_cases() -> list[dict]:
    cases = []
    sample_fmts = ["", "s16", "s16p", "s32", "s32p", "s64", "flt", "fltp", "dbl", "dblp", "u8", "FLT", "xflt", "fl"]
    for sample_fmt in sample_fmts:
        for depth in [0, 8, 16, 17, 20, 24, 25, 32, 64]:
            fmt = SourceFormat(codec_name="x", sample_rate=48000, channels=2, channel_layout=None, bits=depth,
                               sample_fmt=sample_fmt)
            cases.append({"op": "format", "bits": depth, "sample_fmt": sample_fmt,
                          "out": {"is_float": fmt.is_float, "requantized": fmt.requantized, "out_bits": fmt.out_bits,
                                  "flac_sample_fmt": fmt.flac_sample_fmt}})
    return cases


def command_cases() -> list[dict]:
    """What `vsg audio-delay <ms> <rate> [<video end ns>]` must report: the
    delay as typed, through every function in turn."""
    rng = random.Random(29)
    typed = [("-10.834789", 48000, None), ("1001", 44100, 1_420_000_000_000), ("0", 48000, None),
             ("31.25e-3", 48000, None), ("-0.03125", 48000, 10417), ("0.0000005", 96000, None), ("-0.0000015", 192000, None),
             ("3600000.123456", 48000, 5_400_000_000_000), ("-3600000.123456", 44100, None), ("1e-7", 8000, None)]
    typed += [(repr(round(rng.uniform(-9000, 9000), 6)), rng.choice(RATES), rng.choice([None, rng.randint(1, 10**13)]))
              for _ in range(20)]
    cases = []
    for text, rate, video_end in typed:
        ms = float(text)
        bake = bake_delay(ms_to_ns(ms), rate)
        cap = None if video_end is None else end_cap_samples(video_end, rate)
        cases.append({"ms": text, "rate": rate, "video_end": video_end,
                      "out": {"delay_ms": bits(ms), "delay_ns": bake.delay_ns, "rate": rate, "samples": bake.samples,
                              "silence_added": bake.silence_added, "trimmed_start": bake.trimmed_start,
                              "residual_ns": bits(bake.residual_ns), "video_end_ns": video_end,
                              "max_output_samples": cap, "plan": format_edit_plan(plan_for_delay(bake, cap))}})
    return cases


def main() -> None:
    rng = random.Random(11)
    cases = time_cases(rng) + plan_cases(rng) + delay_plan_cases(rng) + format_cases()
    lines = ",\n".join(json.dumps(c, ensure_ascii=True) for c in cases)
    out = ROOT / "tests" / "data" / "audio_samples.json"
    out.write_text('{"generated_by": "tests/reference/gen_audio_samples.py", "cases": [\n' + lines + "\n],\n"
                   '"command_cases": [\n' + ",\n".join(json.dumps(c) for c in command_cases()) + "\n]}\n",
                   encoding="utf-8")
    print(f"{len(cases)} cases -> tests/data/audio_samples.json")


if __name__ == "__main__":
    main()
