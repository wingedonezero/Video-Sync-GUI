"""Reference for src/ocr/output (OCR results made into a subtitle track:
styles, events, the OCR records, positioned lines sized to their disc box,
repeats merged) and for the OCR records in a track's JSON form: the Python
app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_ocr_output.py

Writes tests/data/ocr_output.json. Each case is a list of results as the
pipeline hands them to output.py's create_subtitle_data_from_ocr; what is
kept of the track it returns is its JSON form (save_json: every event with
its OCR record, the styles, the track's OCR record) and the ASS file it is
saved as, byte for byte. A font's widths are made here (the reading of real
font files is its own piece) and handed to output.py in place of the ones
it would load. `vsg-unit ocr-output` must give the same two texts.
"""

import json
import random
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.subtitles.ocr import output  # noqa: E402
from vsg_core.subtitles.ocr.line_fit import FontWidths  # noqa: E402
from vsg_core.subtitles.ocr.output import OCRSubtitleResult, OutputConfig, create_subtitle_data_from_ocr  # noqa: E402

RNG = random.Random(20261130)
WORK = ROOT / "build" / "reference-work" / "ocr_output"

# a made font: every ASCII letter, digit and usual mark has a width, the accented letters do not
WIDTHS = {"advances": [[c, 380 + (c * 37) % 420] for c in range(32, 127)] + [[0x266A, 900], [0x2014, 1000]], "height_units": 2348}


def res(index, start, end, text, zone="bot", pos=(0, 0), box=(200, 400, 320, 30), conf=90.0, raw=None, fixes=None, unknown=None, colours=None, forced=False,
        frame=(720, 480)) -> list:
    """One result: the fields of OCRSubtitleResult the pipeline fills, in the order the runner reads them."""
    colours = colours or []
    return [index, float(start), float(end), text, float(conf), text if raw is None else raw, [[k, v] for k, v in (fixes or {}).items()], unknown or [],
            box[0], box[1], box[2], box[3], frame[0], frame[1], forced, colours, colours[0] if colours else [], zone, pos[0], pos[1]]


def case(name, results, widths=None, font_size=35, font_name="Arial", preserve=True, source_format="vobsub", source_res=(720, 480), output_res=None,
         checks=None, engine="paddleocr-vl-native", language="eng", source_file="/work/job/track_3.idx") -> dict:
    return {"name": name, "results": results, "widths": widths, "config": {"font_size": font_size, "font_name": font_name, "preserve_positions": preserve},
            "source": {"source_file": source_file, "engine": engine, "language": language, "source_format": source_format, "source_resolution": list(source_res),
                       "output_resolution": list(output_res or source_res)},
            "pixel_verification": checks if checks is not None else [["clean", 3], ["empty", 0], ["paddle_empty", 0], ["outside", 1], ["bleed", 0]]}


def hand_cases() -> list:
    sign = dict(zone="pos", pos=(90, 211), box=(90, 200, 180, 22))
    out = [
        case("every_kind", [
            res(0, 1000, 3000, "Hello there"),
            res(1, 3500, 5200.5, "I told you before,\nwe leave at dawn.", conf=67.5),
            res(2, 6000, 8000, "Three days later", zone="top", box=(220, 30, 280, 26)),
            res(2, 6000, 8000, "Where did everyone go?", box=(210, 410, 300, 26)),
            res(3, 9000, 9900, "Tanaka Clinic", **sign),
            res(3, 9000, 9900, "Is this the place?", forced=True),
            res(4, 10000, 12000, "Blue words", colours=[[40, 80, 250]], frame=(1920, 1080), box=(700, 950, 500, 60)),
            res(5, 12500, 14000, "Top in yellow\ntwo lines", zone="top", colours=[[240, 220, 40], [1, 2, 3]], box=(700, 60, 500, 120), frame=(1920, 1080)),
            res(6, 15000, 16000, "SIGN IN RED", zone="pos", pos=(1300, 335), box=(1300, 310, 360, 50), colours=[[255, 0, 16]], frame=(1920, 1080)),
            res(7, 17000, 18000, "Positioned at nothing", zone="pos", pos=(0, 0), box=(0, 0, 100, 0), colours=[[9, 9, 9]]),
            res(8, 19000, 20000, "No zone at all", zone="", box=(0, 0, 720, 480)),
            res(9, 21000, 22000, "   ", raw="~~"),
            res(10, 23000, 24000, "", raw=""),
            res(11, 25000, 26000, "the cat sat", raw="teh cat sat", fixes={"teh→the": 1, "two spaces": 2}, unknown=["Zzyzx", "Zzz"], conf=81.0),
            res(12, 27000, 28000, "the Zzz again", raw="teh Zzz again", fixes={"two spaces": 1, "teh→the": 3}, unknown=["Zzz", "Zzz"], conf=90.0 * 0.6399999999999999),
            res(13, 29000, 30000, "No frame height", frame=(720, 0)),
            res(14, 31000, 32000, "Only x is set", zone="pos", pos=(5, 0), box=(5, 0, 50, 0)),
            res(15, 33000, 34000, "Braces {and} back\\slash \\N kept", zone="top", box=(100, 10, 200, 20)),
        ], checks=[["clean", 12], ["empty", 2], ["paddle_empty", 1], ["outside", 0], ["bleed", 3], ["paddle_empty_recovered", 1]]),
        case("nothing", [], checks=[]),
        case("pgs_track", [res(0, 500, 2500, "On a Blu-ray", frame=(1920, 1080), box=(600, 960, 700, 60)),
                           res(1, 3000, 4000, "A SIGN", zone="pos", pos=(1300, 335), box=(1300, 310, 360, 50), frame=(1920, 1080))],
             source_format="pgs", source_res=(1920, 1080), font_size=78, font_name="Roboto Medium", source_file="relative/dir/../track_5.sup", language="jpn"),
    ]

    # ---- repeats ----
    def repeats(name, rows, **more):
        out.append(case(name, [res(i, *row[:3], **(row[3] if len(row) > 3 else {})) for i, row in enumerate(rows)], **more))

    top = dict(zone="top", box=(220, 30, 280, 26))
    repeats("sign_repeated_under_changing_dialogue", [
        (1000, 2000, "EPISODE 3", top), (1000, 2000, "First line"), (2010, 3000, "EPISODE 3", top), (2010, 3000, "Second line"),
        (3020, 4000, "EPISODE 3", top), (3020, 4000, "Third line"), (4300, 5000, "EPISODE 3", top), (9000, 9500, "EPISODE 3", top)])
    repeats("gap_at_and_past_the_limit", [(1000, 2000, "Same"), (2200, 3000, "Same"), (3200.001, 4000, "Same"), (4000, 5000, "Same"), (4999, 5100, "Same")])
    repeats("the_search_stops_two_seconds_on", [(1000, 2000, "A"), (2100, 2500, "B"), (4000.1, 4100, "C"), (2150, 2400, "A"), (2200, 2300, "A")])
    out.append(case("same_picture_twice_is_two_speakers", [res(4, 1000, 2000, "Yes!"), res(4, 1000, 2000, "Yes!"), res(5, 2050, 3000, "Yes!")]))
    repeats("styles_and_texts_must_match", [(1000, 2000, "Same", top), (2050, 3000, "Same"), (3050, 4000, "same"), (4050, 5000, "Same", top)])
    place = lambda x, y: dict(zone="pos", pos=(x, y), box=(x, y - 11, 180, 22))  # noqa: E731
    repeats("positioned_within_three_pixels", [(1000, 2000, "SIGN", place(90, 211)), (2050, 3000, "SIGN", place(93, 208)), (3050, 4000, "SIGN", place(94, 211)),
                                              (4050, 5000, "SIGN", place(90, 215)), (5050, 6000, "SIGN", place(90, 211))])
    repeats("positioned_and_not", [(1000, 2000, "Words"), (2050, 3000, "Words", place(90, 211)), (3050, 4000, "Words"), (4050, 5000, "Words", place(91, 212))])
    repeats("ends_of_a_run", [(1000, 5000, "Long"), (1100, 2000, "Long"), (2100, 2500, "Long"), (5100, 5200, "Long")])
    repeats("not_merged_when_asked_not_to", [(1000, 2000, "Same"), (2050, 3000, "Same")], preserve=False)
    repeats("tags_in_the_text_itself", [(1000, 2000, "{\\an8\\pos(10,20)}Typed tag"), (2050, 3000, "Typed tag"), (3050, 4000, "{\\an4\\pos(10,20)\\fscx90\\fscy90}Typed tag"),
                                        (4050, 5000, "{\\an4\\pos(10,20)\\fscx90}Typed tag"), (5050, 6000, "\\pos(33,44) loose", top), (6050, 7000, "\\pos(33,45) loose", top),
                                        (7050, 8000, "{\\an٤\\pos(١٠,20)}Typed tag")])
    repeats("coloured_repeats", [(1000, 2000, "Blue", dict(colours=[[40, 80, 250]])), (2050, 3000, "Blue", dict(colours=[[40, 80, 250]])),
                                 (3050, 4000, "Blue", dict(colours=[[40, 80, 251]])), (4050, 5000, "Blue")])

    # ---- positioned lines sized to their disc box ----
    def fit(text, x, width, **more):
        return dict(zone="pos", pos=(x, 211), box=(x, 200, width, 22), **more) | {"text": text}

    rows = [fit("Tanaka Clinic", 90, 180), fit("Tanaka Clinic", 90, 400), fit("Wide box, narrow frame", 600, 500), fit("Too close to the edge", 715, 300),
            fit("At the edge", 720, 300), fit("Café has no width", 90, 180), fit("Two lines here\nthe second is longer than the first", 60, 330),
            fit("♪ La la — la ♪", 100, 240), fit("", 90, 180), fit("Zero box", 90, 0), fit("Margins bind", 5, 715), fit("i", 90, 1), fit("iiii", 90, 2000),
            fit("One line\nCafé", 90, 180), fit("Coloured and sized", 90, 200, colours=[[255, 128, 0]])]
    sized = [res(i, 1000 + 2000 * i, 2500 + 2000 * i, r.pop("text"), **r) for i, r in enumerate(rows)]
    out.append(case("sized_to_the_disc_box", sized, widths=WIDTHS))
    out.append(case("sized_at_another_font_size", sized, widths=WIDTHS, font_size=52))
    out.append(case("not_sized_without_a_font", sized))
    exact = {"advances": [[ord("W"), 1000]], "height_units": 1000}  # at size 40 a W is 40 wide
    out.append(case("exactly_as_wide_as_the_box", [res(0, 1000, 2000, "WWW", zone="pos", pos=(50, 100), box=(50, 90, 120, 20)),
                                                    res(1, 3000, 4000, "WWW", zone="pos", pos=(50, 100), box=(50, 90, 121, 20)),
                                                    res(2, 5000, 6000, "WWW", zone="pos", pos=(50, 100), box=(50, 90, 119, 20)),
                                                    res(3, 7000, 8000, "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", zone="pos", pos=(50, 100), box=(50, 90, 1, 20))],
                    widths=exact, font_size=40))
    return out


def random_case(name: str, pgs: bool) -> dict:
    frame = (1920, 1080) if pgs else (720, 480)
    texts = ["Wait", "Come on", "I know", "Where?", "Not now", "Look out!", "EPISODE 3", "CLOSED", "Fine.\nReally.", "♪ La la ♪", "Café"]
    results, t = [], 500.0
    for index in range(RNG.randrange(25, 60)):
        t += RNG.choice([20, 50, 150, 199.5, 200, 201, 900, 2500])
        end = t + RNG.choice([400, 1200, 2600.25])
        for _ in range(RNG.choice([1, 1, 2, 3])):
            kind = RNG.choice(["bot", "bot", "top", "pos", "pos"])
            x, y = RNG.choice([90, 91, 93, 95, 300]), RNG.choice([200, 201, 204, 330])
            colours = [[RNG.randrange(256) for _ in range(3)]] if pgs and RNG.random() < 0.3 else None
            results.append(res(index, t, end, RNG.choice(texts), zone=kind, pos=(x, y) if kind == "pos" else (0, 0),
                               box=(x, y - 12, RNG.choice([80, 180, 420]), 24) if kind == "pos" else (200, RNG.choice([30, 400]), 320, 30),
                               conf=90.0 * RNG.choice([1.0, 1.0, 0.72, 0.3136, 0.9216, 0.05]), fixes=RNG.choice([None, None, {"a→b": 1}, {"x": 2, "a→b": 1}]),
                               unknown=RNG.choice([None, None, ["Zzz"], ["Qo", "Zzz"]]), colours=colours, forced=RNG.random() < 0.1, frame=frame))
        t = end if RNG.random() < 0.7 else t
    return case(name, results, widths=WIDTHS if RNG.random() < 0.7 else None, font_size=RNG.choice([28, 35, 78]), source_format="pgs" if pgs else "vobsub",
                source_res=frame, source_file=f"/work/{name}.{'sup' if pgs else 'idx'}")


def run(c: dict) -> dict:
    widths = c["widths"]
    output.load_font_widths = lambda path: FontWidths({code: advance for code, advance in widths["advances"]}, widths["height_units"])
    config = OutputConfig(font_size=c["config"]["font_size"], font_name=c["config"]["font_name"], font_file="made" if widths else "",
                          preserve_positions=c["config"]["preserve_positions"])
    results = [OCRSubtitleResult(index=r[0], start_ms=r[1], end_ms=r[2], text=r[3], confidence=r[4], raw_ocr_text=r[5], fixes_applied=dict(r[6]), unknown_words=r[7],
                                 x=r[8], y=r[9], width=r[10], height=r[11], frame_width=r[12], frame_height=r[13], is_forced=r[14], subtitle_colors=r[15],
                                 dominant_color=r[16], zone=r[17], pos_x=r[18], pos_y=r[19]) for r in c["results"]]
    s = c["source"]
    data = create_subtitle_data_from_ocr(ocr_results=results, source_file=s["source_file"], engine=s["engine"], language=s["language"], source_format=s["source_format"],
                                         source_resolution=tuple(s["source_resolution"]), output_resolution=tuple(s["output_resolution"]), config=config,
                                         pixel_verification=dict(c["pixel_verification"]))
    data.save_json(WORK / "track.json")
    data.save_ass(WORK / "track.ass")
    return {"json": (WORK / "track.json").read_text(encoding="utf-8"), "ass": (WORK / "track.ass").read_bytes().hex(), "events": len(data.events)}


def main() -> None:
    WORK.mkdir(parents=True, exist_ok=True)
    cases = hand_cases() + [random_case(f"random_dvd_{i}", False) for i in range(4)] + [random_case(f"random_pgs_{i}", True) for i in range(4)]
    for c in cases:
        c["expected"] = run(c)
    target = ROOT / "tests" / "data" / "ocr_output.json"
    target.write_text(json.dumps({"cases": cases}, ensure_ascii=False) + "\n", encoding="utf-8")
    results = sum(len(c["results"]) for c in cases)
    events = sum(c["expected"]["events"] for c in cases)
    sized = sum(c["expected"]["json"].count("\\\\fscx") for c in cases)
    print(f"{len(cases)} cases, {results} results -> {events} events ({results - events} merged away), {sized} sized lines -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
