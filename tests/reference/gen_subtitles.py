"""Reference for src/subtitles (the data, reading and writing ASS, SRT and
WebVTT files): the Python app's own parsers and writers give the answers.

    cd tests/reference && <python with the app's packages> gen_subtitles.py

Writes tests/data/subtitles.json. A case is a file (its name and bytes),
changes made to what was read, and what is asked of the result: everything
it holds, the files it writes with each rounding, its style counts and so on.
The native code is run on the same cases by `vsg-unit subtitles`.

A file written that is longer than 600 bytes is kept as its SHA-256 and its
length, not as its bytes.

Where the native code refuses on purpose what the Python app goes on with
(a number beyond 64 bits; docs/plans/native-rewrite.md lists them), the case
says so in "native_fails": ["read"] when the file is not read at all, else
the writes that fail.
"""

import hashlib
import math

import json
import shutil
import struct
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

import subtitle_samples as samples
from vsg_core.subtitles.data import SubtitleData, _parse_ass_time
from vsg_core.subtitles.parsers.ass_parser import parse_ass_file
from vsg_core.subtitles.parsers.srt_parser import _convert_srt_tags_to_ass, _convert_vtt_tags_to_ass, parse_srt_file, parse_vtt_file
from vsg_core.subtitles.writers.ass_writer import write_ass_file
from vsg_core.subtitles.writers.srt_writer import _convert_ass_to_srt, write_srt_file

TMP = ROOT / "build" / "gen-subtitles-tmp"
NAN = float("nan")


def bits(x: float) -> str:
    return "nan" if x != x else struct.pack(">d", x).hex()


def from_bits(text: str) -> float:
    return NAN if text == "nan" else struct.unpack(">d", bytes.fromhex(text))[0]


def hexed(text: str) -> str:
    return text.encode("utf-8").hex()


def dump(d: SubtitleData) -> dict:
    return {
        "encoding": d.encoding, "has_bom": d.has_bom, "source_format": d.source_format, "header_lines": d.header_lines,
        "section_order": d.section_order,
        "script_info": [[key, value] for key, value in d.script_info.items()],
        "styles_format": d.styles_format,
        "styles": [[s.name, s.fontname, bits(s.fontsize), s.primary_color, s.secondary_color, s.outline_color, s.back_color, s.bold,
                    s.italic, s.underline, s.strike_out, bits(s.scale_x), bits(s.scale_y), bits(s.spacing), bits(s.angle),
                    s.border_style, bits(s.outline), bits(s.shadow), s.alignment, s.margin_l, s.margin_r, s.margin_v, s.encoding,
                    s._original_line] for s in d.styles.values()],
        "events_format": d.events_format,
        "events": [[bits(e.start_ms), bits(e.end_ms), e.text, e.style, e.layer, e.name, e.margin_l, e.margin_r, e.margin_v, e.effect,
                    e.is_comment, e.extradata_ids, e.original_index, e.srt_index, e._original_line] for e in d.events],
        "fonts": [[f.name, f.data] for f in d.fonts], "graphics": [[g.name, g.data] for g in d.graphics],
        "garbage": [[k, v] for k, v in d.aegisub_garbage.items()], "extradata": d.aegisub_extradata,
        "custom": [[name, lines] for name, lines in d.custom_sections.items()],
    }


def change(d: SubtitleData, edit: list):
    what = edit[0]
    if what == "times":
        d.events[edit[1]].start_ms, d.events[edit[1]].end_ms = from_bits(edit[2]), from_bits(edit[3])
    elif what == "shift":
        d.shift_timing(from_bits(edit[1]))
    elif what == "sort":
        d.sort_events_by_time()
    elif what == "remove":
        return d.remove_events(edit[1])
    elif what == "remove_style":
        return d.remove_events_by_style(edit[1])
    elif what == "dedupe":
        return d.remove_overlapping_events()
    elif what == "style_number":
        if edit[1] in d.styles:
            setattr(d.styles[edit[1]], edit[2], from_bits(edit[3]))
    elif what == "encoding":
        d.encoding, d.has_bom = edit[1], edit[2]
    elif what == "text":
        d.events[edit[1]].text = edit[2]
    elif what == "srt_index":
        d.events[edit[1]].srt_index = edit[2]
    elif what == "comment":
        d.events[edit[1]].is_comment = edit[2]
    elif what == "order":
        d.section_order = list(edit[1])
    elif what == "custom":
        d.custom_sections[edit[1]] = list(edit[2])
    elif what == "clear_info":
        d.script_info.clear()
    elif what == "format":
        if edit[1] == "events":
            d.events_format = list(edit[2])
        else:
            d.styles_format = list(edit[2])
    else:
        raise KeyError(what)
    return None


def written(write, data, mode: str):
    path = TMP / "out.bin"
    try:
        write(data, path, rounding=mode)
    except Exception as error:
        return {"fails": type(error).__name__}
    raw = path.read_bytes()
    return raw.hex() if len(raw) <= 600 else {"sha256": hashlib.sha256(raw).hexdigest(), "size": len(raw)}


def file_case(name: str, raw: bytes, ask: list, edits: list | None = None, native_fails: list | None = None, as_text: str | None = None,
              found_by: str | None = None) -> dict:
    """as_text: the file is not UTF-8. The Python app reads such files wrongly
    (or not at all), so its answer is taken for the same text as a UTF-8
    file, which is what the native reader must give for the bytes; found_by
    says how the native reader has to find the encoding."""
    case = {"op": "file", "name": name, "bytes": raw.hex(), "ask": ask}
    if edits is not None:
        case["edits"] = edits
    marks = (b"\xef\xbb\xbf", b"\xff\xfe", b"\xfe\xff", b"\x00\x00\xfe\xff")
    if as_text is None:
        raw.decode("utf-8")  # (a case that is not UTF-8 has to say what its text is)
        case["source"] = {"found_by": "mark" if raw.startswith(marks[0]) else "utf-8", "mark": raw.startswith(marks[0]), "encoding": "UTF-8"}
    else:
        case["source"] = {"found_by": found_by, "mark": raw.startswith(marks)}
    path = TMP / name
    path.write_bytes(raw if as_text is None else as_text.encode("utf-8"))
    reader = parse_srt_file if name.endswith(".srt") else parse_vtt_file if name.endswith(".vtt") else parse_ass_file
    try:
        data = reader(path)
    except Exception as error:
        out = {"fails": type(error).__name__}
    else:
        out = {"read": dump(data)}
        if edits is not None:
            out["returned"] = [change(data, edit) for edit in edits]
            out["after"] = dump(data)
        for question in ask:
            if question[0] == "ass":
                out["ass:" + question[1]] = written(write_ass_file, data, question[1])
            elif question[0] == "srt":
                out["srt:" + question[1]] = written(write_srt_file, data, question[1])
            elif question[0] == "counts":
                out["counts"] = [[style, count] for style, count in data.get_style_counts().items()]
            elif question[0] == "range":
                out["range"] = [bits(v) for v in data.get_timing_range()]
            elif question[0] == "validate":
                out["validate"] = data.validate()
    case["out"] = out
    if native_fails:
        assert "read" in out and all(key == "read" or isinstance(out[key], (str, dict)) and "fails" not in out[key] for key in native_fails), name
        case["native_fails"] = native_fails
    return case


# ---------------------------------------------------------------------------
# The files
# ---------------------------------------------------------------------------

EVERY_WRITE = [["ass", "floor"], ["ass", "round"], ["ass", "ceil"], ["srt", "floor"], ["srt", "round"], ["srt", "ceil"]]
BASIC = [["ass", "floor"], ["srt", "round"]]

INFO = "[Script Info]\n; Script generated by Aegisub\n; http://www.aegisub.org/\nTitle: Test\nScriptType: v4.00+\nWrapStyle: 0\nPlayResX: 1920\nPlayResY: 1080\nYCbCr Matrix: TV.709\n\n"
GARBAGE = "[Aegisub Project Garbage]\nLast Style Storage: Default\nVideo File: ?dummy:23.976000:40000:1920:1080:47:163:254:\nActive Line: 3\n\n"
STYLES = ("[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, "
          "StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
          "Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n"
          "Style: Sign,Trebuchet MS,36.5,&H00FFFFFF,&H000000FF,&H00101010,&H80000000,-1,0,0,0,95.5,100,1.25,-3.5,1,2.4,0,8,20,20,35,1\n\n")
EVENTS = ("[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
          "Dialogue: 0,0:00:01.00,0:00:03.50,Default,,0,0,0,,Hello, world, with commas\n"
          "Dialogue: 1,0:00:04.25,0:00:06.00,Sign,Actor,5,6,7,fx,{\\an8\\pos(960,100)}A sign\\Nsecond line\n"
          "Comment: 0,0:00:07.00,0:00:08.00,Default,,0,0,0,,a comment, kept\n"
          "Dialogue: 0,1:02:03.45,1:02:05.67,Default,,0,0,0,,{\\i1}Italic{\\i0} and {\\b1}bold{\\b0} 日本語\n\n")
TYPICAL = INFO + GARBAGE + STYLES + EVENTS
EXTRA = ("[Fonts]\nfontname: one_0.ttf\nM1234567890ABCDEF\nM!@#$%^&*()\nfontname: two.otf\nXYZ\n\n[Graphics]\nfilename: logo.png\nMABCDEF\n\n"
         "[Aegisub Extradata]\nData: 0,a,eNotreal\nData: 1,b,uother\n\n[My Own Section]\nanything at all\n  kept as it is  \n; even this\n\n")


def text_cases() -> list[dict]:
    cases = []
    ass = lambda name, text, ask=BASIC, codec="utf-8", **more: cases.append(file_case(name, text.encode(codec), ask, **more))  # noqa: E731
    raw = lambda name, data, ask=BASIC, **more: cases.append(file_case(name, data, ask, **more))  # noqa: E731

    # --- whole files, every part, each way of writing ---
    ass("typical.ass", TYPICAL + EXTRA, EVERY_WRITE + [["counts"], ["range"], ["validate"]])
    raw("typical_mark.ass", b"\xef\xbb\xbf" + (TYPICAL + EXTRA).encode(), EVERY_WRITE)
    ass("typical.ssa", TYPICAL.replace("[V4+ Styles]", "[V4 Styles]"), EVERY_WRITE)
    ass("typical_crlf.ass", (TYPICAL + EXTRA).replace("\n", "\r\n"))
    ass("typical_cr.ass", (TYPICAL + EXTRA).replace("\n", "\r"))
    ass("typical_mixed.ass", TYPICAL.replace("\n\n", "\r\n\r").replace("Style: Sign", "\rStyle: Sign"))
    ass("no_final_newline.ass", (TYPICAL + EXTRA).rstrip("\n"))
    ass("upper_names.ASS", TYPICAL)
    for name, data in (("empty.ass", b""), ("spaces.ass", b"  \n\t\n"), ("one_line.ass", b"just text"), ("header_only.ass", b"; a comment\nsome line\n"),
                       ("mark_only.ass", b"\xef\xbb\xbf"), ("nul.ass", b"\x00")):
        raw(name, data, EVERY_WRITE)

    # --- files that are not UTF-8: each must give what the same text gives as a UTF-8 file ---
    for language, codecs in samples.CODECS.items():
        for codec in codecs:
            for kind, text in ((".ass", samples.ass(samples.LINES[language])), (".srt", samples.srt(samples.LINES[language]))):
                data = text.encode(codec)
                # (an even and an odd count of bytes: the Python app read the first as UTF-16)
                cases.append(file_case(f"{language}_{codec}_{len(data) % 2}{kind}", data, BASIC, as_text=text, found_by="detector"))
                cases.append(file_case(f"{language}_{codec}_{(len(data) + 1) % 2}{kind}", (text + "\n").encode(codec), BASIC, as_text=text + "\n",
                                       found_by="detector"))
    japanese = samples.ass(samples.LINES["japanese"])
    for kind, text in ((".ass", japanese), (".srt", samples.srt(samples.LINES["japanese"])), (".ass", TYPICAL + EXTRA)):
        stem = "typical" if text.startswith(INFO) else "japanese"
        for label, mark, codec in (("utf16le", b"\xff\xfe", "utf-16-le"), ("utf16be", b"\xfe\xff", "utf-16-be"), ("utf32le", b"\xff\xfe\x00\x00", "utf-32-le"),
                                   ("utf32be", b"\x00\x00\xfe\xff", "utf-32-be")):
            cases.append(file_case(f"{stem}_{label}_mark{kind}", mark + text.encode(codec), EVERY_WRITE, as_text=text, found_by="mark"))
    # UTF-16 without a mark is known by its zero bytes: Latin text has them, and at least 64 bytes are asked for
    latin = samples.ass(samples.LINES["german"])
    for label, codec in (("utf16le", "utf-16-le"), ("utf16be", "utf-16-be")):
        cases.append(file_case(f"german_{label}_no_mark.ass", latin.encode(codec), BASIC, as_text=latin, found_by="pattern"))
        cases.append(file_case(f"german_{label}_no_mark.srt", samples.srt(samples.LINES["german"]).encode(codec), BASIC,
                               as_text=samples.srt(samples.LINES["german"]), found_by="pattern"))
    cases.append(file_case("mark_utf16le_only.ass", b"\xff\xfe", EVERY_WRITE, as_text="", found_by="mark"))
    cases.append(file_case("mark_utf16be_only.srt", b"\xfe\xff", EVERY_WRITE, as_text="", found_by="mark"))

    # --- characters Python splits lines on, and ones it does not ---
    for i, mark in enumerate(["\x0b", "\x0c", "\x1c", "\x1d", "\x1e", "\x85", " ", " ", "\x1f", "​", "\x00", "\t"]):
        ass(f"line_mark_{i}.ass", TYPICAL.replace("Hello, world", f"Hello{mark}world").replace("A sign", f"A{mark}Dialogue: 9,0:00:00.00,0:00:01.00,X,,0,0,0,,inside"))

    # --- sections ---
    ass("lower_sections.ass", TYPICAL.replace("[Script Info]", "[script info]").replace("[Events]", "[EVENTS]").replace("[V4+ Styles]", "[v4+ STYLES]"), EVERY_WRITE)
    ass("spaced_sections.ass", TYPICAL.replace("[Events]", "  [Events]  ").replace("[V4+ Styles]", "\t[V4+ Styles]"))
    ass("unknown_sections.ass", "[First]\na\n[Script Info]\nTitle: x\n[V4 Styles+]\nStyle: nope\n[Events ]\nDialogue: nope\n[]\nempty name\n" + EVENTS)
    ass("sections_twice.ass", INFO + STYLES + EVENTS + "[Mine]\nfirst\n" + "[Script Info]\nTitle: Second\nExtra: yes\n" + STYLES.replace("Arial", "Verdana")
        + EVENTS.replace("Hello", "Again") + "[Mine]\nsecond\n", EVERY_WRITE)
    ass("styles_both_kinds.ass", INFO + STYLES + STYLES.replace("[V4+ Styles]", "[V4 Styles]").replace("Sign", "Other") + EVENTS)
    ass("events_first.ass", EVENTS + STYLES + INFO)
    ass("text_before.ass", "Some header\n; and a comment\n\n" + TYPICAL)
    ass("bracket_lines.ass", INFO + "[Fonts]\nfontname: a.ttf\n[looks like a section]\nMDATA\n" + EVENTS + "[Events]\nDialogue: 0,0:00:09.00,0:00:10.00,Default,,0,0,0,,[in brackets]\n[x]\n")
    ass("no_blank_lines.ass", (INFO + STYLES + EVENTS).replace("\n\n", "\n"))
    ass("header_like_dialogue.ass", "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,before any section\n" + TYPICAL)

    # --- [Script Info] ---
    for i, info in enumerate([
        "[Script Info]\nTitle: a\nTitle: b\nNo colon here\nEmpty:\n: no key\nSpaced  :  value  \nUrl: http://x/y:z\n",
        "[Script Info]\nTitle: a\n; late comment\nB: c\n; another\n",
        "[Script Info]\n; first\nTitle: a\n; second\n",
        "[Script Info]\n",
        "[Script Info]\n\n\n",
        "[Script Info]\n; only comments\n",
        "[Script Info]\nscripttype: v4.00\ncollisions: Reverse\n",
        "[Script Info]\nScriptType: v4.00+\n",
        "[Script Info]\nCollisions: Normal\n",
        "[Script Info]\nSCRIPTTYPE: x\nCOLLISIONS: y\nTitle: K\n",
        "[Script Info]\n__comments__: text\nTitle: a\n",
        "[Script Info]\n; c\n__comments__: abc\n",
        "[Script Info]\n__comments__: \n",
        "[Script Info]\n__comments__: x\n; then a comment\n",
        "[Script Info]\n; c\n__comments__: abc\n; again\n",
        "[Script Info]\n;\n ; indented\nKey: ; not a comment\n",
    ]):
        ass(f"info_{i}.ass", info + STYLES + EVENTS)

    # --- styles ---
    style_sections = [
        "[V4+ Styles]\nStyle: NoFormat,Arial,20,&H1,&H2,&H3,&H4,-1,0,0,0,90,80,1,2,3,4,5,7,1,2,3,0\n",
        "[V4+ Styles]\nFormat: Name, Fontsize, Fontname\nStyle: Short,33,Verdana\nStyle: Shorter,12\nStyle: OnlyName\nStyle:\nStyle: Extra,1,F,more,values\n",
        "[V4+ Styles]\nFormat: Name,Fontname,Fontsize,PrimaryColor,SecondaryColor,OutlineColor,BackColor\nStyle: US,Arial,10,&HA,&HB,&HC,&HD\n",
        "[V4+ Styles]\nFormat: Name,PrimaryColour,PrimaryColor,BackColor,BackColour\nStyle: Both,&HBRIT,&HUS,&HUS2,&HBRIT2\n",
        "[V4+ Styles]\nFormat:  Name ,  Fontname  ,Fontsize ,Unknown, Bold\nStyle:  Spaced  ,  A B  , 12.50 ,?, -1 \n",
        "[V4+ Styles]\nFormat: Name, Name, Fontsize, Fontsize\nStyle: First,Second,10,20\n",
        "[V4+ Styles]\nFormat: NAME, FONTNAME, fontsize, StriKeOut, BacKColour\nStyle: Kelvin,Arial,10,-1,&HKK\n",
        "[V4+ Styles]\nFORMAT: Name, Fontsize\nSTYLE: Upper,11\nstyle: lower,12\nStyle : spaced colon,13\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Dup,10\nStyle: Other,11\nStyle: Dup,12\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: A,10\nFormat: Fontsize, Name\nStyle: 20,B\n",
        "[V4+ Styles]\nFormat: Name, Fontsize, ScaleX, Spacing, Angle, Outline, Shadow\nStyle: Nums,1e2,+50.,.5,-0,1_0,1e-7\n",
        "[V4+ Styles]\nFormat: Name, Fontsize, ScaleX, Outline\nStyle: Big,100000000000000000000,1e22,123456789012345678\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Wide,４８\n",
        "[V4+ Styles]\nFormat: Name, Bold, Alignment\nStyle: Wide,-１,٨\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Inf,inf\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: NaN,nan\n",
        "[V4+ Styles]\nFormat: Name, ScaleY\nStyle: NegInf,-Infinity\n",
        "[V4+ Styles]\n; comment\n\nFormat: Name\n; another\nStyle: Commented\n",
        "[V4+ Styles]\nFormat: Fontname\nStyle: Nameless Font\n",
        "[V4+ Styles]\nFormat:\nStyle: x\n",
        "[V4+ Styles]\nFormat: Name, Fontname\nStyle: Comma,Font, with comma\n",
    ]
    for i, section in enumerate(style_sections):
        ass(f"styles_{i}.ass", INFO + section + "\n" + EVENTS, EVERY_WRITE)
    for i, section in enumerate([
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Bad,abc\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Bad,\n",
        "[V4+ Styles]\nFormat: Name, Bold\nStyle: Bad,1.0\n",
        "[V4+ Styles]\nFormat: Name, Bold\nStyle: Bad,yes\n",
        "[V4+ Styles]\nFormat: Name, Encoding\nStyle: Bad,\n",
        "[V4+ Styles]\nFormat: Name, MarginL\nStyle: Bad,1e2\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Bad,1,5\nStyle: Worse,1__0\n",
        "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Bad,12pt\n",
        "[V4+ Styles]\nFormat: Name, Alignment\nStyle: Bad,²\n",
    ]):
        ass(f"styles_bad_{i}.ass", INFO + section + "\n" + EVENTS)
    ass("styles_too_big.ass", INFO + "[V4+ Styles]\nFormat: Name, MarginL\nStyle: Huge,99999999999999999999\n\n" + EVENTS, native_fails=["read"])

    # --- events ---
    head = "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
    event_sections = [
        "[Events]\nDialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,no format line\n",
        "[Events]\nFormat: Start, End, Text\nDialogue: 0:00:01.00,0:00:02.00,short, format\nComment: 0:00:03.00,0:00:04.00,c\n",
        "[Events]\nFormat: Layer, Start, End, Style, Actor, MarginL, MarginR, MarginV, Effect, Text\nDialogue: 3,0:00:01.00,0:00:02.00,S,Bob,1,2,3,e,actor field\n",
        "[Events]\nFormat: Layer, Start, End, Style, Name, Actor, Text\nDialogue: 0,0:00:01.00,0:00:02.00,S,TheName,TheActor,both\n",
        "[Events]\nFormat: Text, Start, End\nDialogue: text first, 0:00:01.00, 0:00:02.00\n",
        "[Events]\nFormat: Start, Text, End, Style\nDialogue: 0:00:01.00,text in the middle,0:00:02.00,Sign\n",
        "[Events]\nFormat: Layer, Start, End, Style\nDialogue: 0,0:00:01.00,0:00:02.00,NoText,and,more\n",
        "[Events]\nFormat: Layer, Start, End, Style, Text, Text\nDialogue: 0,0:00:01.00,0:00:02.00,S,first,second\n",
        "[Events]\nFormat: LAYER, START, END, STYLE, TEXT\nDIALOGUE: 1,0:00:01.00,0:00:02.00,S,upper\ndialogue: 2,0:00:01.00,0:00:02.00,S,lower\nCOMMENT: 3,0:00:01.00,0:00:02.00,S,upper comment\n"
        "Dialogue : 4,0:00:01.00,0:00:02.00,S,spaced\nDialog: 5,0:00:01.00,0:00:02.00,S,not a line\nPicture: 0,0:00:01.00,0:00:02.00,S,nor this\n",
        head + "Dialogue: 0,0:00:01.00,0:00:02.00,Default\nDialogue: 0\nDialogue:\nDialogue: 0,0:00:01.00\n",
        head + "Dialogue:0,0:00:01.00,0:00:02.00,Default,,0,0,0,,  leading spaces kept  \nDialogue:   0  ,  0:00:01.00  ,  0:00:02.00  ,  Default  ,  n  ,  1  ,  2  ,  3  ,  e  ,  text  \n",
        head + "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,\nDialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,,,,\n",
        head + "; a comment line\n\nDialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,after a comment\nFormat: Start, End, Text\nDialogue: 0:00:05.00,0:00:06.00,new format\n",
        "[Events]\nFormat: Layer, Start, End, Style, Name, ExtradataId, Text\nDialogue: 0,0:00:01.00,0:00:02.00,S,n,{=1},one\nDialogue: 0,0:00:01.00,0:00:02.00,S,n,{=1,22,333},three\n"
        "Dialogue: 0,0:00:01.00,0:00:02.00,S,n,x{=7}y{=8},first of two\nDialogue: 0,0:00:01.00,0:00:02.00,S,n,{=},none\nDialogue: 0,0:00:01.00,0:00:02.00,S,n,,empty\n"
        "Dialogue: 0,0:00:01.00,0:00:02.00,S,n,{=1;2},semicolon\nDialogue: 0,0:00:01.00,0:00:02.00,S,n,{=١٢},other digits\nDialogue: 0,0:00:01.00,0:00:02.00,S,n,{=1{=2},nested\n",
        "[Events]\nFormat: Layer, Start, End, Style, Extradata, Text\nDialogue: 0,0:00:01.00,0:00:02.00,S,{=5},other name\n",
        "[Events]\nFormat: Layer, Start, End, Style, ExtradataId, Extradata, Text\nDialogue: 0,0:00:01.00,0:00:02.00,S,,{=9},id empty\nDialogue: 0,0:00:01.00,0:00:02.00,S,{=4},{=9},both\n",
        head + "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,{=1}text with a brace group\n",
        head + "Dialogue: -5,0:00:01.00,0:00:02.00,Default,,-1,+2,007,,signs and zeros\nDialogue:  1_0 ,0:00:01.00,0:00:02.00,Default,,0,0,0,,underscore\nDialogue: ٣,0:00:01.00,0:00:02.00,Default,,0,0,0,,digit of another script\n",
    ]
    for i, section in enumerate(event_sections):
        ass(f"events_{i}.ass", INFO + STYLES + section, EVERY_WRITE + [["counts"], ["validate"]])
    for i, line in enumerate(["Dialogue: x,0:00:01.00,0:00:02.00,Default,,0,0,0,,bad layer", "Dialogue: ,0:00:01.00,0:00:02.00,Default,,0,0,0,,empty layer",
                              "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0.5,0,0,,bad margin", "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,,,empty margin",
                              "Dialogue: 1.0,0:00:01.00,0:00:02.00,Default,,0,0,0,,float layer", "Comment: ²,0:00:01.00,0:00:02.00,Default,,0,0,0,,superscript"]):
        ass(f"events_bad_{i}.ass", INFO + STYLES + head + "Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,fine\n" + line + "\n")
    ass("events_too_big.ass", INFO + STYLES + head + "Dialogue: 99999999999999999999,0:00:01.00,0:00:02.00,Default,,0,0,0,,huge layer\n", native_fails=["read"])

    # --- times as written in a file ---
    times = ["0:00:01.00", "0:00:01.5", "0:00:01.50", "0:00:01.500", "0:00:01.05", "0:00:01", "1:02:03", "00:00:01.00", "0:0:1.0", "9:59:59.99", "10:00:00.00",
             "123:45:67.89", "0:99:99.99", "-1:00:00.00", "0:-1:00.00", "0:00:-1.00", "0:00:01.-5", "+1:+2:+3.+4", " 0:00:01.00 ", "0 :00: 01 . 50", "0:00:01,50",
             "1:2:3:4", "1:2", "1", "", "x", "0:00:xx.00", "0:00:01.xx", "0:00:01.2.3", "0:00:01.", "0:00:.50", "::", "0:00:1_0.00", "0:00:01.0_5",
             "９:００:０１.５０", "0x1:00:00.00", "1e1:00:00.00", "0:00:01.99999999999", "99999999999:00:00.00", "0:00:00.00 "]
    lines = "".join(f"Dialogue: 0,{t},{t},Default,,0,0,0,,time {i}\n" for i, t in enumerate(times))
    ass("times.ass", INFO + STYLES + head + lines, EVERY_WRITE + [["range"], ["validate"]])

    # --- fonts, graphics, Aegisub's own sections ---
    ass("fonts_odd.ass", INFO + "[Fonts]\ndata before any name\nfontname:\ndata of the nameless\nfontname: real.ttf\n  indented data  \n\nmore data\nFONTNAME: upper.ttf\nX\n"
        "fontname:spaced name .ttf\n\n[Graphics]\nstray\nfilename: a.png\nA\nfilename:\nlost\nFileName: b.png\n\n" + STYLES + EVENTS, EVERY_WRITE)
    ass("fonts_empty.ass", INFO + "[Fonts]\n\n[Graphics]\n\n[Aegisub Extradata]\n\n[Aegisub Project Garbage]\n\n" + STYLES + EVENTS)
    ass("garbage_odd.ass", "[Aegisub Project Garbage]\nKey: a\nKey: b\nNo colon\n; comment\nOther:  spaced : value  \n: empty key\n\n[Aegisub Extradata]\n  Data: 0,a,b  \n\nnot data\n" + TYPICAL)

    # --- changes after reading: times at the edges of each rounding ---
    floats = [0.0, -0.0, 4.999, 5.0, 5.001, 9.999, 10.0, 14.999, 15.0, 15.001, 25.0, 35.0, 0.5, 1.5, 2.5, 999.5, 1000.5, -0.5, -5.0, -15.0, -1000.0, 1e-9,
              359999994.9, 359999995.0, 359999999.999, 360000000.0, 3599999995.0, 1e12, 1e15, 9.2e18, 1e19, 1e300, 1001.0000000001, 1000.9999999999,
              0.1 + 0.2, 123456.789, float("inf"), float("-inf"), NAN]
    for i, value in enumerate(floats):
        edits = [["times", 0, bits(value), bits(value + 1000.0)], ["times", 1, bits(value), bits(value)]]
        # (beyond 64 bits of centiseconds or milliseconds Python still writes a time; no such time exists, and the native code refuses it)
        beyond = []
        if math.isfinite(value):
            beyond += [f"ass:{mode}" for mode in ("floor", "round", "ceil") if abs(value / 10) >= 2**63]
            beyond += [f"srt:{mode}" for mode in ("floor", "round", "ceil") if abs(value) >= 2**63]
        cases.append(file_case(f"time_{i}.ass", TYPICAL.encode(), EVERY_WRITE + [["range"], ["validate"]], edits, native_fails=beyond))
    for i, mode in enumerate(["", "FLOOR", "Round", "CEIL", "nearest", "ceiling", "up", " ceil", "Keil", "rOUND"]):
        edits = [["times", 0, bits(1234.5), bits(2345.5)], ["times", 1, bits(15.0), bits(25.0)]]
        cases.append(file_case(f"mode_{i}.ass", TYPICAL.encode(), [["ass", mode], ["srt", mode]], edits))

    # --- changes after reading: the plain operations ---
    many = INFO + STYLES + head + "".join(
        f"{'Comment' if i % 7 == 3 else 'Dialogue'}: {i % 3},0:00:{(i * 37) % 60:02d}.{(i * 13) % 100:02d},0:00:{(i * 37) % 60 + (i % 4):02d}.00,"
        f"{['Default', 'Sign', 'Ghost'][i % 3]},,0,0,0,,line {i % 5}\n" for i in range(24))
    ops = [[["sort"]], [["shift", bits(1500.0)]], [["shift", bits(-20000.0)]], [["shift", bits(0.004)]], [["shift", bits(NAN)]],
           [["remove", [0, 5, 23]]], [["remove", [3, 3, 3]]], [["remove", [-1, 99, 2]]], [["remove", []]], [["remove", [23, 0]]],
           [["remove_style", "Sign"]], [["remove_style", "nope"]], [["remove_style", "Default"], ["remove_style", "Ghost"]],
           [["dedupe"]], [["shift", bits(-100000.0)], ["dedupe"]], [["sort"], ["dedupe"], ["remove", [0]]],
           [["times", 2, bits(NAN), bits(1.0)], ["times", 4, bits(NAN), bits(1.0)], ["dedupe"]],
           [["times", 2, bits(0.0), bits(5.0)], ["times", 4, bits(-0.0), bits(5.0)], ["text", 2, "same"], ["text", 4, "same"], ["dedupe"]],
           [["comment", 0, True], ["comment", 3, False]], [["text", 0, ""], ["text", 1, "a,b,c"], ["text", 2, "multi\nline"], ["text", 5, "tab\there"]]]
    for i, edits in enumerate(ops):
        cases.append(file_case(f"ops_{i}.ass", many.encode(), BASIC + [["counts"], ["range"], ["validate"]], edits))

    # --- changes after reading: what the writer does with a style's numbers, the encoding, the sections ---
    for i, value in enumerate([48.0, 48.5, 0.1 + 0.2, 1e-7, 1e15, 1e16, 1e20, 1e22, 123456789.125, -0.0, -3.0, -3.5, 5e-324, 1.7976931348623157e308,
                               float("inf"), float("-inf"), NAN, 100.00000000000001, 99.99999999999999]):
        cases.append(file_case(f"number_{i}.ass", TYPICAL.encode(), [["ass", "floor"]], [["style_number", "Sign", field, bits(value)] for field in
                                                                                         ("fontsize", "scale_x", "scale_y", "spacing", "angle", "outline", "shadow")]))
    cases.append(file_case("number_one_bad.ass", TYPICAL.encode(), [["ass", "floor"]], [["style_number", "Sign", "shadow", bits(NAN)], ["format", "styles", ["Name", "Fontsize"]]]))
    # (every file is written as UTF-8; what is left of the encoding is whether a byte order mark goes first)
    for i, (codec, mark) in enumerate([("utf-8", False), ("utf-8", True), ("utf-8-sig", False), ("utf-8-sig", True)]):
        cases.append(file_case(f"encoding_{i}.ass", TYPICAL.encode(), BASIC, [["encoding", codec, mark]]))
    cases.append(file_case("encoding_no_mark.srt", b"1\n00:00:01,000 --> 00:00:02,000\nplain\n", EVERY_WRITE, [["encoding", "utf-8", False]]))
    cases.append(file_case("encoding_empty_marked.srt", b"", EVERY_WRITE, [["encoding", "utf-8", True]]))
    cases.append(file_case("encoding_empty_unmarked.ass", b"", EVERY_WRITE, [["encoding", "utf-8", False]]))
    full = TYPICAL + EXTRA
    for i, edits in enumerate([[["order", []]], [["order", ["[Events]", "[Script Info]"]]], [["order", ["[events]", "[EVENTS]", "[v4 styles]", "[V4+ Styles]"]]],
                               [["order", ["[My Own Section]", "[Nothing Here]", "[Fonts]"]]], [["custom", "[Added]", ["one", "two"]]],
                               [["custom", "[added]", ["lower"]], ["custom", "[ADDED]", ["upper"]], ["order", ["[Added]"]]],
                               [["custom", "[Events]", ["a custom section with a known name"]], ["order", []]], [["clear_info"]], [["clear_info"], ["order", []]],
                               [["format", "events", ["Start", "End", "Text"]]], [["format", "events", ["Layer", "Nonsense", "TEXT", "Actor", " name "]]],
                               [["format", "events", []]], [["format", "styles", ["Name", "FONTSIZE", " Bold ", "Whatever", "StriKeOut"]]], [["format", "styles", []]],
                               [["order", ["[Script Info]", "[Script Info]"]]]]):
        cases.append(file_case(f"layout_{i}.ass", full.encode(), [["ass", "floor"]], edits))
    cases.append(file_case("layout_empty_parts.ass", b"[Events]\n", [["ass", "floor"]], [["order", []]]))

    # --- SRT ---
    srt = lambda name, text, ask=EVERY_WRITE, codec="utf-8", **more: cases.append(file_case(name, text.encode(codec), ask, **more))  # noqa: E731
    typical = ("1\n00:00:01,000 --> 00:00:03,500\nHello, world\n\n2\n00:00:04,250 --> 00:00:06,000\n<i>Italic</i> and <b>bold</b>\nsecond line\n\n"
               "3\n01:02:03,456 --> 01:02:05,678\n<font color=\"#FF8000\">orange</font> 日本語\n")
    srt("typical.srt", typical, EVERY_WRITE + [["counts"], ["range"], ["validate"]])
    raw("typical_mark.srt", b"\xef\xbb\xbf" + typical.encode(), EVERY_WRITE)
    srt("typical_crlf.srt", typical.replace("\n", "\r\n"))
    srt("typical_cr.srt", typical.replace("\n", "\r"))
    srt("no_final_newline.srt", typical.rstrip("\n"))
    srt("padded.srt", "\n\n  \n" + typical + "\n\n\n")
    for name, data in (("empty.srt", b""), ("spaces.srt", b" \n \n"), ("one_line.srt", b"1"), ("mark_only.srt", b"\xef\xbb\xbf")):
        raw(name, data)
    cases.append(file_case("typical_utf16le_mark.srt", b"\xff\xfe" + typical.encode("utf-16-le"), EVERY_WRITE, as_text=typical, found_by="mark"))
    blocks = [
        "1\n00:00:01,000 --> 00:00:02,000\nplain", "00:00:01,000 --> 00:00:02,000\nno number", "x\n00:00:01,000 --> 00:00:02,000\nnot a number first",
        "1\n\n00:00:01,000 --> 00:00:02,000\nblank after number", "1\n00:00:01,000 --> 00:00:02,000", "1\n00:00:01,000 --> 00:00:02,000\n",
        "1\n00:00:01,000 --> 00:00:02,000\nline one\n \nline after a line of one space", "  7  \n  00:00:01,000 --> 00:00:02,000  \n  spaced  ",
        "007\n00:00:01,000 --> 00:00:02,000\nzeros", "１２\n00:00:01,000 --> 00:00:02,000\nwide digits", "-1\n00:00:01,000 --> 00:00:02,000\nnegative",
        "1 2\n00:00:01,000 --> 00:00:02,000\ntwo numbers", "5\n6\n00:00:01,000 --> 00:00:02,000\ntwo number lines", "1\n1:02:03,004 --> 1:02:05,006\none digit hours",
        "1\n00:00:01.000 --> 00:00:02.000\ndots", "1\n00:00:01,000-->00:00:02,000\nno spaces", "1\n00:00:01,000\t--> 　00:00:02,000\nodd spaces",
        "1\n00:00:01,000 --> 00:00:02,000 X1:100 X2:200\nposition after", "1\n00:00:01,000 --> 00:00:02,000extra\nglued", "1\n00:00:01,00 --> 00:00:02,00\ntwo digit ms",
        "1\n00:00:01,0000 --> 00:00:02,000\nfour digit ms", "1\n100:00:01,000 --> 100:00:02,000\nthree digit hours", "1\n0:0:1,000 --> 0:0:2,000\nshort fields",
        "1\n00:00:01,000 -> 00:00:02,000\nshort arrow", "1\n00:00:01,000 --> \n00:00:02,000\nbroken line", "1\n99:99:99,999 --> 99:99:99,999\nlarge fields",
        "1\n٠٠:٠٠:٠١,٠٠٠ --> ٠٠:٠٠:٠٢,٠٠٠\nother digits",
        "1\n00:00:01;000 --> 00:00:02;000\nsemicolons", "1\n00:00:02,000 --> 00:00:01,000\nends before it starts", "1\nx00:00:01,000 --> 00:00:02,000\ntext before timing",
        "1\n00:00:01,000 --> 00:00:02,000\n1\n00:00:03,000 --> 00:00:04,000\nno blank between", "9\n00:00:01,000 --> 00:00:02,000\n separator inside text",
        "1\n00:00:01,000 --> 00:00:02,000\nform\x0cfeed and \x0b tab", "3\n00:00:01,000 --> 00:00:02,000\ntrailing spaces   \n   leading",
        # an SRT time needs its hours (WebVTT's may leave them out)
        "1\n00:01,000 --> 00:02,000\nno hours", "1\n00:00:01,000 --> 00:02,000\nno hours at the end", "1\n00:01,000 --> 00:00:02,000\nno hours at the start",
    ]
    for i, block in enumerate(blocks):
        srt(f"block_{i}.srt", block, BASIC)
    srt("blocks_all.srt", "\n\n".join(blocks))
    srt("blocks_spaced.srt", " \n \t \n".join(blocks[:6]) + "\n\n\n\n" + "\n \n".join(blocks[6:12]) + "\n\x0c\n" + blocks[12] + "\n \n" + blocks[13] + "\n​\n" + blocks[14])
    srt("block_superscript.srt", "²\n00:00:01,000 --> 00:00:02,000\nsuperscript two as the number")
    srt("block_circled.srt", "①\n00:00:01,000 --> 00:00:02,000\ncircled one")
    srt("block_number_too_big.srt", "99999999999999999999\n00:00:01,000 --> 00:00:02,000\nhuge number", native_fails=["read"])
    numbered = "5\n00:00:01,000 --> 00:00:02,000\nfive\n\n00:00:03,000 --> 00:00:04,000\nno number\n\n5\n00:00:05,000 --> 00:00:06,000\nfive again\n\n0\n00:00:07,000 --> 00:00:08,000\nzero\n"
    srt("numbers_kept.srt", numbered)
    cases.append(file_case("numbers_changed.srt", numbered.encode(), EVERY_WRITE, [["srt_index", 0, None], ["srt_index", 1, 42], ["comment", 2, True], ["srt_index", 3, -7]]))
    cases.append(file_case("srt_times.srt", typical.encode(), EVERY_WRITE, [["times", 0, bits(0.5), bits(1.5)], ["times", 1, bits(2.5), bits(-3.5)], ["times", 2, bits(359999999.5), bits(1e12 + 0.4999)]]))
    cases.append(file_case("srt_bad_time.srt", typical.encode(), EVERY_WRITE, [["times", 1, bits(1.0), bits(NAN)]]))
    cases.append(file_case("srt_text.srt", typical.encode(), EVERY_WRITE, [["text", 0, "{\\an8}top{\\i1}i{\\i0}\\Nnext\\nsoft\\hhard {unclosed"], ["text", 1, ""], ["text", 2, "a\nb"]]))

    # --- WebVTT ---
    vtt = lambda name, text, ask=EVERY_WRITE, **more: cases.append(file_case(name, text.encode(), ask, **more))  # noqa: E731
    web = ("WEBVTT\n\n00:01.000 --> 00:03.500\nHello, world\n\nid-2\n00:00:04.250 --> 00:00:06.000 line:0 position:50%\n<v Bob>Voice</v> and <c.yellow>class</c>\n\n"
           "NOTE a note\nover lines\n\n3\n01:02:03.456 --> 01:02:05.678\n<i>italic</i> <00:00:05.000>timed <b>bold</b>\n")
    vtt("typical.vtt", web, EVERY_WRITE + [["counts"], ["range"]])
    vtt("no_header.vtt", web.replace("WEBVTT\n\n", ""))
    vtt("header_text.vtt", web.replace("WEBVTT", "WEBVTT - a title\nKind: captions\nLanguage: en"))
    vtt("header_lower.vtt", web.replace("WEBVTT", "  webvtt  "))
    vtt("header_later.vtt", "junk\n\n00:01.000 --> 00:02.000\nbefore the header\n\n" + web)
    vtt("header_twice.vtt", web + "\nWEBVTT\n\n00:09.000 --> 00:10.000\nafter a second header\n")
    raw("mark.vtt", b"\xef\xbb\xbf" + web.encode())
    vtt("crlf.vtt", web.replace("\n", "\r\n"))
    vtt("empty.vtt", "")
    vtt("header_only.vtt", "WEBVTT")
    for i, block in enumerate([
        "00:01.000 --> 00:02.000\nno hours", "1:00:01.000 --> 1:00:02.000\none digit hours", "00:00:01.000 --> 00:02.000\nhours on one side", "00:01.000 --> 00:00:02.000\nhours on the other",
        "00:01,000 --> 00:02,000\ncommas", "123:00:01.000 --> 123:00:02.000\nthree digit hours", "0:01.000 --> 0:02.000\none digit minutes", "00:01.00 --> 00:02.00\ntwo digit ms",
        "cue id\nanother line\n00:01.000 --> 00:02.000\ntiming on the third line", "00:01.000 --> 00:02.000\n00:03.000 --> 00:04.000\ntwo timing lines", "text only\nno timing",
        "00:01.000-->00:02.000\nno spaces", "  00:01.000 --> 00:02.000  \n  spaced  ", "٠٠:٠١.٠٠٠ --> ٠٠:٠٢.٠٠٠\nother digits",
        "00:01.000 --> 00:02.000", "00:01.000 --> 00:02.000\n<c>c</c><c.a.b>cab</c><v>v</v><v Name With Spaces>n</v><lang en>l</lang><ruby>r<rt>t</rt></ruby>",
        "00:01.000 --> 00:02.000\n<c\nacross lines>x</c> <v", "12:34:56.789 --> 12:34.567\nmixed", "00:00:00.000 --> 99:59:59.999\nwhole range"]):
        vtt(f"block_{i}.vtt", "WEBVTT\n\n" + block, BASIC)

    # --- the tags, one text at a time ---
    tags = ["", "plain", "<b>bold</b>", "<B>BOLD</B>", "<i>i</i><I>I</I>", "<İ>dotted</İ>", "<ı>dotless</ı>", "<u>u</u><U>U</U>", "<b><i><u>all</u></i></b>",
            "<b >space</b >", "< b>space</ b>", "<bb>not bold</bb>", "<br>", "<br/>", "a<br />b", "<>", "<<b>>", "a < b > c", "a > b < c", "1 < 2", "<unclosed", "x<y", "<a\nb>across lines",
            "<font color=\"#FF8000\">o</font>", "<font color='#ff8000'>o</font>", "<font color=#FF8000>o</font>", "<FONT COLOR=\"#FF8000\">o</FONT>", "<Font Color=\"#Ff8000\">o</fOnT>",
            "<font  \t color=\"#123456\"  >o</font>", "<font\ncolor=\"#123456\">o</font>", "<font color=\"#123456\">o</font>", "<fontcolor=\"#123456\">o</font>",
            "<font color=\"red\">named</font>", "<font color=\"#FFF\">short</font>", "<font color=\"#FF800080\">long</font>", "<font color=\"FF8000\">no hash</font>", "<font color=\"#GGHHII\">not hex</font>",
            "<font color=\"#日本語あいう\">six characters</font>", "<font color=\"\">empty</font>", "<font color=>empty</font>", "<font color=\"#123456\" size=\"3\">more</font>",
            "<font size=\"3\" color=\"#123456\">other order</font>", "<font color=\"#123456'>mixed quotes</font>", "<font color=\"#12 3456\">space inside</font>", "<font color=#123456\">end quote</font>",
            "<font color=\"#123456\"", "<font face=\"Arial\">face</font>", "</font></font>", "<font color=\"#111111\"><font color=\"#222222\">nested</font></font>",
            "<ſont color=\"#123456\">long s</ſont>", "<font Kolor=\"#123456\">kelvin</font>", "line one\nline two", "\n", "a\n\nb", "back\\slash and \\N", "{\\an8}already ass",
            "<c>c</c>", "<c.yellow.bg_blue>class</c>", "<v Bob>voice</v>", "<v>", "<c", "</c></v>", "<00:00:05.000>timed", "<ruby>r<rt>t</rt></ruby>", "&amp; &lt;b&gt;"]
    for text in tags:
        cases.append({"op": "srt_to_ass", "in": hexed(text), "out": hexed(_convert_srt_tags_to_ass(text))})
        cases.append({"op": "vtt_to_ass", "in": hexed(text), "out": hexed(_convert_vtt_tags_to_ass(text))})
    for text in ["", "plain", "{\\b1}b{\\b0}", "{\\i1}i{\\i0}{\\u1}u{\\u0}", "{\\B1}upper{\\B0}", "{\\b1\\i1}both{\\b0\\i0}", "{\\b700}weight{\\b0}", "{\\an8}top", "{\\pos(1,2)}{\\fad(1,2)}x",
                 "a\\Nb", "a\\nb", "a\\hb", "a\\\\Nb", "{unclosed", "closed}", "{}", "{{x}}", "{a}{b}c{d", "}{", "{\\b1}", "\\N\\N", "{\\i1}line\\N{\\i0}next", "<b>html stays</b>",
                 "{\\r}reset", "{comment}text", "日本語{\\b1}太字{\\b0}", "{\n}across"]:
        cases.append({"op": "ass_to_srt", "in": hexed(text), "out": hexed(_convert_ass_to_srt(text))})
    for text in times:
        cases.append({"op": "ass_time", "in": hexed(text), "out": bits(_parse_ass_time(text))})
    # a part beyond 64 bits: Python reads the time, the native code gives 0 as for any text that is no time
    for text in ["99999999999999999999:00:00.00", "0:00:00.99999999999999999999"]:
        cases.append({"op": "ass_time", "in": hexed(text), "out": bits(_parse_ass_time(text)), "native": bits(0.0)})
    return cases


def main() -> None:
    shutil.rmtree(TMP, ignore_errors=True)
    TMP.mkdir(parents=True)
    cases = text_cases()
    shutil.rmtree(TMP, ignore_errors=True)
    (ROOT / "tests" / "data" / "subtitles.json").write_text(json.dumps({"cases": cases}, separators=(",", ":")) + "\n", encoding="utf-8")
    files = [c for c in cases if c["op"] == "file"]
    print(len(cases), dict(Counter(c["op"] for c in cases)), "files that fail to read:", sum("fails" in c["out"] for c in files),
          "writes that fail:", sum(isinstance(v, dict) and "fails" in v for c in files for k, v in c["out"].items() if k[:4] in ("ass:", "srt:")),
          "native_fails:", sum(bool(c.get("native_fails")) for c in cases), "native:", sum("native" in c for c in cases))


if __name__ == "__main__":
    main()
