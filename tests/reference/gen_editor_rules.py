"""Reference for the style editor's rules without its window
(src/subtitles/editor.h: the editor's document; src/jobs/setup.h: what OK
puts on a row, copy and paste of style edits, the queue's checks). The
Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_editor_rules.py

Writes tests/data/editor_rules.json.

  forms     what the Styles tab's controls hold for a style (StylesTab, the
            real widget: a style picked, the controls read)
  sessions  the editor's state (EditorState) with its real Styles tab and
            Filtering tab, steps done to them as a user does them: a
            control set, Reset, replacements applied (the editor window's
            _apply_font_replacements), a style ticked, a line forced in or
            out. After every step: the style changes, the filter, the lines
            that are kept. A session may open with the records of an
            earlier one.
  reopened  the Python editor opened a second time on the file it saved
            over at the first OK, as the set-up window does it: what it
            hands back (see "python_defects" in the test).
  rows      what the set-up window puts on a row when the editor is closed
            with OK (_launch_subtitle_editor_dialog, with an editor that
            hands back given records)
  pastes    "Copy Style Edits" and "Paste Style Edits" of the set-up
            window (_copy_style_edits, _paste_style_edits) between rows,
            the target's styles read from a real file
  checks    the queue's checks of a configured job (JobQueueLogic.
            _validate_style_edits, _validate_generated_tracks), with the
            styles of each track given instead of taken out of a file; and
            on made files (edit_media.py) for real
"""

import copy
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

from PySide6.QtCore import Qt  # noqa: E402
from PySide6.QtWidgets import QApplication, QDialog  # noqa: E402

import edit_media  # noqa: E402
import vsg_core.extraction.tracks as tracks_module  # noqa: E402
from vsg_core.io.runner import CommandRunner  # noqa: E402
from vsg_core.job_layouts import JobLayoutManager  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.subtitles.data import SubtitleData  # noqa: E402
from vsg_qt.job_queue_dialog.logic import JobQueueLogic  # noqa: E402
from vsg_qt.manual_selection_dialog import ManualSelectionDialog  # noqa: E402
from vsg_qt.manual_selection_dialog import ui as dialog_ui  # noqa: E402
from vsg_qt.subtitle_editor.editor_window import SubtitleEditorWindow  # noqa: E402
from vsg_qt.subtitle_editor.state import EditorState  # noqa: E402
from vsg_qt.subtitle_editor.tabs.filtering_tab import FilteringTab  # noqa: E402
from vsg_qt.subtitle_editor.tabs.styles_tab import StylesTab  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "editor_rules"
MEDIA = WORK / "media"
os.environ["PATH"] = str(ROOT / "dist" / "debug") + os.pathsep + os.environ["PATH"]
APP = QApplication.instance() or QApplication([])
RNG = random.Random(20261203)

HEAD = """[Script Info]
ScriptType: v4.00+
PlayResX: 1280
PlayResY: 720

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
"""
EVENTS = """
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
"""

# Styles whose values the tab's controls cannot hold as they are: sizes outside 1 to 500 and with more than two
# decimals (exact halves among them), borders outside 0 to 20, margins below 0 and above 9999, switches that are
# neither -1 nor 0, colours written short, in small letters, with a closing "&", as a decimal number.
ODD_STYLES = """Style: Plain,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
Style: Small,Arial,0,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,1,1,1,1,100,100,0,0,1,0,0,2,0,0,0,1
Style: Huge,Arial,600,&HFFFFFF,&HFF,&H0,&H123456,-1,-1,-1,-1,100,100,0,0,1,25,20.5,2,12000,9999,10000,1
Style: Halves,Open Sans,52.125,&h00ffffff,&h000000ff,&h00000000,&h00000000,2,-2,0,0,100,100,0,0,1,2.375,0.625,2,-5,-1,10,1
Style: Fine,Open Sans,52.134999,&H00FFFFFF&,&H000000FF&,&H00000000&,&H00000000&,0,0,0,0,100,100,0,0,1,1.005,19.999,2,10,10,10,1
Style: Third,A Font,33.335,16777215,255,0,0,0,0,0,0,100,100,0,0,1,2.675,0.125,2,10,10,10,1
Style: Half,A Font,0.5,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0.005,0.015,2,10,10,10,1
Style: Odd Colour,Arial,48,&HGG000000,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
"""
LINES = """Dialogue: 0,0:00:01.00,0:00:02.00,Plain,,0,0,0,,one
Dialogue: 0,0:00:02.00,0:00:03.00,Small,,0,0,0,,two
Comment: 0,0:00:02.50,0:00:02.90,Plain,,0,0,0,,a comment
Dialogue: 0,0:00:03.00,0:00:04.00,Huge,,0,0,0,,{\\pos(1,2)}three
Dialogue: 0,0:00:04.00,0:00:05.00,Plain,,0,0,0,,four
Dialogue: 0,0:00:05.00,0:00:06.00,Ghost,,0,0,0,,a style the file has not
Dialogue: 0,0:00:06.00,0:00:07.00,Halves,,0,0,0,,six
"""
ODD_ASS = HEAD + ODD_STYLES + EVENTS + LINES


def ass_time(cs: int) -> str:
    cs = max(cs, 0)
    return f"{cs // 360000}:{cs // 6000 % 60:02d}:{cs // 100 % 60:02d}.{cs % 100:02d}"


def write(name: str, text: str) -> Path:
    path = WORK / "files" / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))
    return path


class Editor:
    """The editor's state with its Styles tab and its Filtering tab, as the window joins them."""

    def __init__(self, path: Path, style_patch: dict | None = None, filter_config: dict | None = None, replacements: dict | None = None) -> None:
        self.state = EditorState(existing_style_patch=copy.deepcopy(style_patch) if style_patch else None,
                                 existing_filter_config=copy.deepcopy(filter_config) if filter_config else None)
        assert self.state.load_subtitle(path, None), path
        self.styles = StylesTab()
        self.styles.set_state(self.state)
        self.filtering = FilteringTab()
        self.filtering.set_state(self.state)
        self.replacements = copy.deepcopy(replacements) if replacements else {}

    def form(self, style: str) -> dict | None:
        """The controls after the style is picked; nothing when the tab stops with an error."""
        try:
            self.styles._style_selector.setCurrentText(style)
            self.styles._on_style_selected(style)
        except ValueError:
            return None
        return self.styles._get_ui_attrs()

    def do(self, step: dict) -> None:
        (kind, value), = step.items()
        tab = self.styles
        if kind == "style":
            name, controls = value
            if self.form(name) is None:
                return
            for key, new in controls.items():
                widget = tab._style_widgets[key]
                if key == "fontname":
                    widget.setText(new)
                    widget.editingFinished.emit()  # typed, and Enter
                elif key.endswith("color"):
                    tab._set_color_button(widget, new)  # the colour window, closed with OK
                    tab._update_style()
                elif key in ("bold", "italic", "underline", "strikeout"):
                    widget.setChecked(new)
                else:
                    widget.setValue(new)
        elif kind == "reset":
            if self.form(value) is not None:
                tab._reset_current_style()
        elif kind == "fonts":
            # the Fonts tab's "Apply Replacements" (value: what it made of its lists) or "Clear All" (none)
            self.replacements = {r["style"]: {k: r[k] for k in ("original_font", "new_font_name", "font_file_path")} for r in value}
            self.state.set_font_replacements(self.replacements)
            window = types.SimpleNamespace(_state=self.state, _tab_panel=types.SimpleNamespace(
                get_fonts_tab=lambda: types.SimpleNamespace(get_replacements=lambda: self.replacements)))
            SubtitleEditorWindow._apply_font_replacements(window)
        elif kind == "filter-mode":
            (self.filtering._include_radio if value == "include" else self.filtering._exclude_radio).setChecked(True)
        elif kind == "filter-styles":
            for name, box in self.filtering._style_checkboxes.items():
                box.setChecked(name in value)
        elif kind == "force-include":
            self.state.force_include_event(value)
        elif kind == "force-exclude":
            self.state.force_exclude_event(value)
        elif kind == "clear-forced":
            self.state.clear_forced_event(value)
        elif kind == "resample":
            # the Styles tab's "Resample...", its window closed with OK on this size
            self.state.subtitle_data.apply_rescale((value[0], value[1]))
            self.state.mark_modified()
            self.state.save_preview()
            tab._populate_styles()
        elif kind == "strip-tags":
            # "Strip Tags" with these lines selected (nothing in the Python window selects lines for it: see the plan)
            self.state.set_selection(list(value))
            tab._strip_tags_from_selected()
        elif kind == "line-style":
            # a line's "Change style...", its window closed with OK on this style
            self.state.update_event_style(value[0], value[1])
            self.state.save_preview()
        else:
            raise ValueError(kind)

    def script(self) -> str:
        """The track as the editor has it now: the file its preview is drawn from."""
        self.state.save_preview()
        return Path(self.state._preview_path).read_bytes().decode("utf-8")  # (as it is written: its line ends too)

    def records(self) -> dict:
        """What the window hands back at OK, and which lines the filter keeps."""
        config = self.filtering.get_filter_config()
        return {"style_patch": self.state.generate_style_patch(), "font_replacements": copy.deepcopy(self.replacements),
                "filter_config": {"filter_mode": config["filter_mode"], "filter_styles": sorted(config["filter_styles"]),
                                  "forced_include": sorted(config["forced_include"]), "forced_exclude": sorted(config["forced_exclude"])},
                "kept": sorted(self.state.get_filtered_event_indices()),
                "fontnames": {name: style.fontname for name, style in self.state.styles.items()}}

    def close(self, save: bool = False) -> None:
        if save:
            self.state.save_to_original()
        self.state.cleanup()
        self.styles.deleteLater()
        self.filtering.deleteLater()


# ---- forms ----

def form_cases() -> list[dict]:
    out = []
    for name, text in (("odd.ass", ODD_ASS), ("full.ass", edit_media.FULL_ASS), ("old.ssa", edit_media.OLD_SSA)):
        editor = Editor(write(name, text))
        out.append({"name": name, "text": text, "forms": [{"style": style, "form": editor.form(style)} for style in editor.state.style_names]})
        editor.close()
    return out


# ---- sessions ----

FONT = {"original_font": "Arial", "new_font_name": "Comic Neue", "font_file_path": "/fonts/ComicNeue-Regular.ttf"}
SESSIONS = [
    ("one control of each kind", ODD_ASS, None, [
        {"style": ["Plain", {"fontsize": 60}]}, {"style": ["Plain", {"bold": True}]}, {"style": ["Plain", {"primarycolor": "#ff102030"}]},
        {"style": ["Plain", {"fontname": "Noto Sans"}]}, {"style": ["Plain", {"outline": 3.5, "shadow": 0}]}, {"style": ["Plain", {"marginl": 25, "marginv": 0}]},
        {"style": ["Plain", {"italic": True, "underline": True, "strikeout": True}]}, {"style": ["Plain", {"backcolor": "#00000000", "outlinecolor": "#80FFFFFF"}]},
        {"style": ["Plain", {"secondarycolor": "#FFFF0000"}]}]),
    ("a control set to what it holds changes nothing", ODD_ASS, None, [
        {"style": ["Huge", {"fontsize": 500}]}, {"style": ["Huge", {"bold": True}]}, {"style": ["Small", {"marginl": 0}]}, {"style": ["Halves", {"outline": 2.38}]}]),
    ("one change writes every control's value", ODD_ASS, None, [
        {"style": ["Huge", {"italic": False}]}, {"style": ["Small", {"shadow": 1}]}, {"style": ["Halves", {"marginv": 11}]}, {"style": ["Fine", {"bold": True}]},
        {"style": ["Third", {"underline": True}]}, {"style": ["Half", {"strikeout": True}]}]),
    ("a name typed again writes every control's value", ODD_ASS, None, [{"style": ["Halves", {"fontname": "Open Sans"}]}, {"style": ["Huge", {"fontname": "Arial"}]}]),
    ("a colour picked again writes every control's value", ODD_ASS, None, [{"style": ["Third", {"primarycolor": "#FFFFFFFF"}]}]),
    ("values outside what a control holds", ODD_ASS, None, [
        {"style": ["Plain", {"fontsize": 0}]}, {"style": ["Plain", {"fontsize": 1000}]}, {"style": ["Plain", {"fontsize": 48.125}]}, {"style": ["Plain", {"fontsize": 48.375}]},
        {"style": ["Plain", {"fontsize": 48.1249}]}, {"style": ["Plain", {"outline": 21}]}, {"style": ["Plain", {"outline": -1}]}, {"style": ["Plain", {"shadow": 0.005}]},
        {"style": ["Plain", {"shadow": 0.015}]}, {"style": ["Plain", {"marginr": 10000}]}, {"style": ["Plain", {"marginr": -3}]}]),
    ("back to what the file has", ODD_ASS, None, [{"style": ["Plain", {"fontsize": 60}]}, {"style": ["Plain", {"fontsize": 48}]}, {"style": ["Plain", {"bold": True}]},
                                              {"style": ["Plain", {"bold": False}]}]),
    ("Reset", ODD_ASS, None, [{"style": ["Plain", {"fontsize": 60, "bold": True}]}, {"style": ["Huge", {"italic": False}]}, {"reset": "Plain"}, {"reset": "Small"},
                              {"reset": "Huge"}, {"style": ["Plain", {"fontsize": 61}]}]),
    ("a style whose colour is no number", ODD_ASS, None, [{"style": ["Odd Colour", {"fontsize": 60}]}, {"reset": "Odd Colour"}, {"style": ["Plain", {"fontsize": 60}]}]),
    ("font replacements", ODD_ASS, None, [
        {"fonts": [dict(FONT, style="Plain")]}, {"fonts": [dict(FONT, style="Plain"), dict(FONT, style="Halves", original_font="Open Sans", new_font_name="Lato")]},
        {"style": ["Small", {"fontname": "Typed Font"}]}, {"fonts": [dict(FONT, style="Halves", original_font="Open Sans", new_font_name="Lato")]},
        {"fonts": [dict(FONT, style="Plain", new_font_name="")]}, {"fonts": [dict(FONT, style="Ghost"), dict(FONT, style="Huge", font_file_path=None)]}, {"fonts": []}]),
    ("the filter", ODD_ASS, None, [
        {"filter-styles": ["Plain"]}, {"filter-mode": "include"}, {"filter-styles": ["Plain", "Small", "Ghost"]}, {"force-include": 3}, {"force-exclude": 0},
        {"force-exclude": 3}, {"force-include": 0}, {"clear-forced": 3}, {"clear-forced": 5}, {"force-include": 99}, {"force-exclude": -1}, {"force-include": 2},
        {"force-exclude": 2}, {"filter-mode": "exclude"}, {"filter-styles": []}]),
    ("opened with records", ODD_ASS, {"style_patch": {"Plain": {"fontsize": 60.0, "bold": -1}, "Gone": {"fontsize": 10.0}, "Small": {"no_such_value": 1, "italic": 0}},
                                      "filter_config": {"filter_mode": "include", "filter_styles": ["Small", "Gone"], "forced_include": [4], "forced_exclude": [1, 77]},
                                      "font_replacements": {"Plain": dict(FONT)}},
     [{"style": ["Plain", {"italic": True}]}, {"reset": "Plain"}, {"filter-styles": ["Small"]}, {"fonts": []}]),
    ("opened with a filter in its older names", ODD_ASS, {"filter_config": {"mode": "include", "styles": ["Huge"]}}, [{"force-exclude": 3}]),
    ("opened with a filter for a style the track has not", ODD_ASS, {"filter_config": {"filter_mode": "include", "filter_styles": ["Gone"]}},
     [{"filter-styles": []}, {"force-include": 1}, {"filter-styles": ["Plain"]}, {"filter-styles": []}]),
    ("opened with an empty filter", ODD_ASS, {"filter_config": {"filter_mode": "", "filter_styles": []}}, [{"filter-styles": ["Plain"]}]),
    ("an old script", edit_media.OLD_SSA, None, [{"style": ["Top", {"fontsize": 20}]}, {"filter-styles": ["Top"]}, {"reset": "Top"}]),
]


def random_steps(rng: random.Random, styles: list[str], lines: int) -> list[dict]:
    steps = []
    for _ in range(rng.randrange(3, 12)):
        kind = rng.random()
        style = rng.choice(styles)
        if kind < 0.45:
            controls = {}
            for key in rng.sample(["fontsize", "outline", "shadow", "marginl", "marginr", "marginv", "bold", "italic", "underline", "strikeout", "fontname",
                                   "primarycolor", "secondarycolor", "outlinecolor", "backcolor"], rng.choice([1, 1, 2, 3])):
                if key == "fontsize":
                    controls[key] = rng.choice([0.5, 1, 20, 48, 48.125, 52.5, 52.13, 99.995, 500, 501])
                elif key in ("outline", "shadow"):
                    controls[key] = rng.choice([0, 0.5, 1.005, 2, 2.375, 19.999, 20, 25])
                elif key.startswith("margin"):
                    controls[key] = rng.choice([0, 10, 60, 9999, 10000, -1])
                elif key == "fontname":
                    controls[key] = rng.choice(["Arial", "Open Sans", "Noto Sans CJK JP", ""])
                elif key.endswith("color"):
                    controls[key] = rng.choice(["#FFFFFFFF", "#ff000000", "#80123456", "#00FFFFFF", "#ABCDEF"])
                else:
                    controls[key] = rng.random() < 0.5
            steps.append({"style": [style, controls]})
        elif kind < 0.55:
            steps.append({"reset": style})
        elif kind < 0.65:
            steps.append({"fonts": [dict(FONT, style=name, new_font_name=rng.choice(["Lato", "Comic Neue"])) for name in rng.sample(styles, rng.randrange(0, 3))]})
        elif kind < 0.75:
            steps.append({"filter-styles": rng.sample(styles, rng.randrange(0, len(styles)))})
        elif kind < 0.8:
            steps.append({"filter-mode": rng.choice(["include", "exclude"])})
        else:
            steps.append({rng.choice(["force-include", "force-exclude", "clear-forced"]): rng.randrange(-1, lines + 1)})
    return steps


def session_cases() -> list[dict]:
    good = ["Plain", "Small", "Huge", "Halves", "Fine", "Third", "Half"]
    sessions = list(SESSIONS) + [(f"random {n}", ODD_ASS, None, random_steps(RNG, good, 7)) for n in range(40)]
    out = []
    for number, (name, text, opened_with, steps) in enumerate(sessions):
        opened_with = opened_with or {}
        path = write(f"session_{number}.ass", text) if "[V4 Styles]" not in text else write(f"session_{number}.ssa", text)
        editor = Editor(path, opened_with.get("style_patch"), opened_with.get("filter_config"), opened_with.get("font_replacements"))
        case = {"name": name, "file": path.name, "text": text, "opened_with": opened_with, "opened": editor.records(), "steps": []}
        for step in steps:
            editor.do(step)
            case["steps"].append({"step": step, "after": editor.records()})
        editor.close()
        out.append(case)
    return out


def reopened_cases() -> list[dict]:
    """The file the editor saved over, opened again with the row's records, as the set-up window does it."""
    out = []
    for name, first, second in (("nothing changed the second time", [{"style": ["Plain", {"fontsize": 60}]}], []),
                                ("another change the second time", [{"style": ["Plain", {"fontsize": 60}]}], [{"style": ["Plain", {"bold": True}]}])):
        path = write(f"reopened_{len(out)}.ass", ODD_ASS)
        editor = Editor(path)
        for step in first:
            editor.do(step)
        after_first = editor.records()["style_patch"]
        editor.close(save=True)
        editor = Editor(path, after_first)
        for step in second:
            editor.do(step)
        after_second = editor.records()["style_patch"]
        editor.close()
        out.append({"name": name, "text": ODD_ASS, "first": first, "second": second, "after_first": after_first, "python_after_second": after_second})
    return out


# ---- rows: what OK puts on a row ----

PATCH = {"Default": {"fontsize": 60.0}}
REPLACED = {"Default": dict(FONT)}
FILTER = {"filter_mode": "include", "filter_styles": ["Signs"], "forced_include": [], "forced_exclude": [2]}
EMPTY_FILTER = {"filter_mode": "exclude", "filter_styles": [], "forced_include": [], "forced_exclude": []}


def row_cases() -> list[dict]:
    out = []
    befores = [{}, {"style_patch": {"Old": {"bold": -1}}, "font_replacements": {"Old": dict(FONT)}, "filter_config": dict(FILTER)},
               {"is_generated": True, "needs_configuration": True}, {"is_generated": True, "needs_configuration": True, "filter_config": dict(FILTER)}]
    for before in befores:
        for accepted in (True, False):
            for patch in ({}, PATCH):
                for replaced in ({}, REPLACED):
                    for filter_config in (EMPTY_FILTER, FILTER, {}):
                        track = dict({"source": "Source 1", "id": 2, "type": "subtitles", "codec_id": "S_TEXT/ASS"}, **copy.deepcopy(before))

                        class Fake:
                            def __init__(self, **given):
                                pass

                            def exec(self):
                                return QDialog.DialogCode.Accepted if accepted else QDialog.DialogCode.Rejected

                            def get_style_patch(self):
                                return copy.deepcopy(patch)

                            def get_font_replacements(self):
                                return copy.deepcopy(replaced)

                            def get_filter_config(self):
                                return copy.deepcopy(filter_config)

                        widget = types.SimpleNamespace(track_data=track, logic=types.SimpleNamespace(refresh_badges=lambda: None, refresh_summary=lambda: None))
                        window = types.SimpleNamespace(log_callback=lambda message: None, config=types.SimpleNamespace(
                            settings=types.SimpleNamespace(temp_root=str(WORK)), get_fonts_dir=lambda: WORK / "fonts"))
                        kept = dialog_ui.SubtitleEditorWindow
                        dialog_ui.SubtitleEditorWindow = Fake
                        try:
                            ManualSelectionDialog._launch_subtitle_editor_dialog(window, widget=widget, subtitle_path="/x.ass", video_path="/x.mkv", fonts_dir=None,
                                                                                 existing_font_replacements=None)
                        finally:
                            dialog_ui.SubtitleEditorWindow = kept
                        out.append({"before": before, "accepted": accepted, "style_patch": patch, "font_replacements": replaced, "filter_config": filter_config,
                                    "after": {key: track.get(key) for key in ("style_patch", "font_replacements", "filter_config", "needs_configuration", "is_generated")
                                              if key in track}})
    return out


# ---- pastes ----

class Label:
    def __init__(self) -> None:
        self.text = None

    def setText(self, text: str) -> None:  # noqa: N802 (Qt's name)
        self.text = text

    def setVisible(self, on: bool) -> None:  # noqa: N802
        pass


class Boxes:
    def __init__(self) -> None:
        self.shown: list[dict] = []

    def warning(self, parent, title, text, *args):
        self.shown.append({"title": title, "text": text})

    information = critical = warning


def paste_cases() -> list[dict]:
    target_file = write("paste_target.ass", ODD_ASS)
    two = {"Plain": {"fontsize": 60.0, "bold": -1}, "Small": {"italic": -1}}
    out = []
    sources = [
        ("nothing to copy", {}),
        ("style changes", {"style_patch": two}),
        ("font replacements", {"font_replacements": {"Plain": dict(FONT)}}),
        ("both", {"style_patch": two, "font_replacements": {"Huge": dict(FONT), "Plain": dict(FONT, new_font_name="Lato")}}),
        ("a style the target has not", {"style_patch": {"Plain": {"fontsize": 60.0}, "Elsewhere": {"bold": -1}}, "font_replacements": {"Elsewhere": dict(FONT)}}),
        ("only styles the target has not", {"style_patch": {"Elsewhere": {"bold": -1}}, "font_replacements": {"Nowhere": dict(FONT)}}),
        ("a replacement without a name", {"font_replacements": {"Plain": dict(FONT, new_font_name="")}}),
        ("named by its custom name", {"style_patch": two, "custom_name": "Signs & Songs", "description": "ASS (eng)"}),
    ]
    targets = [("a bare row", {}), ("a row with edits", {"style_patch": {"Plain": {"shadow": 0.0}, "Halves": {"bold": -1}}, "font_replacements": {"Plain": dict(FONT, new_font_name="Old")}})]
    for source_name, source in sources:
        for target_name, target in targets:
            boxes, label = Boxes(), Label()
            window = types.SimpleNamespace(_style_edit_clipboard=None, info_label=label, config=types.SimpleNamespace(get_style_editor_temp_dir=lambda: WORK / "style_editor"),
                                           edited_widget=None)
            shutil.copy(target_file, WORK / "files" / "paste_work.ass")
            window._ensure_editable_subtitle_path = lambda widget: str(WORK / "files" / "paste_work.ass")
            copied_from = types.SimpleNamespace(track_data=copy.deepcopy(source))
            pasted_onto = types.SimpleNamespace(track_data=copy.deepcopy(target), refresh_badges=lambda: None, refresh_summary=lambda: None)
            kept = dialog_ui.QMessageBox
            dialog_ui.QMessageBox = boxes
            try:
                ManualSelectionDialog._copy_style_edits(window, copied_from)
                copy_said, copy_boxes = label.text, list(boxes.shown)
                label.text, boxes.shown = None, []
                ManualSelectionDialog._paste_style_edits(window, pasted_onto)
            finally:
                dialog_ui.QMessageBox = kept
            after = pasted_onto.track_data
            out.append({"name": f"{source_name} onto {target_name}", "source": source, "target": target, "target_styles": list(SubtitleData.from_file(target_file).styles),
                        "copy_said": copy_said, "copy_boxes": copy_boxes, "paste_said": label.text, "paste_boxes": boxes.shown,
                        "after": {key: after.get(key) for key in ("style_patch", "font_replacements", "pasted_warnings") if key in after}})
    return out


# ---- checks ----

def check_run(layout: dict, sources: dict, styles_of: dict | None, manager: JobLayoutManager) -> dict:
    """Both checks on a layout. styles_of: (file, track id) -> the track's styles, or None for a track that cannot be taken out, or "error" for a file that cannot be
    read; None instead of the table: the tracks are taken out of the files for real."""
    saved: list[dict] = []
    logic = types.SimpleNamespace(runner=CommandRunner(AppSettings(), lambda message: None), tool_paths={t: shutil.which(t) for t in ["mkvmerge", "mkvextract", "ffmpeg", "ffprobe"]},
                                  layout_manager=types.SimpleNamespace(generate_job_id=manager.generate_job_id, persistence=types.SimpleNamespace(
                                      save_layout=lambda job_id, data: saved.append(copy.deepcopy(data)))))
    kept_extract, kept_counts = tracks_module.extract_tracks, SubtitleData.get_style_counts_from_file
    if styles_of is not None:
        def extract(source_file, temp_dir, runner, tool_paths, role, specific_tracks=None):
            found = styles_of.get(f"{source_file}#{specific_tracks[0]}")
            return [] if found is None else [{"path": f"{source_file}#{specific_tracks[0]}"}]

        def counts(path):
            found = styles_of[path]
            if found == "error":
                raise ValueError("the file cannot be read")
            return {name: 1 for name in found}
        tracks_module.extract_tracks = extract
        SubtitleData.get_style_counts_from_file = staticmethod(counts)
    job = {"sources": sources}
    data = copy.deepcopy(layout)
    try:
        generated = JobQueueLogic._validate_generated_tracks(logic, data, job)
        style_edits = JobQueueLogic._validate_style_edits(logic, data, job)
    finally:
        tracks_module.extract_tracks, SubtitleData.get_style_counts_from_file = kept_extract, kept_counts
    # as _update_row joins them for the row's status and its tip
    issues = [f"Generated: {issue}" for issue in generated] + [f"Style Edit: {issue}" for issue in style_edits]
    return {"issues": issues, "status": "Configured" + (" ⚠️" if issues else ""), "tip": ("Layout validation warnings:\n" + "\n".join(issues)) if issues else "",
            "saved": saved[-1]["enhanced_layout"] if saved else None}


def sub_row(source: str, track_id: int, **more) -> dict:
    """A subtitle row as a layout file holds it (a name and a description are always there, empty or not)."""
    return dict({"source": source, "id": track_id, "type": "subtitles", "codec_id": "S_TEXT/ASS", "name": "", "description": f"ASS track {track_id}"}, **more)


def check_cases(manager: JobLayoutManager) -> list[dict]:
    sources = {"Source 1": "/shows/one/01.mkv", "Source 2": "/shows/two/01.mkv"}
    table = {"/shows/one/01.mkv#2": ["Default", "Signs"], "/shows/two/01.mkv#3": ["Default", "Signs", "OP"], "/shows/two/01.mkv#5": "error", "/shows/two/01.mkv#4": []}
    patch = lambda *names: {name: {"bold": -1} for name in names}  # noqa: E731
    fonts = lambda *names: {name: dict(FONT) for name in names}  # noqa: E731
    gen = lambda source_id, **more: sub_row("Source 2", source_id, is_generated=True, source_track_id=source_id, **more)  # noqa: E731
    layouts = [
        ("nothing to check", [sub_row("Source 1", 2), {"source": "Source 1", "id": 0, "type": "video", "name": "", "description": "video"}]),
        ("style changes that fit", [sub_row("Source 1", 2, style_patch=patch("Default", "Signs"))]),
        ("style changes for styles that are not there", [sub_row("Source 1", 2, style_patch=patch("Signs", "Zeta", "Alpha"))]),
        ("replacements for styles that are not there", [sub_row("Source 2", 3, font_replacements=fonts("Default", "Lost"), custom_name="My Name")]),
        ("both, on two rows", [sub_row("Source 1", 2, style_patch=patch("X"), font_replacements=fonts("Y")), sub_row("Source 2", 3, style_patch=patch("OP", "Q"))]),
        ("an audio row with style changes is not looked at", [{"source": "Source 1", "id": 1, "type": "audio", "name": "", "description": "AC-3", "style_patch": patch("X")}]),
        ("empty records are not looked at", [sub_row("Source 1", 2, style_patch={}, font_replacements=None)]),
        ("an OCR row", [sub_row("Source 1", 7, codec_id="S_HDMV/PGS", perform_ocr=True, style_patch=patch("Default", "Top"), font_replacements=fonts("Top"))]),
        ("an OCR row with other styles", [sub_row("Source 1", 7, codec_id="S_HDMV/PGS", perform_ocr=True, style_patch=patch("Default", "Signs", "Bottom"),
                                                  font_replacements=fonts("Signs"))]),
        ("a source the job has not", [sub_row("Source 3", 2, style_patch=patch("Default"))]),
        ("a file that is in no source", [sub_row("External", 0, style_patch=patch("Default"), original_path="/outside/a.ass")]),
        ("a track that cannot be taken out", [sub_row("Source 1", 9, style_patch=patch("Default"))]),
        ("a track that cannot be read", [sub_row("Source 2", 5, style_patch=patch("Default"))]),
        ("a track without styles", [sub_row("Source 2", 4, font_replacements=fonts("Default"))]),
        ("a row with an empty description", [sub_row("Source 1", 2, description="", style_patch=patch("Nope"))]),
        ("a signs track as the set-up window makes it", [gen(3, filter_config={"filter_mode": "include", "filter_styles": ["Signs", "Gone"], "forced_include": [], "forced_exclude": []},
                                                             original_style_list=[])]),
        ("a signs track with the styles it was made with", [gen(3, filter_config={"filter_mode": "include", "filter_styles": ["Signs"]}, original_style_list=["Default", "OP", "Signs"])]),
        ("a signs track whose filter names a style that is gone", [gen(3, filter_config={"filter_mode": "include", "filter_styles": ["Signs", "Gone", "Away"]},
                                                                       original_style_list=["Default", "OP", "Signs"], name="Signs (eng)")]),
        ("a signs track whose source lost styles", [gen(3, filter_config={"filter_mode": "exclude", "filter_styles": ["Default"]},
                                                        original_style_list=["Default", "OP", "Signs", "Old", "Older"])]),
        ("a signs track whose source has new styles", [gen(3, filter_config=None, original_style_list=["Default"], custom_name="Signs")]),
        ("a signs track whose source lost and gained styles", [gen(3, original_style_list=["Default", "Was", "Before"])]),
        ("a signs track of a source the job has not", [dict(gen(3, original_style_list=["Default"]), source="Source 3")]),
        ("a signs track whose source cannot be taken out", [gen(9, original_style_list=["Default"])]),
        ("a signs track whose source cannot be read", [gen(5, original_style_list=["Default"])]),
        ("a signs track with style changes too", [gen(3, original_style_list=["Default", "New"], style_patch=patch("Signs", "Nope"))]),
        ("two signs tracks, one brought up to date", [gen(3, original_style_list=["Default", "OP", "Signs", "Old"]), gen(3, original_style_list=["Default"]),
                                                      sub_row("Source 1", 2, style_patch=patch("Zed"))]),
    ]
    return [dict({"name": name, "layout": {"enhanced_layout": rows}, "sources": sources, "styles": table},
                 **check_run({"enhanced_layout": rows}, sources, table, manager)) for name, rows in layouts]


def media_check_cases(manager: JobLayoutManager) -> list[dict]:
    edit_media.build(MEDIA, ROOT / "dist" / "debug" / "ffmpeg")
    sources = {"Source 1": str(MEDIA / "plain.mkv"), "Source 2": str(MEDIA / "subs.mkv")}
    patch = lambda *names: {name: {"bold": -1} for name in names}  # noqa: E731
    layouts = [
        ("style changes that fit", [sub_row("Source 2", 1, style_patch=patch("Default", "OP Romaji"))]),
        ("style changes for styles the track has not", [sub_row("Source 2", 1, style_patch=patch("Default", "Nope")), sub_row("Source 2", 2, style_patch=patch("Top", "Signs"))]),
        ("a SubRip track has no styles", [sub_row("Source 2", 3, codec_id="S_TEXT/UTF8", style_patch=patch("Default"))]),
        ("a track that is not there", [sub_row("Source 2", 9, style_patch=patch("Default"))]),
        ("a signs track whose source has new styles", [sub_row("Source 2", 1, is_generated=True, source_track_id=1, original_style_list=["Default", "Signs"],
                                                                filter_config={"filter_mode": "include", "filter_styles": ["Signs", "Gone"]})]),
    ]
    out = []
    for name, rows in layouts:
        done = check_run({"enhanced_layout": rows}, sources, None, manager)
        out.append(json.loads(json.dumps(dict({"name": name, "layout": {"enhanced_layout": rows}, "sources": sources}, **done)).replace(str(MEDIA), "{MEDIA}")))
    return out


# ---- tables: what the lines table works out with a filter ----

EFFECT_TEXTS = [
    "plain", "{\\pos(1,2)}a", "{\\POS (1,2)}a", "{\\pos\u3000(1,2)}a", "{\\pos}a", "\\pos(1,2) outside a block", "{\\move(1,2,3,4)}a", "{\\org(1,2)}a",
    "{\\k20}a", "{\\K20}a", "{\\kf5}a", "{\\ko5}a", "{\\kx5}a", "{\\k}a", "{\\k\u0663}a", "{\\\u212a5}a", "{\\an8}a", "{\\an0}a", "{\\AN5}a", "{\\a6}a",
    "{\\fad(1,2)}a", "{\\fade(1,2,3,4,5,6,7)}a", "{\\fad}a", "{\\t(\\fs20)}a", "{\\T (0,1,\\bord2)}a", "{\\t}a", "{\\clip(1,2,3,4)}a", "{\\iclip(1,2,3,4)}a",
    "{\\\u0131clip(1,2,3,4)}a", "{\\ICLIP(1,2,3,4)}a", "{\\p1}m 0 0 l 1 1", "{\\p0}a", "{\\P2}m 0 0", "{\\po\u017f(1,2)}a", "{\\b1\\i1}a", "{\\fs20\\c&HFF&}a",
    "pos(1,2) with no backslash", "{\\frz30}a", "{\\blur2\\be1}a", "",
]


def table_cases() -> list[dict]:
    """The lines table with a filter: which lines overlap a line, which are flagged (dropped by the filter and with effect tags), the filter's count line."""
    from vsg_qt.subtitle_editor.events_table import EventsTable
    out = []
    rng = random.Random(20261204)
    for number in range(8):
        lines = []
        styles = ["Plain", "Small", "Huge"]
        texts = list(EFFECT_TEXTS) if number == 0 else rng.sample(EFFECT_TEXTS, 14)
        at = 0
        for text in texts:
            start = at + rng.choice([0, 0, 50, 100, 300])
            end = start + rng.choice([0, 100, 100, 250, 600, -50])
            kind = "Comment" if rng.random() < 0.15 else "Dialogue"
            lines.append(f"{kind}: 0,{ass_time(start)},{ass_time(end)},{rng.choice(styles)},,0,0,0,,{text}")
            at = start if rng.random() < 0.4 else max(end, start)
        text = HEAD + ODD_STYLES + EVENTS + "\n".join(lines) + "\n"
        path = write(f"table_{number}.ass", text)
        filters = [{"filter_mode": "exclude", "filter_styles": []}, {"filter_mode": "include", "filter_styles": ["Plain"]},
                   {"filter_mode": "exclude", "filter_styles": ["Plain", "Small"], "forced_include": [1, 3], "forced_exclude": [0, 2]},
                   {"filter_mode": "include", "filter_styles": [], "forced_include": [5]}]
        for filter_config in filters:
            state = EditorState(existing_filter_config=copy.deepcopy(filter_config))
            assert state.load_subtitle(path, None)
            table = EventsTable()
            table.set_state(state)
            table.refresh()
            tab = FilteringTab()
            tab.set_state(state)
            table.set_flag_effects_mode(True)
            cells = table._table
            # "Next": from every line, and from no line picked, the flagged line it goes to
            jumps = []
            for current in range(-1, cells.rowCount()):
                if current >= 0:
                    table.select_row(current)
                else:
                    cells.clearSelection()
                    cells.setCurrentCell(-1, -1)
                jumped = table.jump_to_next_flagged()
                jumps.append(table.get_selected_row() if jumped else None)
            tab.update_flagged_count(table.get_flagged_count())
            out.append({"file": path.name, "text": text, "filter": filter_config,
                        "overlaps": [state.get_overlapping_events(i) for i in range(len(state.events))],
                        "effects": [bool(table._has_effect_tags(e.text)) for e in state.events],
                        "flagged": list(table._flagged_effect_indices), "numbers": [cells.item(r, 0).text() for r in range(cells.rowCount())],
                        "kept": sorted(state.get_filtered_event_indices()), "said": tab._stats_label.text(), "found": tab._flagged_count_label.text(),
                        "jumps": jumps})
            state.cleanup()
            table.deleteLater()
            tab.deleteLater()
    return out


# ---- fonts: the Fonts tab ----

USER_FONTS = ROOT / "tests" / "data" / "fonts" / "find"  # a fonts folder of the user's: made fonts, in subfolders too, one broken, two of one name
FONT_STYLES = """Style: Plain,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
Style: Fontless,,40,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
Style: Signs,Open Sans,40,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
Style: Third,Find Alpha,40,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
"""
FONT_ASS = HEAD + FONT_STYLES + EVENTS + "Dialogue: 0,0:00:01.00,0:00:02.00,Plain,,0,0,0,,one\n"


PANEL_FONTS = ROOT / "tests" / "data" / "editor_fonts"  # two fonts named with a bracket, made here


def make_panel_fonts() -> None:
    """Two fonts whose names hold " (": the made font "Test Sans" under other names (nothing else of it is changed, so the files come out the same every time)."""
    from fontTools.ttLib import TTFont
    PANEL_FONTS.mkdir(exist_ok=True)
    for file, family, style, full in (("bracket.ttf", "Panel (Wide)", "Regular", "Panel (Wide)"), ("bracket_full.ttf", "Panel", "Bold", "Panel Bold (Display)")):
        font = TTFont(str(ROOT / "tests" / "data" / "fonts" / "basic.ttf"), recalcTimestamp=False)
        for record in font["name"].names:
            text = {1: family, 2: style, 4: full}.get(record.nameID)
            if text is not None:
                record.string = text
        font.save(str(PANEL_FONTS / file))


def font_cases() -> list[dict]:
    """The Fonts tab (the real widget): its rows, the fonts it offers, what is picked when the row has a replacement already, and what "Apply Replacements" makes
    of the picks."""
    from vsg_qt.subtitle_editor.tabs.fonts_tab import FontPreviewComboBox, FontsTab
    alpha = str(USER_FONTS / "alpha.ttf")
    make_panel_fonts()
    cases = [
        ("nothing picked", None, None, {}),
        ("one font picked", None, None, {"Plain": "Find Alpha"}),
        ("fonts of subfolders", None, None, {"Plain": "Find Beta Medium", "Signs": "Find Gamma"}),
        ("a file that is no font, named by its file", None, None, {"Third": "broken"}),
        ("opened with a replacement that is in the folder", {"Plain": {"original_font": "Arial", "new_font_name": "Find Alpha", "font_file_path": alpha}}, None, None),
        ("... and one picked beside it", {"Plain": {"original_font": "Arial", "new_font_name": "Find Alpha", "font_file_path": alpha}}, None, {"Signs": "Find Gamma"}),
        ("... and it is taken away again", {"Plain": {"original_font": "Arial", "new_font_name": "Find Alpha", "font_file_path": alpha}}, None, {"Plain": "(none)"}),
        ("opened with a replacement that is in no file", {"Signs": {"original_font": "Open Sans", "new_font_name": "Somewhere Else", "font_file_path": "/gone/else.ttf"}},
         None, None),
        ("... and Apply keeps its name, without its file", {"Signs": {"original_font": "Open Sans", "new_font_name": "Somewhere Else", "font_file_path": "/gone/else.ttf"}},
         None, {}),
        ("opened with a replacement for a style the track has not", {"Ghost": {"original_font": "Arial", "new_font_name": "Find Alpha", "font_file_path": alpha}},
         None, {"Plain": "Find Gamma"}),
        ("opened with style changes: the row shows the file's font", None, {"Plain": {"fontname": "Typed Font"}}, {"Plain": "Find Alpha"}),
        # a bracket in a name: a font of the folder keeps its whole name, a name that is in no file is cut at it
        ("a family named with a bracket", None, None, {"Plain": "Panel (Wide)"}, PANEL_FONTS),
        ("a full name with a bracket", None, None, {"Signs": "Panel Bold (Display)"}, PANEL_FONTS),
        ("a replacement in no file, named with a bracket", {"Signs": {"original_font": "Open Sans", "new_font_name": "Elsewhere (Bold)", "font_file_path": None}},
         None, {}),
    ]
    out = []
    for number, (name, replacements, style_patch, picks, *other) in enumerate(cases):
        folder = other[0] if other else USER_FONTS
        path = write(f"fonts_{number}.ass", FONT_ASS)
        state = EditorState(existing_style_patch=copy.deepcopy(style_patch) if style_patch else None)
        assert state.load_subtitle(path, None)
        tab = FontsTab()
        tab.set_state(state)
        tab.set_fonts_dir(None, user_fonts_dir=folder, temp_root=str(WORK))
        tab.set_replacements(copy.deepcopy(replacements) if replacements else {})
        table = tab._fonts_table
        rows = [[table.item(r, c).text() for c in range(3)] for r in range(table.rowCount())]
        combos = tab._font_combos
        offered = {}
        for style, combo in combos.items():
            offered[style] = {"current": combo.currentText(),
                              "choices": [{"shown": combo.itemText(i), "path": combo.itemData(i, Qt.ItemDataRole.UserRole),
                                           "libass_name": (combo.itemData(i, FontPreviewComboBox.FontDataRole) or {}).get("family_name")}
                                          for i in range(combo.count())]}
        applied = None
        if picks is not None:
            for style, shown in picks.items():
                index = combos[style].findText(shown)
                assert index >= 0, (name, shown)
                combos[style].setCurrentIndex(index)
            tab._apply_replacements()
            applied = copy.deepcopy(tab.get_replacements())
        out.append(json.loads(json.dumps({"name": name, "text": FONT_ASS, "replacements": replacements or {}, "style_patch": style_patch or {}, "label": tab._folder_label.text(),
                                          "rows": rows, "offered": offered, "picks": picks, "applied": applied,
                                          **({"folder": folder.name} if other else {})}).replace(str(folder), "{FONTS}")))
        state.cleanup()
        tab.deleteLater()
    # a folder that is not there
    state = EditorState()
    assert state.load_subtitle(write("fonts_none.ass", FONT_ASS), None)
    tab = FontsTab()
    tab.set_state(state)
    tab.set_fonts_dir(None, user_fonts_dir=WORK / "no such folder", temp_root=str(WORK))
    tab.set_replacements({})
    out.append({"name": "no fonts folder", "text": FONT_ASS, "replacements": {}, "style_patch": {}, "label": tab._folder_label.text(),
                "rows": [[tab._fonts_table.item(r, c).text() for c in range(3)] for r in range(tab._fonts_table.rowCount())],
                "offered": {style: {"current": combo.currentText(), "choices": [{"shown": combo.itemText(i), "path": None, "libass_name": None} for i in range(combo.count())]}
                            for style, combo in tab._font_combos.items()}, "picks": None, "applied": None, "missing_folder": True})
    return out


# ---- Resample, Strip Tags, a line's "Change style..." ----

STRIP_TEXTS = [
    "plain text", "{\\pos(640,120)\\fad(200,200)}A SIGN", "{\\i1}italic{\\i0} and plain", "{\\c&H0000FF&}red{\\r} again",
    "{\\1c&HFFFFFF&\\2c&H000000&\\3c&H111111&\\4c&H222222&}four colours", "{\\fnArial\\fs40\\bord2\\shad1}font, size, border, shadow",
    "{\\b1\\i1\\u1\\s1}switches", "{\\an8}top", "{\\move(1,2,3,4)\\org(5,6)\\clip(1,2,3,4)}moving", "{\\frx10\\fry20\\frz30\\fax0.1\\fay0.2}turned",
    "{\\fscx120\\fscy80\\fsp2\\fe1\\q2}scaled", "{\\t(0,500,\\fs60\\c&H00FF00&)}animated", "{\\p1}m 0 0 l 10 0 10 10{\\p0} drawn",
    # tags the list does not name stay; a name of the list that another tag starts with takes that tag too
    "{\\k20}ka{\\k30}ra{\\kf25}o{\\ko25}ke", "{\\K20}big k", "{\\alpha&H80&\\1a&H40&}alphas", "{\\blur2\\be1}soft", "{\\iclip(1,2,3,4)}inverse clip",
    "{\\a6}old alignment", "{\\xbord2\\ybord3\\xshad1\\yshad2}axis borders", "{\\pbo10}baseline", "{\\fade(255,0,255,0,100,200,300)}long fade",
    # what is left of a block; blocks that end up empty; a comment in a block
    "{\\k20\\i1}kept and gone", "{\\i1}{\\b1}two blocks", "{note}a comment in braces", "{note\\i1}comment then tag", "{\\i1 note}tag then words",
    "{}empty block", "a {} in the middle {\\i1}x", "{\\i1}{}{\\b1}", "{{\\i1}}nested braces",
    # outside braces: a line with a block is searched whole, a line without one is left alone
    "line\\Nbreak {\\i1}x", "soft\\nbreak and \\h space {\\i1}x", "C:\\path\\bin {\\i1}x", "C:\\path\\bin without a block", "a \\b outside {note}",
    "tail \\pos(1,2) after {x}", "{\\i1", "\\i1} only a closing brace", "{\\i1}unclosed {\\b1", "}{\\i1}",
    # letters, case, other characters
    "{\\I1\\B1\\POS(1,2)}capital tags", "{\\fnMS Gothic\\fs20}a font with a space", "{\\fn日本語\\c&HFFFFFF&}字幕", "{\\\\i1}two backslashes",
    "{\\}a bare backslash", "{\\ i1}space after the backslash", "{\\r}reset", "{\\rSigns}reset to a style", "{\\u}bare u", "{\\q}{\\p}bare",
    # a tag that goes, then one that stays
    "{\\i1\\k20}gone and kept", "{\\b1\\alpha&H80&\\fs20\\K10\\pos(1,2)\\1a&H10&}mixed",
]


def strip_cases() -> dict:
    """The Styles tab's "Strip Tags" (the real tab) on lines of every kind, and what it says."""
    text = HEAD + FONT_STYLES + EVENTS + "".join(f"Dialogue: 0,0:00:{i // 60:02}:{i % 60:02}.00,0:01:00.00,Plain,,0,0,0,,{line}\n" for i, line in enumerate(STRIP_TEXTS))
    editor = Editor(write("strip.ass", text))
    before = [event.text for event in editor.state.events]
    said = []
    # what the tab says: nothing selected, lines without a tag, then every line
    for lines in ([], [0], [0, 34], [1], [1], list(range(len(before))), [len(before) + 5, -1, 3]):
        editor.do({"strip-tags": lines})
        said.append({"lines": lines, "said": editor.styles._tag_warning.text(), "texts": [event.text for event in editor.state.events]})
    editor.close()
    return {"text": text, "before": before, "after": said[-2]["texts"], "said": said}


EDIT_STYLES = """Style: Default,Open Sans,52.5,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,-1,0,0,0,100,100,0,0,1,2.4,1,2,60,60,45,1
Style: Signs,Arial,40,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,1.5,0,1,0,0,8,10,10,10,1
Style: Song,Times New Roman,36,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,-1,0,0,100,100,0,0,1,1.5,0.5,8,20,20,20,1
"""
EDIT_LINES = """Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,Hello there.
Dialogue: 0,0:00:02.00,0:00:03.00,Default,Alice,0,0,0,,{\\i1}Italic{\\i0} and {\\c&H0000FF&\\fs60}big red
Comment: 0,0:00:02.50,0:00:02.90,Default,,0,0,0,,{\\pos(1,2)}a comment
Dialogue: 5,0:00:03.00,0:00:04.00,Signs,,0,0,0,,{\\pos(640,120)\\fad(200,200)\\bord3\\blur1}A SIGN
Dialogue: 0,0:00:04.00,0:00:05.00,Signs,,100,200,30,,{\\move(100,100,400,300)\\clip(10,20,300,400)\\fscx120}moved, with margins
Dialogue: 0,0:00:05.00,0:00:06.00,Song,,0,0,0,karaoke,{\\k20}ka{\\k30}ra{\\k25}o{\\k25}ke
Dialogue: 0,0:00:06.00,0:00:07.00,Song,,0,0,0,,{\\an7\\p1}m 0 0 l 100 0 100 50 0 50{\\p0}
Dialogue: 0,0:00:07.00,0:00:08.00,Ghost,,0,0,0,,a style the file has not
Dialogue: 0,0:00:08.00,0:00:09.00,Default,,0,0,0,Banner;20;0;50,a banner
"""
EDIT_ASS = HEAD + EDIT_STYLES + EVENTS + EDIT_LINES
NO_RES = EDIT_ASS.replace("PlayResX: 1280\nPlayResY: 720\n", "")
LAYOUT_RES = EDIT_ASS.replace("PlayResY: 720\n", "PlayResY: 720\nLayoutResX: 1920\nLayoutResY: 1080\nScaledBorderAndShadow: yes\n")
SIGNS_FILTER = {"filter_mode": "include", "filter_styles": ["Signs"], "forced_include": [], "forced_exclude": []}
# sessions with one Resample at most: there the editor's script and the native one are the same text
EDIT_SESSIONS = [
    ("a resample alone", EDIT_ASS, None, [{"resample": [1920, 1080]}]),
    ("a resample to another shape", EDIT_ASS, None, [{"resample": [1440, 1080]}]),
    ("a resample down, to an odd size", EDIT_ASS, None, [{"resample": [853, 479]}]),
    ("a resample to the size the script has", EDIT_ASS, None, [{"resample": [1280, 720]}]),
    ("a script without a resolution only gets one", NO_RES, None, [{"resample": [1920, 1080]}, {"style": ["Default", {"fontsize": 60}]}]),
    ("a script with a layout resolution and scaled borders", LAYOUT_RES, None, [{"resample": [1920, 1080]}]),
    ("style changes, then a resample", EDIT_ASS, None, [{"style": ["Default", {"fontsize": 60, "outline": 3, "marginv": 50}]}, {"style": ["Signs", {"bold": True}]},
                                                          {"resample": [1920, 1080]}]),
    ("a resample, then style changes", EDIT_ASS, None, [{"resample": [1920, 1080]}, {"style": ["Default", {"fontsize": 60}]}, {"style": ["Song", {"primarycolor": "#FF102030"}]}]),
    ("tags stripped", EDIT_ASS, None, [{"strip-tags": [1]}, {"strip-tags": [3, 4]}, {"strip-tags": [0, 1, 7]}, {"strip-tags": [5, 6, 2]}]),
    ("tags stripped, then a resample", EDIT_ASS, None, [{"strip-tags": [3]}, {"resample": [1920, 1080]}, {"strip-tags": [4]}]),
    ("a resample, then tags stripped", EDIT_ASS, None, [{"resample": [1920, 1080]}, {"strip-tags": [3, 4]}]),
    ("a drawing stripped, then a resample", EDIT_ASS, None, [{"strip-tags": [6]}, {"resample": [1920, 1080]}]),
    ("lines given another style", EDIT_ASS, None, [{"line-style": [0, "Signs"]}, {"line-style": [3, "Default"]}, {"line-style": [0, "Default"]}, {"line-style": [7, "Song"]},
                                                    {"line-style": [2, "Song"]}, {"line-style": [1, "Ghost"]}, {"line-style": [99, "Song"]}, {"line-style": [5, "Song"]}]),
    ("another style and the filter", EDIT_ASS, {"filter_config": SIGNS_FILTER}, [{"line-style": [0, "Signs"]}, {"line-style": [3, "Song"]}, {"force-include": 5},
                                                                                {"line-style": [5, "Signs"]}, {"filter-styles": ["Signs", "Song"]}]),
    ("everything together", EDIT_ASS, None, [{"style": ["Signs", {"fontsize": 44}]}, {"line-style": [1, "Signs"]}, {"strip-tags": [1, 3]}, {"resample": [1920, 1080]},
                                              {"style": ["Default", {"italic": True}]}, {"line-style": [4, "Song"]}, {"fonts": [{"style": "Song", **FONT}]},
                                              {"strip-tags": [4]}]),
    # where the native editor is not the Python editor, on purpose (the plan: "Differences on purpose"):
    # Reset after a resample: the Python tab gives the style the file's values, on the resampled script
    ("apart: Reset after a resample", EDIT_ASS, None, [{"resample": [1920, 1080]}, {"style": ["Default", {"fontsize": 60}]}, {"reset": "Default"}]),
    # a drawing stripped after a resample: its numbers, plain text once the tags are gone, are the resampled ones in the Python editor
    ("apart: a drawing stripped after a resample", EDIT_ASS, None, [{"resample": [1920, 1080]}, {"strip-tags": [6]}]),
]


def edit_cases() -> dict:
    """Editor sessions with Resample, Strip Tags and "Change style...": the script the editor has after every step (what its preview draws), the lines its filter
    keeps and every line's style; and a script whose resolution is no whole number, where the rescale stops with an error."""
    sessions = []
    for number, (name, text, opened_with, steps) in enumerate(EDIT_SESSIONS):
        opened_with = opened_with or {}
        editor = Editor(write(f"edit_{number}.ass", text), None, opened_with.get("filter_config"))
        case = {"name": name, "text": text, "opened_with": opened_with, "opened": editor.script(), "steps": []}
        for step in steps:
            editor.do(step)
            case["steps"].append({"step": step, "script": editor.script(), "kept": sorted(editor.state.get_filtered_event_indices()),
                                  "styles": [event.style for event in editor.state.events]})
        editor.close()
        sessions.append(case)
    broken = EDIT_ASS.replace("PlayResX: 1280", "PlayResX: wide")
    editor = Editor(write("edit_broken.ass", broken))
    try:
        editor.do({"resample": [1920, 1080]})
        stopped = None
    except Exception as error:  # noqa: BLE001
        stopped = type(error).__name__
    editor.close()
    return {"sessions": sessions, "no_whole_number": {"text": broken, "python_stops_with": stopped}}


def main() -> None:
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    manager = JobLayoutManager(str(WORK), log_callback=lambda message: None)
    data = {"forms": form_cases(), "sessions": session_cases(), "reopened": reopened_cases(), "rows": row_cases(), "pastes": paste_cases(),
            "checks": check_cases(manager), "media_checks": media_check_cases(manager), "tables": table_cases(), "fonts": font_cases(), "strips": strip_cases(), "edits": edit_cases()}
    out = ROOT / "tests" / "data" / "editor_rules.json"
    out.write_text(json.dumps(data, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    steps = sum(len(case["steps"]) for case in data["sessions"])
    print(f"{out}: {sum(len(c['forms']) for c in data['forms'])} forms, {len(data['sessions'])} sessions ({steps} steps), {len(data['reopened'])} reopened, "
          f"{len(data['rows'])} rows, {len(data['pastes'])} pastes, {len(data['checks'])} + {len(data['media_checks'])} checks, {len(data['tables'])} tables, {len(data['fonts'])} font panels, "
          f"{len(data['strips']['before'])} stripped texts, {len(data['edits']['sessions'])} edit sessions ({sum(len(s['steps']) for s in data['edits']['sessions'])} steps)")


if __name__ == "__main__":
    main()
