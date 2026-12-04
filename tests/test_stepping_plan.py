"""Stepping correction from the analysis to the edits in samples
(src/stepping: data_io.h, edl.h, edits.h, timeline.h) against the Python app.

tests/data/stepping_plan.json holds inputs and what the Python app gave for
each (written by tests/reference/gen_stepping_plan.py): a stepped analysis
kept as a file (its name and bytes), read back; the stretches in which the
delay changes, with a small group given back at a chapter mark; a file's
chapter marks as ffprobe prints them; the edit list for places to cut; the
edits it makes of samples; edits carried out. vsg-unit runs the native code
on the same inputs.

Then the commands (`vsg stepping zones`, `vsg stepping edits`), and one
check that owes nothing to Python: a made track whose second half sits 50 ms
off, put right by the edits and held against the track it was made from."""

import json
import struct
import subprocess
import sys
from collections import Counter

import pytest

from helpers import FFMPEG, ROOT, VSG, VSG_UNIT, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

DATA = ROOT / "tests" / "data" / "stepping_plan.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]

DATA_UNREADABLE = 750  # message numbers (src/base/msg.h)
EDITS_REFUSED = 752
REQUEST_INVALID = 753
PLAN_INVALID = 600


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


def unit(cases: list, folder) -> list:
    asked = folder / "cases.json"
    asked.write_text(json.dumps({"cases": cases}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "stepping", str(asked), str(folder / "work")], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


@pytest.fixture(scope="module")
def ours(tmp_path_factory):
    folder = tmp_path_factory.mktemp("stepping_plan")
    out = subprocess.run([str(VSG_UNIT), "stepping", str(DATA), str(folder)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def same(case: dict, mine) -> bool:
    op, want = case["op"], case["out"] if "out" in case else None
    if op == "data":
        got = dict(mine)
        asks, again = got.pop("asks", None), got.pop("same_again", None)
        return got == want and asks == [a["out"] for a in case["asks"]] and again is True
    if op == "zones":
        return mine == {"asks": [a["out"] for a in case["asks"]]}
    if op == "load" and "error" in want:
        return mine == {"error": DATA_UNREADABLE}  # (whatever Python raised: one message here)
    if op == "edits" and "error" in want:
        return mine == {"error": want["error"], "msg": EDITS_REFUSED, "log": want["log"]}
    return mine == want


def test_same_as_python(ours):
    assert len(ours) == len(CASES)
    wrong = [(n, case, mine) for n, (case, mine) in enumerate(zip(CASES, ours)) if not same(case, mine)]
    shown = [f'case {n} ({c["op"]}, {c.get("note", "")}): ours {json.dumps(mine)[:700]}\n  Python {json.dumps(c.get("out", c.get("asks")))[:700]}'
             for n, c, mine in wrong[:8]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {"data", "load", "zones", "chapters", "segments", "edits", "render", "timeline"}
    # the kept analysis: every made run that is stepped, small and large, names with spaces and letters outside ASCII
    data = [c for c in CASES if c["op"] == "data"]
    assert len(data) >= 20 and any("text" in c["out"] for c in data) and {c["out"]["folder"] for c in data} == {"stepping_data"}
    assert {"Source_2_1.json", "A_B__C_3.json", "Quelle_ä_2_2.json"} <= {c["out"]["name"] for c in data}
    assert any(c["out"]["noise"] for c in data) and any(len(c["out"]["valid"]) < 3 for c in data)
    loads = [c for c in CASES if c["op"] == "load"]
    assert sum("error" in c["out"] for c in loads) >= 8 and sum("error" not in c["out"] for c in loads) >= 5
    # the zones: every line the builder logs, and the noise recovery's every way out
    lines = [line for c in CASES if c["op"] in ("data", "zones") for a in c["asks"] for line in a["out"]["log"]]
    for start in ("[EDL Builder] No valid clusters", "[EDL Builder] Only one valid cluster", "[EDL Builder] Transition 3:",
                  "[EDL Builder] RECOVERED Transition (from 2 noise points)", "[EDL Builder] RECOVERED Transition (from 37 noise points)",
                  "[EDL Builder] Found 1 transition zone(s)", "[EDL Builder] Found 4 transition zone(s)"):
        assert any(line.startswith(start) for line in lines), start
    asks = [a for c in CASES if c["op"] == "zones" for a in c["asks"]]
    given_back = [a for a in asks if any("RECOVERED" in line for line in a["out"]["log"])]
    not_given = [a for a in asks if a["recover"] and a["chapters"] and not any("RECOVERED" in line for line in a["out"]["log"])]
    assert len(given_back) >= 30 and len(not_given) >= 30
    assert any(not a["recover"] for a in asks) and any(a["chapters"] is None for a in asks) and any(a["chapters"] == [] for a in asks)
    # the edits: each kind of line, each refusal
    edits = [c for c in CASES if c["op"] == "edits"]
    said = [line for c in edits for line in c["out"]["log"]]
    for part in ("samples of silence", "-> cut ", ": insert ", ": remove ", "step ignored (<= 10 ms)"):
        assert sum(part in line for line in said) >= 20, part
    refused = Counter(c["out"]["error"].split(" at ")[0] for c in edits if "error" in c["out"])
    assert set(refused) == {"empty EDL", "segment"} and refused["segment"] >= 20
    assert any(c["out"].get("ignored") for c in edits) and len({c["rate"] for c in edits}) >= 10
    assert sum(1 for c in CASES if c["op"] == "chapters" and c["out"]["times"]) >= 8
    assert sum(1 for c in CASES if c["op"] == "chapters" and not c["out"]["times"]) >= 15


def test_values_of_another_kind_are_refused(tmp_path):
    """The Python loader takes whatever a file holds (a group's id as a text, a time range of one number) and fails
    later, where it is used. Here the file is refused when read."""
    good = next(c["text"] for c in CASES if c["op"] == "load" and "error" not in c["out"] and '"cluster_id": 0' in c["text"])
    broken = [good.replace('"cluster_id": 0', '"cluster_id": "0"'), good.replace('"accepted": true', '"accepted": "yes"'),
              good.replace('"track_id": 1', '"track_id": 1.5'), good.replace('"source_key": "Source 2"', '"source_key": 2'),
              good.replace('"time_range": [\n        5.0,\n        600.0\n      ]', '"time_range": [\n        5.0\n      ]'),
              good.replace('"delay_ms": 100', '"delay_ms": true'), good.replace('"start_s": 5.0', '"start_s": "5.0"'),
              good.replace('"chunk_numbers": [\n        1,', '"chunk_numbers": [\n        1.5,')]
    assert len(set(broken)) == 8 and good not in broken
    assert unit([{"op": "load", "text": text} for text in broken], tmp_path) == [{"error": DATA_UNREADABLE}] * 8


# ---------------------------------------------------------------- the commands

def made(note: str) -> dict:
    return next(c for c in CASES if c.get("note") == note)


def zone_dicts(listed: list) -> list:
    keys = ("ref_start_s", "ref_end_s", "delay_before_ms", "delay_after_ms", "correction_ms")
    return [dict(zip(keys, (number(b) for b in zone))) for zone in listed]


def info_lines(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


def in_order(part: list[str], whole: list[str]) -> bool:
    it = iter(whole)
    return all(line in it for line in part)


@pytest.fixture(scope="module")
def command_file(tmp_path_factory):
    """The made data file of the commands' case, and a media file with chapter marks at 0 and 2 s."""
    folder = tmp_path_factory.mktemp("stepping_command")
    (folder / "data.json").write_text(made("the command's file")["text"], encoding="utf-8")
    (folder / "chapters.txt").write_text(";FFMETADATA1\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=2000\ntitle=One\n"
                                          "[CHAPTER]\nTIMEBASE=1/1000\nSTART=2000\nEND=3000\ntitle=Two\n", encoding="utf-8")
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=3:r=48000", "-i", str(folder / "chapters.txt"),
                    "-map", "0:a", "-map_metadata", "1", "-map_chapters", "1", "-c:a", "flac", str(folder / "marked.mka")], check=True)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=3:r=48000", "-c:a", "flac", str(folder / "plain.mka")],
                   check=True)
    return folder


def test_zones_command(config, command_file):
    case = made("the command's file")
    with_marks, without, one_group = (a["out"] for a in case["asks"])
    data = str(command_file / "data.json")

    run = vsg(config, "stepping", "zones", data)
    assert run.status == "ok"
    event = run.one("stepping_zones")
    assert event["zones"] == zone_dicts(without["zones"]) and len(event["zones"]) == 1
    assert (event["source_key"], event["track_id"], event["windows"], event["clusters"], event["noise_points"]) == ("Source 2", 1, 0, 2, 2)
    assert event["valid_clusters"] == [0, 1] and event["chapter_times"] is None
    assert in_order(without["log"], info_lines(run))

    # a file's chapter marks, read by ffprobe: the two windows in no group lie at the second one
    run = vsg(config, "--chapters-of", str(command_file / "marked.mka"), "stepping", "zones", data)
    assert run.status == "ok"
    event = run.one("stepping_zones")
    assert event["chapter_times"] == [0.0, 2.0]
    assert event["zones"] == zone_dicts(with_marks["zones"]) and len(event["zones"]) == 2
    assert in_order(["[SteppingCorrection] 2 chapter markers found", *with_marks["log"]], info_lines(run))
    # a file without chapters: asked for, none there
    run = vsg(config, "--chapters-of", str(command_file / "plain.mka"), "stepping", "zones", data)
    assert run.status == "ok" and run.one("stepping_zones")["chapter_times"] == []
    assert run.one("stepping_zones")["zones"] == zone_dicts(without["zones"])

    run = vsg(config, "--groups", "1", "stepping", "zones", data)
    assert run.status == "ok" and run.one("stepping_zones")["zones"] == [] and run.one("stepping_zones")["valid_clusters"] == [1]
    assert in_order(one_group["log"], info_lines(run))

    run = vsg(config, "--groups", "0,5", "stepping", "zones", data)
    assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1 and not run.of("stepping_zones")
    run = vsg(config, "stepping", "zones", str(command_file / "not there.json"))
    assert run.status == "failed" and len(run.log(DATA_UNREADABLE)) == 1
    run = vsg(config, "stepping", "zones", str(command_file / "chapters.txt"))
    assert run.status == "failed" and len(run.log(DATA_UNREADABLE)) == 1
    run = vsg(config, "--chapters-of", str(command_file / "not there.mka"), "stepping", "zones", data)
    assert run.status == "failed" and not run.of("stepping_zones")


def plan_text(ops: list) -> str:
    return " ".join(f"S{o[1]}" if o[0] == "S" else f"T{o[1]}-{'' if o[2] is None else o[2]}" for o in ops)


def test_edits_command(config, tmp_path):
    pieces = made("three pieces")
    (tmp_path / "data.json").write_text(pieces["text"], encoding="utf-8")
    cuts = [{"src2_time_s": number(t), "delay_after_ms": number(d)} for t, d in pieces["cuts"]]
    (tmp_path / "cuts.json").write_text(json.dumps({"cuts": cuts}), encoding="utf-8")
    edl = [[b[0], b[3]] for b in pieces["out"]["edl"]]  # (each entry's time and its delay with its fraction)

    for rate, offset in ((48000, 0.0), (44100, 345.8), (96000, 2000.0)):
        want = next(c for c in CASES if c["op"] == "edits" and c["edl"] == edl and c["rate"] == rate and number(c["offset"]) == offset)["out"]
        run = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / "cuts.json"), str(rate),
                  *([str(offset)] if offset else []))
        assert run.status == "ok", run.events
        event = run.one("stepping_edits")
        assert event["ops"] == want["ops"] and event["plan"] == plan_text(want["ops"])
        assert (event["rate"], event["start_offset_ms"], event["start_delay_ms"], event["start_samples"]) == (
            rate, offset, number(want["start_delay_ms"]), want["start_samples"])
        assert [(s["start_s"], s["end_s"], s["delay_ms"], s["delay_raw"]) for s in event["segments"]] == [
            (number(s[0]), number(s[1]), s[2], number(s[3])) for s in pieces["out"]["edl"]]
        assert event["ignored_steps"] == []
        assert in_order([*pieces["out"]["log"], *want["log"]], info_lines(run))

    # a step too small to put in is reported
    (tmp_path / "small.json").write_text(json.dumps({"cuts": [{"src2_time_s": 100.0, "delay_after_ms": -340.0}]}), encoding="utf-8")
    run = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / "small.json"), "48000")
    assert run.status == "ok" and run.one("stepping_edits")["ignored_steps"] == [{"at_s": 100.0, "step_ms": pytest.approx(5.8, abs=1e-9)}]
    assert run.one("stepping_edits")["plan"] == "T16598-4800000 T4800000-"

    # refused: a cut longer than its piece; an edit list the finisher could not carry out; what cannot be read
    (tmp_path / "long.json").write_text(json.dumps({"cuts": [{"src2_time_s": 10.0, "delay_after_ms": -99999.0},
                                                              {"src2_time_s": 20.0, "delay_after_ms": 0.0}]}), encoding="utf-8")
    run = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / "long.json"), "48000")
    assert run.status == "failed" and not run.of("stepping_edits")
    refusal = [e["text"] for e in run.log(EDITS_REFUSED)]
    assert len(refusal) == 1 and refusal[0].startswith("segment at 10.000s is shorter than the 47833")
    assert refusal[0].endswith("-sample cut at its start")
    (tmp_path / "last.json").write_text(json.dumps({"cuts": [{"src2_time_s": 10.0, "delay_after_ms": -99999.0}]}), encoding="utf-8")
    run = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / "last.json"), "48000")
    assert run.status == "ok"  # (the last piece has no end to hold a cut against: the Python app's rule, kept)
    for name, text in (("no.json", "{"), ("none.json", "{}"), ("kind.json", '{"cuts": [{"src2_time_s": "1", "delay_after_ms": 2}]}')):
        (tmp_path / name).write_text(text, encoding="utf-8")
        run = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / name), "48000")
        assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1, name
    run = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / "not there.json"), "48000")
    assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1
    run = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / "cuts.json"), "0")
    assert run.status == "failed" and len(run.log(REQUEST_INVALID)) == 1
    run = vsg(config, "stepping", "edits", str(tmp_path / "not there.json"), str(tmp_path / "cuts.json"), "48000")
    assert run.status == "failed" and len(run.log(DATA_UNREADABLE)) == 1


def test_usage(config, tmp_path):
    for args in (["stepping"], ["stepping", "zones"], ["stepping", "something", "x"], ["stepping", "zones", "a", "b"],
                 ["stepping", "edits", "a", "b"], ["stepping", "edits", "a", "b", "rate"], ["stepping", "edits", "a", "b", "48000", "x"],
                 ["--groups", "a", "stepping", "zones", "x"]):
        out = subprocess.run([str(VSG), "--config", str(config), *args], capture_output=True, text=True, timeout=60)
        assert out.returncode == 2, args


# ---------------------------------------------------------------- against the truth

def test_a_stepped_track_is_put_right(config, tmp_path):
    """Four seconds of noise at 8 kHz; the "source" has it 100 ms later for its first two seconds and 50 ms later
    after that (as when 50 ms were taken out of it at 2 s). With the delays the analysis would report for it (-100
    ms, then -50 ms) and the cut at 2 s, the edits put every sample where the first track has it: what was taken
    out comes back as silence, and nothing else differs."""
    rate = 8000
    base = gpu_signals.noise("stepping truth", 4 * rate)
    source = gpu_signals.shifted(base, 800)[: 2 * rate] + gpu_signals.shifted(base, 400)[2 * rate:]
    data = {"source_key": "Source 2", "track_id": 0, "windows": [], "noise_points": [],
            "clusters": [{"cluster_id": i, "mean_delay_ms": delay, "std_delay_ms": 0.0, "chunk_count": 0, "chunk_numbers": [], "raw_delays": [],
                          "time_range": [start, end], "mean_match_pct": 100.0, "min_match_pct": 100.0}
                         for i, (delay, start, end) in enumerate([(-100.0, 0.25, 1.5), (-50.0, 2.25, 3.5)])]}
    (tmp_path / "data.json").write_text(json.dumps(data), encoding="utf-8")
    (tmp_path / "cuts.json").write_text(json.dumps({"cuts": [{"src2_time_s": 2.0, "delay_after_ms": -50.0}]}), encoding="utf-8")

    zones = vsg(config, "stepping", "zones", str(tmp_path / "data.json")).one("stepping_zones")["zones"]
    assert zones == [{"ref_start_s": 1.5, "ref_end_s": 2.25, "delay_before_ms": -100.0, "delay_after_ms": -50.0, "correction_ms": 50.0}]
    event = vsg(config, "stepping", "edits", str(tmp_path / "data.json"), str(tmp_path / "cuts.json"), str(rate)).one("stepping_edits")
    assert event["ops"] == [["T", 800, 16000], ["S", 400], ["T", 16000, None]] and event["start_samples"] == -800

    fixed = unit([{"op": "render", "pcm": source, "channels": 1, "ops": event["ops"]}], tmp_path)[0]
    assert len(fixed) == len(base) - 400
    gap = range(15200, 15600)  # (the 50 ms the source does not have)
    assert all(fixed[i] == 0 for i in gap)
    assert all(fixed[i] == base[i] for i in range(len(fixed)) if i not in gap)
    # and without the edits it is not: the plain track is 100 ms off, then 50 ms
    assert sum(source[i] == base[i] for i in range(len(base))) < len(base) // 100
