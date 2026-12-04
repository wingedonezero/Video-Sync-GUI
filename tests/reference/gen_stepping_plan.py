"""Writes tests/data/stepping_plan.json: what the Python app's stepping
correction gives from the analysis to the edits in samples
(vsg_core/correction/stepping/data_io.py, edl_builder.py, edit_plan.py,
timeline.py, and the few rules beside them in run.py), for src/stepping.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_stepping_plan.py

The cases:

  data      runs of window results the analysis calls stepped (the made runs
            of gen_run_analysis.py), diagnosed by the Python app, saved with
            save_stepping_data: the file's name and bytes (their SHA-256;
            the text itself for the small ones), and for each the transition
            zones of several choices of groups
  load      files read back: an older one without the windows in no group,
            whole numbers where fractions are expected, files that cannot be
            read
  zones     hand-made files with windows in no group and chapter marks: every
            rule of noise recovery, its edges, and seeded random ones
  chapters  what ffprobe prints for a file's chapters, and the times read
            from it
  segments  the group the edit list starts from and the list for places to
            cut (run.py does the first inline: its three lines are repeated
            here, in anchor_of)
  edits     edit lists made exact edits at many sample rates and start
            offsets, with every refusal
  render    edits carried out on a few samples
  timeline  the two sums between Source 1's time and the source's

A float is written as the 16 hex digits of its 8 bytes. The files the Python
app writes on the way go to build/reference-work/stepping_plan/.
"""

from __future__ import annotations

import hashlib
import json
import random
import shutil
import sys
import warnings
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import gen_run_analysis as ra  # noqa: E402
from vsg_core.analysis import drift_detection  # noqa: E402
from vsg_core.audio_processing.types import Silence, Take  # noqa: E402
from vsg_core.correction.stepping import run as stepping_run  # noqa: E402
from vsg_core.correction.stepping.data_io import load_stepping_data, save_stepping_data  # noqa: E402
from vsg_core.correction.stepping.edit_plan import edl_to_edits, render_edits  # noqa: E402
from vsg_core.correction.stepping.edl_builder import build_segments_from_splice_points, find_transition_zones  # noqa: E402
from vsg_core.correction.stepping.timeline import ref_to_src2, src2_to_ref  # noqa: E402
from vsg_core.correction.stepping.types import AudioSegment  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "stepping_plan"
OUT = ROOT / "tests" / "data" / "stepping_plan.json"
bits = ra.bits


# ---------------------------------------------------------------- zones

def zones_out(data, valid: list[int], recover: bool, chapters) -> dict:
    lines: list[str] = []
    settings = AppSettings().model_copy(update={"stepping_noise_recovery_enabled": recover})
    zones = find_transition_zones(data, {"valid_clusters": {cid: [] for cid in valid}}, settings, lines.append,
                                  chapter_times=chapters)
    return {"zones": [[bits(z.ref_start_s), bits(z.ref_end_s), bits(z.delay_before_ms), bits(z.delay_after_ms),
                       bits(z.correction_ms)] for z in zones], "log": lines}


def zone_ask(data, valid, recover=True, chapters=None) -> dict:
    """One question to find_transition_zones. chapters: None for no chapter marks asked for."""
    return {"valid": list(valid), "recover": recover, "chapters": None if chapters is None else [bits(c) for c in chapters],
            "out": zones_out(data, list(valid), recover, chapters)}


# ---------------------------------------------------------------- data

DATA_SETTINGS = [{}, {"stepping_correction_mode": "filtered"}, {"stepping_quality_mode": "lenient"},
                 {"stepping_correction_mode": "filtered", "stepping_quality_mode": "strict"},
                 {"detection_dbscan_epsilon_ms": 5.0}]
SOURCES = [("Source 2", 1), ("Source 3", 0), ("Source 10", 12), ("A B  C", 3), ("Source_2", 7), ("Quelle ä 2", 2)]


def data_cases(rng: random.Random) -> list[dict]:
    cases = []
    shutil.rmtree(WORK, ignore_errors=True)
    # every run as the settings stand; the first six under each of the other settings too
    runs = ra.stepped_runs()
    todo = [(run, {}) for run in runs] + [(run, changes) for run in runs[:6] for changes in DATA_SETTINGS[1:]]
    for n, (run, changes) in enumerate(todo):
        results = ra.results_of(run)
        runner = ra.Runner("24000/1001\n")
        framerate = drift_detection._get_video_framerate("video.mkv", runner, {})
        with warnings.catch_warnings():
            warnings.simplefilter("ignore")
            diagnosis = drift_detection.diagnose_audio_issue("video.mkv", results, AppSettings().model_copy(update=changes),
                                                             runner, {}, "A_AC3")
        if diagnosis.diagnosis != "STEPPING":
            continue
        source_key, track_id = SOURCES[len(cases) % len(SOURCES)]
        path = save_stepping_data(WORK / str(n), source_key, track_id, results, diagnosis)
        raw = path.read_bytes()
        loaded = load_stepping_data(path)
        ids = [c.cluster_id for c in loaded.clusters]
        valid = [int(k) for k in diagnosis.valid_clusters]
        asks = [zone_ask(loaded, valid), zone_ask(loaded, list(reversed(valid))), zone_ask(loaded, ids),
                zone_ask(loaded, ids[:2]), zone_ask(loaded, ids[:1]), zone_ask(loaded, []), zone_ask(loaded, [*valid, 99]),
                zone_ask(loaded, [99, 100]), zone_ask(loaded, valid, True, [some_time(rng) for _ in range(4)]),
                zone_ask(loaded, valid, False, [100.0, 500.0])]
        case = {"op": "data", "windows": [[r.delay_ms, bits(r.raw_delay_ms), bits(r.match_pct), bits(r.start_s), r.accepted]
                                           for r in results],
                "settings": changes, "framerate": bits(framerate), "codec": "A_AC3", "source_key": source_key, "track_id": track_id,
                "asks": asks,
                "out": {"name": path.name, "folder": path.parent.name, "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest(),
                        "valid": valid, "noise": len(loaded.noise_points),
                        "anchor": anchor_out(loaded)}}
        if len(results) <= 40:
            case["out"]["text"] = raw.decode("utf-8")
        cases.append(case)
    return cases


def some_time(rng: random.Random) -> float:
    return rng.uniform(0.0, 600.0)


# ---------------------------------------------------------------- hand-made files

def made_text(clusters, noise=(), windows=(), source_key="Source 2", track_id=1, drop=()) -> str:
    """A stepping data file as save_stepping_data lays it out. clusters: (id, mean delay, first window's place, last
    window's place). drop: keys left out."""
    payload = {
        "source_key": source_key, "track_id": track_id,
        "windows": [{"delay_ms": w[0], "raw_delay_ms": w[1], "match_pct": w[2], "start_s": w[3], "accepted": w[4]} for w in windows],
        "clusters": [{"cluster_id": c[0], "mean_delay_ms": c[1], "std_delay_ms": 0.25, "chunk_count": 3, "chunk_numbers": [1, 2, 3],
                      "raw_delays": [c[1], c[1] - 0.5, c[1] + 0.5], "time_range": [c[2], c[3]], "mean_match_pct": 91.5,
                      "min_match_pct": 88.0} for c in clusters],
        "noise_points": [[t, d] for t, d in noise],
    }
    for key in drop:
        del payload[key]
    return json.dumps(payload, indent=2)


def read_made(text: str, name: str = "made.json"):
    path = WORK / "made" / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return load_stepping_data(path)


def loaded_out(data) -> dict:
    return {"source_key": data.source_key, "track_id": data.track_id,
            "windows": [[w.delay_ms, bits(float(w.raw_delay_ms)), bits(float(w.match_pct)), bits(float(w.start_s)), w.accepted]
                        for w in data.windows],
            "clusters": [[c.cluster_id, bits(float(c.mean_delay_ms)), bits(float(c.std_delay_ms)), c.chunk_count, list(c.chunk_numbers),
                          [bits(float(d)) for d in c.raw_delays], bits(float(c.time_range[0])), bits(float(c.time_range[1])),
                          bits(float(c.mean_match_pct)), bits(float(c.min_match_pct))] for c in data.clusters],
            "noise": [[bits(t), bits(d)] for t, d in data.noise_points]}


def load_cases() -> list[dict]:
    two = [(0, 100.0, 5.0, 600.0), (1, 350.5, 610.0, 1300.0)]
    texts = [
        made_text(two, [(700.0, 2000.0)], [(100, 100.2, 91.0, 5.0, True), (350, 350.4, 12.5, 610.0, False)]),
        made_text(two, drop=["noise_points"]),                                       # from before they were kept
        made_text([(0, 100, 5, 600), (1, 350, 610, 1300)], [(700, 2000)], [(100, 100, 91, 5, True)]),  # whole numbers
        made_text([], [], []),
        made_text(two, source_key="Quelle ä 2", track_id=0),
        json.dumps(json.loads(made_text(two, [(1.5, 2.5)]))),                        # on one line
        made_text(two, drop=["windows"]), made_text(two, drop=["clusters"]), made_text(two, drop=["source_key"]),
        made_text(two, drop=["track_id"]), made_text(two)[:-20], "", "[]", "null", '{"source_key": 5}',
    ]
    cases = []
    for text in texts:
        try:
            out = loaded_out(read_made(text))
        except Exception as error:  # noqa: BLE001 (the loader raises whatever the JSON reader and its own lookups raise)
            out = {"error": type(error).__name__}
        cases.append({"op": "load", "text": text, "out": out})
    return cases


def zone_cases(rng: random.Random) -> list[dict]:
    cases = []

    def ask_all(clusters, noise, asks, note):
        text = made_text(clusters, noise)
        data = read_made(text)
        cases.append({"op": "zones", "note": note, "text": text,
                      "asks": [zone_ask(data, valid, recover, chapters) for valid, recover, chapters in asks]})

    two = [(0, 100.0, 5.0, 600.0), (1, 350.0, 610.0, 1300.0)]
    still = [(0, 0.0, 5.0, 600.0), (1, 350.0, 610.0, 1300.0)]  # a first group at 0: a window's place is the source's time
    end_part = [(1310.0, 500.25), (1312.0, 501.875), (1314.0, 499.75)]
    ask_all(two, end_part,
            [([0, 1], True, [1309.0]), ([0, 1], False, [1309.0]), ([0, 1], True, None), ([0, 1], True, []), ([1, 0], True, [1309.0]),
             ([0, 1], True, [50.0, 1305.0, 1311.0]), ([0, 1], True, [50.0, 900.0]), ([0], True, [1309.0]), ([], True, [1309.0])],
            "a short last part given back; the switch, no chapter marks, the first mark that is near, no mark near, one group")
    ask_all(still, [(1311.0, 500.0), (1313.0, 500.0)],
            [([0, 1], True, [1322.0]), ([0, 1], True, [1321.9999]), ([0, 1], True, [1302.0]), ([0, 1], True, [1302.0001])],
            "a mark exactly 10 s away is not near; a little less is")
    ask_all(two, [(1310.0, 352.0), (1312.0, 353.0), (1320.0, 800.0), (1322.0, 801.0)], [([0, 1], True, [1311.0, 1321.0])],
            "a group whose delay is the last group's (under 5 ms) is passed over for the next")
    ask_all(two, [(1310.0, 355.0), (1312.0, 355.0)], [([0, 1], True, [1311.0])], "a jump of exactly 5 ms counts")
    ask_all(two, [(1310.0, 354.9990234375), (1312.0, 354.9990234375)], [([0, 1], True, [1311.0])], "a little under 5 ms does not")
    ask_all(two, [(1310.0, 345.0), (1312.0, 345.0)], [([0, 1], True, [1311.0])], "a jump of exactly -5 ms counts")
    ask_all(two, [(1310.0, 600.0), (1312.0, 605.0), (1314.0, 610.0)], [([0, 1], True, [1311.0])],
            "exactly 5 ms from the mean so far joins the group; 7.5 ms does not")
    ask_all(two, [(1310.0, 600.0), (1312.0, 605.0000001), (1314.0, 610.0)], [([0, 1], True, [1311.0, 1313.0])],
            "a little over 5 ms starts a group of its own")
    ask_all(two, [(1310.0, 800.0), (1312.0, 801.0), (700.0, 600.0), (702.0, 601.0)], [([0, 1], True, [701.0, 1311.0])],
            "two groups of one size: the one with the lower delay is tried first")
    ask_all(two, [(700.0, 600.0), (702.0, 601.0), (1310.0, 800.0), (1312.0, 801.0), (1314.0, 802.0)],
            [([0, 1], True, [701.0, 1311.0]), ([0, 1], True, [701.0])],
            "the larger group first, whatever its delay; when it is at no mark, the next")
    ask_all(two, [(1310.0 + i * 0.37, 500.0 + ((i * 7919) % 13) * 0.3077) for i in range(12)], [([0, 1], True, [1312.0])],
            "twelve windows: the mean as numpy adds them")
    ask_all(two, [(1310.0 + i * 1.13, 720.0 + ((i * 104729) % 29) * 0.171) for i in range(37)], [([0, 1], True, [1330.0])],
            "thirty-seven")
    ask_all(two, [(700.0, 2000.0), (1311.0, 3000.0), (20.0, -4000.0)], [([0, 1], True, [700.0, 1311.0, 20.0])],
            "single windows give nothing back")
    ask_all(two, [(300.0, 800.0), (302.0, 801.0)], [([0, 1], True, [300.0])],
            "a group in the middle of the file: put last, from the last group's end back to it")
    ask_all([(0, -345.8, 5.0, 601.0), (1, 1159.9, 603.0, 1317.0), (2, 1243.3, 1319.0, 1409.0)], [(1412.0, 1300.5), (1414.0, 1300.25)],
            [([0, 1, 2], True, [1411.5]), ([2, 1, 0], True, [1411.5]), ([0, 2], True, [1411.5]), ([1, 2], True, [1411.5])],
            "three groups, a delay below 0 first: the source's time by the first of the groups taken")
    ask_all([(5, 100.0, 700.0, 1300.0), (2, 350.0, 5.0, 600.0), (9, -20.5, 5.0, 300.0)], [],
            [([5, 2, 9], True, None), ([9, 2, 5], True, None), ([2, 9, 5], True, None)],
            "two groups that begin at one place keep the order they were named in")
    ask_all([(0, 100.4999, 5.0, 600.0), (1, -0.4, 610.0, 1300.0), (2, 0.5, 1310.0, 1400.0), (3, 1.5, 1410.0, 1500.0),
             (4, 2.5, 1510.0, 1600.0)], [], [([0, 1, 2, 3, 4], True, None)], "delays and corrections that round to a half, to -0")
    ask_all([(0, 100.0, 5.0, 600.0), (0, 350.0, 610.0, 1300.0), (1, 500.0, 1310.0, 1400.0)], [], [([0, 1], True, None)],
            "one id twice: the later group is the one meant")

    ask_all([(0, 0.0, 0.5, 1.0), (1, 350.0, 1.25, 1.5)], [(2.0, 500.0), (2.25, 500.0)],
            [([0, 1], True, [0.0, 2.0]), ([0, 1], True, None), ([1], True, None)], "the command's file")

    for _ in range(160):
        count = rng.choice([2, 2, 3, 3, 4])
        clusters, at = [], 5.0
        for cid in rng.sample(range(8), count):
            length = rng.uniform(40.0, 500.0)
            clusters.append((cid, round(rng.uniform(-900.0, 900.0), rng.choice([0, 1, 3, 6])), at, at + length))
            at += length + rng.choice([2.0, 4.0, 10.0])
        noise = []
        for _ in range(rng.choice([0, 1, 2, 2, 3])):
            where, delay = rng.uniform(0.0, at + 60.0), rng.uniform(-900.0, 900.0)
            for _ in range(rng.choice([1, 2, 2, 3, 5, 9])):
                noise.append((where + rng.uniform(0.0, 12.0), delay + rng.uniform(-4.0, 4.0)))
        rng.shuffle(noise)
        chapters = rng.choice([None, [], sorted(rng.uniform(0.0, at + 60.0) for _ in range(rng.randrange(1, 9)))])
        if noise and chapters and rng.random() < 0.6:
            t, _d = rng.choice(noise)
            chapters = sorted([*chapters, t + rng.uniform(-9.0, 9.0)])
        ids = [c[0] for c in clusters]
        valid = rng.choice([ids, ids, rng.sample(ids, len(ids)), ids[:-1], [*ids, 77]])
        ask_all(clusters, noise, [(valid, rng.random() < 0.85, chapters)], "random")
    return cases


# ---------------------------------------------------------------- chapters

class ChapterRunner:
    def __init__(self, says) -> None:
        self.says = says

    def run(self, cmd, tool_paths):
        assert cmd[:6] == ["ffprobe", "-v", "error", "-show_chapters", "-of", "json"], cmd
        return self.says


def chapter_cases() -> list[dict]:
    def chapters(*starts) -> str:
        return json.dumps({"chapters": [{"id": i, "time_base": "1/1000000000", "start": 0, "start_time": s, "end_time": "9.0",
                                         "tags": {"title": f"Chapter {i + 1}"}} for i, s in enumerate(starts)]}, indent=4)

    texts = [
        chapters("0.000000", "92.050000", "1323.489000", "1413.580000"), chapters("0.000000"), chapters(), '{"chapters": []}', "{}",
        "", '{\n    "chapters": [\n    ]\n}\n', chapters(" 7.25 ", "1e3", "1_0.5", "-3.5", "+4", ".5", "5."),
        chapters("12.5", "abc"), chapters("12.5", ""), chapters(12.5, 3, 0), chapters(True, False), chapters("1.5", None),
        chapters("1e400", "inf", "-Infinity"), chapters("١٢.٥"),
        '{"chapters": [{"id": 0}, {"start_time": "5.5"}, {"id": 2, "end_time": "9"}]}', '{"chapters": null}', '{"chapters": {}}',
        '{"chapters": {"a": 1}}', '{"chapters": [5]}', '{"chapters": ["abc", {"start_time": "2.5"}]}',
        '{"chapters": ["the start_time", {"start_time": "2.5"}]}', '{"chapters": [["x"], {"start_time": "2.5"}]}',
        '{"chapters": [["start_time"], {"start_time": "2.5"}]}', '{"chapters": [null]}', "[]", '"text"', "5", "not json", '{"chapters": [',
        '{"other": 1}', '{"chapters": [{"start_time": [1]}]}', '{"chapters": [{"start_time": {"a": 1}}]}',
    ]
    cases = []
    for text in texts:
        lines: list[str] = []
        times = stepping_run._extract_chapter_times("video.mkv", ChapterRunner(text), {}, lines.append)
        cases.append({"op": "chapters", "text": text, "out": {"times": [bits(t) for t in times or []], "log": lines}})
    return cases


# ---------------------------------------------------------------- the edit list

def anchor_of(data):
    """run.py, "Build final EDL": the three lines that choose where the list starts."""
    first_cluster = min(data.clusters, key=lambda c: c.time_range[0])
    anchor_ms = int(round(first_cluster.mean_delay_ms))
    anchor_raw = first_cluster.mean_delay_ms
    return anchor_ms, anchor_raw


def anchor_out(data):
    if not data.clusters:
        return None
    anchor_ms, anchor_raw = anchor_of(data)
    return [anchor_ms, bits(float(anchor_raw))]


def segments_out(text: str, cuts: list[tuple[float, float]]) -> dict:
    data = read_made(text)
    anchor_ms, anchor_raw = anchor_of(data)
    lines: list[str] = []
    # (run.py hands a cut's delay over twice: as the delay and as the delay with its fraction)
    edl = build_segments_from_splice_points(anchor_ms, anchor_raw, [(t, d, d) for t, d in cuts], lines.append)
    return {"anchor": [anchor_ms, bits(float(anchor_raw))],
            "edl": [[bits(float(s.start_s)), bits(float(s.end_s)), s.delay_ms, bits(float(s.delay_raw))] for s in edl], "log": lines}


def segment_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(clusters, cuts, note="random"):
        text = made_text(clusters)
        cases.append({"op": "segments", "note": note, "text": text, "cuts": [[bits(t), bits(d)] for t, d in cuts],
                      "out": segments_out(text, cuts)})

    add([(0, -345.8, 5.0, 601.0), (1, 1159.9, 603.0, 1317.0), (2, 1243.3, 1319.0, 1409.0)], [(601.9, 1159.9), (1317.8, 1243.3)], "three pieces")
    add([(1, 350.0, 610.0, 1300.0), (0, 100.0, 5.0, 600.0)], [(605.0, 350.0)], "the group that begins first, not the first listed")
    add([(4, 350.0, 5.0, 1300.0), (0, 100.0, 5.0, 600.0)], [(605.0, 350.0)], "two begin at one place: the first listed")
    add([(0, 100.0, 5.0, 600.0)], [], "no cut: one piece")
    add([(0, 100.0, 5.0, 600.0)], [(900.0, 5.0), (300.0, 7.0), (600.0, 6.0)], "cuts out of order are put in order")
    add([(0, 100.0, 5.0, 600.0)], [(300.0, 5.0), (300.0, 7.0), (0.0, 9.0), (300.0, 6.0)], "cuts at one time, and one at 0, keep their order")
    for delay in (0.5, 1.5, 2.5, -0.5, -1.5, -2.5, 0.49999999999999994, -0.4, 1e-9, 123456.5, -123457.5, 99.5, 100.5):
        add([(0, delay, 5.0, 600.0)], [(300.0, delay + 1.0), (600.0, -delay)], "a half goes to the even millisecond")
    add([(0, 100.0, 5.0, 600.0)], [(-2.0, 50.0), (0.0005, 51.0), (0.00049999, 52.0), (12345.6785, 53.0)], "times as they are written")
    for _ in range(60):
        clusters = [(i, round(rng.uniform(-2000.0, 2000.0), rng.choice([0, 1, 3, 9])), rng.choice([5.0, 5.0, rng.uniform(0.0, 900.0)]),
                     1000.0) for i in range(rng.randrange(1, 5))]
        cuts = [(rng.uniform(0.0, 1500.0), rng.choice([rng.uniform(-2000.0, 2000.0), rng.randrange(-50, 50) + 0.5]))
                for _ in range(rng.randrange(0, 6))]
        add(clusters, cuts)
    return cases


# ---------------------------------------------------------------- the edits

RATES = [8000, 16000, 22050, 44100, 48000, 96000, 192000]


def ops_json(ops) -> list:
    return [["S", op.samples] if isinstance(op, Silence) else ["T", op.start, op.end] for op in ops]


def edits_out(edl: list[tuple[float, float]], rate: int, offset: float) -> dict:
    lines: list[str] = []
    segments = [AudioSegment(start_s=t, end_s=t, delay_ms=int(round(d)), delay_raw=d) for t, d in edl]
    try:
        edits = edl_to_edits(segments, rate, offset, lines.append)
    except ValueError as error:
        return {"error": str(error), "log": lines}
    return {"ops": ops_json(edits.ops), "start_delay_ms": bits(edits.start_delay_ms), "start_samples": edits.start_samples,
            "ignored": [[bits(s.at_s), bits(s.step_ms)] for s in edits.ignored_steps], "log": lines}


def edit_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(edl, rate=48000, offset=0.0, note="random"):
        cases.append({"op": "edits", "note": note, "edl": [[bits(t), bits(d)] for t, d in edl], "rate": rate, "offset": bits(offset),
                      "out": edits_out(edl, rate, offset)})

    zetman = [(0.0, -345.8), (601.9, 1159.9), (1317.8, 1243.3)]
    for rate in RATES:
        add(zetman, rate, 0.0, "a cut at the start, then silence twice")
        add(zetman, rate, 345.8, "a start offset that takes the first delay to 0")
        add(zetman, rate, 2000.0, "silence at the start")
    add([], 48000, 0.0, "an empty list is refused")
    add([(0.0, 100.0)], 48000, 0.0, "one piece: its delay and the whole source")
    add([(0.0, 0.0)], 48000, 0.0, "nothing at all: only the source")
    add([(0.0, -0.0)], 48000, -0.0, "minus nought")
    add([(0.0, 5.0)], 48000, 0.0, "a start of 10 ms or less is put in all the same")
    add([(0.0, 0.004)], 48000, 0.0, "a start too small for a sample: nothing")
    add([(0.0, 0.0), (10.0, 10.0)], 48000, 0.0, "a growth of exactly 10 ms is left out")
    add([(0.0, 0.0), (10.0, 10.000001)], 48000, 0.0, "a hair over 10 ms is put in")
    add([(0.0, 0.0), (10.0, 0.3), (20.0, 9.9), (30.0, 19.9), (40.0, 19.9), (50.0, 30.0)], 48000, 0.0,
        "small growths left out one after the other; no change at all says nothing")
    add([(0.0, 100.0), (10.0, 99.999), (20.0, 50.0), (30.0, 49.99)], 48000, 0.0, "any fall is cut, however small")
    add([(0.0, 0.0), (10.0, -0.001)], 48000, 0.0, "a fall too small for a sample: a cut of 0")
    add([(0.0, 500.0), (10.0, -9600.0), (20.0, 0.0)], 48000, 0.0, "a cut longer than the piece it is taken from: refused")
    add([(0.0, 500.0), (10.0, -9600.0)], 48000, 0.0, "the same cut from the last piece, which has no end to check against: taken")
    add([(0.0, 500.0), (10.0, -9500.0), (20.0, 0.0)], 48000, 0.0, "a cut that leaves exactly nothing of its piece: refused")
    add([(0.0, 500.0), (10.0, -9499.0), (20.0, 0.0)], 48000, 0.0, "a cut that leaves a little")
    add([(0.0, -10000.0), (10.0, 0.0)], 48000, 0.0, "a start cut as long as the first piece: refused")
    add([(0.0, -9999.0), (10.0, 0.0)], 48000, 0.0, "a start cut that leaves a little")
    add([(0.0, 0.0), (10.0, 20.0), (10.0, 40.0)], 48000, 0.0, "two entries at one time: the first has no length, refused")
    add([(0.0, 0.0), (20.0, 20.0), (10.0, 40.0)], 48000, 0.0, "entries out of order: refused")
    add([(5.0, 100.0), (10.0, 200.0)], 48000, 0.0, "a first entry not at 0: the source from there")
    # places that fall exactly half way between two samples, and delays that do
    for rate, t in ((2, 0.25), (2, 0.75), (2, 1.25), (4, 0.125), (4, 0.375), (8000, 0.0000625), (8000, 0.0001875), (48000, 1.5 / 48000)):
        add([(0.0, 0.0), (t, 100.0), (t + 1.0, 200.0)], rate, 0.0, "a place half way between two samples")
    for rate, step in ((2, 250.0), (2, 750.0), (2, 1250.0), (8, 62.5), (8, 187.5), (1000, 12.5), (1000, 13.5)):
        add([(0.0, 0.0), (10.0, step), (20.0, 0.0)], rate, 0.0, "a step of half a sample, up and down")
    for rate, delay in ((2, 250.0), (2, 750.0), (2, -250.0), (2, -750.0), (1000, 0.5), (1000, 1.5), (1000, -0.5), (1000, -1.5)):
        add([(0.0, delay)], rate, 0.0, "a start of half a sample: away from 0")
    for _ in range(260):
        rate = rng.choice([*RATES, 44100, 48000, 48000, 1, 3, 999, 47999])
        t, delay, edl = 0.0, rng.choice([0.0, rng.uniform(-1500.0, 1500.0), float(rng.randrange(-500, 500))]), []
        for _ in range(rng.randrange(1, 7)):
            edl.append((t, delay))
            t += rng.choice([rng.uniform(0.01, 900.0), rng.uniform(0.0, 0.3), float(rng.randrange(1, 600))])
            delay += rng.choice([rng.uniform(-2000.0, 2000.0), rng.uniform(-12.0, 12.0), 10.0, 0.0, float(rng.randrange(-90, 90)),
                                 rng.uniform(-40.0, 40.0)])
        offset = rng.choice([0.0, 0.0, rng.uniform(-800.0, 800.0), float(rng.randrange(0, 3000)), -edl[0][1]])
        add(edl, rate, offset)
    return cases


def render_cases(rng: random.Random) -> list[dict]:
    cases = []

    def add(pcm, channels, ops, note="random"):
        made = tuple(Silence(o[1]) if o[0] == "S" else Take(o[1], o[2]) for o in ops)
        out = render_edits(np.array(pcm, dtype=np.int32), channels, made)
        assert out.dtype == np.int32
        cases.append({"op": "render", "note": note, "pcm": pcm, "channels": channels, "ops": ops, "out": [int(v) for v in out]})

    ten = list(range(1, 11))
    add(ten, 1, [["T", 0, None]], "the whole source")
    add(ten, 1, [["S", 3], ["T", 0, None]], "silence first")
    add(ten, 1, [["T", 2, None]], "a cut at the start")
    add(ten, 1, [["T", 0, 4], ["S", 2], ["T", 4, None]], "silence put in")
    add(ten, 1, [["T", 0, 4], ["T", 7, None]], "samples cut out")
    add(ten, 1, [["T", 0, 4], ["T", 4, 25]], "a piece that ends past the source ends with it")
    add(ten, 1, [["T", 0, 4], ["T", 12, 25], ["T", 30, None]], "pieces past the source's end are nothing")
    add(ten, 1, [], "no edit: nothing")
    add([], 1, [["S", 2], ["T", 0, None]], "no samples at all")
    add(ten, 2, [["S", 1], ["T", 1, 3], ["S", 2], ["T", 4, None]], "two channels: a moment is two samples")
    add(ten[:9], 2, [["T", 0, None]], "an odd sample out at the end is left")
    add([2**31 - 1, -(2**31), 0, -1], 1, [["T", 0, None], ["S", 1]], "the largest and the smallest")
    for _ in range(40):
        channels = rng.choice([1, 1, 2, 6])
        pcm = [rng.randrange(-(2**31), 2**31) for _ in range(rng.randrange(0, 40) * channels)]
        ops, at = [], 0
        for _ in range(rng.randrange(1, 6)):
            if rng.random() < 0.4:
                ops.append(["S", rng.randrange(1, 5)])
            else:
                start = at + rng.randrange(0, 6)
                at = start + rng.randrange(1, 12)
                ops.append(["T", start, at])
        if rng.random() < 0.5:
            ops.append(["T", at + rng.randrange(0, 4), None])
        add(pcm, channels, ops)
    return cases


def timeline_cases(rng: random.Random) -> list[dict]:
    pairs = [(601.0, -345.8), (603.0, 1159.9), (0.0, 0.0), (0.0, -0.0), (1e-9, 1e9), (1319.0, 1243.3)]
    pairs += [(rng.uniform(0.0, 9000.0), rng.uniform(-5000.0, 5000.0)) for _ in range(80)]
    return [{"op": "timeline", "t": bits(t), "delay": bits(d), "out": [bits(ref_to_src2(t, d)), bits(src2_to_ref(t, d))]} for t, d in pairs]


def main() -> None:
    rng = random.Random(20261204)
    cases = [*data_cases(rng), *load_cases(), *zone_cases(rng), *chapter_cases(), *segment_cases(rng), *edit_cases(rng), *render_cases(rng),
             *timeline_cases(rng)]
    counts: dict[str, int] = {}
    for case in cases:
        counts[case["op"]] = counts.get(case["op"], 0) + 1
    OUT.write_text(json.dumps({"python": sys.version.split()[0], "numpy": np.__version__, "cases": cases}, indent=None, ensure_ascii=False)
                   + "\n", encoding="utf-8")
    refused = sum(1 for c in cases if c["op"] == "edits" and "error" in c["out"])
    recovered = sum(1 for c in cases if c["op"] in ("zones", "data") for a in c["asks"] if any("RECOVERED" in line for line in a["out"]["log"]))
    print(f"{OUT.relative_to(ROOT)}: {len(cases)} cases {counts}; {refused} edit lists refused, {recovered} zones given back; "
          f"{OUT.stat().st_size} bytes")


if __name__ == "__main__":
    main()
