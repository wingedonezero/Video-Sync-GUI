"""Reference for src/ocr/report, debug, annotate, png and record (the OCR
report and the debug folder of a track): the Python app's own pipeline,
report and debugger give the answers.

    cd tests/reference && <python with the app's packages> gen_ocr_debug.py

Writes tests/data/ocr_debug.json (a run names its track when it is one of
tests/data/ocr_reading.json). The tracks of tests/data/ocr_reading.json
(pictures made of rectangles, the model's answers as written there) and one
more made here go through OCRPipeline._process_subtitles_vlm as in
gen_ocr_reading.py, with the same stand-ins for the model and the fix-ups;
then the report is finalised and saved and the debugger's folder written.
Kept for every run:

  * every text and JSON file of the debug folder, as it is;
  * every picture of it as its kind (grey, RGB, RGBA), size and a digest of
    its pixels (the PNG files' bytes are each writer's own);
  * the report file, as it is, and the report's short summary.

Runs: every track with the debug folder on; one track with it off (nothing
is written, and the pixel check's counts stay empty: the Python app keeps
them only in the debugger); one track with the machine's spell checker
asked for suggestions (compared only where the dictionaries are the ones
the reference was made with, as in gen_ocr_tools.py).

The pictures' labels are drawn by OpenCV: the reference is made with the
release libs/opencv holds (the file records which the script ran with).
`vsg-unit ocr-debug` must give the same.
"""

import hashlib
import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import cv2  # noqa: E402
from PIL import Image  # noqa: E402

import gen_ocr_reading as g  # noqa: E402
from gen_ocr_tools import machine  # noqa: E402
from vsg_core.subtitles.ocr import report as report_mod  # noqa: E402
from vsg_core.subtitles.ocr import vlm_backends  # noqa: E402
from vsg_core.subtitles.ocr.debug import OCRDebugger  # noqa: E402
from vsg_core.subtitles.ocr.parsers.base import SubtitleImage  # noqa: E402
from vsg_core.subtitles.ocr.pipeline import OCRPipeline  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "ocr_debug"
STAMP = "20261201_120000"
STARTED = "2026-12-01T12:00:00.123456"
OPENCV = "5.1.0"  # libs/opencv


def extra_track() -> dict:
    """What the other tracks do not have: other alphabets, a long line, a word unknown in several subtitles."""
    w, h = 720, 480
    S = lambda lines: g.said(lines, w, h)  # noqa: E731
    one, upper, lower, top = g.bar(360, 410, 300), g.bar(360, 380, 260), g.bar(360, 414, 320), g.bar(360, 30, 280)
    subs = [
        ("other_alphabets", [upper, lower], S([("Café “naïve” — ¿qué?", g.around(upper)), ("日本語 と Ελληνικά 🎬", g.around(lower))]), None),
        ("a_long_line_with_an_unknown_word", [one],
         S([("This line runs on well past fifty characters before Zzyzx turns up in it", g.around(one))]), None),
        ("the_word_again", [one], S([("Zzyzx once more, and Zzz", g.around(one))]), None),
        ("and_again_with_a_fix", [upper, lower], S([("teh Zzyzx road", g.around(upper)), ("and  Zzz again", g.around(lower))]), None),
        ("quotes_and_backslashes", [one], S([('He said "no" \\ and {left}', g.around(one))]), None),
        ("a_tab_in_the_text", [top, one], S([("Top\tline", g.around(top)), ("teh bottom", g.around(one))]), None),
        ("only_the_second_question", [one], "</s>", "Recovered teh text  here</s>"),
        ("nothing", [], "</s>", None),
        ("pixels_and_no_text", [one], "</s>", "</s>"),
        ("far_outside", [one, [40, 60, 60, 80, *g.WHITE]], S([("Read Zzyzx line", g.around(one))]), None),
    ]
    return {"name": "debug_extra", "width": w, "height": h, "pgs": False, "keep": [False, False, False],
            "subs": [{"name": n, "index": i * 3 + 2, "start_ms": 500 + 4000 * i, "end_ms": 3500 + 4000 * i, "forced": False, "rects": r, "objects": None,
                      "spotting": a, "text_only": t} for i, (n, r, a, t) in enumerate(subs)]}


def kept(path: Path):
    if path.suffix == ".png":
        image = Image.open(path)
        return ["png", image.mode, image.width, image.height, hashlib.sha256(image.tobytes()).hexdigest()]
    return path.read_bytes().decode("utf-8")  # as written: a carriage return in a text stays one


def run(track: dict, debug: bool, suggestions: bool) -> dict:
    work = WORK / f"{track['name']}_{'debug' if debug else 'plain'}{'_machine' if suggestions else ''}"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    width, height = track["width"], track["height"]
    images, answers = [], {}
    for sub in track["subs"]:
        image = g.picture(width, height, sub["rects"])
        objects = None if sub["objects"] is None else [{"pgs_x": o[0], "pgs_y": o[1], "obj_w": o[2], "obj_h": o[3]} for o in sub["objects"]]
        images.append(SubtitleImage(index=sub["index"], start_ms=sub["start_ms"], end_ms=sub["end_ms"], image=image, frame_width=width, frame_height=height,
                                    is_forced=sub["forced"], pgs_objects=objects))
        answers[id(image)] = (sub["spotting"], sub["text_only"])
    settings = {"ocr_debug_output": debug, "ocr_generate_report": True, "ocr_pgs_keep_bot_colors": track["keep"][0], "ocr_pgs_keep_top_colors": track["keep"][1],
                "ocr_pgs_keep_pos_colors": track["keep"][2]}
    pipeline = OCRPipeline(settings_dict=settings, work_dir=work, logs_dir=work)
    pipeline._postprocessor = g.StandInFixups()
    vlm_backends.get_vlm_backend = lambda name: g.CannedBackend(answers)
    debugger = OCRDebugger(logs_dir=work, base_name=track["name"], timestamp=STAMP, enabled=debug)
    report = report_mod.create_report("in.idx", "out.ass")
    report.timestamp = STARTED
    available = report_mod.ENCHANT_AVAILABLE
    report_mod.ENCHANT_AVAILABLE = suggestions
    try:
        pipeline._process_subtitles_vlm(images, "paddleocr-vl-native", report, debugger)
    finally:
        report_mod.ENCHANT_AVAILABLE = available
    # as OCRPipeline.process goes on
    report.pixel_verification = dict(debugger.verification_counts)
    report.finalize()
    report.duration_seconds = 12.5
    report.save(work / "report.json")
    debugger.save()
    files = {str(p.relative_to(work)): kept(p) for p in sorted(work.rglob("*")) if p.is_file()}
    return {"track": track if track["name"] == "debug_extra" else track["name"], "debug": debug, "suggestions": suggestions,
            "expected": {"files": files, "summary": report.to_summary(), "verification_counts": [[k, v] for k, v in debugger.verification_counts.items()],
                         "grouping_counts": [[k, v] for k, v in debugger.grouping_counts.items()]}}


def main() -> None:
    assert cv2.__version__ == OPENCV, f"this reference is to be made with OpenCV {OPENCV} (libs/opencv); the Python here has {cv2.__version__}"
    tracks = json.loads((ROOT / "tests" / "data" / "ocr_reading.json").read_text(encoding="utf-8"))["tracks"]
    for track in tracks:
        track.pop("expected", None)
    tracks.append(extra_track())
    runs = [run(track, True, False) for track in tracks]
    runs.append(run(tracks[0], False, False))
    runs.append(run(tracks[-1], False, False))
    runs.append(run(tracks[-1], True, True))
    target = ROOT / "tests" / "data" / "ocr_debug.json"
    target.write_text(json.dumps({"made_with": {"opencv": cv2.__version__}, "machine": machine(), "runs": runs}, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(runs)} runs -> {target} ({target.stat().st_size // 1024} KiB)")
    for r in runs:
        files = r["expected"]["files"]
        folders: dict[str, int] = {}
        for name in files:
            parts = name.split("/")
            key = parts[1] if len(parts) > 2 else "(top)"
            folders[key] = folders.get(key, 0) + 1
        name = r["track"] if isinstance(r["track"], str) else r["track"]["name"]
        print(f"  {name:22s} debug {'on ' if r['debug'] else 'off'}{' machine' if r['suggestions'] else ''}: {len(files)} files "
              f"({sum(isinstance(v, list) for v in files.values())} pictures) {folders}; unknown words {r['expected']['summary']['unknown_word_count']}")


if __name__ == "__main__":
    main()
