"""Reference for the style editor's first step: a subtitle row's track made
ready, and what the editor opens with (src/jobs/setup.h: edit_request;
src/subtitles/editor.h; the engine's edit_track). The Python app's own code
gives the answers.

    cd tests/reference && <python with the app's packages> gen_edit_track.py

Writes tests/data/edit_track.json.

  requests  the set-up window's "Style Editor..." (ManualSelectionDialog.
            _launch_style_editor, run as it is on rows of every kind): what
            it does with the row. "editor": the track is taken out (which
            file, which track) and the editor is given a video; "ocr": the
            row is an image track with OCR ticked, read by OCR first;
            "message": the window says something and nothing opens.
  ready     the same on made files (edit_media.py), taken all the way: the
            file the editor is given (_ensure_editable_subtitle_path: the
            track taken out with mkvextract, a file that is in no source
            copied, SubRip made into ASS), the fonts taken out of the
            source, and what the editor then shows: its state loaded from
            the file (EditorState.load_subtitle), the lines table
            (EventsTable, the real widget, cell by cell), the styles with
            their line counts (FilteringTab's boxes), every style's values
            and its colours as the Styles tab has them, and the script as
            the editor writes it for its preview (save_preview).
  views     subtitle files with made-up content (seeded), for the lines
            table and the styles alone: odd times, exact halves of the
            characters per second, comments, unknown styles, odd colours.
"""

import hashlib
import json
import os
import random
import shutil
import sys
import types
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from PySide6.QtWidgets import QApplication  # noqa: E402

import edit_media  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.subtitles.style_engine import ass_color_to_qt  # noqa: E402
from vsg_qt.manual_selection_dialog import ManualSelectionDialog  # noqa: E402
from vsg_qt.manual_selection_dialog import ui as dialog_ui  # noqa: E402
from vsg_qt.subtitle_editor.events_table import EventsTable  # noqa: E402
from vsg_qt.subtitle_editor.state import EditorState  # noqa: E402
from vsg_qt.subtitle_editor.tabs.filtering_tab import FilteringTab  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "edit_track"
MEDIA = WORK / "media"
# ours first, as the native app runs its own programs
os.environ["PATH"] = str(ROOT / "dist" / "debug") + os.pathsep + os.environ["PATH"]
APP = QApplication.instance() or QApplication([])
RNG = random.Random(20261202)


class Boxes:
    """The message boxes the window shows, written down instead."""

    def __init__(self) -> None:
        self.shown: list[dict] = []

    def _show(self, kind: str):
        def show(parent, title, text, *args):
            self.shown.append({"kind": kind, "title": title, "text": text})
        return show

    def __getattr__(self, name: str):
        if name in ("information", "warning", "critical"):
            return self._show(name)
        raise AttributeError(name)


def launch(track_data: dict, ocr_ticked: bool, track_info: dict, real_files: bool) -> dict:
    """_launch_style_editor as the window runs it, on a row. With real_files the track is taken out for real."""
    boxes = Boxes()
    log: list[str] = []
    out: dict = {"outcome": None}
    config = types.SimpleNamespace(settings=AppSettings(), get_style_editor_temp_dir=lambda: WORK / "style_editor")
    window = types.SimpleNamespace(config=config, log_callback=log.append, track_info=track_info)

    def ocr_first(widget):
        out["outcome"] = "ocr"
        return None

    def open_editor(**given):
        out["outcome"] = "editor"
        out["editor"] = given

    def taken_out(widget):
        out["asked"] = {"file": widget.track_data.get("original_path"), "track": None if widget.track_data.get("source") == "External" else widget.track_data.get("id")}
        if real_files:
            return ManualSelectionDialog._ensure_editable_subtitle_path(window, widget)
        return "/made/up.ass"

    window._prepare_ocr_preview_with_progress = ocr_first
    window._launch_subtitle_editor_dialog = open_editor
    window._ensure_editable_subtitle_path = taken_out
    widget = types.SimpleNamespace(track_data=dict(track_data), cb_ocr=types.SimpleNamespace(isChecked=lambda: ocr_ticked))
    kept_boxes, kept_fonts = dialog_ui.QMessageBox, dialog_ui.extract_attachments
    dialog_ui.QMessageBox = boxes
    if not real_files:
        dialog_ui.extract_attachments = lambda *args: []
    try:
        ManualSelectionDialog._launch_style_editor(window, widget)
    finally:
        dialog_ui.QMessageBox, dialog_ui.extract_attachments = kept_boxes, kept_fonts
    if out["outcome"] is None:
        out["outcome"] = "message"
    out["boxes"] = boxes.shown
    out["log"] = log
    return out


# ---- requests: what the button does with a row ----

SUBTITLE_CODECS = ["S_TEXT/ASS", "S_TEXT/SSA", "S_TEXT/UTF8", "S_TEXT/WEBVTT", "S_HDMV/PGS", "S_VOBSUB", "S_HDMV/TEXTST", "s_vobsub", "S_DVBSUB", "S_KATE", ""]


def request_cases() -> list[dict]:
    info = {
        "Source 1": [{"original_path": "/shows/one/Show - 01.mkv", "id": 0, "type": "video"}],
        "Source 2": [{"original_path": "/shows/two/Show - 01.mkv", "id": 0, "type": "audio"}],
        "Source 3": [{"original_path": "/shows/three/Show - 01.mks", "id": 0, "type": "subtitles"}],
    }
    out = []
    for source in ("Source 1", "Source 2", "Source 3", "External"):
        for codec in SUBTITLE_CODECS:
            for ticked in (False, True):
                for generated in (False, True):
                    if generated and (source == "External" or codec not in ("S_TEXT/ASS", "S_TEXT/SSA")):
                        continue
                    path = "/outside/My Subs.ass" if source == "External" else info[source][0]["original_path"]
                    row = {"source": source, "original_path": path, "id": 0 if source == "External" else 3, "type": "subtitles", "codec_id": codec,
                           "perform_ocr": ticked}
                    if generated:
                        row.update(is_generated=True, source_track_id=3, needs_configuration=True)
                    done = launch(row, ticked, info, real_files=False)
                    case = {"row": row, "sources": {name: tracks[0]["original_path"] for name, tracks in info.items()}, "outcome": done["outcome"]}
                    if done["outcome"] == "editor":
                        case["file"], case["track"], case["video"] = done["asked"]["file"], done["asked"]["track"], done["editor"]["video_path"]
                    elif done["outcome"] == "message":
                        case["message"] = done["boxes"][0]
                    out.append(case)
    return out


# ---- what the editor shows of a file ----

def view_of(path: str) -> dict:
    """The editor's state loaded from a file, and what its table and its tabs show of it."""
    state = EditorState()
    if not state.load_subtitle(Path(path), None):
        return {"loaded": False}
    table = EventsTable()
    table.set_state(state)
    table.refresh()
    tab = FilteringTab()
    tab.set_state(state)
    cells = table._table
    rows = []
    for r in range(cells.rowCount()):
        cps = cells.item(r, EventsTable.COL_CPS)
        rows.append({
            "cells": [cells.item(r, c).text() for c in range(cells.columnCount())],
            "cps_color": list(cps.background().color().getRgb()[:3]),
            "cps_tip": cps.toolTip(),
            "grey": cells.item(r, 0).foreground().color().getRgb()[:3] == (128, 128, 128),
            "start_ms": state.events[r].start_ms,
            "end_ms": state.events[r].end_ms,
        })
    styles = []
    for name in state.style_names:
        style = state.styles[name]
        colours = {}
        for key, value in (("primary", style.primary_color), ("secondary", style.secondary_color), ("outline", style.outline_color), ("back", style.back_color)):
            try:
                colours[key] = ass_color_to_qt(value)
            except ValueError:
                colours[key] = None  # the Styles tab stops with an error when such a style is picked
        styles.append({"name": name, "label": tab._style_checkboxes[name].text(), "values": style.to_dict(), "qt": colours})
    # the script as the editor writes it for its preview once anything is changed
    try:
        state.save_preview()
        preview = state.preview_path.read_bytes().decode("utf-8")
    except Exception as error:  # noqa: BLE001 (a file the editor cannot write: .vtt)
        preview = None
        print(f"  (no preview for {Path(path).name}: {error})")
    state.cleanup()
    table.deleteLater()
    tab.deleteLater()
    return {"loaded": True, "rows": rows, "styles": styles, "script": preview}


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def ready_cases() -> list[dict]:
    edit_media.build(MEDIA, ROOT / "dist" / "debug" / "ffmpeg")
    rows = []
    for mkv, tracks in (("subs.mkv", edit_media.SUBS_TRACKS), ("plain.mkv", [(1, "plain.srt")]), ("subs_only.mks", [(0, "full.ass")])):
        for track_id, was in tracks:
            codec = {"ass": "S_TEXT/ASS", "ssa": "S_TEXT/SSA", "srt": "S_TEXT/UTF8", "vtt": "S_TEXT/WEBVTT"}[was.rsplit(".", 1)[1]]
            rows.append((f"{mkv} track {track_id} ({was})", {"source": "Source 2", "original_path": str(MEDIA / mkv), "id": track_id, "type": "subtitles",
                                                           "codec_id": codec}))
    for name, _, _ in edit_media.EXTERNAL:
        rows.append((name, {"source": "External", "original_path": str(MEDIA / name), "id": 0, "type": "subtitles", "codec_id": "S_TEXT/ASS"}))
    info = {"Source 1": [{"original_path": str(MEDIA / "plain.mkv")}], "Source 2": [{"original_path": "(the row's own file)"}]}
    out = []
    for name, row in rows:
        info["Source 2"] = [{"original_path": row["original_path"]}]
        shutil.rmtree(WORK / "style_editor", ignore_errors=True)
        done = launch(row, False, info, real_files=True)
        case = {"name": name, "file": row["original_path"], "track": None if row["source"] == "External" else row["id"], "outcome": done["outcome"],
                "log": [line for line in done["log"] if line.startswith(("[INFO] Extracted", "[WARN]", "[WARNING]", "[ERROR]"))]}
        if done["outcome"] == "editor":
            given = done["editor"]
            edit_file = Path(given["subtitle_path"])
            fonts = sorted(Path(given["fonts_dir"]).iterdir()) if given["fonts_dir"] else []
            case.update(edit_name=edit_file.name, edit_sha256=digest(edit_file), edit_text=edit_file.read_bytes().decode("utf-8"),
                        fonts=[{"name": font.name, "sha256": digest(font)} for font in fonts], video=given["video_path"], view=view_of(str(edit_file)))
        else:
            case["message"] = done["boxes"][0] if done["boxes"] else None
        out.append(case)
        shown = case.get("view", {})
        print(f"  {name}: {done['outcome']}" + (f", {len(shown.get('rows', []))} lines, {len(shown.get('styles', []))} styles, {len(case['fonts'])} fonts"
                                                if shown.get("loaded") else ", not loaded" if done["outcome"] == "editor" else ""))
    return out


# ---- views: made-up files ----

STYLE_NAMES = ["Default", "Signs", "Alt", "Top", "OP", "ED", "Note", "Title Card", "日本語", "Sign-2", "default", " Padded "]
FONTS = ["Arial", "Open Sans", "Times New Roman", "Noto Sans CJK JP", ""]
WORDS = ["Hello", "there", "a", "sign", "日本語", "ですね", "naïve", "…", "word", "1,234", "it's", "—", "🙂", "ok"]
TAGS = ["{\\i1}", "{\\i0}", "{\\pos(320,240)}", "{\\an8}", "{\\fad(100,200)}", "{\\k30}", "{\\c&H0000FF&}", "{\\b1\\fs40}", "{}", "{note to self}",
        "{\\move(0,0,100,100)}", "{\\blur2}", "{\\p1}m 0 0 l 10 0 10 10{\\p0}"]
BREAKS = ["\\N", "\\n", "\\h", " ", " ", " ", " ", "　", "  "]
DURATIONS_CS = [0, 1, 5, 20, 50, 100, 150, 200, 250, 300, 333, 400, 1000, -50]


def ass_time(cs: int) -> str:
    cs = max(cs, 0)
    return f"{cs // 360000}:{cs // 6000 % 60:02d}:{cs // 100 % 60:02d}.{cs % 100:02d}"


def colour(rng: random.Random) -> str:
    kind = rng.random()
    if kind < 0.7:
        return f"&H{rng.getrandbits(32):08X}"
    if kind < 0.8:
        return f"&H{rng.getrandbits(24):06X}"
    if kind < 0.9:
        return f"&h{rng.getrandbits(32):08x}"
    return rng.choice(["&H0", "&HFF", "&H00FFFFFF&", "16777215", "&H123", "H00FFFFFF"])


def number(rng: random.Random, values: list) -> str:
    value = rng.choice(values)
    return str(value)


def text_of(rng: random.Random) -> str:
    parts = []
    for _ in range(rng.choice([0, 1, 1, 2, 3, 4, 6, 9])):
        kind = rng.random()
        parts.append(rng.choice(TAGS) if kind < 0.25 else rng.choice(BREAKS) if kind < 0.45 else rng.choice(WORDS))
    text = "".join(part if part in BREAKS or part.startswith("{") else part + " " for part in parts)
    if rng.random() < 0.15:
        text = rng.choice(["  ", "\t", "　"]) + text
    if rng.random() < 0.1:
        text += rng.choice(["{", "}", "{\\i1", "\\N"])
    return text


def random_ass(rng: random.Random) -> str:
    names = rng.sample(STYLE_NAMES, rng.choice([1, 1, 2, 3, 4, 5]))
    if rng.random() < 0.1:
        names.append(names[0])  # the same name twice
    lines = ["[Script Info]", "ScriptType: v4.00+"]
    if rng.random() < 0.8:
        lines += [f"PlayResX: {rng.choice([640, 1280, 1920])}", f"PlayResY: {rng.choice([480, 720, 1080])}"]
    lines += ["", "[V4+ Styles]",
              "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, "
              "ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding"]
    for name in names:
        lines.append("Style: " + ",".join([
            name, "A Font, With A Comma?" if rng.random() < 0.03 else rng.choice(FONTS), number(rng, [20, 36, 48, 52.5, 72.25, 0, 100]), colour(rng), colour(rng), colour(rng), colour(rng),
            number(rng, [-1, 0, 1]), number(rng, [-1, 0]), number(rng, [-1, 0]), number(rng, [-1, 0]), number(rng, [100, 95.5, 120]),
            number(rng, [100, 80]), number(rng, [0, 1.5, -2]), number(rng, [0, 15, -3.5]), number(rng, [1, 3]), number(rng, [0, 2, 2.4, 3.75]),
            number(rng, [0, 1, 1.5]), number(rng, [1, 2, 5, 8, 9]), number(rng, [0, 10, 135]), number(rng, [0, 10, 60]), number(rng, [0, 10, 45]),
            number(rng, [0, 1, 128])]))
    lines += ["", "[Events]", "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text"]
    for _ in range(rng.choice([0, 1, 3, 6, 12, 20])):
        start = rng.choice([0, rng.randrange(0, 6000), rng.randrange(0, 600000), rng.randrange(360000, 720000)])
        end = start + rng.choice(DURATIONS_CS)
        style = rng.choice(names) if rng.random() < 0.9 else rng.choice(["Ghost", "*Default", ""])
        lines.append(f"{'Comment' if rng.random() < 0.15 else 'Dialogue'}: {rng.choice([0, 0, 0, 1, 5, 12])},{ass_time(start)},{ass_time(end)},{style},"
                     f"{rng.choice(['', '', 'A', 'Bob Smith', '字'])},0,0,0,{rng.choice(['', '', 'karaoke', 'Banner;5'])},{text_of(rng)}")
    return "\n".join(lines) + "\n"


def cps_ass() -> str:
    """Lines whose characters per second fall on an exact half, and on the borders between the colours."""
    lines = [edit_media.FULL_ASS.split("[Events]")[0] + "[Events]", "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text"]
    cs = 0
    for chars, length in [(1, 200), (3, 200), (5, 200), (7, 200), (29, 200), (31, 200), (39, 200), (41, 200), (49, 200), (51, 200), (15, 100), (20, 100),
                          (25, 100), (14, 100), (19, 100), (24, 100), (1, 300), (2, 300), (10, 300), (1, 1), (0, 100), (5, 0), (7, 3), (250, 1), (44, 7),
                          (45, 300), (59, 400), (61, 400), (149, 1000), (151, 1000)]:
        lines.append(f"Dialogue: 0,{ass_time(cs)},{ass_time(cs + length)},Default,,0,0,0,,{'x' * chars}")
        cs += 500
    return "\n".join(lines) + "\n"


def random_srt(rng: random.Random) -> str:
    blocks = []
    at = rng.randrange(0, 5000)
    for index in range(rng.choice([1, 2, 5, 9])):
        length = rng.choice([0, 1, 9, 10, 499, 500, 1001, 2345, 4000])
        rows = [rng.choice(["<i>", "<b>", "", "", ""]) + " ".join(rng.choice(WORDS) for _ in range(rng.choice([1, 2, 5]))) for _ in range(rng.choice([1, 1, 2, 3]))]

        def stamp(ms: int) -> str:
            return f"{ms // 3600000:02d}:{ms // 60000 % 60:02d}:{ms // 1000 % 60:02d},{ms % 1000:03d}"
        blocks.append(f"{index + rng.choice([1, 1, 1, 5])}\n{stamp(at)} --> {stamp(at + length)}\n" + "\n".join(rows) + "\n")
        at += length + rng.choice([0, 1, 37, 999, 3600000])
    return "\n".join(blocks)


def view_cases() -> list[dict]:
    folder = WORK / "views"
    folder.mkdir(parents=True, exist_ok=True)
    files = [("cps.ass", cps_ass())]
    files += [(f"random_{n}.ass", random_ass(RNG)) for n in range(60)]
    out = []
    for name, text in files:
        path = folder / name
        path.write_bytes(text.encode("utf-8"))
        out.append({"name": name, "text": text, "view": view_of(str(path))})
    # SubRip files: made into ASS first, as the set-up window does before the editor opens
    from vsg_core.subtitles.data import SubtitleData
    for n in range(20):
        text = random_srt(RNG)
        path = folder / f"random_{n}.srt"
        path.write_bytes(text.encode("utf-8"))
        made = path.with_suffix(".ass")
        SubtitleData.from_file(str(path)).save_ass(made)
        out.append({"name": path.name, "text": text, "view": view_of(str(made))})
    return out


def main() -> None:
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    data = {"requests": request_cases(), "ready": ready_cases(), "views": view_cases()}
    out = ROOT / "tests" / "data" / "edit_track.json"
    out.write_text(json.dumps(data, ensure_ascii=False, indent=1).replace(str(MEDIA), "{MEDIA}") + "\n", encoding="utf-8")
    outcomes: dict[str, int] = {}
    for case in data["requests"]:
        outcomes[case["outcome"]] = outcomes.get(case["outcome"], 0) + 1
    lines = sum(len(case["view"].get("rows", [])) for case in data["views"])
    print(f"{out}: {len(data['requests'])} requests {outcomes}, {len(data['ready'])} tracks made ready, {len(data['views'])} files shown ({lines} lines)")


if __name__ == "__main__":
    main()
