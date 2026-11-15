"""Reference for src/subtitles/stepping, json_form and diagnostics: the
Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_track_extras.py

Writes tests/data/track_extras.json. The native code is run on the same
cases by `vsg-unit track-extras`.

  stepping   a track's lines moved by an audio edit list, in each mode
  json       a track's JSON form (save_json) after real operations, as text
  raw_times  the times of an ASS file's first lines, as written
  precision  how many digits a written time has after its point
  time_text  a written time as milliseconds

The moment an operation was applied is part of a track's JSON form; here it
is set to a fixed moment on both sides.
"""

import json
import math
import random
import sys
from collections import Counter
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.correction.stepping.types import AudioSegment  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.subtitles.data import SubtitleData, SubtitleEvent  # noqa: E402
from vsg_core.subtitles.diagnostics import check_timestamp_precision, parse_ass_time_str, read_raw_ass_timestamps  # noqa: E402
from vsg_core.subtitles.operations import style_ops  # noqa: E402
from vsg_core.subtitles.operations.stepping import apply_stepping  # noqa: E402
from vsg_core.subtitles.parsers.ass_parser import parse_ass_file  # noqa: E402
from vsg_core.subtitles.parsers.srt_parser import parse_srt_file, parse_vtt_file  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.time_based import TimeBasedSync  # noqa: E402

TMP = ROOT / "build" / "gen-track-extras-tmp"
WHEN = datetime(2026, 1, 2, 3, 4, 5, 678901)


def bits(x) -> float:
    x = float(x)
    assert math.isfinite(x)
    return x


def value(v):
    if isinstance(v, dict):
        return {"named": [[k, value(x)] for k, x in v.items()]}
    if isinstance(v, (list, tuple)):
        return [value(x) for x in v]
    return v


class Runner:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def _log_message(self, message: str) -> None:
        self.lines.append(message)


# ---- stepping ----

EDLS = {
    "none": [],
    "one": [[0.0, 600.0, 100, 100.4]],
    "two": [[0.0, 300.0, 100, 100.4], [300.0, 600.0, 350, 350.25]],
    "three": [[0.0, 100.0, -50, -50.5], [100.0, 200.0, 200, 199.75], [200.0, 600.0, -1000, -1000.125]],
    "back_to_start": [[0.0, 100.0, 0, 0.0], [100.0, 200.0, 500, 500.0], [200.0, 600.0, 0, 0.0]],
    "unsorted": [[300.0, 600.0, 350, 350.25], [0.0, 300.0, 100, 100.4], [150.0, 300.0, 200, 200.0]],
    "late_start": [[50.0, 300.0, 100, 100.0], [300.0, 600.0, 400, 400.5]],
    "same_start": [[0.0, 100.0, 10, 10.0], [100.0, 100.0, 20, 20.0], [100.0, 600.0, 35, 35.5]],
    "same_delay": [[0.0, 100.0, 80, 80.0], [100.0, 600.0, 80, 80.0]],
    "close": [[0.0, 10.0, 0, 0.0], [10.0, 10.5, 100, 100.0], [10.5, 11.0, 300, 300.0], [11.0, 600.0, 50, 50.0]],
    "whole_delays_only": [[0.0, 300.0, 100, 0.0], [300.0, 600.0, 350, 0.0]],
    # a second of another delay, then back: a line over it lasts longest under the first delay, in two stretches
    "there_and_back": [[0.0, 10.0, 0, 0.0], [10.0, 11.0, 400, 400.0], [11.0, 600.0, 0, 0.0]],
    # delays that are no exact binary fractions: the changes added up one by one are not the last delay minus the first
    # (0.2 - 0.0) + (0.9 - 0.2) is 0.8999999999999999, not 0.9: it shows as the largest move
    "inexact": [[0.0, 100.0, 0, 0.0], [100.0, 200.0, 0, 0.2], [200.0, 600.0, 1, 0.9]],
}


def stepping_lines(rng: random.Random) -> list[list]:
    lines = []
    for boundary in (0.0, 10.0, 10.5, 11.0, 50.0, 100.0, 150.0, 200.0, 300.0):
        ms = boundary * 1000
        lines += [[ms - 2000, ms - 500, False], [ms - 500, ms + 500, False], [ms - 100, ms + 900, False], [ms - 900, ms + 100, False], [ms, ms + 1000, False],
                  [ms - 1000, ms, False], [ms - 500, ms + 500.0001, False], [ms + 0.5, ms + 0.5, False], [ms + 300, ms - 300, False], [ms - 1, ms + 1, True]]
    lines += [[rng.uniform(0, 400000), 0, i % 6 == 1] for i in range(40)]
    for line in lines[-40:]:
        line[1] = line[0] + rng.choice([0.0, 800.0, 2500.0, 120000.0, rng.uniform(1, 9000)])
    lines += [[9500.0, 11500.0, False], [9000.0, 320000.0, False], [-5000.0, -1000.0, False], [0.0, 0.0, False], [9200.0, 11900.0, False], [9900.0, 11300.0, False]]
    return lines


def stepping_cases() -> list[dict]:
    cases = []
    rng = random.Random("stepping")
    lines = stepping_lines(rng)
    for name, edl in EDLS.items():
        for mode in ("start", "midpoint", "majority", "nearest"):
            data = SubtitleData(events=[SubtitleEvent(start_ms=a, end_ms=b, text="x", is_comment=c) for a, b, c in lines])
            runner = Runner()
            result = apply_stepping(data, [AudioSegment(start_s=s, end_s=e, delay_ms=d, delay_raw=r) for s, e, d, r in edl], mode, runner)
            record = data.operations[0] if data.operations else None
            cases.append({"op": "stepping", "edl_name": name, "edl": edl, "mode": mode, "lines": lines,
                          "out": {"result": [result.success, result.operation, result.events_affected, result.styles_affected, result.summary,
                                             [[k, value(v)] for k, v in result.details.items()], result.error],
                                  "record": None if record is None else [record.operation, [[k, value(v)] for k, v in record.parameters.items()],
                                                                         record.events_affected, record.styles_affected, record.summary],
                                  "log": runner.lines, "events": [[bits(e.start_ms), bits(e.end_ms)] for e in data.events]}})
    return cases


# ---- the JSON form ----

ASS = """[Script Info]
; made for the reference
Title: Extras "quoted" \\ and a tab\there
ScriptType: v4.00+
; a second note
PlayResX: 1280
PlayResY: 720
ScaledBorderAndShadow: yes

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
Style: Sign,Verdana 日本,35.5,&H0000FFFF,&H000000FF,&H00000000,&H80000000,-1,0,0,0,90,110,1.5,0,1,3.5,0,8,30,40,25,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:01.00,0:00:02.50,Default,Actor "A",0,0,0,,plain \\N two lines {\\i1}italic{\\i0}
Dialogue: 2,0:00:02.00,0:00:03.00,Sign,,20,30,40,Banner;15;0;60,{\\pos(640,360)\\fs30}café 日本語 \x01 \x7f   end
Comment: 0,0:00:05.00,0:00:06.00,Default,,0,0,0,,a note
Dialogue: 0,0:01:00.00,0:01:02.00,Default,,0,0,0,,{=3=12}with extradata
Dialogue: 0,1:00:00.00,1:00:05.25,Missing,,0,0,0,,the last line
"""

SRT = "1\n00:00:01,000 --> 00:00:02,500\nfirst <i>line</i>\n\n7\n00:00:03,000 --> 00:00:04,000\nsecond\nline\n\n"
VTT = "WEBVTT\n\n00:01.000 --> 00:02.000\nhello\n\n00:03.000 --> 00:04.500\n<b>bold</b>\n"

STEPS = {  # what is done to the track before it is written, in order
    "untouched": [],
    "mkvmerge_sync": [["sync", 1001.0, False]],
    "raw_sync": [["sync", -250.5, True]],
    "rescale": [["rescale", [1920, 1080]]],
    "filter": [["filter", ["Sign", "Nothing"], "exclude", [1], [0]]],
    "stepping": [["stepping", "three", "majority"]],
    "fonts_and_size": [["font", [["Arial", "Noto Sans"], ["Verdana 日本", "DejaVu"]]], ["size", 1.25]],
    "everything": [["filter", ["Missing"], "exclude", [], []], ["stepping", "two", "start"], ["sync", 41.708333333333336, True], ["font", [["Arial", "Noto Sans"]]],
                   ["rescale", [720, 480]], ["size", 0.8]],
    "nothing_happens": [["size", 1.0], ["font", []], ["filter", [], "exclude", [], []], ["stepping", "none", "start"]],
}


def json_case(kind: str, text: str, path: str, steps_name: str) -> dict:
    TMP.mkdir(parents=True, exist_ok=True)
    file = TMP / f"in.{kind}"
    file.write_bytes(text.encode("utf-8"))
    data = {"ass": parse_ass_file, "srt": parse_srt_file, "vtt": parse_vtt_file}[kind](file)
    data.source_path = Path(path) if path else None
    for step in STEPS[steps_name]:
        if step[0] == "sync":
            TimeBasedSync().apply(data, step[1], 0.0, settings=AppSettings(time_based_use_raw_values=step[2]))
        elif step[0] == "rescale":
            style_ops.apply_rescale(data, tuple(step[1]))
        elif step[0] == "filter":
            style_ops.apply_style_filter(data, step[1], step[2], forced_include=step[3], forced_exclude=step[4])
        elif step[0] == "stepping":
            apply_stepping(data, [AudioSegment(start_s=s, end_s=e, delay_ms=d, delay_raw=r) for s, e, d, r in EDLS[step[1]]], step[2])
        elif step[0] == "font":
            style_ops.apply_font_replacement(data, dict(step[1]))
        elif step[0] == "size":
            style_ops.apply_size_multiplier(data, step[1])
    for record in data.operations:
        record.timestamp = WHEN
    out = TMP / "out.json"
    data.save_json(out)
    written = out.read_bytes()
    json.loads(written)  # (it is JSON)
    steps = [[*step[:1], EDLS[step[1]], *step[2:]] if step[0] == "stepping" else step for step in STEPS[steps_name]]
    return {"op": "json", "kind": kind, "text": text.encode("utf-8").hex(), "path": path, "steps_name": steps_name, "steps": steps, "when": WHEN.isoformat(),
            "out": written.hex()}


def json_cases() -> list[dict]:
    cases = [json_case("ass", ASS, "/subs/Show (2024)/track 3.ass", name) for name in STEPS]
    cases += [json_case("srt", SRT, "/subs/in.srt", name) for name in ("untouched", "raw_sync", "rescale")]
    cases += [json_case("vtt", VTT, "in.vtt", name) for name in ("untouched", "raw_sync")]
    cases += [json_case("ass", ASS, path, "untouched") for path in ("", "relative/../odd//path/./x.ass", "/")]
    cases.append(json_case("ass", "[Script Info]\nTitle: no styles, no lines\n", "/e.ass", "untouched"))
    cases.append(json_case("ass", "", "/empty.ass", "raw_sync"))
    cases.append(json_case("srt", "", "/empty.srt", "untouched"))
    # a track that was not read from a file: its lines have no place in one
    for steps in ([], [["sync", 12.5, True]]):
        lines = [[1000.0, 2000.5, False, "made, not read"], [0.0, 0.0, True, "a note"], [-3.25, 1e7, False, "third"]]
        data = SubtitleData(events=[SubtitleEvent(start_ms=a, end_ms=b, text=t, is_comment=c) for a, b, c, t in lines])
        for step in steps:
            TimeBasedSync().apply(data, step[1], 0.0, settings=AppSettings(time_based_use_raw_values=step[2]))
        for record in data.operations:
            record.timestamp = WHEN
        out = TMP / "out.json"
        data.save_json(out)
        cases.append({"op": "json", "kind": "lines", "lines": lines, "path": "", "steps_name": "built", "steps": steps, "when": WHEN.isoformat(),
                      "out": out.read_bytes().hex()})
    return cases


# ---- the diagnostics ----

RAW = [ASS, "", "nothing here", "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,x", "Dialogue: 0,0:00:01.000,0:00:02.5,Default,,0,0,0,,x\n",
       "Dialogue:0,0:00:01.00,0:00:02.00,,rest\nComment:  \t7,1:2:3.4,5:6:7.8,S t y l e,rest\n", " Dialogue: 0,0:00:01.00,0:00:02.00,Default,x\n",
       "dialogue: 0,0:00:01.00,0:00:02.00,Default,x\n", "Dialogue: 0,0:00:01.00,0:00:02.00,Default\nDialogue: 1,0:00:03.00,0:00:04.00,Second,x\n",
       "Dialogue: 0,0:00:01,0:00:02.00,Default,x\n", "Dialogue: ,0:00:01.00,0:00:02.00,Default,x\n", "Dialogue: 0,0:00:01.00 ,0:00:02.00,Default,x\n",
       "Dialogue:\n\n 0,0:00:01.00,0:00:02.00,Default,x\n", "Dialogue: 0,0:00:01.00,0:00:02.00,Default,\nDialogue: 0,0:00:03.00,0:00:04.00,D,\n",
       "Dialogue: ٠,١:٢:٣.٤,0:00:02.00,Default,x\n", "x\r\nDialogue: 0,0:00:01.00,0:00:02.00,CRLF,x\r\nComment: 0,0:00:03.00,0:00:04.00,Two,x\r\n",
       "Dialogue: 0,0:00:01.00,0:00:02.00,A,Dialogue: 0,0:00:03.00,0:00:04.00,B,\n", "Format: Layer\nDialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,x\n" * 9]

TIMES = ["0:00:00.00", "0:00:01.5", "1:23:45.678", "0:00:00", "0:00", "", " 0:00:01.00 ", "0:00:01.00.5", "0.5", "a:b:c.d", "0:00:0x.00", "-1:00:00.00", "0:-1:00.00",
         "0:00:01.", "0:00:.50", "0:00:01,50", "1_0:00:00.00", "١:٢:٣.٤", "99999:59:59.99", "0:0:0.0", "+1:+2:+3.+4", "0:00:01.5e1", ".", "..", "1.2.3", "1:2:3:4", "0:0:0:0.5", "1:2:3:", ":::", "1:2"]


def diagnostic_cases() -> list[dict]:
    TMP.mkdir(parents=True, exist_ok=True)
    cases = []
    for text in RAW:
        file = TMP / "raw.ass"
        file.write_bytes(text.encode("utf-8"))
        for most in (0, 1, 3, 5, 100):
            cases.append({"op": "raw_times", "text": text.encode("utf-8").hex(), "max": most, "out": [list(t) for t in read_raw_ass_timestamps(file, max_events=most)]})
    cases.append({"op": "precision", "times": TIMES, "out": [check_timestamp_precision(t) for t in TIMES]})
    cases.append({"op": "time_text", "times": TIMES, "out": [bits(parse_ass_time_str(t)) for t in TIMES]})
    return cases


def main() -> None:
    cases = stepping_cases() + json_cases() + diagnostic_cases()
    out = ROOT / "tests" / "data" / "track_extras.json"
    out.write_text(json.dumps({"made_with": "the Python app's operations/stepping.py, SubtitleData.save_json and diagnostics/timestamp_debug.py", "cases": cases},
                              ensure_ascii=True, separators=(",", ":")) + "\n", encoding="utf-8")
    print(len(cases), dict(Counter(c["op"] for c in cases)), out.stat().st_size, "bytes")
    stepping = [c for c in cases if c["op"] == "stepping"]
    print("adjusted", sum(c["out"]["result"][2] for c in stepping), "spanning logs", sum(any("span" in line for line in c["out"]["log"]) for c in stepping))
    print("raw times found", Counter(len(c["out"]) for c in cases if c["op"] == "raw_times"))


if __name__ == "__main__":
    main()
