"""Reference for src/subtitles/bitmap_audit, vobsub_timing and pgs_timing
(moving an image subtitle track by a delay, and auditing where it lands): the
Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_bitmap_timing.py

Writes tests/data/bitmap_timing.json. The tracks moved are those of
tests/data/image_subs/ (written by gen_image_subs.py) and index texts made
here for what only the shifter looks at (blank lines, "delay:" lines, odd
spacing, entries out of order). Each is moved by several delays, with and
without a frame mapping of each kind (a verified frame offset, a whole-frame
delay, a delay from the audio), on real-time grids and on a constant-rate
one. `vsg-unit bitmap-timing` must give the same: the new file byte for
byte, every count, the delay chosen, every start and end's audit record
(floats bit for bit) and the log.
"""

import hashlib
import json
import math
import random
import sys
from fractions import Fraction
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from gen_subtitle_sync import cfr, fine  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_clock import FrameClock  # noqa: E402
from vsg_core.subtitles.frame_utils.frame_table import FrameTable  # noqa: E402
from vsg_core.subtitles.operations import bitmap_audit, pgs_timing, vobsub_timing  # noqa: E402
from vsg_core.subtitles.operations.bitmap_audit import BitmapEvent, FrameMapping  # noqa: E402

FIXTURES = ROOT / "tests" / "data" / "image_subs"
RNG = random.Random(20261129)

FILM = cfr(24000, 1001, 3000)  # 125 s of whole-millisecond frame times
TIMELINES = {
    "film": FILM,
    "film_fine": fine(24000, 1001, 3000),
    "film_late": cfr(24000, 1001, 3000, 83.0),
    "ntsc": cfr(30000, 1001, 3600),
    "pal": cfr(25, 1, 3000),
    "film_hole": [t for i, t in enumerate(FILM) if i not in (400, 401, 1500)],
    "short": cfr(24000, 1001, 200),
}


def grid_of(spec):
    return FrameClock(*spec["clock"]) if "clock" in spec else FrameTable.from_timestamps(TIMELINES[spec["table"]], "ffms2 index")


def mapping_of(spec):
    if spec is None:
        return None
    return FrameMapping(source=grid_of(spec["source"]), target=grid_of(spec["target"]), frame_offset=spec.get("frame_offset"),
                        fps=Fraction(*spec["fps"]) if spec.get("fps") else None, whole_frame_delay=spec.get("whole_frame_delay", False))


def mapping(source="film", target="film", **more):
    as_grid = lambda g: g if isinstance(g, dict) else {"table": g}  # noqa: E731
    return {"source": as_grid(source), "target": as_grid(target), **more}


MAPPINGS = [
    None,
    mapping(),                                                          # a delay from the audio
    mapping(frame_offset=3),                                            # a verified frame match
    mapping(frame_offset=-24),
    mapping("film_late", "film", frame_offset=-2),
    mapping(whole_frame_delay=True, fps=[24000, 1001]),                 # whole frames, not verified
    mapping(whole_frame_delay=True),
    mapping("ntsc", "film"),
    mapping("film", "film_fine"),
    mapping("film", "film_hole"),
    mapping("film", "short", frame_offset=1),
    mapping("pal", "pal", whole_frame_delay=True, fps=[25, 1]),
    mapping({"clock": [24000, 1001]}, {"clock": [24000, 1001]}),        # no real frame times: the formula's
    mapping("film", {"clock": [24000, 1001]}, frame_offset=5),
]
DELAYS = [0.0, 41.708, 83.4169, 1001.0, 125.125, 1386.9999999, 0.5, 1.5, 2.5, -0.5, 0.4999999, -41.7, -1500.0, -3000.25, 250.0, 16.683, 5000.0000004]


def choice_fields(c) -> list | None:
    return None if c is None else [c.requested_ms, c.applied_ms, c.plain_round_ms, c.method, c.on_target, c.plain_on_target, c.total, c.changed]


def tier2_fields(t) -> dict | None:
    if t is None:
        return None
    return {"numbers": [t.target_fps, t.frame_period_ms, t.frame_shift, t.starts_total, t.starts_on_target, t.ends_total, t.ends_on_target, t.starts_drifted,
                        t.ends_drifted, t.max_start_drift_ms, t.max_end_drift_ms, t.all_starts_on_target, t.all_ends_on_target],
            "grid_label": t.grid_label,
            "endpoints": [[e.event_index, e.role, e.source_ms, e.shifted_ms, e.source_frame, e.target_frame, e.actual_frame, e.on_target, e.would_be_correction_ms]
                          for e in t.endpoints]}


def tier1_cases() -> list[dict]:
    out = []

    def add(events, video=None, dropped=0, clamped=0):
        r = bitmap_audit.tier1_sanity([BitmapEvent(a, b) for a, b in events], video_duration_ms=video, events_dropped_pre_shift=dropped,
                                      events_clamped_start=clamped)
        out.append({"op": "tier1", "events": events, "video": video, "dropped": dropped, "clamped": clamped,
                    "expected": [r.events_total, r.events_dropped_pre_shift, r.events_clamped_start, r.events_overflow_video, r.events_zero_duration,
                                 r.events_negative_duration, r.events_excessive_duration, r.events_below_min_duration, r.monotonicity_violations,
                                 r.video_duration_known, r.has_any]})

    add([])
    add([[1000.0, 2000.0], [3000.0, 4000.0]])
    add([[1000.0, 2000.0], [3000.0, None]])
    add([[1000.0, 1000.0], [2000.0, 1500.0], [3000.0, 63000.0], [70000.0, 130000.0], [130000.0, 130100.0], [131000.0, 131099.999], [132000.0, 192000.0]])
    add([[5000.0, 6000.0], [4000.0, 4500.0], [4000.0, 4600.0], [3999.999, None], [9000.0, 9500.0]])
    add([[1000.0, 2000.0], [3000.0, 4000.0], [5000.0, None]], video=3999.0)
    add([[1000.0, 2000.0], [3000.0, 4000.0]], video=4000.0)
    add([[1000.0, 2000.0]], dropped=2, clamped=1)
    add([[1000.0, 1050.0]])            # only short: not counted as trouble
    add([[1000.0, 2000.0]], video=0.0)
    for _ in range(20):
        events = [[t := RNG.uniform(0, 100000), RNG.choice([None, t, t - 5, t + RNG.uniform(0, 200), t + RNG.uniform(0, 70000)])] for _ in range(RNG.randrange(1, 30))]
        add(events, video=RNG.choice([None, 50000.0, 120000.0]), dropped=RNG.randrange(3), clamped=RNG.randrange(2))
    return out


def mapping_cases() -> list[dict]:
    out = []
    for spec in MAPPINGS[1:]:
        m = mapping_of(spec)
        times = sorted(RNG.choice(TIMELINES["film"]) + RNG.choice([0.0, 0.0, 0.4, -0.4, 1.0, 20.9, RNG.uniform(-30, 30)]) for _ in range(40))
        times += [0.0, -5.0, 124999.0, 500000.0]
        for delay in DELAYS:
            c = bitmap_audit.choose_uniform_delay(times, delay, m)
            out.append({"op": "choose", "mapping": spec, "endpoints": times, "delay": delay,
                        "expected": {"choice": choice_fields(c), "line": bitmap_audit.describe_delay_choice("PGSTiming", c),
                                     "nominal": m.nominal_shift(delay), "frame_based": m.frame_based,
                                     "intended": [m.intended_frame(t, delay) for t in times[:12]], "source": [m.source_frame(t) for t in times[:12]],
                                     "in_target": [m.in_target(f) for f in (-1, 0, 199, 200, 2999, 3000, 10**9)]}})
    # the whole milliseconds on a frame, and the one nearest a time
    for spec in ({"table": "film"}, {"table": "film_fine"}, {"table": "film_hole"}, {"table": "pal"}, {"clock": [24000, 1001]}, {"clock": [1000, 1]},
                 {"clock": [120000, 1001]}):
        g = grid_of(spec)
        frames = [0, 1, 2, 3, 24, 399, 400, 401, 1000]
        rows = []
        for f in frames:
            lo, hi = bitmap_audit.integer_ms_window_for_frame(f, g)
            picks = [bitmap_audit.pick_integer_ms_in_frame(d, f, g) for d in (lo - 3.2, lo + 0.0, (lo + hi) / 2, lo + 0.5, lo + 1.5, hi + 0.0, hi + 7.7)]
            rows.append([lo, hi, picks])
        out.append({"op": "window", "grid": spec, "frames": frames, "expected": rows})
    return out


IDX_HEAD = "# VobSub index file, v7 (do not modify this line!)\nsize: 720x480\npalette: 000000, ffffff\nid: en, index: 0\n"


def made_idx_texts() -> dict[str, str]:
    stamp = lambda ms, pos=0: f"timestamp: {ms // 3600000:02d}:{ms // 60000 % 60:02d}:{ms // 1000 % 60:02d}:{ms % 1000:03d}, filepos: {pos:09x}"  # noqa: E731
    plain = IDX_HEAD + "\n".join(stamp(1000 + 2500 * i, 100 * i) for i in range(12)) + "\n"
    return {
        "plain": plain,
        "no_final_newline": plain[:-1],
        "blank_lines": IDX_HEAD + "\n\n" + "\n\n\n".join(stamp(1000 + 2500 * i) for i in range(6)) + "\n\n",
        "delay_lines": IDX_HEAD + "delay: 00:00:01:000\n" + stamp(1000) + "\n" + stamp(3000) + "\n\ndelay: -00:00:00:500\n\n\n" + stamp(9000)
                       + "\n  delay:   +01:02:03:004   \n" + stamp(12000) + "\ndelay: 1:2:3\ndelay: 00:00:00:000 trailing\n" + stamp(15000) + "\ndelay: 00:00:02:000",
        # runs of blank lines before lines that are neither: closed up to one blank line, but only when a "delay:" line was taken out
        "gaps_and_delay": "# VobSub index file, v7\n\n\n\nsize: 720x480\n\n\n\n\n\npalette: 000000, ffffff\n\n\nid: en, index: 0\ndelay: 00:00:01:000\n"
                          + stamp(1000) + "\n\n\n\n# a note\n\n\n" + stamp(4000) + "\n\n\n\n",
        "gaps_no_delay": "# VobSub index file, v7\n\n\n\nsize: 720x480\n\n\n\n\n\npalette: 000000, ffffff\n\n\nid: en, index: 0\n"
                         + stamp(1000) + "\n\n\n\n# a note\n\n\n" + stamp(4000) + "\n\n\n\n",
        "crlf": plain.replace("\n", "\r\n"),
        "odd_spacing": IDX_HEAD + "   timestamp:00:00:01:000,filepos:00000000a\n\ttimestamp:  00:00:05:5 ,  filepos:  1F trailing words\n"
                       + "timestamp: 0:0:9:1234, filepos: abc\nTimestamp: 00:00:10:000, filepos: 0\ntimestamp: 00:00:11:000 filepos: 0\n"
                       + "x timestamp: 00:00:12:000, filepos: 0\ntimestamp: 00:00:13:000, filepos: xyz\ntimestamp:\n 00:00:14:000,\n filepos:\n 000000010\n",
        "out_of_order": IDX_HEAD + "\n".join(stamp(ms) for ms in (9000, 1000, 5000, 300, 20000, 100)) + "\n",
        "early_entries": IDX_HEAD + "\n".join(stamp(ms) for ms in (0, 10, 499, 500, 501, 1499, 1500, 3000, 3001, 90000)) + "\n",
        "latin1": IDX_HEAD + "# café   \u0085\n" + stamp(1000) + " \n " + stamp(4000) + "\n\u0085delay: 00:00:01:000 \n" + stamp(7000) + "\n",
        "no_entries": IDX_HEAD,
        "empty": "",
        "long_times": IDX_HEAD + stamp(359999999) + "\n" + stamp(360000000) + "\n",
    }


def run_vobsub(idx_bytes: bytes, sub_bytes: bytes | None, delay: float, spec, audit: bool, drop: bool) -> dict:
    log: list[str] = []
    text = idx_bytes.decode("latin-1")
    new_text, r = vobsub_timing.apply_constant_shift(text, sub_bytes, delay, frame_mapping=mapping_of(spec), frame_alignment_audit=audit, drop_negative=drop,
                                                     log=log.append)
    entries = vobsub_timing.parse_idx(text)
    ends, sources = vobsub_timing.infer_end_times(entries, sub_bytes)
    return {"idx_hex": new_text.encode("latin-1").hex(),
            "result": [r.entries_total, r.entries_shifted, r.entries_dropped, r.delay_lines_stripped, r.requested_delay_ms, r.applied_delay_ms,
                       r.earliest_timestamp_ms, r.latest_timestamp_ms],
            "choice": choice_fields(r.delay_choice), "tier2": tier2_fields(r.tier2), "sources": [r.end_time_sources[i] for i in sorted(r.end_time_sources)],
            "log": log, "entries": [[e.index, e.timestamp_ms, e.filepos, e.line_start, e.line_end] for e in entries],
            "ends": [[ends[e.index], sources[e.index]] for e in entries]}


def vobsub_cases() -> list[dict]:
    out = []
    run = run_vobsub

    # the tracks of tests/data/image_subs: their own index and pictures
    for name in ("vob_text", "vob_ends", "vob_controls", "vob_damaged", "vob_packets", "vob_idx_forms", "vob_forced", "vob_last_has_stop", "vob_empty"):
        idx, sub = (FIXTURES / f"{name}.idx").read_bytes(), (FIXTURES / f"{name}.sub").read_bytes()
        for spec, delay, audit, drop in ((None, 0.0, False, True), (None, 1001.4, False, True), (None, -1500.5, False, True), (None, -1500.5, False, False),
                                         (MAPPINGS[1], 41.708, True, True), (MAPPINGS[2], 125.125, True, True), (MAPPINGS[5], 83.4169, True, True),
                                         (MAPPINGS[2], -2000.0, True, True), (MAPPINGS[12], 41.5, True, True), (MAPPINGS[1], 41.708, False, True)):
            out.append({"op": "vobsub", "idx": f"{name}.idx", "sub": f"{name}.sub", "delay": delay, "mapping": spec, "audit": audit, "drop_negative": drop,
                        "expected": run(idx, sub, delay, spec, audit, drop)})
        out.append({"op": "vobsub", "idx": f"{name}.idx", "sub": None, "delay": 250.0, "mapping": MAPPINGS[1], "audit": True, "drop_negative": True,
                    "expected": run(idx, None, 250.0, MAPPINGS[1], True, True)})
    # index texts made for the shifter
    for name, text in made_idx_texts().items():
        idx = text.encode("latin-1")
        for spec in (None, MAPPINGS[1], MAPPINGS[3], MAPPINGS[6], MAPPINGS[9], MAPPINGS[10]):
            for delay in (RNG.sample(DELAYS, 4) + [-500.0]):
                audit, drop = spec is not None and RNG.random() < 0.8, RNG.random() < 0.7
                out.append({"op": "vobsub", "idx_hex": idx.hex(), "name": name, "sub": None, "delay": delay, "mapping": spec, "audit": audit,
                            "drop_negative": drop, "expected": run(idx, None, delay, spec, audit, drop)})
    return out


def run_pgs(data: bytes, delay: float, spec, audit: bool, drop: bool) -> dict:
    log: list[str] = []
    segments, invalid = pgs_timing.walk_segments(data)
    events = pgs_timing.extract_events(segments, data)
    try:
        new, r = pgs_timing.apply_constant_shift(data, delay, frame_mapping=mapping_of(spec), frame_alignment_audit=audit, drop_negative=drop, log=log.append)
    except OverflowError:
        return {"raises": True}
    return {"sha256": hashlib.sha256(new).hexdigest(), "size": len(new),
            "result": [r.segments_scanned, r.segments_shifted, r.segments_dropped, r.events_dropped, r.requested_delay_ms, r.applied_delay_ms, r.delta_ticks,
                       r.invalid_segments, r.earliest_pts_ms, r.latest_pts_ms],
            "choice": choice_fields(r.delay_choice), "tier2": tier2_fields(r.tier2), "log": log,
            "segments": [len(segments), invalid, [[s.header_offset, s.end_offset, s.pts_ticks, s.dts_ticks, s.seg_type] for s in segments[:6]]],
            "events": [[e.start_pts_ticks, e.end_pts_ticks, e.start_segment_index, e.end_segment_index, e.composition_object_count] for e in events]}


def pgs_cases() -> list[dict]:
    out = []
    run = run_pgs

    names = sorted(p.name for p in FIXTURES.glob("pgs_*.sup"))
    for name in names:
        data = (FIXTURES / name).read_bytes()
        combos = [(None, 0.0, False, True), (None, 1001.4, False, True), (None, -1500.5, False, True), (None, -1500.5, False, False), (None, 0.4, False, True),
                  (MAPPINGS[1], 41.708, True, True), (MAPPINGS[2], 125.125, True, True), (MAPPINGS[5], 83.4169, True, True), (MAPPINGS[2], -2000.0, True, True),
                  (MAPPINGS[12], 41.5, True, True), (MAPPINGS[1], 41.708, False, True), (MAPPINGS[9], -41.7, True, False)]
        for spec, delay, audit, drop in combos:
            out.append({"op": "pgs", "sup": name, "delay": delay, "mapping": spec, "audit": audit, "drop_negative": drop,
                        "expected": run(data, delay, spec, audit, drop)})
    # times at the top of the 32 bits, and decode times that are given
    seg = lambda pts, dts, kind=0x80, payload=b"": b"PG" + pts.to_bytes(4, "big") + dts.to_bytes(4, "big") + bytes([kind]) + len(payload).to_bytes(2, "big") + payload  # noqa: E731
    pcs = lambda count: bytes(10) + bytes([count])  # noqa: E731
    made = {
        "decode_times": seg(90000, 89000, 0x16, pcs(1)) + seg(90000, 0) + seg(180000, 1, 0x16, pcs(0)) + seg(180000, 179999),
        "near_the_top": seg(2**32 - 900, 0, 0x16, pcs(1)) + seg(2**32 - 900, 0) + seg(2**32 - 1, 0, 0x16, pcs(0)) + seg(2**32 - 1, 2**32 - 1),
        "short_pcs": seg(90000, 0, 0x16, bytes(5)) + seg(180000, 0, 0x16, pcs(2)) + seg(270000, 0, 0x16, bytes(10)) + seg(360000, 0, 0x16, pcs(0)),
        "palette_updates": seg(90000, 0, 0x16, pcs(1)) + seg(135000, 0, 0x16, bytes(8) + b"\x80\x00\x01") + seg(180000, 0, 0x16, bytes(8) + b"\x80\x00\x00")
                           + seg(270000, 0, 0x16, pcs(0)) + seg(360000, 0, 0x16, pcs(3)),
    }
    for name, data in made.items():
        for spec, delay, audit, drop in ((None, 0.0, False, True), (None, 10.0, False, True), (None, -5.0, False, True), (None, -1500.0, False, True),
                                         (None, -1500.0, False, False), (MAPPINGS[1], 41.708, True, True), (MAPPINGS[2], -1200.0, True, True)):
            out.append({"op": "pgs", "hex": data.hex(), "name": name, "delay": delay, "mapping": spec, "audit": audit, "drop_negative": drop,
                        "expected": run(data, delay, spec, audit, drop)})
    return out


def plain(x):
    """JSON cannot hold a number that is not finite: none is expected here."""
    if isinstance(x, float):
        assert math.isfinite(x)
    elif isinstance(x, dict):
        for v in x.values():
            plain(v)
    elif isinstance(x, list):
        for v in x:
            plain(v)
    return x


def main() -> None:
    cases = tier1_cases() + mapping_cases() + vobsub_cases() + pgs_cases()
    target = ROOT / "tests" / "data" / "bitmap_timing.json"
    target.write_text(json.dumps(plain({"timelines": TIMELINES, "cases": cases}), ensure_ascii=False) + "\n", encoding="utf-8")
    kinds = {}
    for c in cases:
        kinds[c["op"]] = kinds.get(c["op"], 0) + 1
    endpoints = sum(len(c["expected"]["tier2"]["endpoints"]) for c in cases if isinstance(c["expected"], dict) and c["expected"].get("tier2"))
    raises = sum(1 for c in cases if isinstance(c["expected"], dict) and c["expected"].get("raises"))
    print(f"{len(cases)} cases {kinds}; {endpoints} audited starts and ends; {raises} that Python refuses -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
