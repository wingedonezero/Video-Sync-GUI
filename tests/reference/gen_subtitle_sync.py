"""Reference for src/subtitles/sync, duration_audit and the writers' rounding
with a frame grid: the Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_subtitle_sync.py

Writes tests/data/subtitle_sync.json. The native code is run on the same
cases by `vsg-unit subtitle-sync`, which prints every float as its 8 bytes in
hex; the test compares them with the floats here bit for bit.

  delay        apply_delay_to_events: one delay, or an exact frame shift
  frame_shift  build_frame_shift: when a frame shift is made, and which
  time_based   the time-based sync mode, both ways
  save         a track written as ASS and as SRT with a frame grid
  clamp        lines that end after the video: counted, cut, dropped
"""

import json
import math
import random
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.subtitles.data import SubtitleData, SubtitleEvent  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_clock import FrameClock  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_table import FrameShift, FrameTable  # noqa: E402
from vsg_core.subtitles.operations.duration_audit import audit_subtitle_duration, clamp_events_to_video_end  # noqa: E402
from vsg_core.subtitles.parsers.ass_parser import parse_ass_file  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.time_based import TimeBasedSync  # noqa: E402
from vsg_core.subtitles.sync_utils import apply_delay_to_events, build_frame_shift  # noqa: E402
from vsg_core.subtitles.writers.ass_writer import write_ass_file  # noqa: E402
from vsg_core.subtitles.writers.srt_writer import write_srt_file  # noqa: E402

RNG = random.Random(20261115)
TMP = ROOT / "build" / "gen-subtitle-sync-tmp"


def bits(x) -> float:
    """A float of an answer, as it is (the native side prints its 8 bytes)."""
    x = float(x)
    assert math.isfinite(x)
    return x


def cfr(num: int, den: int, n: int, start: float = 0.0) -> list[float]:
    return [start + (2 * i * 1000 * den + num) // (2 * num) for i in range(n)]


def fine(num: int, den: int, n: int) -> list[float]:
    return [float(f"{i * 1000 * den / num:.2f}") for i in range(n)]


FILM = cfr(24000, 1001, 240)
TIMELINES = {
    "film": FILM, "film_start_83": cfr(24000, 1001, 240, 83.0), "film_fine": fine(24000, 1001, 240), "ntsc": cfr(30000, 1001, 240),
    "film_hole": [t for i, t in enumerate(FILM) if i != 100], "film_late_last": FILM[:-1] + [FILM[-1] + 300.0],
    "creep": [float(round(i * 1000 / 23.98)) for i in range(240)], "short": cfr(24000, 1001, 30),
}


def table_of(name: str) -> FrameTable:
    return FrameTable.from_timestamps(TIMELINES[name], "ffms2 index")


def grid_of(spec):
    if spec is None:
        return None
    return FrameClock(*spec["clock"]) if "clock" in spec else table_of(spec["table"])


class Runner:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def _log_message(self, message: str) -> None:
        self.lines.append(message)


def lines_around(times: list[float], rng: random.Random, count: int) -> list[list]:
    """Lines whose times sit on frames, just off them and between them: [start, end, is a comment]."""
    out = []
    for i in range(count):
        a = rng.choice(times) + rng.choice([0.0, 0.0, 0.0, 0.4, -0.4, 0.5, 1.0, -1.0, 13.3, rng.uniform(-20, 20)])
        b = rng.choice([t for t in times if t >= a] or times) + rng.choice([0.0, 0.0, 0.0, 0.49, -0.5, 20.9, rng.uniform(0, 3000)])
        out.append([a, b, i % 9 == 4])
    out += [[times[0] - 500.0, times[0], False], [times[-1], times[-1] + 2000.0, False], [0.0, 0.0, False], [-10.0, 5.0, True]]
    return out


def events_of(lines: list[list]) -> list[SubtitleEvent]:
    return [SubtitleEvent(start_ms=a, end_ms=b, text=f"line {i}", is_comment=c) for i, (a, b, c) in enumerate(lines)]


def after(events: list[SubtitleEvent]) -> list:
    """Each line's times, and what sync recorded on it."""
    return [[bits(e.start_ms), bits(e.end_ms), None if e.sync is None else [bits(e.sync.original_start_ms), bits(e.sync.original_end_ms),
                                                                               bits(e.sync.start_adjustment_ms), bits(e.sync.end_adjustment_ms),
                                                                               e.sync.snapped_to_frame, e.sync.target_frame_start, e.sync.target_frame_end]]
            for e in events]


# ---- delay ----

def delay_cases() -> list[dict]:
    cases = []
    rng = random.Random("delay")
    for delay in (0.0, 1001.0, -1001.0, 41.708333333333336, -0.5, 2502.5, 1e-9, -83.4):
        for snapped in (False, True):
            lines = lines_around(FILM, rng, 30)
            data = SubtitleData(events=events_of(lines))
            count = apply_delay_to_events(data, delay, snapped)
            cases.append({"op": "delay", "lines": lines, "delay": delay, "snapped": snapped, "shift": None, "out": {"count": count, "events": after(data.events)}})
    shifts = [("film", {"table": "film"}, 0, None, False), ("film", {"table": "film_start_83"}, 2, None, False), ("film_start_83", {"table": "film"}, -2, None, False),
              ("film", {"table": "film"}, 24, None, False), ("film_fine", {"table": "film"}, 1, None, False), ("film", {"table": "film_fine"}, -3, None, False),
              ("film", {"table": "film_late_last"}, 0, 239, False), ("film", {"table": "film"}, 5, 100, False), ("film", {"table": "film"}, 5, 0, False),
              ("creep", {"table": "film"}, 0, None, True), ("film", {"table": "creep"}, 1, None, True), ("creep", {"table": "film"}, 3, 200, True),
              ("film", {"clock": [24000, 1001]}, 3, None, False), ("ntsc", {"table": "film"}, 0, None, False), ("short", {"table": "film"}, 100, None, False),
              ("film", {"table": "short"}, 0, None, False), ("film", {"table": "short"}, -230, None, True)]
    for source, target_spec, frames, source_end, per_frame in shifts:
        for delay, snapped in ((frames * 1001 / 24, False), (frames * 41.7 + 0.3, True)):
            lines = lines_around(TIMELINES[source], rng, 40)
            data = SubtitleData(events=events_of(lines))
            shift = FrameShift(source=table_of(source), target=grid_of(target_spec), frames=frames, source_end=source_end, per_frame=per_frame)
            count = apply_delay_to_events(data, delay, snapped, frame_shift=shift)
            cases.append({"op": "delay", "lines": lines, "delay": delay, "snapped": snapped,
                          "shift": {"source": {"table": source}, "target": target_spec, "frames": frames, "source_end": source_end, "per_frame": per_frame},
                          "out": {"count": count, "events": after(data.events)}})
    # the formula's own shift
    for num, den, frames in ((24000, 1001, 2), (30000, 1001, -1)):
        clock = FrameClock(num, den)
        lines = lines_around([float(clock.frame_ms(n)) for n in range(200)], rng, 40)
        data = SubtitleData(events=events_of(lines))
        count = apply_delay_to_events(data, frames * 1000 * den / num, frame_shift=FrameShift(source=clock, target=clock, frames=frames))
        cases.append({"op": "delay", "lines": lines, "delay": frames * 1000 * den / num, "snapped": False,
                      "shift": {"source": {"clock": [num, den]}, "target": {"clock": [num, den]}, "frames": frames, "source_end": None, "per_frame": False},
                      "out": {"count": count, "events": after(data.events)}})
    cases.append({"op": "delay", "lines": [], "delay": 5.0, "snapped": False, "shift": None, "out": {"count": 0, "events": []}})
    return cases


# ---- frame_shift ----

def frame_shift_case(source, target_spec, clock, details: dict, global_shift: float, fallback: bool) -> dict:
    """source: a timeline's name, or None when the source's frame times cannot be read.
    details: the matcher's fields under the Python app's names, "windows" as [[first source frame, count], ...]."""
    python_details = {k: v for k, v in details.items() if k != "windows"}
    if "windows" in details:
        python_details["per_position_results"] = [{"src_start": a, "total": b} for a, b in details["windows"]]
    loaded = []

    def load_source():
        loaded.append(1)
        return None if source is None else table_of(source)

    log: list[str] = []
    warnings: list[str] = []
    target = grid_of(target_spec)
    shift = build_frame_shift(load_source, target, None if clock is None else FrameClock(*clock), python_details, global_shift, log.append, warnings.append,
                              fallback=fallback)
    native = {k: v for k, v in details.items() if k != "windows"}
    if details.get("windows"):
        native["compared_source_end"] = max(a + b for a, b in details["windows"])
    out = None
    if shift is not None:
        out = ["clock" if isinstance(shift.source, FrameClock) else "table", "clock" if isinstance(shift.target, FrameClock) else "table", shift.frames,
               shift.source_end, shift.per_frame, shift.coverage]
    return {"op": "frame_shift", "source": source, "target": target_spec, "clock": clock, "details": native, "global_shift": global_shift, "fallback": fallback,
            "out": {"shift": out, "log": log, "warnings": warnings, "source_read": len(loaded)}}


def frame_shift_cases() -> list[dict]:
    matched = {"reason": "sliding-matched", "index_consensus_frames": 0, "pts_delta_frames": 0, "frame_offset": 0}
    film, clock = {"table": "film"}, [24000, 1001]
    cases = []
    # the conditions before any frame times are read
    for details in ({}, {"reason": "correlation-fallback", "frame_offset": 2}, matched):
        for global_shift in (0.0, 500.0, -0.25):
            for fallback in (False, True):
                cases.append(frame_shift_case("film", film, clock, details, global_shift, fallback))
    # Source 1's real times not there: the formula, or nothing
    for target_spec in (None, {"clock": clock}):
        for target_clock in (None, clock, [30000, 1001]):
            for details in (matched, {**matched, "frame_offset": 3}, {**matched, "frame_offset": -2, "pts_delta_frames": 1},
                            {"reason": "sliding-matched", "index_consensus_frames": 1}, {**matched, "pts_delta_frames": -2}):
                cases.append(frame_shift_case("film", target_spec, target_clock, details, 0.0, False))
    # the source's real times not there
    for target_clock in (None, clock):
        for details in (matched, {**matched, "frame_offset": 5}, {**matched, "pts_delta_frames": 2}, {"reason": "sliding-matched", "index_consensus_frames": 0}):
            cases.append(frame_shift_case(None, film, target_clock, details, 0.0, False))
    # both there: the match decides
    for source, target, details in (
        ("film", "film", matched), ("film", "film", {**matched, "index_consensus_frames": 3}), ("film", "film_start_83", {**matched, "pts_delta_frames": 2}),
        ("film", "film", {**matched, "index_consensus_frames": 500}), ("film_hole", "film", matched), ("film", "ntsc", matched),
        ("film", "film_late_last", {**matched, "windows": [[0, 100]]}), ("film", "film_late_last", {**matched, "windows": [[0, 240]]}),
        ("film", "film_late_last", matched), ("film", "film", {**matched, "video_offset_ms": 0.0}), ("film", "film", {**matched, "video_offset_ms": 30.0}),
        ("creep", "film", matched), ("creep", "film", {**matched, "source_fps": 23.976, "target_fps": 23.976}),
        ("film", "creep", {**matched, "index_consensus_frames": 2, "source_fps": 23.976, "target_fps": 23.976}),
        ("creep", "film", {**matched, "source_fps": 23.976, "target_fps": 24.0}), ("film", "film", {"reason": "sliding-matched"}),
        ("short", "film", {**matched, "index_consensus_frames": 100}), ("film", "short", {**matched, "index_consensus_frames": -239}),
    ):
        for target_clock in (None, clock):
            cases.append(frame_shift_case(source, {"table": target}, target_clock, details, 0.0, False))
    return cases


# ---- time_based ----

def time_based_cases() -> list[dict]:
    cases = []
    rng = random.Random("time-based")
    for delay in (0.0, 1001.0, -250.5, 41.708333333333336, 0.04, -0.05, 123456.789, -0.0):
        for raw in (False, True):
            for count in (0, 1, 25):
                lines = lines_around(FILM, rng, count)[:count] if count else []
                data = SubtitleData(events=events_of(lines))
                runner = Runner()
                result = TimeBasedSync().apply(data, delay, 0.0, runner=runner, settings=AppSettings(time_based_use_raw_values=raw))
                (record,) = data.operations
                cases.append({"op": "time_based", "lines": lines, "delay": delay, "raw": raw,
                              "out": {"result": [result.success, result.operation, result.events_affected, result.styles_affected, result.summary,
                                                 [[k, v] for k, v in result.details.items()], result.error],
                                      "record": [record.operation, [[k, v] for k, v in record.parameters.items()], record.events_affected, record.styles_affected,
                                                 record.summary],
                                      "log": runner.lines, "events": after(data.events)}})
    return cases


# ---- save ----

ASS = """[Script Info]
Title: sync reference
ScriptType: v4.00+
PlayResX: 1920
PlayResY: 1080

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
"""


def save_cases() -> list[dict]:
    TMP.mkdir(parents=True, exist_ok=True)
    cases = []
    rng = random.Random("save")
    specs = [{"table": name} for name in ("film", "film_start_83", "film_fine", "ntsc", "film_hole", "creep")] + [{"clock": [24000, 1001]}, {"clock": [25, 1]}, None]
    for spec in specs:
        grid = grid_of(spec)
        frame_times = TIMELINES[spec["table"]] if spec and "table" in spec else [float(FrameClock(24000, 1001).frame_ms(n)) for n in range(240)]
        for count in (40, 0):
            lines = lines_around(frame_times, rng, count)[:count] if count else []
            if count:
                lines += [[-25.0, 30.0, False], [5.0, 5.0, False], [359999995.0, 360000004.9, False], [100.5, 99.5, False]]
            text = ASS + "".join(f"{'Comment' if c else 'Dialogue'}: 0,0:00:00.00,0:00:00.00,Default,,0,0,0,,line {i} {{\\i1}}x{{\\i0}}\n" for i, (_, _, c) in enumerate(lines))
            path = TMP / "in.ass"
            path.write_bytes(text.encode("utf-8"))
            out = {}
            for mode in ("floor", "round", "ceil"):
                for kind, write in (("ass", write_ass_file), ("srt", write_srt_file)):
                    data = parse_ass_file(path)
                    for event, (a, b, _) in zip(data.events, lines):
                        event.start_ms, event.end_ms = a, b
                    written = TMP / f"out.{kind}"
                    stats = write(data, written, rounding=mode, clock=grid)
                    out[f"{kind}:{mode}"] = [written.read_bytes().hex(),
                                             None if stats is None else [stats.total_events, stats.total_timing_points, stats.starts_adjusted, stats.ends_adjusted,
                                                                         stats.ends_coordinated, stats.durations_preserved, stats.durations_changed,
                                                                         stats.points_identical_to_floor, stats.points_different_from_floor,
                                                                         stats.events_with_adjustments]]
            cases.append({"op": "save", "ass": text.encode("utf-8").hex(), "times": [[a, b] for a, b, _ in lines], "grid": spec, "out": out})
    return cases


# ---- clamp ----

def clamp_cases() -> list[dict]:
    cases = []
    rng = random.Random("clamp")
    texts = ["short", "x" * 40, "y" * 41, "two\\Nlines here", "a\nb", "é" * 45, "ends with a backslash at forty.........\\N and more", "{\\an8}sign", "",
             "\\\\N double", "tab\tand \\n small n"]
    for duration in (1420461.0, 1420461.7, 1420460.0, 1420469.99, 5.0, 9.99, 10.0, 0.0, -15.5, -10.0, 1e9):
        lines = []
        for i in range(30):
            start = duration + rng.choice([-5000.0, -100.0, -10.0, -9.99, -0.5, 0.0, 0.5, 10.0, 3000.0, rng.uniform(-8000, 200)])
            end = start + rng.choice([0.0, 5.0, 41.7, 42.0, 42.01, 2000.0, 9000.0, rng.uniform(0, 6000)])
            lines.append([start, end, i % 7 == 5, rng.choice(texts)])
        lines += [[duration - 3.0, duration + 100.0, False, "starts in the last sliver"], [duration - 10.0, duration + 41.9, False, "ends 41.9 past"],
                  [duration - 10.0, duration + 42.0, False, "ends 42 past"], [duration - 10.0, duration + 42.5, False, "ends 42.5 past"],
                  [duration, duration + 1.0, True, "a comment at the end"], [duration, duration, False, "no length, at the very end"],
                  [duration - 500.0, duration, False, "ends exactly at the end"], [duration - 500.0, duration + 0.001, False, "ends a hair past the end"]]
        for subset in (lines, lines[:0], [line for line in lines if line[2]], lines[:6]):
            before = [SubtitleEvent(start_ms=a, end_ms=b, text=t, is_comment=c) for a, b, c, t in subset]
            plain = audit_subtitle_duration(before, duration, "Track 3")
            unknown = audit_subtitle_duration(before, None, "Track 3")
            events = [SubtitleEvent(start_ms=a, end_ms=b, text=t, is_comment=c) for a, b, c, t in subset]
            result = clamp_events_to_video_end(events, duration)
            clamped = audit_subtitle_duration(events, duration, "ASS (jpn)", result)

            def audit(a) -> list:
                return [a.track_label, None if a.video_duration_ms is None else bits(a.video_duration_ms), a.events_total, a.events_overflow,
                        a.events_start_past_video, bits(a.max_end_ms), bits(a.overflow_ms), a.clamp_applied, a.events_clamped, a.events_dropped, a.has_overflow]

            cases.append({"op": "clamp", "lines": subset, "duration": duration,
                          "out": {"audit": audit(plain), "audit_unknown": audit(unknown),
                                  "clamp": [bits(result.video_duration_ms), result.clamp_target_ms, result.events_clamped, result.events_dropped, result.touched,
                                            [[x.event_index, x.action, bits(x.start_ms), bits(x.end_ms), None if x.new_end_ms is None else bits(x.new_end_ms),
                                              x.text_preview] for x in result.actions]],
                                  "events": [[bits(e.start_ms), bits(e.end_ms), e.is_comment, e.text] for e in events], "audit_after": audit(clamped)}})
    return cases


def main() -> None:
    cases = delay_cases() + frame_shift_cases() + time_based_cases() + save_cases() + clamp_cases()
    out = ROOT / "tests" / "data" / "subtitle_sync.json"
    out.write_text(json.dumps({"made_with": "the Python app's sync_utils, time_based, duration_audit, ass_writer and srt_writer", "timelines": TIMELINES,
                               "cases": cases}, ensure_ascii=True, separators=(",", ":")) + "\n", encoding="utf-8")
    print(len(cases), dict(Counter(c["op"] for c in cases)), out.stat().st_size, "bytes")
    shifts = [c for c in cases if c["op"] == "frame_shift"]
    print("shifts made", Counter(None if c["out"]["shift"] is None else tuple(c["out"]["shift"][:2]) for c in shifts), "warnings", sum(bool(c["out"]["warnings"]) for c in shifts),
          "source read", Counter(c["out"]["source_read"] for c in shifts))
    print("snapped", sum(1 for c in cases if c["op"] == "delay" and c["shift"] for e in c["out"]["events"] if e[2] and e[2][2] != c["delay"]))
    clamps = [c for c in cases if c["op"] == "clamp"]
    print("clamped", sum(c["out"]["clamp"][2] for c in clamps), "dropped", sum(c["out"]["clamp"][3] for c in clamps))


if __name__ == "__main__":
    main()
