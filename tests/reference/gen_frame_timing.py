"""Reference for src/subtitles/frame_grid and surgical_rounding (where a
video's frames are in time, which frame a subtitle time shows on, exact
moves by whole frames, rounding that keeps a time on its frame): the Python
app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_frame_timing.py

Writes tests/data/frame_timing.json. The native code is run on the same
cases by `vsg-unit frame-timing`, which prints every float as its 8 bytes in
hex; the test compares them with the floats here bit for bit.

The file holds each timeline once, by name ("timelines"), and for each the
times asked about ("queries"); the cases name them.

The grids are made here from rules a real file follows (a constant rate
kept in whole milliseconds, soft telecine, a start that is not 0, holes, a
last frame stamped late, a clock that creeps), not read from files: reading
a file's frame times is checked against the Python app on real videos
(tests/test_frame_index.py and the notes in docs/plans/native-rewrite.md).
"""

import json
import math
import os
import random
import statistics
import struct
import sys
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.subtitles import frame_grids  # noqa: E402
from vsg_core.subtitles.data import SubtitleEvent  # noqa: E402
from vsg_core.subtitles.frame_utils import video_reader  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_clock import FrameClock  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_table import (  # noqa: E402
    FrameShift, FrameTable, check_timeline, frame_at, parse_timecodes_v2)
from vsg_core.subtitles.frame_utils.surgical_rounding import (  # noqa: E402
    surgical_round_batch, surgical_round_event, surgical_round_single)

RNG = random.Random(20261114)
RATES = [(24000, 1001), (30000, 1001), (25, 1), (24, 1), (60000, 1001), (2997, 100), (23976, 1000), (48000, 1001), (120, 1), (1, 1), (1000, 1)]


def bits(x) -> float:
    """A float of an answer, as it is (the name is what the native side prints it as)."""
    x = float(x)
    assert math.isfinite(x)
    return x


# ---- the timelines ----

def cfr(num: int, den: int, n: int, start: float = 0.0) -> list[float]:
    """A constant rate as a Matroska file keeps it: whole milliseconds, a half rounded up."""
    return [start + (2 * i * 1000 * den + num) // (2 * num) for i in range(n)]


def cfr_cut(num: int, den: int, n: int) -> list[float]:
    """The same with every time cut to the millisecond (some muxers)."""
    return [float(i * 1000 * den // num) for i in range(n)]


def fine(num: int, den: int, n: int, start: float = 0.0) -> list[float]:
    """Times to a hundredth of a millisecond, as ffms2 gives them for MP4 or M2TS."""
    return [float(f"{start + i * 1000 * den / num:.2f}") for i in range(n)]


def telecine(n: int) -> list[float]:
    """Soft telecine: film frames shown for 3 and 2 fields in turn of 60000/1001."""
    times, fields = [], 0
    for i in range(n):
        times.append(float((2 * fields * 1001 * 1000 + 60000) // (2 * 60000)))
        fields += 3 if i % 2 == 0 else 2
    return times


def without(times: list[float], *holes: int) -> list[float]:
    return [t for i, t in enumerate(times) if i not in holes]


def timelines() -> list[tuple[str, list[float]]]:
    film = cfr(24000, 1001, 240)
    ntsc = cfr(30000, 1001, 240)
    # a file stamped by a clock a little off the rate it declares (23.98 for 24000/1001): the times creep
    creep = [float(round(i * 1000 / 23.98)) for i in range(240)]
    creep_long = [float(round(i * 1000 / 23.98)) for i in range(3100)]
    out = [
        ("film", film), ("ntsc", ntsc), ("pal", cfr(25, 1, 120)), ("film_long", cfr(24000, 1001, 3100)),
        ("film_cut", cfr_cut(24000, 1001, 240)), ("film_fine", fine(24000, 1001, 240)), ("ntsc_fine", fine(30000, 1001, 200)),
        ("film_fine_start", fine(24000, 1001, 200, 83.42)), ("film_start_83", cfr(24000, 1001, 240, 83.0)), ("film_start_66", cfr(24000, 1001, 240, 66.0)),
        ("telecine", telecine(300)), ("film_hole", without(film, 100)), ("film_holes", without(film, 30, 31, 32, 150)),
        ("film_first_missing", without(film, 0)), ("film_late_last", film[:-1] + [film[-1] + 300.0]), ("film_late_last_small", film[:-1] + [film[-1] + 20.0]),
        ("creep", creep), ("creep_long", creep_long), ("creep_1200", creep_long[:1200]), ("film_1200", cfr(24000, 1001, 1200)),
        ("creep_hole", without(creep, 120)), ("film_jump_5", film[:120] + [t + 5.0 for t in film[120:]]),
        ("film_jump_2", film[:120] + [t + 2.0 for t in film[120:]]), ("fps_2997_100", cfr(2997, 100, 240)), ("sixty", cfr(60000, 1001, 300)),
        ("two", [0.0, 42.0]), ("three", [0.0, 42.0, 83.0]), ("three_odd", [10.0, 20.5, 1000.25]), ("negative_start", [-84.0, -42.0, 0.0, 42.0, 83.0]),
        ("unsorted", [83.0, 0.0, 125.0, 42.0, 167.0]), ("mixed_lengths", [0.0, 33.0, 67.0, 100.0, 150.0, 183.0, 217.0, 250.0, 300.0, 333.0, 367.0]),
        ("all_different", [0.0, 10.0, 30.0, 60.0, 100.0, 150.0, 210.0]), ("half_ms", [i * 41.5 for i in range(60)]),
        ("vfr", sorted({float(int(t)) for t in (RNG.uniform(0, 20000) for _ in range(300))})),
    ]
    # times that are no frame list
    out += [("empty", []), ("one", [5.0]), ("duplicate", [0.0, 42.0, 42.0, 83.0]), ("duplicate_first", [0.0, 0.0, 42.0]),
            ("duplicate_unsorted", [83.0, 0.0, 42.0, 83.0, 125.0])]
    return out


TIMELINES = dict(timelines())
QUERIES: dict[str, list[float]] = {}


def queries(times: list[float], rng: random.Random) -> list[float]:
    """Times around the frames: on them, half a millisecond and a hundredth off, cut and rounded, between, outside."""
    if not times:
        return [0.0, 41.7]
    ordered = sorted(times)
    picked = ordered[:10] + ordered[-3:] + rng.sample(ordered, min(12, len(ordered)))
    out = []
    for t in picked:
        out += [t, t - 0.5, t + 0.5, t - 0.01, t + 0.01, float(math.floor(t)), float(math.floor(t + 0.5)), t + 0.49, t - 1.0, t + 1.0]
    out += [ordered[0] - 1000.0, ordered[0] - 0.001, ordered[-1] + 0.001, ordered[-1] + 5000.0, 0.0, -0.0, 0.5, 1.5, 2.5, -0.5, -1.5]
    if len(ordered) > 1:  # where frames would be if the timeline went on at either end: no frame is there
        head, tail = ordered[1] - ordered[0], ordered[-1] - ordered[-2]
        out += [ordered[-1] + tail, ordered[-1] + 2 * tail, ordered[0] - head, ordered[0] - 2 * head]
    out += [rng.uniform(ordered[0] - 50, ordered[-1] + 50) for _ in range(25)]
    out += [float(round(rng.uniform(ordered[0], ordered[-1]))) + 0.5 for _ in range(6)]
    return out


def table_of(name: str) -> FrameTable:
    return FrameTable.from_timestamps(TIMELINES[name], "ffms2 index")


def grid_of(spec):
    return FrameClock(*spec["clock"]) if "clock" in spec else table_of(spec["table"])


def queries_of(name: str) -> list[float]:
    """The times asked about for a timeline, or for a clock ("24000/1001"): made once, kept in the file by name."""
    if name not in QUERIES:
        if name in TIMELINES:
            times = TIMELINES[name]
        else:
            num, den = (int(part) for part in name.split("/"))
            times = [float(FrameClock(num, den).frame_ms(n)) for n in range(80)]
        QUERIES[name] = queries(times, random.Random(name))
    return QUERIES[name]


def note(n) -> list:
    return [n.severity, n.message, n.label]


def notes_for(table: FrameTable, clock: FrameClock | None) -> list:
    """The notes of frame_grids.source1_frame_table, through that function itself."""
    class Ctx:  # what the function reads of a job
        frame_tables = {"v": table}
        frame_grid_checked: set = set()
        frame_grid_notes: list = []
    ctx = Ctx()
    ctx.frame_grid_checked, ctx.frame_grid_notes = set(), []
    logged: list[str] = []
    frame_grids.source1_frame_table(ctx, Path("v"), clock, logged.append)
    return [note(n) for n in ctx.frame_grid_notes]


# ---- the cases ----

def clock_case(num: int, den: int) -> dict:
    clock = FrameClock(num, den)
    ns = list(range(0, 50)) + [-1, -2, -13, 999, 1000, 34525, 10 ** 6, 10 ** 9, 12345678901]
    frame_times = [clock.frame_ms(n) for n in range(0, 40)]
    times = []
    for t in frame_times:
        times += [float(t), t - 0.5, t + 0.5, t - 0.001, t + 0.001, t + 0.49, t + 0.51]
    times += [0.0, -0.0, 0.4, -1.0, -41.7, -42.0, -100.5, 1e7 + 0.5, 123456.789, 5e9, 0.5, 1.5, 2.5, 3.5]
    times += [RNG.uniform(-200, 100000) for _ in range(40)]
    return {"op": "clock", "clock": [num, den], "ns": ns, "times": times,
            "out": {"frame_ms": [clock.frame_ms(n) for n in ns], "frame_of": [clock.frame_of(t) for t in times],
                    "on_frame": [clock.is_on_frame(t) for t in times], "duration": bits(clock.frame_duration_ms), "label": clock.label}}


def table_case(name: str, times: list[float]) -> dict:
    case = {"op": "table", "name": name}
    try:
        table = FrameTable.from_timestamps(times, "ffms2 index")
    except ValueError as error:
        case["out"] = {"fails": str(error)}
        return case
    ask = queries_of(name)
    ns = [-3, -2, -1, 0, 1, 2, table.num_frames - 2, table.num_frames - 1, table.num_frames, table.num_frames + 1, table.num_frames + 7]
    timeline = check_timeline(table)
    case["ns"] = ns
    case["out"] = {
        "times": [bits(t) for t in table.times_ms], "nominal": bits(table.nominal_frame_ms), "label": table.label,
        "frame_of": [table.frame_of(t) for t in ask], "frame_ms": [bits(table.frame_ms(n)) for n in ns],
        "frame_at": [frame_at(table, t) for t in ask],
        "timeline": [bits(timeline.first_frame_ms), bits(timeline.regular_max_ms), [[g.frame, bits(g.before_ms), bits(g.after_ms), bits(g.jump_ms)] for g in timeline.gaps]],
        "notes": {"none": notes_for(table, None), "24000/1001": notes_for(table, FrameClock(24000, 1001)), "30000/1001": notes_for(table, FrameClock(30000, 1001)),
                  "2997/100": notes_for(table, FrameClock(2997, 100))},
    }
    return case


def frame_at_clock_case(num: int, den: int) -> dict:
    clock = FrameClock(num, den)
    times = queries_of(f"{num}/{den}")
    return {"op": "frame_at", "grid": {"clock": [num, den]}, "ask": f"{num}/{den}", "out": [frame_at(clock, t) for t in times]}


def shift_case(source_spec: dict, target_spec: dict, ask: str, frames: int, source_end, per_frame: bool, delays: list[float]) -> dict:
    """Every time of the query set `ask`, each with one of the four delays in turn."""
    shift = FrameShift(source=grid_of(source_spec), target=grid_of(target_spec), frames=frames, source_end=source_end, per_frame=per_frame)
    return {"op": "shift", "source": source_spec, "target": target_spec, "frames": frames, "source_end": source_end, "per_frame": per_frame, "ask": ask,
            "delays": delays,
            "out": {"shifted": [bits(shift.shifted_ms(t, delays[i % 4])) for i, t in enumerate(queries_of(ask))], "coverage": shift.coverage}}


def shift_cases() -> list[dict]:
    pairs = [("film", "film"), ("film", "film_start_83"), ("film_start_66", "film"), ("film", "film_cut"), ("film_fine", "film"), ("film", "film_fine"),
             ("film_fine", "film_fine_start"), ("ntsc", "telecine"), ("telecine", "telecine"), ("film_hole", "film"), ("film", "film_late_last"),
             ("creep", "film"), ("film", "creep"), ("three", "two"), ("half_ms", "film")]
    cases = []
    for source_name, target_name in pairs:
        rng = random.Random(source_name + target_name)
        frames_in_source = len(TIMELINES[source_name])
        for frames in (0, 1, -1, 2, -3, 5, 24, -240, 500):
            for source_end in (None, 0, 100, frames_in_source, frames_in_source + 5):
                for per_frame in (False, True):
                    if rng.random() < 0.85:  # (a sample of the combinations; every value of each is met many times)
                        continue
                    cases.append(shift_case({"table": source_name}, {"table": target_name}, source_name, frames, source_end, per_frame,
                                            [frames * 1001 / 24, 0.0, -100.5, 1001.0]))
    # the formula's own move (source and target the same clock), and a clock on one side
    for num, den in ((24000, 1001), (30000, 1001), (25, 1)):
        clock = {"clock": [num, den]}
        for frames, source_end, per_frame in ((0, None, False), (3, None, False), (-2, None, True), (7, 40, False), (-500, None, False), (2, 10, True)):
            for source_spec, target_spec in ((clock, clock), (clock, {"table": "film"}), ({"table": "film"}, clock)):
                cases.append(shift_case(source_spec, target_spec, f"{num}/{den}", frames, source_end, per_frame, [41.7 * frames] * 4))
    return cases


def single(r) -> list:
    return [r.centisecond_ms, r.rounded_ms, r.was_adjusted, r.target_frame, r.floor_frame, r.method]


def event(r) -> list:
    return [single(r.start), single(r.end), r.duration_preserved, r.coordination_applied]


def surgical_cases() -> list[dict]:
    specs = [{"clock": [24000, 1001]}, {"clock": [30000, 1001]}, {"clock": [25, 1]}, {"clock": [60000, 1001]}]
    specs += [{"table": name} for name in ("film", "ntsc", "film_start_83", "film_fine", "telecine", "film_hole", "film_late_last", "creep", "half_ms",
                                                      "sixty", "three_odd", "vfr")]
    cases = []
    for spec in specs:
        grid = grid_of(spec)
        rng = random.Random(json.dumps(spec))
        frame_times = [float(grid.frame_ms(n)) for n in range(0, 200 if "clock" in spec else grid.num_frames)]
        times = []
        for t in rng.sample(frame_times, min(40, len(frame_times))):
            times += [t, t + 0.4, t - 0.4, t + rng.uniform(-12, 12), t + 5.0, t - 5.0, t + 9.99, t - 9.99, t + 0.5, t + 10.0]
        times += [0.0, -0.0, 0.5, 9.99, 10.0, 10.01, -5.0, -10.0, -0.01, frame_times[-1] + 500.0, 1e6 + 0.5]
        for precision in (10, 1):
            pairs = [[times[i], times[i] + rng.choice([0.0, 41.7, 2002.0, 1668.33, 500.0, -30.0, 3.3])] for i in range(0, len(times), 2)]
            pairs += [[a, b] for a in rng.sample(frame_times, min(25, len(frame_times))) for b in [a + rng.uniform(100, 5000)]]
            events = [SubtitleEvent(start_ms=a, end_ms=b, text="x", is_comment=(i % 7 == 3)) for i, (a, b) in enumerate(pairs)]
            results, stats = surgical_round_batch(events, grid, precision)
            cases.append({"op": "surgical", "grid": spec, "precision": precision, "times": times, "events": [[a, b, e.is_comment] for (a, b), e in zip(pairs, events)],
                          "out": {"single": [single(surgical_round_single(t, grid, precision)) for t in times],
                                  "event": [event(surgical_round_event(a, b, grid, precision)) for a, b in pairs],
                                  "batch": [[index, event(r)] for index, r in results.items()],
                                  "stats": [stats.total_events, stats.total_timing_points, stats.starts_adjusted, stats.ends_adjusted, stats.ends_coordinated,
                                            stats.durations_preserved, stats.durations_changed, stats.points_identical_to_floor,
                                            stats.points_different_from_floor, stats.events_with_adjustments]}})
    return cases


def match_case(source_name: str, target_name: str, details: dict, allow_tail: bool, allow_creep: bool) -> dict:
    """details holds the matcher's fields under the Python app's names; the
    compared windows are given as "windows": [[first source frame, count], ...]."""
    source, target = table_of(source_name), table_of(target_name)
    python_details = {k: v for k, v in details.items() if k != "windows"}
    if "windows" in details:
        python_details["per_position_results"] = [{"src_start": a, "total": b} for a, b in details["windows"]]
    logged: list[str] = []
    match = frame_grids.matched_frame_range(source, target, python_details, logged.append, allow_tail=allow_tail, allow_creep=allow_creep)
    native = {k: v for k, v in details.items() if k != "windows"}
    if details.get("windows"):
        native["compared_source_end"] = max(a + b for a, b in details["windows"])
    return {"op": "match", "source": source_name, "target": target_name, "details": native, "allow_tail": allow_tail, "allow_creep": allow_creep,
            "out": {"match": None if match is None else [match.frames, match.source_end, bits(match.creep_ms)], "log": logged}}


def match_cases() -> list[dict]:
    film, start83, hole, late, late_small, creep, ntsc, fine_film = ("film", "film_start_83", "film_hole", "film_late_last", "film_late_last_small", "creep",
                                                                     "ntsc", "film_fine")
    matched = {"reason": "sliding-matched", "index_consensus_frames": 0, "pts_delta_frames": 0}
    cases = []

    def add(source, target, details, tails=(False, True), creeps=(False, True)):
        for allow_tail in tails:
            for allow_creep in creeps:
                cases.append(match_case(source, target, details, allow_tail, allow_creep))

    add(film, film, {"reason": "correlation-fallback", "index_consensus_frames": 0})
    add(film, film, {})
    add(film, film, {"reason": "sliding-matched"})
    add(film, film, {"reason": "sliding-matched", "pts_delta_frames": 2})
    for r in (0, 1, -1, 5, -7, 24, 238, 239, 240, -238, -239, -240, 1000):
        add(film, film, {**matched, "index_consensus_frames": r})
        add(film, start83, {**matched, "index_consensus_frames": r, "pts_delta_frames": 2})
        add(film, film, {**matched, "index_consensus_frames": r, "video_offset_ms": r * 1001 / 24})
        add(film, film, {**matched, "index_consensus_frames": r, "video_offset_ms": r * 1001 / 24 + 20.0})
        add(film, film, {**matched, "index_consensus_frames": r, "video_offset_ms": r * 1001 / 24 + 21.0})
        add(film, film, {**matched, "index_consensus_frames": r, "video_offset_ms": r * 1001 / 24 - 20.86})
    for delta in (-3, 1, 4):
        add(film, film, {**matched, "index_consensus_frames": 2, "pts_delta_frames": delta, "video_offset_ms": 83})
    # a hole on either side, another rate, finer times
    for windows in (None, [], [[0, 50]], [[0, 50], [60, 30]], [[0, 50], [80, 40]], [[150, 60]]):
        details = dict(matched) if windows is None else {**matched, "windows": windows}
        add(hole, film, details)
        add(film, hole, details)
        add(film, ntsc, details)
        add(fine_film, film, details)
        add(film, fine_film, {**details, "index_consensus_frames": 3})
    # a last frame stamped late: the break comes after every compared picture, or does not
    for target in (late, late_small):
        for windows in ([[0, 100]], [[0, 239]], [[0, 240]], [[200, 39]], [[200, 40]], [[230, 20]], []):
            add(film, target, {**matched, "windows": windows})
            add(target, film, {**matched, "windows": windows, "video_offset_ms": 0.0})
            add(film, target, {**matched, "index_consensus_frames": 1, "windows": windows})
    # the same pictures on a clock that creeps
    for fps in ({}, {"source_fps": 23.976, "target_fps": 23.976}, {"source_fps": 23.976, "target_fps": 23.976023976023978}, {"source_fps": 23.976},
                {"target_fps": 23.976}, {"source_fps": 24, "target_fps": 24.0}):
        for r in (0, 2, -1):
            add(creep, film, {**matched, "index_consensus_frames": r, **fps})
            add(film, creep, {**matched, "index_consensus_frames": r, **fps, "video_offset_ms": r * 41.7})
            add(creep, film, {**matched, "index_consensus_frames": r, **fps, "windows": [[0, 30]]})
    same_rate = {"source_fps": 23.976, "target_fps": 23.976}
    add("creep_long", "film_long", {**matched, **same_rate})  # the creep passes half a frame
    add("creep_1200", "film_1200", {**matched, **same_rate})
    add("creep_1200", "film_1200", {**matched, **same_rate, "video_offset_ms": 0.0})
    add("creep_1200", "film_1200", {**matched, **same_rate, "video_offset_ms": 40.0})
    add("creep_hole", film, {**matched, **same_rate})  # creep and a hole
    # times that step by more than whole milliseconds allow between two neighbours, though by less than half a frame in all: no creep
    for jumped in ("film_jump_5", "film_jump_2"):
        add(jumped, film, {**matched, **same_rate})
        add(film, jumped, {**matched, **same_rate})
        add(jumped, film, {**matched, **same_rate, "windows": [[0, 100]]})
    add("two", "three", matched)
    add("two", "three", {**matched, "index_consensus_frames": 1})
    add("two", "three", {**matched, "index_consensus_frames": 2})
    return cases


def timecodes_cases() -> list[dict]:
    texts = ["# timecode format v2\n0.00\n41.71\n83.42\n", "# timecode format v2\n", "", "0\n42\n", "# Timecode Format V2 made by x\n0\n42\n",
             "  # timecode format v2  \r\n 0.00 \r\n\r\n# a note\r\n42\r\n", "# timecode format v1\n0\n", "# timecode format v2\n0\nx\n",
             "# timecode format v2\n1e3\n-5\n+7.5\n.5\n5.\ninf\nnan\n", "# timecode format v2\n1_0\n", "# timecode format v2\n0,5\n",
             "# timecode format v2\n٤٢\n", "# timecode format v2\x0c12\x1c13 14\n", "﻿# timecode format v2\n0\n", "# timecode format v2\n0x10\n",
             "# timecode format v2\n 1 2\n", "#timecode format v2\n0\n", "# TIMECODE FORMAT V2\n0\n\n\n"]
    cases = []
    for text in texts:
        try:
            out = [struct.pack(">d", t).hex() if math.isfinite(t) else repr(t) for t in parse_timecodes_v2(text)]  # (a file can say "inf")
        except ValueError:
            out = {"fails": True}
        cases.append({"op": "timecodes", "text": text.encode("utf-8").hex(), "out": out})
    return cases


def clock_text_cases() -> dict:
    values = [0.0, 0.4, 999.9, 1000.0, 59999.0, 60000.0, 3599999.0, 3600000.0, 3725670.5, 86400000.0, 360000000.0, -0.5, -1.0, -999.0, -1000.0, -3600001.0, 1e12]
    values += [RNG.uniform(-5e6, 5e7) for _ in range(30)]
    return {"op": "format_clock", "values": values, "out": [frame_grids.format_clock(v) for v in values]}


def index_name_cases() -> list[dict]:
    """The index file's name. The file's size and time and the full path the
    Python app asks the system for are given here, so the answer does not
    depend on the machine the reference is made on."""
    tmp = ROOT / "build" / "gen-frame-timing-tmp"
    tmp.mkdir(parents=True, exist_ok=True)
    cases = []
    for path, full in [("/videos/Show (2024)/01.mkv", None), ("/videos/Show (2024)/S01E01 - Name.v2.final.mkv", None), ("Source 2/1.mkv", None),
                       ("./a/b/../c/ep.mkv", None), ("ep.mkv", "/work/dir/ep.mkv"), ("./ep.mkv", "/work/dir/ep.mkv"), ("/ep.mkv", "/ep.mkv"),
                       ("../ep.mkv", "/work/ep.mkv"), ("a//b///ep.mkv", None), ("a/.hidden", None), ("a/name.", None), ("a/b/", None), ("dir.with.dots/x.tar.gz", None),
                       ("ひらがな/エピソード 1.mkv", None), ("ep", "/work/dir/ep"), ("a/./ep.mkv", None)]:
        for size, mtime in ((1234567890, 1763150000.75), (0, 0.0), (5, 1.999)):
            real_stat = os.stat

            def stat(asked, *args, size=size, mtime=mtime, path=path, **kwargs):  # the video's own, every other file's real one
                return mock.Mock(st_size=size, st_mtime=mtime) if asked == path else real_stat(asked, *args, **kwargs)

            with mock.patch("os.stat", stat), mock.patch.object(Path, "resolve", lambda self, full=full, path=path: Path(full or "/unused/" + path)):
                name = video_reader._get_ffms2_cache_path(path, tmp).name
            cases.append({"op": "index_name", "path": path, "full": full or "/unused/" + path, "size": size, "mtime": int(mtime), "out": name})
    return cases


def stats_cases() -> list[dict]:
    rng = random.Random(7)
    lists = [[0.1] * 10, [1e16, 1.0, -1e16], [1e307, 1e307, -1e307], [0.1, 0.2, 0.3], [1.0], [1.0, 2.0], [3.0, 1.0, 2.0], [41.0, 42.0, 42.0, 41.0],
             [1e-320, 1e-320, 1e-320], [2.0 ** 53, 1.0, 1.0], [2.0 ** 53, 1.0, 1.0, -(2.0 ** 53)], [0.5, 2.0 ** 53, 0.5], [-0.0, -0.0], [5e-324, -5e-324, 1.0],
             # sums exactly half way between two floats but for a part far below, which decides the rounding
             [1.0, 2.0 ** -53, 2.0 ** -54], [1.0, 2.0 ** -53, -(2.0 ** -54)], [-1.0, -(2.0 ** -53), -(2.0 ** -54)], [1.0, 2.0 ** -53, 2.0 ** -200],
             [2.0 ** 53, 1.0, 2.0 ** -30], [2.0 ** 53, 3.0, -(2.0 ** -30)], [1.0, 2.0 ** -53], [1.0, 3 * 2.0 ** -53, 2.0 ** -110], [1e16, 1.0, 1e-9, 2.0, 1.0]]
    lists += [[rng.choice([41.0, 42.0, 33.0, 34.0, 50.0, 41.71, 41.7]) for _ in range(rng.randint(1, 400))] for _ in range(40)]
    lists += [[rng.uniform(-1e6, 1e6) * 10 ** rng.randint(-8, 8) for _ in range(rng.randint(1, 60))] for _ in range(60)]
    return [{"op": "stats", "values": values, "out": [bits(math.fsum(values)), bits(statistics.fmean(values)), bits(statistics.median(values))]} for values in lists]


def main() -> None:
    cases = [clock_case(num, den) for num, den in RATES]
    cases += [table_case(name, times) for name, times in TIMELINES.items()]
    cases += [frame_at_clock_case(num, den) for num, den in RATES[:6]]
    cases += shift_cases() + surgical_cases() + match_cases() + timecodes_cases() + [clock_text_cases()] + index_name_cases() + stats_cases()
    out = ROOT / "tests" / "data" / "frame_timing.json"
    out.write_text(json.dumps({"made_with": "the Python app's frame_clock, frame_table, surgical_rounding, frame_grids and video_reader",
                               "timelines": TIMELINES, "queries": QUERIES, "cases": cases},
                              ensure_ascii=True, separators=(",", ":")) + "\n", encoding="utf-8")
    from collections import Counter
    print(len(cases), dict(Counter(c["op"] for c in cases)), out.stat().st_size, "bytes")


if __name__ == "__main__":
    main()
