"""Reference for src/subtitles/style_ops (rescale to another video's picture,
style patches, font replacement, size multiplier, style filter, colours):
the Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_style_ops.py

Writes tests/data/style_ops.json. The native code is run on the same cases
by `vsg-unit style-ops`, which prints every float as its 8 bytes in hex.

  geometry  rescale_geometry: where a script's coordinates land
  tags      a line's override tags scaled
  drawing   a drawing's coordinates scaled
  effect    the pixel values of a scroll or banner effect scaled
  rescale   a whole file rescaled, and written
  patch     style values changed
  font      font names replaced
  size      font sizes multiplied
  filter    lines kept or dropped by style
  color     the style editor's colours to ASS's and back

Named values (Python dictionaries) are kept as lists of [name, value] pairs,
so that their order is in the file.
"""

import json
import math
import random
import sys
from collections import Counter
from fractions import Fraction
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.subtitles import style_engine  # noqa: E402
from vsg_core.subtitles.operations import style_ops  # noqa: E402
from vsg_core.subtitles.parsers.ass_parser import parse_ass_file  # noqa: E402
from vsg_core.subtitles.writers.ass_writer import write_ass_file  # noqa: E402

RNG = random.Random(20261116)
TMP = ROOT / "build" / "gen-style-ops-tmp"


def bits(x) -> float:
    x = float(x)
    assert math.isfinite(x)
    return x


def value(v):
    """A value of a record or a result: a dictionary as {"named": [[name, value], ...]}."""
    if isinstance(v, dict):
        return {"named": [[k, value(x)] for k, x in v.items()]}
    if isinstance(v, (list, tuple, set, frozenset)):
        return [value(x) for x in v]
    return v


def pairs(d: dict) -> list:
    return [[k, value(v)] for k, v in d.items()]


class Runner:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def _log_message(self, message: str) -> None:
        self.lines.append(message)


def result_of(result) -> list:
    return [result.success, result.operation, result.events_affected, result.styles_affected, result.summary, pairs(result.details), result.error]


def record_of(data) -> list | None:
    if not data.operations:
        return None
    (record,) = data.operations
    return [record.operation, pairs(record.parameters), record.events_affected, record.styles_affected, record.summary]


# ---- geometry ----

def frac(f) -> list | None:
    return None if f is None else [f.numerator, f.denominator]


def geometry_out(g) -> dict:
    tags = ["blur", "be", "bord", "ybord", "shad", "yshad", "xbord", "xshad", "fs", "fsp", "pbo", "pos", "fscx", "", "BORD"]
    return {"geometry": [bits(g.scale_x), bits(g.scale_y), bits(g.offset_x), bits(g.offset_y), bits(g.text_x), None if g.video_x is None else bits(g.video_x),
                         None if g.video_y is None else bits(g.video_y), g.scaled_borders, None if g.layout_res is None else list(g.layout_res)],
            "factors": [None if g.size_factor(t) is None else bits(g.size_factor(t)) for t in tags], "identity": g.is_identity}


PLAY = [(1920, 1080), (1280, 720), (640, 480), (720, 480), (384, 288), (1440, 1080), (848, 480), (704, 396), (1, 1), (1921, 1079), (640, 360), (720, 576)]
TARGETS = [(1920, 1080), (720, 480), (720, 576), (1440, 1080), (3840, 2160), (1280, 720), (704, 480), (1918, 802)]
DARS = [None, Fraction(16, 9), Fraction(4, 3), Fraction(853, 480), Fraction(3, 2), Fraction(64, 27), Fraction(1479, 1000)]
SARS = [Fraction(1), Fraction(32, 27), Fraction(8, 9), Fraction(40, 33), Fraction(853, 720), Fraction(16, 11), Fraction(4, 3)]
LAYOUTS = [None, (1920, 1080), (720, 480), (640, 480), (853, 480)]
SIZES = [None, (720, 480), (1920, 1080), (704, 396)]


def geometry_args(rng) -> dict:
    return {"play": list(rng.choice(PLAY)), "target": list(rng.choice(TARGETS)), "dar": frac(rng.choice(DARS)), "sar": frac(rng.choice(SARS)),
            "layout": rng.choice(LAYOUTS) and list(rng.choice(LAYOUTS[1:])) if rng.random() < 0.4 else None,
            "size": list(rng.choice(SIZES[1:])) if rng.random() < 0.4 else None, "scaled": rng.random() < 0.6}


def make_geometry(a: dict):
    return style_ops.rescale_geometry(tuple(a["play"]), tuple(a["target"]), source_dar=None if a["dar"] is None else Fraction(*a["dar"]),
                                      target_sar=Fraction(*a["sar"]), layout_res=None if a["layout"] is None else tuple(a["layout"]),
                                      source_size=None if a["size"] is None else tuple(a["size"]), scaled_borders=a["scaled"])


def geometry_cases() -> list[dict]:
    rng = random.Random("geometry")
    plain = {"dar": None, "sar": [1, 1], "layout": None, "size": None, "scaled": True}
    given = [{**plain, "play": list(p), "target": list(t)} for p in PLAY for t in TARGETS[:4]]
    given += [{**plain, "play": [640, 480], "target": [720, 480], "dar": [4, 3], "sar": [8, 9]},
              {**plain, "play": [1920, 1080], "target": [720, 480], "dar": [16, 9], "sar": [32, 27]},
              {**plain, "play": [1920, 1080], "target": [720, 480], "dar": [16, 9], "sar": [853, 720], "scaled": False},
              {**plain, "play": [720, 480], "target": [1920, 1080], "dar": [853, 480], "layout": [720, 480]},
              {**plain, "play": [1920, 1080], "target": [1920, 1080]}, {**plain, "play": [1920, 1080], "target": [1920, 1080], "layout": [1920, 1080]},
              {**plain, "play": [1920, 1080], "target": [1920, 1080], "size": [720, 480]},
              # nothing moves, but the glyphs' shape changes: not "nothing to do"
              {**plain, "play": [720, 480], "target": [720, 480], "dar": [16, 9], "sar": [32, 27], "layout": [853, 480]}]
    given += [geometry_args(rng) for _ in range(400)]
    return [{"op": "geometry", **a, "out": geometry_out(make_geometry(a))} for a in given]


# a few geometries the text cases are run with
GEOMETRIES = [
    {"play": [1280, 720], "target": [1920, 1080], "dar": None, "sar": [1, 1], "layout": None, "size": None, "scaled": True},   # 1.5 times
    {"play": [1920, 1080], "target": [1920, 1080], "dar": None, "sar": [1, 1], "layout": None, "size": None, "scaled": True},  # nothing moves
    {"play": [640, 480], "target": [1920, 1080], "dar": None, "sar": [1, 1], "layout": None, "size": None, "scaled": True},    # bars at the sides
    {"play": [1920, 1080], "target": [640, 480], "dar": None, "sar": [1, 1], "layout": None, "size": None, "scaled": False},   # bars above and below
    {"play": [1920, 1080], "target": [720, 480], "dar": [16, 9], "sar": [32, 27], "layout": None, "size": None, "scaled": True},  # an anamorphic target
    {"play": [720, 480], "target": [1920, 1080], "dar": [4, 3], "sar": [1, 1], "layout": [720, 480], "size": [720, 480], "scaled": False},
    {"play": [1920, 1080], "target": [3840, 2160], "dar": [16, 9], "sar": [1, 1], "layout": None, "size": [1280, 720], "scaled": False},
]

TEXTS = [
    "plain text, no tags", "", "{}", "{\\pos(100,200)}at a place", "{\\pos(100.5, 200.25)}", "{\\pos( 100 ,200 )}", "{\\move(10,20,30,40)}", "{\\move(10,20,30,40,0,500)}",
    "{\\org(960,540)\\frz30}", "{\\clip(10,20,300,400)}", "{\\iclip(10,20,300,400)}", "{\\clip(m 0 0 l 100 0 100 100 0 100)}", "{\\clip(2,m 0 0 l 100 0 100 100)}",
    "{\\iclip(m 10 10 b 20 20 30 30 40 40)}", "{\\clip(1,2,3)}", "{\\clip(1,2,3,4,5)}", "{\\clip(1,2,m 0 0 l 5 5)}", "{\\pos(1,2,3)}", "{\\org(1,2,3,4)}",
    "{\\t(\\clip(0,0,10,10)\\fs20)}", "{\\t(0,500,\\pos(1,2),\\fs20)}", "{\\clip(2, m 0 0 l 100 0 100 100)}", "{\\fad( 200 , x )}", "{\\pos( a , b )}", "{\\fs20}", "{\\fs20.5}", "{\\fs-2}", "{\\fs+2}", "{\\fs}", "{\\fsp2}", "{\\fsp-1.5}",
    "{\\bord2}", "{\\bord0}", "{\\xbord3\\ybord4}", "{\\shad1.5}", "{\\xshad-2\\yshad2}", "{\\blur0.6}", "{\\be1}", "{\\pbo10}", "{\\fscx120\\fscy80}", "{\\fscx100}",
    "{\\b1\\i1\\u0\\s1}", "{\\an8}", "{\\frx10\\fry20\\frz30}", "{\\1c&H0000FF&\\3c&HFFFFFF&}", "{\\alpha&H80&}", "{\\fnArial}", "{\\fnArial20}", "{\\fn Comic Sans MS}",
    "{\\r}", "{\\rAlt}", "{\\k20}ka{\\k30}ra", "{\\kf50}", "{\\q2}", "{\\fad(200,300)}", "{\\fade(255,0,255,0,500,1000,1500)}",
    "{\\t(\\fs40)}", "{\\t(0,500,\\fs40)}", "{\\t(0,500,2,\\fs40\\bord4)}", "{\\t(0, 500 , \\pos(10,20))}", "{\\t(\\clip(0,0,100,100))}", "{\\t(100,200)}", "{\\t()}",
    "{\\t(\\t(\\fs10))}", "{\\t(0,100,\\fs20)\\t(100,200,\\fs40)}", "{\\fs10\\t(\\fs20)\\fs30}", "{\\t(\\fs40", "{\\t(0,500,\\fs40\\bord2", "{\\t(}", "{\\t(\\fs10))\\fs20}",
    "{\\pos(100,200}", "{\\pos(100", "{\\fs(20)}", "{\\bord(2,3)}", "{\\pos()}", "{\\pos(x,y)}", "{\\pos(1e2,2e1)}", "{\\pos(inf,nan)}", "{\\pos(-10,-20)}", "{\\pos(.5,5.)}",
    "{\\POS(100,200)}", "{\\Pos(100,200)\\FS20\\Bord2}", "{\\fs٢٠}", "{\\pos(١٠,٢٠)}", "{\\fs1_0}", "{\\pos(1_0,2)}",
    "{\\p1}m 0 0 l 100 0 100 100 0 100{\\p0}", "{\\p1}m 0 0 l 100 0 100 100 0 100", "{\\p2}m 0 0 l 200 0 200 200{\\p0} text 10 20", "{\\pos(10,20)\\p1}m 5 5 l 50.5 5 b 1 2 3 4 5 6",
    "{\\p1}m 0 0 s 10 10 20 20 c{\\p0}", "{\\p1}m 0 0\tl\t10\t10  l 20   20", "{\\p1}{\\p0}m 1 1", "{\\p1\\p0}m 1 1", "{\\p0\\p1}m 1 1 l 2 2", "{\\p12}m 1 1 l 2 2",
    "{\\p1}m 1 1 l 2 2{\\fs20}m 3 3", "{\\pbo5\\p1}m 0 0 l 10 10", "{\\p1}m 1e1 inf l nan 2", "{\\p1}m 1,2 l 3;4", "{\\p}m 1 1", "{\\p-1}m 1 1", "{\\p٣}m 1 1 l 9 9",
    "text {\\fs20}more{\\bord2} text", "{\\fs20} {\\fs30}", "{unclosed \\fs20", "closed} {\\fs20}", "{\\fs20}{", "}{\\fs20}", "{{\\fs20}}", "{\\fs20}}", "{a{\\fs20}",
    "{\\", "{\\}", "{\\\\fs20}", "{\\ fs20}", "{\\fs 20}", "{\\fs20\\}", "{comment, no tags (1,2)}", "{\\pos(100,200)\\fs20\\bord2\\blur1\\clip(0,0,50,50)\\t(0,100,\\fs30\\clip(m 0 0 l 9 9))}all",
    "{\\fs20.}", "{\\fs.5}", "{\\fs-}", "{\\fs--2}", "{\\bord-2}", "{\\blur-0.5}", "{\\fscx-50}", "{\\be1.5.5}", "{\\fs20,5}", "{\\move(1,2,3,4,5,6,7)}", "{\\org(1)}",
    "{\\pos(100,200)}éè 日本語", "{\\fn日本語\\fs20}", "{\\fs20 }", "{\\pos( 100 , 200)}",
]

DRAWINGS = ["m 0 0 l 100 0 100 100 0 100", "", " ", "m", "m 0", "0 0", "m 0.5 0.25 l 1.125 3", "m -10 -20 l +5 +6", "m 1e2 2", "m inf 2 nan 3", "m 0 0 b 1 2 3 4 5 6 c",
            "m 0 0\tl\n1 1", "m  0   0", " m 0 0 ", "m 1 2 3 n 4 5", "x y z", "1 2 3 4 5", "m 1,2", "m ١ ٢ l ٣ ٤", "m 1_0 2", "m 0x10 2", "m 1.2.3 4", "m 1 2"]

EFFECTS = ["", "Scroll up;100;200;50", "Scroll up;100;200;50;30", "scroll down;10;20;5;8", "SCROLL UP; 100 ;200;0", "Scroll up;a;200;50", "Scroll up;100", "Scroll up",
           "Banner;20", "Banner;20;1;50", "banner;0;0;0", "Banner;x;1;y", " Banner ;7;0;9", "Karaoke", "fx;1;2;3", "Scroll up;-100;-200;-50;-30", "Scroll up;1_0;2;3",
           "Scroll up;100.5;200;50", "Scroll up;٥٠;200;50", "Banner;1", "Banner;3;;4", "Scroll down;100;200;1;", ";1;2;3"]


def text_cases() -> list[dict]:
    cases = []
    for index, args in enumerate(GEOMETRIES):
        g = make_geometry(args)
        cases.append({"op": "tags", "geometry": args, "texts": TEXTS, "out": [style_ops._scale_override_tags(t, g) for t in TEXTS]})
        cases.append({"op": "effect", "geometry": args, "effects": EFFECTS, "out": [style_ops._scale_effect(e, g) for e in EFFECTS]})
    for sx, sy, ox, oy in ((1.5, 1.5, 0.0, 0.0), (2.0, 0.5, 10.0, -20.0), (1.0, 1.0, 0.0, 0.0), (0.375, 0.4444444444444444, 240.0, 0.0), (1 / 3, 3.0, 0.5, 0.25)):
        cases.append({"op": "drawing", "scale": [sx, sy, ox, oy], "drawings": DRAWINGS, "out": [style_ops._scale_drawing(d, sx, sy, ox, oy) for d in DRAWINGS]})
    return cases


# ---- whole files ----

def ass(info: str, styles: list[str] | None = None, events: list[str] | None = None) -> str:
    styles = styles if styles is not None else [
        "Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1",
        "Style: Sign,Verdana,35,&H0000FFFF,&H000000FF,&H00000000,&H80000000,-1,0,0,0,90,110,1.5,0,1,3.5,0,8,30,40,25,1",
        "Style: Top,Arial,52.5,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,-1,0,0,100,100,0,0,3,1,1,8,0,0,0,1",
    ]
    events = events if events is not None else [
        "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,plain line",
        "Dialogue: 0,0:00:02.00,0:00:03.00,Sign,,20,30,40,,{\\pos(640,360)\\fs30\\bord3\\blur0.8}a sign",
        "Dialogue: 1,0:00:03.00,0:00:04.00,Top,,0,0,15,Scroll up;100;300;40;20,{\\clip(100,100,500,300)}scrolling",
        "Dialogue: 0,0:00:04.00,0:00:05.00,Default,,5,0,0,Banner;15;0;60,banner",
        "Comment: 0,0:00:05.00,0:00:06.00,Default,,10,10,10,template line,{\\pos($x,$y)\\fs20}",
        "Comment: 0,0:00:05.00,0:00:06.00,Default,,10,10,10,Code once,x = 10",
        "Comment: 0,0:00:06.00,0:00:07.00,Default,,10,10,10,,{\\pos(10,20)}a note",
        "Dialogue: 0,0:00:07.00,0:00:08.00,Sign,,0,0,0,,{\\p1\\pos(300,200)}m 0 0 l 100 0 100 50 0 50{\\p0}",
        "Dialogue: 0,0:00:08.00,0:00:09.00,Default,,0,0,0,,{\\move(0,0,1280,720)\\t(0,500,\\fscx150\\fs60)}moving",
        "Dialogue: 0,0:00:09.00,0:00:10.00,Default,,5,6,7,template shown,{\\pos(10,20)\\fs20}a shown line whose effect starts like a template's",
    ]
    return ("[Script Info]\n" + info + "\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, "
            "StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n" + "\n".join(styles) +
            "\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n" + "\n".join(events) + "\n")


INFOS = {
    "720p": "ScriptType: v4.00+\nPlayResX: 1280\nPlayResY: 720\nScaledBorderAndShadow: yes\n",
    "720p_unscaled": "ScriptType: v4.00+\nPlayResX: 1280\nPlayResY: 720\nScaledBorderAndShadow: no\n",
    "720p_no_flag": "ScriptType: v4.00+\nPlayResX: 1280\nPlayResY: 720\n",
    "720p_flag_odd": "PlayResX: 1280\nPlayResY: 720\nScaledBorderAndShadow:  TRUE \n",
    "720p_flag_1": "PlayResX: 1280\nPlayResY: 720\nScaledBorderAndShadow: 1\n",
    "1080p": "PlayResX: 1920\nPlayResY: 1080\nScaledBorderAndShadow: yes\n",
    "1080p_layout": "PlayResX: 1920\nPlayResY: 1080\nLayoutResX: 1920\nLayoutResY: 1080\nScaledBorderAndShadow: yes\n",
    "480_layout": "PlayResX: 640\nPlayResY: 480\nLayoutResX: 720\nLayoutResY: 480\nScaledBorderAndShadow: yes\n",
    "layout_bad": "PlayResX: 640\nPlayResY: 480\nLayoutResX: wide\nLayoutResY: 480\n",
    "layout_zero": "PlayResX: 640\nPlayResY: 480\nLayoutResX: 0\nLayoutResY: 480\n",
    "layout_half": "PlayResX: 640\nPlayResY: 480\nLayoutResX: 720\n",
    "sd": "PlayResX: 640\nPlayResY: 480\nScaledBorderAndShadow: yes\n",
    "dvd": "PlayResX: 720\nPlayResY: 480\nScaledBorderAndShadow: yes\n",
    "none": "ScriptType: v4.00+\nTitle: no resolution\n",
    "only_x": "PlayResX: 1280\n",
    "zero_y": "PlayResX: 1280\nPlayResY: 0\n",
    "spaces": "PlayResX:  1280 \nPlayResY:\t720\n",
    "bad_x": "PlayResX: wide\nPlayResY: 720\n",
    "bad_y": "PlayResX: 1280\nPlayResY: 720.0\n",
    "twice": "PlayResX: 1280\nPlayResY: 720\nPlayResX: 640\nPlayResY: 480\n",
}

RESCALES = [  # target, source_dar, target_sar, source_size
    ([1920, 1080], None, [1, 1], None), ([1280, 720], None, [1, 1], None), ([720, 480], None, [32, 27], None), ([720, 480], [16, 9], [32, 27], [1920, 1080]),
    ([720, 480], [4, 3], [8, 9], [640, 480]), ([640, 480], None, [1, 1], None), ([1920, 1080], [4, 3], [1, 1], [720, 480]), ([3840, 2160], [16, 9], [1, 1], [1280, 720]),
    ([1440, 1080], [16, 9], [4, 3], None), ([1920, 1080], [853, 480], [1, 1], [720, 480]),
]


def load(text: str):
    TMP.mkdir(parents=True, exist_ok=True)
    path = TMP / "in.ass"
    path.write_bytes(text.encode("utf-8"))
    return parse_ass_file(path)


def written(data) -> str:
    out = TMP / "out.ass"
    write_ass_file(data, out, rounding="floor")
    return out.read_bytes().hex()


def file_case(op: str, text: str, given: dict, call) -> dict:
    data = load(text)
    runner = Runner()
    case = {"op": op, "ass": text.encode("utf-8").hex(), **given}
    try:
        result = call(data, runner)
    except ValueError:
        case["out"] = {"raises": True}
        return case
    case["out"] = {"result": result_of(result), "record": record_of(data), "log": runner.lines, "ass": written(data)}
    return case


def rescale_cases() -> list[dict]:
    cases = []
    for name, info in INFOS.items():
        for target, dar, sar, size in RESCALES if name in ("720p", "720p_unscaled", "1080p", "sd", "dvd", "480_layout", "1080p_layout") else RESCALES[:4]:
            cases.append(file_case("rescale", ass(info), {"name": name, "target": target, "dar": dar, "sar": sar, "size": size},
                                   lambda data, runner, t=target, d=dar, s=sar, z=size: style_ops.apply_rescale(
                                       data, tuple(t), runner, source_dar=None if d is None else Fraction(*d), target_sar=Fraction(*s),
                                       source_size=None if z is None else tuple(z))))
    # a file with no styles, one with no lines, one whose lines have no tags
    for styles, events in (([], None), (None, []), (None, ["Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,one", "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,7,8,9,,two"])):
        cases.append(file_case("rescale", ass(INFOS["720p"], styles, events), {"name": "720p", "target": [1920, 1080], "dar": None, "sar": [1, 1], "size": None},
                               lambda data, runner: style_ops.apply_rescale(data, (1920, 1080), runner)))
    return cases


PATCHES = [
    [],
    [["Default", [["fontname", "Verdana"], ["fontsize", 60.0], ["bold", True], ["italic", False], ["primary_color", "#FF112233"], ["outline", 3], ["margin_l", 25]]]],
    [["Default", [["font", "Comic Sans MS"], ["size", 40], ["color", "#80FFFFFF"], ["align", 8], ["border", 3], ["strikeout", True], ["scalex", 95.5]]],
     ["Sign", [["primarycolor", "#00000000"], ["secondarycolor", "&H00FFFFFF"], ["outlinecolor", "#FFFF0000"], ["backcolor", "#7F00FF00"], ["marginv", 0]]]],
    [["Missing", [["fontsize", 10.0]]], ["Top", [["Font-Size", 30.5], ["FONT_NAME", "Arial Black"], ["Shadow", 0.0], ["spacing", -1.5], ["angle", 15]]]],
    [["Default", [["nonsense", 1], ["font size", 5], ["", "x"], ["fontsize", 72.0]]]],
    [["Default", []], ["Sign", [["underline", True], ["underline", False], ["bold", 1], ["italic", -1], ["encoding", 0], ["scale_y", 100]]]],
    [["Default", [["colour", "#FFFFFF"], ["primary", "#F"], ["secondary", "#123456789"], ["outline_colour", "plain"], ["back_colour", "#ffaabbcc"]]]],
    # (A value of the wrong kind for its field, a number for a font's name, say, is not here: the Python app stores it
    # and then cannot write the file. The native code refuses it: tests/test_style_ops.py.)
    [["Default", [["name", "Renamed"], ["fontsize", 33]]]],
    [["Default", [["fontsize", 48.0]]], ["Default", [["fontsize", 50.0]]]],
    [["Sign", [["marginl", 100], ["marginr", 200], ["border_style", 1], ["outline", 0.5], ["shadow", 2]]]],
    [["Default", [["Primary-Color", "#FF000000"], ["margin-l", 3], ["Font-Size", 9], ["strike-out", True], ["back color", "#00000000"]]]],
]

FONTS = [[], [["Arial", "Noto Sans"]], [["Verdana", "DejaVu Sans"], ["Arial", "Liberation Sans"]], [["Nothing", "X"]], [["Arial", "Verdana"], ["Verdana", "Arial"]],
         [["arial", "lower case is another name"]], [["Arial", ""]], [["Arial", "One"], ["Arial", "Two"]], [["Arial", "Arial"]]]

MULTIPLIERS = [1.0, 1.0000001, 1.000001, 0.999999, 1.2, 0.5, 2.0, 0.1, 10.0, 0.09999, 10.0001, 0.0, -1.0, 1.25, 1 / 3, 3.3333333]

FILTERS = [  # styles, mode, forced include, forced exclude
    ([], "exclude", [], []), (["Sign"], "exclude", [], []), (["Sign"], "include", [], []), (["Sign", "Top"], "exclude", [], []), (["Default", "Missing"], "include", [], []),
    (["Missing", "Also missing"], "exclude", [], []), (["Missing"], "include", [], []), (["Sign"], "exclude", [1], []), (["Sign"], "include", [0, 8], []),
    (["Sign"], "exclude", [], [0, 3]), (["Default"], "include", [1], [1]), ([], "exclude", [2], []), ([], "include", [2, 3], []), ([], "exclude", [], [4, 5, 99]),
    (["Sign", "Sign"], "exclude", [7, 7, 1], [3, 3]), (["Default", "Sign", "Top"], "exclude", [], []), (["Default", "Sign", "Top"], "include", [], []),
    (["Sign"], "keep", [], []), (["Sign"], "INCLUDE", [], []), (["sign"], "exclude", [], []),
]


def unordered(case: dict) -> dict:
    """The lists a filter makes from sets come out in an order that changes from run to run: kept sorted."""
    if "result" in case["out"]:
        for pair in case["out"]["result"][5]:
            if pair[0] in ("styles_found", "styles_missing"):
                pair[1] = sorted(pair[1])
    return case


def operation_cases() -> list[dict]:
    text = ass(INFOS["720p"])
    cases = []
    for patches in PATCHES:
        python_patches = {style: dict(attributes) for style, attributes in patches}
        if len(python_patches) != len(patches) or any(len(dict(a)) != len(a) for _, a in patches):
            continue  # (a name given twice cannot be said in a dictionary)
        cases.append(file_case("patch", text, {"patches": patches}, lambda data, runner, p=python_patches: style_ops.apply_style_patch(data, p, runner)))
    for fonts in FONTS:
        cases.append(file_case("font", text, {"fonts": fonts}, lambda data, runner, f=fonts: style_ops.apply_font_replacement(data, dict(f), runner)))
    for multiplier in MULTIPLIERS:
        cases.append(file_case("size", text, {"multiplier": multiplier}, lambda data, runner, m=multiplier: style_ops.apply_size_multiplier(data, m, runner)))
    for styles, mode, forced_in, forced_out in FILTERS:
        cases.append(unordered(file_case("filter", text, {"styles": styles, "mode": mode, "forced_include": forced_in, "forced_exclude": forced_out},
                                         lambda data, runner, s=styles, m=mode, i=forced_in, o=forced_out: style_ops.apply_style_filter(
                                             data, s, m, forced_include=i, forced_exclude=o, runner=runner))))
    return cases


COLORS = ["#FFFFFFFF", "#00000000", "#80112233", "#FF0000FF", "#ffaabbcc", "#FFFFFF", "#F", "#", "", "#123456789", "FF112233", "##FF112233", "#GG112233", "#-1112233",
          "#+F112233", "# F112233", "#0x112233", "&H00FFFFFF", "&H80112233", "&HFF0000FF", "&h00ffffff", "&H", "&HFFFFFF", "&H&H00112233", "H00112233", "hH&&12", "&H0G112233",
          "&H-1112233", "&H 1112233", "plain", "#1_112233", "&H00FFFFFF&", "#FF11223", "12", "-12", "+", " "]


def color_cases() -> list[dict]:
    def call(function, text):
        try:
            return function(text)
        except ValueError:
            return {"raises": True}

    return [{"op": "color", "colors": COLORS, "out": {"to_ass": [call(style_engine.qt_color_to_ass, c) for c in COLORS],
                                                      "to_qt": [call(style_engine.ass_color_to_qt, c) for c in COLORS]}}]


def main() -> None:
    cases = geometry_cases() + text_cases() + rescale_cases() + operation_cases() + color_cases()
    out = ROOT / "tests" / "data" / "style_ops.json"
    out.write_text(json.dumps({"made_with": "the Python app's operations/style_ops.py and the colour conversions of style_engine.py", "cases": cases},
                              ensure_ascii=True, separators=(",", ":")) + "\n", encoding="utf-8")
    print(len(cases), dict(Counter(c["op"] for c in cases)), out.stat().st_size, "bytes")
    rescales = [c for c in cases if c["op"] == "rescale"]
    print("rescales", Counter("raises" if "raises" in c["out"] else c["out"]["result"][4].split(" ")[0] for c in rescales))
    geometries = [c for c in cases if c["op"] == "geometry"]
    print("geometry: identity", sum(c["out"]["identity"] for c in geometries), "side bars", sum(c["out"]["geometry"][2] != 0 for c in geometries), "top bars",
          sum(c["out"]["geometry"][3] != 0 for c in geometries), "text_x", sum(c["out"]["geometry"][4] != 1 for c in geometries))
    tags = [c for c in cases if c["op"] == "tags"]
    print("texts changed", sum(a != b for c in tags for a, b in zip(c["texts"], c["out"])), "of", sum(len(c["texts"]) for c in tags))


if __name__ == "__main__":
    main()
