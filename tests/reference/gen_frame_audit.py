"""Reference for src/subtitles/frame_audit (would centisecond rounding put a
line on another frame?): the Python app's own frame_audit.py gives the
answers.

    cd tests/reference && <python with the app's packages> gen_frame_audit.py

Writes tests/data/frame_audit.json. The native code is run on the same cases
by `vsg-unit frame-audit`; the test compares every count, every issue (floats
bit for bit), the log, the report's text and file name, the summary lines,
and the report again after the save's correction figures were applied.

The timelines and the lines on them are those of gen_subtitle_sync.py, with
lines added for what only the audit looks at (long text, text with line
breaks, text in other scripts, times before 0). The report's date is fixed.
One more case checks Python's str.isalnum() for every character there is
(the report's file name is built with it).
"""

import datetime as real_datetime
import hashlib
import json
import random
import sys
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from gen_subtitle_sync import TIMELINES, bits, grid_of, lines_around  # noqa: E402
from vsg_core.subtitles.data import SubtitleData, SubtitleEvent  # noqa: E402
from vsg_core.subtitles.frame_utils import frame_audit  # noqa: E402
from vsg_core.subtitles.frame_utils.surgical_rounding import surgical_round_batch  # noqa: E402

WHEN = real_datetime.datetime(2026, 11, 28, 9, 5, 7)
WORK = ROOT / "build" / "reference-tmp" / "frame_audit"

TEXTS = [
    "short",
    "exactly forty characters long, this one.",
    "forty-one characters long, this one here.",
    "a much longer line of dialogue that goes on well past the fortieth character",
    "two lines\\Nin the ASS way, the second of them long enough to be cut off",
    "a real line break\nin the text, and then more text to get past forty",
    "日本語の字幕で、四十文字をこえる長さになるように、もうすこし文字をたしておきます。これでじゅうぶん。",
    "émigré café naïve façade — accents and a dash, long enough to be cut somewhere",
    "",
    "\\N\\N\\N",
]
JOBS = ["Episode 01_Source 2", "Show - 01 [BD 1080p] (ABCD1234)_track3", "日本語の名前_字幕", "a/b\\c:d*e?f", "plain.name-1_x", "", "naïve café №5 ½"]


class FixedDatetime(real_datetime.datetime):
    @classmethod
    def now(cls, tz=None):
        return WHEN


def issue_fields(i) -> list:
    return [i.line_index, i.text_preview, i.timestamp_display, bits(i.exact_start_ms), i.rounded_start_ms, i.target_start_frame, i.actual_start_frame,
            i.start_drift, i.start_fix_needed_ms, bits(i.exact_end_ms), i.rounded_end_ms, i.target_end_frame, i.actual_end_frame, i.end_drift,
            i.end_fix_needed_ms, bits(i.original_duration_ms), i.rounded_duration_ms, i.duration_delta_ms, i.issue_type]


def summary(result) -> list[str]:
    """The lines the sync step logs after the audit (sync_dispatcher.py, plugin.py)."""
    lines = []
    total = result.audited_events
    if total > 0:
        lines.append(f"[FrameAudit] Start times OK: {result.start_ok}/{total} ({100 * result.start_ok / total:.1f}%)")
        lines.append(f"[FrameAudit] End times OK: {result.end_ok}/{total} ({100 * result.end_ok / total:.1f}%)")
        if result.has_issues:
            best = min([("floor", result.floor_issues), ("round", result.round_issues), ("ceil", result.ceil_issues)], key=lambda x: x[1])[0]
            lines.append(f"[FrameAudit] Issues found: {len(result.issues)} events with frame drift")
            lines.append(f"[FrameAudit] Suggested rounding mode: {best}")
            if result.predicted_corrections > 0:
                lines.append(f"[FrameAudit] Surgical rounding will correct: {result.predicted_corrections} timing points "
                             f"({result.predicted_correction_events} events)")
        else:
            lines.append("[FrameAudit] No frame drift issues detected")
    return lines


def run(case: dict) -> dict:
    events = [SubtitleEvent(start_ms=a, end_ms=b, text=text, is_comment=c) for a, b, c, text in case["lines"]]
    data = SubtitleData(events=events)
    grid = grid_of(case["grid"])
    log: list[str] = []
    folder = WORK / "reports"
    with mock.patch.object(frame_audit, "datetime", FixedDatetime):
        result = frame_audit.run_frame_audit(data, grid, case["rounding"], case["offset"], case["job"], log.append)
        path = frame_audit.write_audit_report(result, folder, log.append)
    report = path.read_text(encoding="utf-8")
    counts = [result.total_events, result.audited_events, result.start_ok, result.start_early, result.start_late, result.end_ok, result.end_early,
              result.end_late, result.span_ok, result.span_changed, result.duration_unchanged, result.duration_delta_10ms,
              result.duration_delta_frame_time, result.duration_delta_20ms, result.duration_delta_large, result.floor_issues, result.round_issues,
              result.ceil_issues, result.predicted_corrections, result.predicted_correction_events]
    # the report once the save has told the audit what it corrected
    _, stats = surgical_round_batch(events, grid)
    result.apply_correction_stats(stats)
    with mock.patch.object(frame_audit, "datetime", FixedDatetime):
        after = frame_audit.write_audit_report(result, folder).read_text(encoding="utf-8")
    return {"fps": bits(result.fps), "frame_duration_ms": bits(result.frame_duration_ms), "grid_label": result.grid_label, "counts": counts,
            "issues": [issue_fields(i) for i in result.issues], "log": [line.replace(str(folder), "<folder>") for line in log],
            "report_name": path.name, "report": report, "summary": summary(result), "report_after_save": after}


def main() -> None:
    rng = random.Random(20261128)
    cases = []
    specs = [{"table": name} for name in ("film", "film_start_83", "film_fine", "ntsc", "film_hole", "creep", "short")] + [
        {"clock": [24000, 1001]}, {"clock": [25, 1]}, {"clock": [30000, 1001]}]
    for g, spec in enumerate(specs):
        times = TIMELINES[spec["table"]] if "table" in spec else [i * 1000 * spec["clock"][1] / spec["clock"][0] for i in range(240)]
        for r, rounding in enumerate(("floor", "round", "ceil")):
            lines = [[a, b, c, TEXTS[i % len(TEXTS)]] for i, (a, b, c) in enumerate(lines_around(times, rng, 30))]
            # times before 0, a line of no length, a line that ends before it starts
            lines += [[-1234.5, -1000.0, False, "before the video"], [times[5], times[5], False, "no length"], [times[9], times[7], False, "backwards"]]
            cases.append({"name": f"{spec.get('table', spec.get('clock'))}-{rounding}", "grid": spec, "rounding": rounding,
                          "offset": rng.choice([0.0, -41.708, 1001.0, 83.4169]), "job": JOBS[(g + r) % len(JOBS)], "lines": lines})
    film = TIMELINES["film"]
    cases += [
        {"name": "no_lines", "grid": {"table": "film"}, "rounding": "floor", "offset": 0.0, "job": "empty", "lines": []},
        {"name": "only_comments", "grid": {"table": "film"}, "rounding": "floor", "offset": 0.0, "job": "comments",
         "lines": [[film[3], film[9], True, "a comment"], [film[20], film[30], True, "another"]]},
        {"name": "all_on_frames", "grid": {"table": "film"}, "rounding": "floor", "offset": 125.0, "job": "clean",
         "lines": [[film[i], film[i + 24], False, f"line {i}"] for i in range(0, 200, 10) if film[i] % 10 == 0 and film[i + 24] % 10 == 0]},
        {"name": "frame_times_exact", "grid": {"table": "film"}, "rounding": "floor", "offset": 0.0, "job": "snapped",
         "lines": [[film[i], film[i + 30], False, f"line {i}"] for i in range(1, 200, 7)]},
        {"name": "unknown_mode", "grid": {"table": "film"}, "rounding": "nearest", "offset": 0.0, "job": "odd mode",
         "lines": [[film[i] + 3.3, film[i + 30] - 0.2, False, f"line {i}"] for i in range(1, 200, 9)]},
        {"name": "no_mode", "grid": {"clock": [24000, 1001]}, "rounding": "", "offset": 0.0, "job": "no mode",
         "lines": [[film[i] + 0.4, film[i + 30] + 0.4, False, f"line {i}"] for i in range(1, 200, 9)]},
        {"name": "exact_halves", "grid": {"clock": [25, 1]}, "rounding": "round", "offset": 0.0, "job": "halves",
         "lines": [[i * 40 + 5.0, i * 40 + 85.0, False, f"line {i}"] for i in range(0, 60)] + [[i * 40 + 15.0, i * 40 + 95.0, False, "x"] for i in range(0, 60)]},
        {"name": "long_durations", "grid": {"table": "ntsc"}, "rounding": "ceil", "offset": 0.0, "job": "long",
         "lines": [[TIMELINES["ntsc"][i] + 0.9, TIMELINES["ntsc"][i] + 3600000.7, False, f"line {i}"] for i in range(0, 200, 11)]},
    ]
    for case in cases:
        case["expected"] = run(case)
    # str.isalnum() of every character
    sha = hashlib.sha256()
    for cp in range(0x110000):
        sha.update(b"1" if chr(cp).isalnum() else b"0")
    used = sorted({c["grid"]["table"] for c in cases if "table" in c["grid"]})
    target = ROOT / "tests" / "data" / "frame_audit.json"
    target.write_text(json.dumps({"when": [WHEN.year, WHEN.month, WHEN.day, WHEN.hour, WHEN.minute, WHEN.second], "timelines": {n: TIMELINES[n] for n in used},
                                  "cases": cases, "alnum_each": sha.hexdigest()}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    issues = sum(len(c["expected"]["issues"]) for c in cases)
    kinds = {}
    for c in cases:
        for i in c["expected"]["issues"]:
            kinds[i[-1]] = kinds.get(i[-1], 0) + 1
    print(f"{len(cases)} cases, {sum(len(c['lines']) for c in cases)} lines, {issues} issues {kinds} -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
