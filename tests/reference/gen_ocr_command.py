"""Reference for `vsg ocr` (src/ocr/track, the engine's ocr call): a whole
image subtitle track turned into text. The Python app's own entry point
gives the answers.

    cd tests/reference && <python with the app's packages> gen_ocr_command.py

Writes tests/data/ocr_command.json. The tracks are files of
tests/data/image_subs/ (VobSub and PGS, made by gen_image_subs.py), read by
the app's real parsers. No GPU and no model: the app's backend class is
given, in place of the network's output, an answer written here for every
subtitle (a line boxed around the picture's pixels, two lines, nothing and
then a text to the second question, a box too small, a line without a box,
nothing at all, in turn). run_ocr_unified does everything else as it does in
a job: the fix-ups with the OCR folder tests/data/ocr_fixups/rules, the
report, the debug folder, the track.

Kept for every case: the answers (the native command is run from them with
--answers), the track as the app saves it (its JSON form and the .ass
file), the report and every file of the debug folder (pictures as kind,
size and a digest of their pixels), or for a track that cannot be read the
error the app logs. Times of day, how long the run took and the work
folder's path are taken out of all of them; the test does the same to the
native files.

The cases run without a spell checker (the same on every machine) but one,
which is compared only where the machine's dictionaries are the ones the
reference was made with. One case sets the four Blu-ray settings the app's
own settings builder leaves out (they never reach its pipeline): they are
added to what it builds, to see what the pipeline does with them.
"""

import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import cv2  # noqa: E402
import enchant  # noqa: E402
import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

import gen_ocr_reading as g  # noqa: E402
from gen_ocr_tools import machine  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.subtitles import ocr as ocr_package  # noqa: E402
from vsg_core.subtitles.ocr import dictionaries, postprocess, vlm_backends  # noqa: E402
from vsg_core.subtitles.ocr import report as report_mod  # noqa: E402
from vsg_core.subtitles.ocr.parsers.base import SubtitleImageParser  # noqa: E402

TRACKS = ROOT / "tests" / "data" / "image_subs"
OCR_FOLDER = ROOT / "tests" / "data" / "ocr_fixups" / "rules"
FONTS = ROOT / "tests" / "data" / "fonts" / "find"
WORK = ROOT / "build" / "reference-work" / "ocr_command"
OPENCV = "5.1.0"  # libs/opencv

TEXTS = ["Hello there.", "vou and teh end", "lt is late", "Wait.. what", "|'ve got it", "Qwzx said so", "tbe cat sat", "Tanaka arrived", "Is this the place?",
         "He said ''no''", "U B D N TR S A", "It cost 1,234 then", "Senpai noticed", "two  spaces here", "Really.,", "H ey."]


class SequenceBackend(g.CannedBackend):
    """The app's backend, answering by the order of the questions: the first is the model's warm-up on the first picture."""

    def __init__(self, answers: list) -> None:
        self.answers = answers
        self.asked = -1
        self.current = None

    def spotting_direct(self, image):
        self.current = self.answers[max(self.asked, 0)]
        self.asked += 1
        return g.backend_mod.PaddleOCRVLTorchNative.spotting_direct(self, image)

    def ocr_single(self, image):
        return g.backend_mod.PaddleOCRVLTorchNative.ocr_single(self, image)


def answers_for(path: Path) -> list | None:
    """An answer per subtitle of the track (its number, the reading, the second question's answer), from where its picture's pixels are."""
    work = WORK / "parse"
    work.mkdir(parents=True, exist_ok=True)
    parser = SubtitleImageParser.detect_parser(path, raw=True)
    parsed = parser.parse(path, work) if parser else None
    if parsed is None or not parsed.success or not parsed.subtitles:
        return None
    answers = []
    for i, sub in enumerate(parsed.subtitles):
        h, w = sub.image.shape[:2]
        solid = sub.image[:, :, 3] > 10
        text, other = TEXTS[i % len(TEXTS)], TEXTS[(i * 5 + 3) % len(TEXTS)]
        if not solid.any():
            answers.append([sub.index, "</s>", None])
            continue
        ys, xs = np.where(solid.any(axis=1))[0], np.where(solid.any(axis=0))[0]
        box = (int(xs[0]), int(ys[0]), int(xs[-1]) + 1, int(ys[-1]) + 1)
        middle = (box[1] + box[3]) // 2
        kind = i % 6
        if kind == 0:
            answers.append([sub.index, g.said([(text, box)], w, h), None])
        elif kind == 1 and box[3] - box[1] >= 8:
            answers.append([sub.index, g.said([(text, (box[0], box[1], box[2], middle)), (other, (box[0], middle, box[2], box[3]))], w, h), None])
        elif kind == 2:
            answers.append([sub.index, "</s>", text + "</s>"])
        elif kind == 3:
            answers.append([sub.index, g.said([(text, (box[0] + (box[2] - box[0]) // 3, box[1], box[2], box[3]))], w, h), None])
        elif kind == 4:
            answers.append([sub.index, g.said([(text, box), (other, None)], w, h), None])
        elif kind == 5 and i % 12 == 5:
            answers.append([sub.index, "</s>", "</s>"])
        else:
            answers.append([sub.index, g.said([(text, box)], w, h), None])
    return answers


class Lines:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def _log_message(self, message: str) -> None:
        self.lines.append(message)


def neutral(text: str, work: Path, stamp: str | None) -> str:
    """Without what changes from run to run: the work folder's path, the time of day, the seconds taken."""
    text = text.replace(str(work), "WORK")
    if stamp:
        text = text.replace(stamp, "STAMP")
    text = re.sub(r'("timestamp": ")[^"]*(")', r"\1T\2", text)
    return re.sub(r'("duration_seconds": )[0-9.e+-]+', r"\g<1>0", text)


def kept(path: Path, work: Path, stamp: str | None):
    if path.suffix == ".png":
        image = Image.open(path)
        return ["png", image.mode, image.width, image.height, hashlib.sha256(image.tobytes()).hexdigest()]
    return neutral(path.read_bytes().decode("utf-8"), work, stamp)


def run(name: str, track: str, settings: dict, extra: dict | None = None, with_machine: bool = False, lang: str = "eng") -> dict:
    work = WORK / name
    if work.exists():
        shutil.rmtree(work)
    (work / "logs").mkdir(parents=True)
    for file in TRACKS.glob(Path(track).stem + ".*"):
        shutil.copy(file, work / file.name)
    shutil.copytree(OCR_FOLDER, work / "ocr")
    track_path = work / track
    answers = answers_for(track_path.with_suffix(".idx") if track_path.suffix == ".sub" else track_path) if track_path.exists() else None
    app = AppSettings().model_copy(update={"fonts_directory": str(FONTS), **settings})

    real_build = ocr_package._build_ocr_settings
    real_exists, real_fixups, real_report = enchant.dict_exists, postprocess.ENCHANT_AVAILABLE, report_mod.ENCHANT_AVAILABLE
    if extra:  # what the app's own builder leaves out
        ocr_package._build_ocr_settings = lambda s, l: {**real_build(s, l), **extra}
    if not with_machine:
        enchant.dict_exists = lambda tag: False
        postprocess.ENCHANT_AVAILABLE = report_mod.ENCHANT_AVAILABLE = False
    vlm_backends.get_vlm_backend = lambda engine: SequenceBackend([a[1:] for a in answers or []])
    dictionaries.get_dictionaries(work / "ocr")
    log = Lines()
    try:
        data = ocr_package.run_ocr_unified(str(track_path), lang, log, {}, app, work_dir=work / "ocr_work", logs_dir=work / "logs", track_id=3)
    finally:
        ocr_package._build_ocr_settings = real_build
        enchant.dict_exists, postprocess.ENCHANT_AVAILABLE, report_mod.ENCHANT_AVAILABLE = real_exists, real_fixups, real_report

    case = {"name": name, "track": track, "lang": lang, "settings": settings, "extra": extra or {}, "machine": with_machine,
            "answers": None if answers is None else [{"index": a[0], "spotting": a[1], "text_only": a[2]} for a in answers]}
    if data is None:
        errors = [line for line in log.lines if "ERROR" in line or "Skipping" in line]
        case["expected"] = {"error": neutral(errors[-1], work, None) if errors else "(nothing logged)"}
        return case
    data.save_json(work / "track.json")
    data.save(work / "track.ass")
    reports = sorted((work / "logs").glob("*_ocr_report_*.json"))
    stamp = reports[0].stem.split("_ocr_report_")[1] if reports else None
    if stamp is None:
        folders = sorted((work / "logs").glob("*_ocr_debug_*"))
        stamp = folders[0].name.split("_ocr_debug_")[1] if folders else None
    files = {neutral(str(p.relative_to(work / "logs")), work, stamp): kept(p, work, stamp) for p in sorted((work / "logs").rglob("*")) if p.is_file()}
    case["expected"] = {"track_json": neutral((work / "track.json").read_text(encoding="utf-8"), work, stamp),
                        "ass": (work / "track.ass").read_bytes().decode("utf-8"), "logs": files, "events": len(data.events)}
    return case


def main() -> None:
    assert cv2.__version__ == OPENCV, f"this reference is to be made with OpenCV {OPENCV} (libs/opencv); the Python here has {cv2.__version__}"
    debug = {"ocr_debug_output": True}
    cases = [
        run("vobsub", "vob_text.idx", debug),
        run("vobsub_by_its_sub", "vob_text.sub", {}),
        run("vobsub_ends", "vob_ends.idx", debug),
        run("vobsub_colours", "vob_colours.idx", debug),
        run("vobsub_idx_forms", "vob_idx_forms.idx", {}),
        run("vobsub_pal", "vob_pal.idx", debug),
        run("pgs", "pgs_plain.sup", debug),
        run("pgs_runs", "pgs_runs.sup", debug),
        run("pgs_two_objects", "pgs_two_objects.sup", debug),
        run("pgs_kept", "pgs_kept.sup", debug),
        run("pgs_times", "pgs_times.sup", {}),
        run("pgs_crops", "pgs_crops.sup", debug),
        run("no_report", "vob_text.idx", {"ocr_generate_report": False}),
        run("no_cleanup", "vob_ends.idx", {"ocr_cleanup_enabled": False, "ocr_debug_output": True}),
        run("low_confidence", "pgs_runs.sup", {"ocr_low_confidence_threshold": 95.0, "ocr_debug_output": True}),
        run("font_named", "pgs_kept.sup", {"ocr_font_name": "Find Alpha", "ocr_font_size_ratio": 7.25}),
        run("font_not_there", "pgs_kept.sup", {"ocr_font_name": "Nobody"}),
        run("font_size_at_a_half", "vob_text.idx", {"ocr_font_size_ratio": 7.5}),  # 4.5 of 60 lines: to the even neighbour
        run("another_language", "vob_text.idx", {}, lang="chi"),
        run("blu_ray_settings", "pgs_colours.sup", debug,
            extra={"ocr_pgs_keep_bot_colors": True, "ocr_pgs_keep_top_colors": True, "ocr_pgs_keep_pos_colors": True, "ocr_pgs_save_object_crops": True}),
        run("blu_ray_settings_two_objects", "pgs_two_objects.sup", debug,
            extra={"ocr_pgs_keep_bot_colors": True, "ocr_pgs_keep_pos_colors": True, "ocr_pgs_save_object_crops": True}),
        run("spell_checker", "pgs_runs.sup", debug, with_machine=True),
        run("no_subtitles", "vob_empty.idx", {}),
        run("sub_file_missing", "vob_alone.idx", {}),
        run("idx_file_missing", "vob_orphan.sub", {}),
        run("not_a_track", "pgs_not_pgs.sup", {}),
        run("empty_file", "pgs_empty.sup", {}),
        run("other_ending", "notes.txt", {}),
    ]
    target = ROOT / "tests" / "data" / "ocr_command.json"
    target.write_text(json.dumps({"made_with": {"opencv": cv2.__version__}, "machine": machine(), "cases": cases}, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")
    for c in cases:
        e = c["expected"]
        if "error" in e:
            print(f"  {c['name']:30s} {c['track']:22s} error: {e['error']}")
        else:
            print(f"  {c['name']:30s} {c['track']:22s} {len(c['answers'])} subtitles, {e['events']} events, {len(e['logs'])} files in the logs folder "
                  f"({sum(isinstance(v, list) for v in e['logs'].values())} pictures)")


if __name__ == "__main__":
    main()
