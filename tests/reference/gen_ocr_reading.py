"""Reference for src/ocr/spotting and src/ocr/reading (the model's answer
into lines, the pixel check, the boxes shrunk to the pixels, the grouping,
the colours, one result per group): the Python app's own pipeline gives the
answers.

    cd tests/reference && <python with the app's packages> gen_ocr_reading.py

Writes tests/data/ocr_reading.json. No GPU and no model: the pipeline's
OCRPipeline._process_subtitles_vlm is run as it is, on pictures made here
(rectangles standing for lines of text), with the model's answers written
here as the model writes them (text and position tokens) and handed to the
app's real backend class in place of the network's output. The fix-ups are a
stand-in with three small rules, so that what the pipeline does with their
results (joining, adding up, a failure) is seen; the real fix-ups are their
own piece. `vsg-unit ocr-reading` must give the same for every subtitle.
"""

import json
import random
import sys
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

import numpy as np  # noqa: E402

from vsg_core.subtitles.ocr import vlm_backends  # noqa: E402
from vsg_core.subtitles.ocr.debug import OCRDebugger  # noqa: E402
from vsg_core.subtitles.ocr.parsers.base import SubtitleImage  # noqa: E402
from vsg_core.subtitles.ocr.pipeline import OCRPipeline  # noqa: E402
from vsg_core.subtitles.ocr.report import create_report  # noqa: E402
from vsg_core.subtitles.ocr.vlm_backends import paddleocr_vl_torch as backend_mod  # noqa: E402

RNG = random.Random(20261128)
WORK = ROOT / "build" / "reference-work" / "ocr_reading"
WHITE = [255, 255, 255, 255]


class CannedBackend(backend_mod.PaddleOCRVLTorchNative):
    """The app's backend with the network's output replaced by a text written here."""

    def __init__(self, answers: dict) -> None:  # the model is never loaded
        self.answers = answers
        self.current = None

    def load(self) -> None:
        pass

    def unload(self) -> None:
        pass

    def spotting_direct(self, image):
        self.current = self.answers[id(image)]
        return super().spotting_direct(image)

    def ocr_single(self, image):
        self.current = self.answers[id(image)]
        return super().ocr_single(image)

    def _generate(self, image, prompt, max_pixels):
        raw = self.current[0] if prompt == "Spotting:" else self.current[1]
        if raw == "!raise":
            raise RuntimeError("the model could not be asked")
        return raw.replace("</s>", "").strip()  # the real _generate's last line


class StandInFixups:
    """Three rules in place of the real fix-ups: "teh" becomes "the", two spaces
    become one, a word starting with "Zz" is unknown; a text with BOOM in it fails."""

    def __init__(self) -> None:
        self.calls: list = []

    def process(self, text, confidence=100.0, timestamp=""):
        self.calls.append([text, confidence, timestamp])
        if "BOOM" in text:
            raise ValueError("the fix-ups failed")
        fixes = {}
        if text.count("teh"):
            fixes["teh→the"] = text.count("teh")
        fixed = text.replace("teh", "the")
        if "  " in fixed:
            fixes["two spaces"] = 1
            fixed = fixed.replace("  ", " ")
        return SimpleNamespace(text=fixed, original_text=text, fixes_applied=fixes, unknown_words=[w for w in fixed.split() if w.startswith("Zz")],
                               was_modified=fixed != text)


def picture(width: int, height: int, rects: list) -> np.ndarray:
    image = np.zeros((height, width, 4), np.uint8)
    for x1, y1, x2, y2, r, g, b, a in rects:
        image[y1:y2, x1:x2] = (r, g, b, a)
    return image


def tokens(numbers) -> str:
    return "".join(f"<|LOC_{n}|>" for n in numbers)


def quad(box, width, height, skew=(0,) * 8) -> str:
    """The eight position tokens the model would write for a box around these pixels."""
    x1, y1, x2, y2 = box
    t = lambda v, side: round(v * 1000 / side)  # noqa: E731
    corners = [t(x1, width), t(y1, height), t(x2, width), t(y1, height), t(x2, width), t(y2, height), t(x1, width), t(y2, height)]
    return tokens(max(0, c + s) for c, s in zip(corners, skew))


def said(lines, width, height, end="</s>") -> str:
    """An answer: (text, box or None) per line."""
    return "\n".join(text + (quad(box, width, height) if box else "") for text, box in lines) + end


def bar(cx, y, width, height=26, colour=WHITE) -> list:
    """A line of text as a filled rectangle centred on cx."""
    return [cx - width // 2, y, cx - width // 2 + width, y + height, *colour]


def around(rect, grow=4) -> tuple:
    return (rect[0] - grow, rect[1] - grow, rect[2] + grow, rect[3] + grow)


def dvd_basics() -> dict:
    w, h = 720, 480
    S = lambda lines: said(lines, w, h)  # noqa: E731
    one, upper, lower = bar(360, 410, 300), bar(360, 380, 260), bar(360, 414, 320)
    top, sign = bar(360, 30, 280), [80, 200, 260, 222, *WHITE]
    subs = [
        ("one_bottom_line", [one], S([("Hello there", around(one))]), None),
        ("two_bottom_lines", [upper, lower], S([("I told you before,", around(upper)), ("we leave at dawn.", around(lower))]), None),
        ("top_and_bottom", [top, one], S([("Three days later", around(top)), ("Where did everyone go?", around(one))]), None),
        ("sign_and_line", [sign, one], S([("Tanaka Clinic", around(sign)), ("Is this the place?", around(one))]), None),
        ("nothing_at_all", [], "</s>", None),
        ("a_line_where_no_pixels_are", [], S([("Ghost line", (200, 400, 500, 430))]), None),
        ("nothing_read_then_text", [one], "</s>", "Recovered text</s>"),
        ("nothing_read_twice", [one], "", "</s>"),
        ("nothing_read_then_tokens_only", [one], "</s>", "<|LOC_3|><|x|></s>"),
        ("nothing_read_then_odd_marks", [one], "</s>", "  A <|b|> c <|> d <||> e <|f>|> g </s> h</s>"),
        ("second_question_fails", [one], "</s>", "!raise"),
        ("a_line_without_box", [one], "No box here" + tokens([1, 2]) + "</s>", None),
        ("boxed_and_unboxed", [one, top], "Unboxed first\n" + S([("Boxed second", around(one))]), None),
        ("pixels_far_outside", [one, [40, 60, 50, 70, *WHITE]], S([("Only this is read", around(one))]), None),
        ("pixels_just_outside", [one], S([("Box too short", (206, 406, 498, 440))]), None),
        ("few_pixels_outside", [one, [40, 60, 46, 66, *WHITE]], S([("Speck ignored", around(one))]), None),
        ("answer_out_of_order", [top, one], S([("Bottom said first", around(one)), ("Top said second", around(top))]), None),
        ("three_bottom_lines", [bar(360, 350, 250), bar(360, 382, 270), bar(360, 414, 300)],
         S([("One,", around(bar(360, 350, 250))), ("two,", around(bar(360, 382, 270))), ("three.", around(bar(360, 414, 300)))]), None),
        ("heights_too_different", [bar(360, 366, 260, 38), lower], S([("Tall line", around(bar(360, 366, 260, 38))), ("normal line", around(lower))]), None),
        ("centres_too_far_apart", [bar(330, 380, 200), bar(390, 414, 200)], S([("Left one", around(bar(330, 380, 200))), ("right one", around(bar(390, 414, 200)))]), None),
        ("bottom_line_off_centre", [bar(360, 380, 200), bar(200, 414, 200)], S([("Centred", around(bar(360, 380, 200))), ("off to the left", around(bar(200, 414, 200)))]), None),
        ("gap_too_wide", [bar(360, 350, 260), lower], S([("Far above", around(bar(360, 350, 260), 2)), ("the last line", around(lower, 2))]), None),
        ("side_by_side", [bar(330, 414, 50), bar(392, 414, 50)], S([("Yes!", around(bar(330, 414, 50), 2)), ("No!", around(bar(392, 414, 50), 2))]), None),
        ("upper_line_above_the_middle", [bar(360, 200, 260), one], S([("Mid-frame note", around(bar(360, 200, 260))), ("and a line", around(one))]), None),
        ("two_top_lines_and_a_middle_one", [bar(360, 30, 260), bar(360, 62, 280), bar(360, 230, 240)],
         S([("Title", around(bar(360, 30, 260))), ("subtitle", around(bar(360, 62, 280))), ("lower down", around(bar(360, 230, 240)))]), None),
        ("too_faint_to_count", [bar(360, 410, 300, colour=[255, 255, 255, 10])], "</s>", None),
        ("just_solid_enough", [[360, 410, 361, 411, 255, 255, 255, 11]], "</s>", "</s>"),
        ("odd_answer_text", [one, top],
         "  Spaced   out  " + quad(around(one), w, h) + "\n" + quad(around(top), w, h) + "\n\n \t \nTab\tand\rreturn" + quad(around(top), w, h) + tokens([5, 6, 7])
         + "\nArabic digits<|LOC_٣٠٠|><|LOC_|> kept<|LOC_12" + "</s>", None),
        ("boxes_at_and_past_the_edges", [one], "Whole frame" + tokens([0, 0, 1000, 0, 1000, 1000, 0, 1000]) + "\nPast it" + tokens([900, 900, 1200, 900, 1200, 1300, 900, 1300])
         + "\nNo size" + tokens([500, 500, 500, 500, 500, 500, 500, 500]) + "\nInside out" + tokens([600, 870, 300, 860, 310, 850, 590, 900]) + "</s>", None),
        ("fixups_add_up", [upper, lower], S([("teh  cat sat on teh mat", around(upper)), ("Zzyzx saw teh Zzz", around(lower))]), None),
        ("fixups_fail_on_one_line", [upper, lower], S([("BOOM goes this line", around(upper)), ("teh other is fixed", around(lower))]), None),
        ("single_top_line", [top], S([("Alone at the top", around(top))]), None),
        ("single_middle_line", [bar(360, 220, 200)], S([("Alone in the middle", around(bar(360, 220, 200)))]), None),
        ("single_bottom_line_off_centre", [bar(150, 414, 200)], S([("Alone, bottom left", around(bar(150, 414, 200)))]), None),
        ("skewed_corners", [one], "Skewed" + quad(around(one), w, h, (3, -2, -4, 5, 6, -3, -5, 4)) + "</s>", None),
        # 100 pixels far from the box, at an alpha of exactly 10: not pixels
        ("faint_blob_far_away", [one, [40, 60, 50, 70, 255, 255, 255, 10]], S([("Faint speck ignored", around(one))]), None),
        # the line runs 13 past its box: all but one column of that is within reach of the box
        ("pixels_thirteen_outside", [one], S([("Box much too short", (206, 406, 496, 440))]), None),
    ]
    return {"name": "dvd_basics", "width": w, "height": h, "pgs": False, "keep": [False, False, False],
            "subs": [{"name": n, "index": i, "start_ms": 1000 + 2500 * i, "end_ms": 3000 + 2500 * i, "forced": i % 7 == 3, "rects": r, "objects": None,
                      "spotting": a, "text_only": t} for i, (n, r, a, t) in enumerate(subs)]}


def pgs_subs() -> list:
    w, h = 1920, 1080
    S = lambda lines: said(lines, w, h)  # noqa: E731
    yellow, blue = [240, 220, 40, 255], [40, 80, 250, 255]
    a, b = bar(960, 920, 800, 50), bar(960, 980, 900, 50)
    top = bar(960, 80, 700, 50)
    sign = [1320, 310, 1680, 360, *yellow]
    sign_edge = [1320, 306, 1680, 310, 10, 10, 10, 20]      # too see-through to count for the colour
    sign_soft = [1320, 360, 1680, 364, 200, 100, 50, 40]    # counts for it
    bot_obj, top_obj, sign_obj = [460, 900, 1000, 140], [560, 60, 800, 90], [1300, 300, 400, 80]
    two = [[100, 500, 101, 501, 10, 20, 30, 255], [101, 500, 102, 501, 11, 23, 37, 255]]
    return [
        ("bottom_object_two_lines", [a, b], [bot_obj], S([("It was never about the money,", around(a)), ("and you know it.", around(b))]), None),
        ("top_and_bottom_objects", [top, b], [top_obj, bot_obj], S([("Episode 4", around(top)), ("Looks like we came for nothing.", around(b))]), None),
        ("sign_and_dialogue", [sign, sign_edge, sign_soft, b], [sign_obj, bot_obj], S([("CLOSED ON SUNDAYS", around(sign)), ("Shall we go?", around(b))]), None),
        ("line_outside_every_object", [bar(300, 500, 300, 40, blue), b], [bot_obj], S([("Stray", around(bar(300, 500, 300, 40))), ("Inside", around(b))]), None),
        ("object_too_tall_for_dialogue", [bar(960, 720, 800, 50), b], [[460, 700, 1000, 340]], S([("Upper", around(bar(960, 720, 800, 50))), ("lower", around(b))]), None),
        ("no_objects_listed", [b], [], S([("Nobody's object", around(b))]), None),
        ("bottom_object_off_centre", [bar(400, 980, 500, 50, yellow)], [[150, 960, 500, 90]], S([("Bottom left sign", around(bar(400, 980, 500, 50)))]), None),
        ("two_bottom_objects", [bar(700, 980, 300, 50), bar(1220, 980, 300, 50, blue)], [[540, 960, 320, 90], [1060, 960, 320, 90]],
         S([("First speaker", around(bar(700, 980, 300, 50))), ("Second speaker", around(bar(1220, 980, 300, 50)))]), None),
        ("two_pixels_two_colours", two, [[90, 490, 30, 30]], "Dot" + quad((98, 498, 104, 503), w, h) + "</s>", None),
        ("top_object_two_lines", [bar(960, 70, 600, 44, yellow), bar(960, 124, 640, 44, yellow)], [[640, 60, 660, 120]],
         S([("PART ONE", around(bar(960, 70, 600, 44))), ("The Arrival", around(bar(960, 124, 640, 44)))]), None),
        ("nothing_read_then_text", [bar(960, 980, 400, 50, blue)], [[740, 970, 440, 70]], "</s>", "Read on the second try</s>"),
        ("top_object_too_low", [bar(960, 330, 600, 50)], [[640, 190, 660, 200]], S([("Not a title", around(bar(960, 330, 600, 50)))]), None),
        ("nothing_at_all", [], [], "</s>", None),
    ]


def pgs_track(name: str, keep: list) -> dict:
    return {"name": name, "width": 1920, "height": 1080, "pgs": True, "keep": keep,
            "subs": [{"name": n, "index": i, "start_ms": 500 + 4000 * i, "end_ms": 3500 + 4000 * i, "forced": False, "rects": r, "objects": o, "spotting": a,
                      "text_only": t} for i, (n, r, o, a, t) in enumerate(pgs_subs())]}


def random_track(name: str, width: int, height: int, pgs: bool, count: int) -> dict:
    subs = []
    words = ["Wait", "teh  end", "Zzz", "Come on", "I know", "Where?", "Not now", "Look out!", "Fine.", "BOOM", "Yes", "Right here", "Never mind that"]
    for i in range(count):
        rects, lines, objects = [], [], []
        scale = height / 480
        rows = RNG.sample([30, 62, 94, 180, 230, 300, 350, 382, 414], RNG.randrange(0, 5))
        for y in sorted(rows):
            cx = width // 2 + RNG.choice([0, 0, 0, 12, -20, 45, -55, 150, -200])
            rect = bar(cx, round(y * scale), round(RNG.choice([120, 200, 260, 320]) * scale), round(RNG.choice([24, 26, 26, 30, 36]) * scale),
                       [RNG.choice([255, 240, 40]), RNG.choice([255, 220, 80]), RNG.choice([255, 40, 250]), RNG.choice([255, 255, 200, 40, 25])])
            rect[0], rect[2] = max(0, rect[0]), min(width, rect[2])
            rects.append(rect)
            if RNG.random() < 0.9:
                jitter = [RNG.randrange(-9, 10) for _ in range(4)]
                box = (max(0, rect[0] + jitter[0]), max(0, rect[1] + jitter[1]), rect[2] + jitter[2], rect[3] + jitter[3])
                lines.append((RNG.choice(words), box if RNG.random() < 0.93 else None))
            if pgs and RNG.random() < 0.8:
                grow = RNG.randrange(0, 30)
                objects.append([max(0, rect[0] - grow), max(0, rect[1] - grow), rect[2] - rect[0] + 2 * grow, rect[3] - rect[1] + 2 * grow + RNG.choice([0, 0, 60, 300])])
        if RNG.random() < 0.2:
            x, y = RNG.randrange(0, width - 20), RNG.randrange(0, height - 20)
            rects.append([x, y, x + RNG.randrange(2, 16), y + RNG.randrange(2, 16), 255, 255, 255, 255])
        RNG.shuffle(lines)
        subs.append({"name": f"{name}_{i}", "index": i, "start_ms": 100 + 3000 * i, "end_ms": 2600 + 3000 * i, "forced": RNG.random() < 0.1, "rects": rects,
                     "objects": objects if pgs else None, "spotting": said(lines, width, height, RNG.choice(["</s>", "</s>", ""])),
                     "text_only": RNG.choice(["</s>", "Second try</s>", "!raise", "teh second  try</s>"])})
    return {"name": name, "width": width, "height": height, "pgs": pgs, "keep": [RNG.random() < 0.5, RNG.random() < 0.5, RNG.random() < 0.5] if pgs else [True, True, True],
            "subs": subs}


def run(track: dict) -> dict:
    """The track through the app's pipeline; what it and its debugger hold afterwards."""
    width, height = track["width"], track["height"]
    images, answers = [], {}
    for sub in track["subs"]:
        image = picture(width, height, sub["rects"])
        objects = None if sub["objects"] is None else [{"pgs_x": o[0], "pgs_y": o[1], "obj_w": o[2], "obj_h": o[3]} for o in sub["objects"]]
        images.append(SubtitleImage(index=sub["index"], start_ms=sub["start_ms"], end_ms=sub["end_ms"], image=image, frame_width=width, frame_height=height,
                                    is_forced=sub["forced"], pgs_objects=objects))
        answers[id(image)] = (sub["spotting"], sub["text_only"])
    settings = {"ocr_debug_output": True, "ocr_generate_report": False, "ocr_pgs_keep_bot_colors": track["keep"][0], "ocr_pgs_keep_top_colors": track["keep"][1],
                "ocr_pgs_keep_pos_colors": track["keep"][2]}
    pipeline = OCRPipeline(settings_dict=settings, work_dir=WORK, logs_dir=WORK)
    fixups = StandInFixups()
    pipeline._postprocessor = fixups
    vlm_backends.get_vlm_backend = lambda name: CannedBackend(answers)
    debugger = OCRDebugger(logs_dir=WORK, base_name=track["name"], timestamp="x", enabled=True)
    results = pipeline._process_subtitles_vlm(images, "paddleocr-vl-native", create_report("in.idx", "out.ass"), debugger)
    per_sub = []
    for sub in track["subs"]:
        i = sub["index"]
        check = debugger.verification_results.get(i)
        lines = debugger.region_data.get(i)
        grouping = debugger.grouping_data.get(i)
        objects = debugger.pgs_object_data.get(i)
        per_sub.append({
            "check": None if check is None else [[k, v] for k, v in check.items()],
            "lines": None if lines is None else [[l["line_id"], l["bbox"], l["text"]] for l in lines],
            "grouping": None if grouping is None else [[g["zone"], g["line_count"], g["line_ids"], g["bbox"], float(g["confidence"]), g["reasons"]] for g in grouping],
            "objects": None if objects is None else [[o["pgs_x"], o["pgs_y"], o["obj_w"], o["obj_h"], o["zone"]] for o in objects],
        })
    return {
        "subs": per_sub,
        "results": [[r.index, r.start_ms, r.end_ms, r.text, float(r.confidence), r.raw_ocr_text, [[k, v] for k, v in r.fixes_applied.items()], r.unknown_words,
                     r.x, r.y, r.width, r.height, r.frame_width, r.frame_height, r.is_forced, r.subtitle_colors, r.dominant_color, r.zone, r.pos_x, r.pos_y]
                    for r in results],
        "verification_counts": dict(debugger.verification_counts),
        "grouping_counts": dict(debugger.grouping_counts),
        # every call of the fix-ups but the model's warm-up has none: text, confidence, the subtitle's start
        "fixup_calls": fixups.calls,
    }


def main() -> None:
    WORK.mkdir(parents=True, exist_ok=True)
    tracks = [dvd_basics(), pgs_track("pgs_keep_positioned", [False, False, True]), pgs_track("pgs_keep_dialogue", [True, True, False]),
              pgs_track("pgs_keep_none", [False, False, False]), random_track("dvd_random", 720, 480, False, 60), random_track("pal_random", 720, 576, False, 30),
              random_track("pgs_random", 1920, 1080, True, 60), random_track("pgs_720_random", 1280, 720, True, 30)]
    for track in tracks:
        track["expected"] = run(track)
    target = ROOT / "tests" / "data" / "ocr_reading.json"
    target.write_text(json.dumps({"tracks": tracks}, ensure_ascii=False) + "\n", encoding="utf-8")
    subs = sum(len(t["subs"]) for t in tracks)
    statuses: dict = {}
    zones: dict = {}
    for t in tracks:
        for k, v in t["expected"]["verification_counts"].items():
            statuses[k] = statuses.get(k, 0) + v
        for k, v in t["expected"]["grouping_counts"].items():
            zones[k] = zones.get(k, 0) + v
    print(f"{len(tracks)} tracks, {subs} subtitles, {sum(len(t['expected']['results']) for t in tracks)} results; checks {statuses}; regions {zones} "
          f"-> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
