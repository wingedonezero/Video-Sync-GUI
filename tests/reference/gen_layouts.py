"""Reference for a job's layout and its set-up (src/jobs/layout.h, setup.h,
src/mux/chapter_source.h): the Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_layouts.py

Writes tests/data/layouts.json. A job's tracks are given as the lists the
Python app makes of them; only "media" runs on files (the made ones of
analyze_media.py, with the programs of dist/debug first on PATH).

  job_ids      vsg_core/job_layouts: JobLayoutManager.generate_job_id
  signatures   EnhancedSignatureGenerator: the count of tracks by source and
               type, and the structure with its hash
  setups       the Python app's own set-up window (ManualSelectionDialog,
               made without a screen): opened on a job's tracks, with or
               without a saved layout, the steps done as a user does them
               (a double click on a source's track, a click on a row's box,
               a drag, the Delete key, the boxes below), then OK; and what
               the queue then does with the result (JobLayoutManager.
               save_job_layout): the layout file.
  pastes       the queue's paste of a copied layout onto another job
               (_replace_paths_in_layout, structures_are_compatible,
               save_job_layout)
  refusals     LayoutValidator on files that are not layouts
  chapters     vsg_core/chapters/compat.py: ffprobe's answer read into a
               probe, and whether a source can give the chapters
  media        a set-up on real files: the tracks listed by the Python app
               (get_track_info_for_dialog), the window, the saved file
  track_settings  Python's track settings window (TrackSettingsDialog): the
               languages it offers, and what it shows and lets be changed
               for each kind of track. In the set-ups an "options" step is
               that window itself: the row's Settings button opens it, the
               controls are set as a user sets them, OK.
  track_names  vsg_core/track_names.py: the saved names' list built up and
               changed, the file after each step, the search, files as found
  externals    the window's "Add External Subtitle(s)..." on made subtitle
               files (looked at with the ffprobe of dist/debug): the track it
               lists for each, or what it says; with ffprobe's own answer.
               In the set-ups the steps "external", "sync-to" and "signs" are
               the window's own: the file added, the row's "Sync to" list,
               "Create Signs Track..." on a text subtitle track.
  source_settings  Python's source settings window (SourceSettingsDialog):
               the audio tracks it offers for a source and what it opens
               with. In the set-ups a "source-settings" step is that window
               itself, opened by the set-up window as its menu opens it.

What a user cannot do in the Python window is not done here: a click on a
box that is not shown (Forced on an audio row), a double click on a track
that is greyed out. Those steps are marked "refused"; the native side must
refuse them.

Three things the Python window does are left out of the steps because the
native app does not follow them (the plan, "Fixed here"); they are written
down under "python_defects" with what Python does, so the test can show
the native answer is another:
  * a tick on Default below a row that has it is undone, and the first
    Default cannot be unticked;
  * a tick on Forced below a subtitle that has it is undone;
  * Move Up / Move Down (the menu, Ctrl+Up/Down) leaves the moved row
    blank, and OK then fails. Rows are moved here the way a drag moves them.
"""

import copy
import json
import subprocess
import types
import os
import random
import shutil
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from PySide6.QtCore import QModelIndex, Qt  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

from vsg_core.chapters import compat  # noqa: E402
from vsg_core.job_layouts import JobLayoutManager  # noqa: E402
from vsg_core.job_layouts.validation import LayoutValidator  # noqa: E402
from vsg_qt.job_queue_dialog.logic import JobQueueLogic  # noqa: E402
from vsg_qt.manual_selection_dialog import ManualSelectionDialog  # noqa: E402
from vsg_qt.manual_selection_dialog import ui as dialog_ui  # noqa: E402
import vsg_qt.source_settings_dialog as source_settings_module  # noqa: E402
from vsg_qt.track_names_dialog import TrackNamesDialog  # noqa: E402
from vsg_qt.track_settings_dialog import TrackSettingsDialog  # noqa: E402
from vsg_qt.track_widget import ui as track_widget_ui  # noqa: E402
from vsg_core.track_names import TrackNamesManager  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "layouts"
# Subtitle files that are in no source, for the window's "Add External Subtitle(s)...": made by make_subs().
SUBS = WORK / "subs"
# ours first, as the native app runs its own ffprobe (the window looks at an external subtitle file with it)
os.environ["PATH"] = str(ROOT / "dist" / "debug") + os.pathsep + os.environ["PATH"]
APP = QApplication.instance() or QApplication([])
RNG = random.Random(20261202)

CODECS = {
    "video": ["V_MPEG4/ISO/AVC", "V_MPEGH/ISO/HEVC", "V_MPEG2", "V_MS/VFW/FOURCC"],
    "audio": ["A_AC3", "A_EAC3", "A_DTS", "A_FLAC", "A_TRUEHD", "A_AAC", "A_PCM/INT/LIT", "A_OPUS"],
    "subtitles": ["S_TEXT/ASS", "S_TEXT/UTF8", "S_HDMV/PGS", "S_VOBSUB", "S_TEXT/SSA"],
}
LANGS = ["jpn", "eng", "und", "ger", "fre", "zxx"]


def track(source: str, tid: int, ttype: str, codec: str, lang: str = "und", name: str = "", path: str | None = None) -> dict:
    """A track as get_track_info_for_dialog lists it."""
    return {"source": source, "original_path": path or f"/media/{source.replace(' ', '')}/Show - 01.mkv", "id": tid, "type": ttype, "codec_id": codec,
            "lang": lang, "name": name, "audio_channels": RNG.choice([1, 2, 6, 8]) if ttype == "audio" else "",
            "description": f"{codec} ({lang})" + (f" '{name}'" if name else "")}


def info_of(*sources: tuple[str, list[tuple]]) -> dict:
    """A job's tracks: for each source its tracks as (type, codec, lang, name), ids counted from 0."""
    out = {}
    for source, tracks in sources:
        out[source] = [track(source, i, *t) for i, t in enumerate(tracks)]
    return out


def sources_of(info: dict, folder: str = "/media") -> dict:
    return {source: (tracks[0]["original_path"] if tracks else f"{folder}/{source.replace(' ', '')}/Show - 01.mkv") for source, tracks in info.items()}


def random_info(sources: int) -> dict:
    out = {}
    for n in range(1, sources + 1):
        source = f"Source {n}"
        kinds = (["video"] if RNG.random() < 0.9 else []) + ["audio"] * RNG.randint(0, 3) + ["subtitles"] * RNG.randint(0, 4)
        if RNG.random() < 0.3:
            RNG.shuffle(kinds)
        out[source] = [track(source, i, kind, RNG.choice(CODECS[kind]), RNG.choice(LANGS), RNG.choice(["", "", "Commentary", "Signs & Songs", "日本語"]))
                       for i, kind in enumerate(kinds)]
    return out


def pairs(mapping: dict) -> list:
    return [[key, value] for key, value in mapping.items()]


# ---------------------------------------------------------------- job ids and signatures

def job_id_cases(manager: JobLayoutManager) -> list[dict]:
    cases = [
        {"Source 1": "/a/b/Show - 01.mkv"},
        {"Source 1": "/a/b/Show - 01.mkv", "Source 2": "/c/Show - 01.mkv"},
        {"Source 2": "/c/Show - 01.mkv", "Source 1": "/a/b/Show - 01.mkv"},  # the order given does not matter
        {"Source 1": "/a/b/Show - 01.mkv", "Source 2": ""},  # a source without a path is left out
        {"Source 1": "/a/b/Show - 01.mkv", "Source 3": "/d/other.mkv"},
        {"Source 1": "relative/name.mkv", "Source 2": "name.mkv"},
        {"Source 1": "/a/folder/", "Source 2": "/a//b/./c.mkv"},  # a slash at the end, two in a row, a "." part
        {"Source 1": "/", "Source 2": "."},
        {"Source 1": "/a/b/..", "Source 2": "/a/b/.hidden"},
        {"Source 1": "/日本語/エピソード 01.mkv", "Source 2": "/x/Ep “1” – é.mkv"},
        {"Source 1": "/a/Show|01:x.mkv", "Source 2": "/b/we ird\tname.mkv"},
        {f"Source {n}": f"/s{n}/Ep {n}.mkv" for n in (1, 2, 10, 11, 3)},  # Source 10 sorts before Source 2
        {},
        # the same file names as the second case, in another folder: one id in the Python app (the native app's is of the whole paths)
        {"Source 1": "/x/b/Show - 01.mkv", "Source 2": "/c/Show - 01.mkv"},
    ]
    return [{"sources": pairs(sources), "id": manager.generate_job_id(sources)} for sources in cases]


def signature_cases(manager: JobLayoutManager) -> list[dict]:
    infos = [
        info_of(("Source 1", [("video", "V_MPEG4/ISO/AVC"), ("audio", "A_AC3", "jpn"), ("subtitles", "S_TEXT/ASS", "eng")])),
        info_of(("Source 1", [])),
        info_of(("Source 1", [("video", "V_MPEG2")]), ("Source 2", [])),
        # a kind of track that is none of the three is counted, and is not in the structure
        info_of(("Source 1", [("video", "V_AVC"), ("buttons", "B_VOBBTN"), ("audio", "A_AC3", "eng")])),
        # text that needs escaping where the hash is taken
        info_of(("Source 1", [("audio", 'A_"quoted"\\back', "日本語"), ("subtitles", "S_TEXT/ASS\ttab", "é\u0001\x7f"), ("audio", "A_😀", "𝒳")])),
        # sources sorted as text: Source 10 before Source 2
        info_of(*[(f"Source {n}", [("audio", "A_AC3", "eng")]) for n in (2, 10, 1, 3)]),
    ]
    infos += [random_info(RNG.randint(1, 4)) for _ in range(30)]
    return [{"tracks": pairs(info), "track_signature": manager.signature_gen.generate_track_signature(info),
             "structure_signature": manager.signature_gen.generate_structure_signature(info)} for info in infos]


# ---------------------------------------------------------------- the set-up window

PROBES: dict[str, compat.ChapterProbe] = {}


def probe_of(d: dict) -> compat.ChapterProbe:
    return compat.ChapterProbe(codec_name=d["codec_name"], fps_num=d["fps_num"], fps_den=d["fps_den"], field_order=d["field_order"], width=d["width"],
                               height=d["height"], ok=d["ok"])


GOOD = {"codec_name": "h264", "fps_num": 24000, "fps_den": 1001, "field_order": "progressive", "width": 1920, "height": 1080, "ok": True}
FAILED = {"codec_name": "", "fps_num": 0, "fps_den": 1, "field_order": "unknown", "width": 0, "height": 0, "ok": False}


def fake_quick_probe(path: str) -> compat.ChapterProbe:
    return PROBES.get(path, probe_of(FAILED))


dialog_ui.quick_probe = fake_quick_probe  # the window asks this for every source's video


class DrivenSettings(track_widget_ui.TrackSettingsDialog):
    """The track settings window with a user's hands on it: instead of waiting for one, it sets what `pending` names."""

    pending: dict = {}
    done = False

    def exec(self) -> int:
        boxes = {"perform_ocr": self.cb_ocr, "convert_to_ass": self.cb_convert, "convert_to_flac": self.cb_flac, "rescale": self.cb_rescale}
        for name, value in DrivenSettings.pending.items():
            control = boxes.get(name, self.size_multiplier if name == "size_multiplier" else self.lang_combo if name == "custom_lang" else self.custom_name_input)
            if not (control.isEnabled() and control.isVisibleTo(self)):
                return 0
            if name in boxes:
                control.setChecked(value)
            elif name == "size_multiplier":
                control.setValue(value)
            elif name == "custom_lang":
                index = control.findData(value)
                if index < 0:
                    return 0
                control.setCurrentIndex(index)
            else:
                control.setText(value)
        DrivenSettings.done = True
        return 1


track_widget_ui.TrackSettingsDialog = DrivenSettings  # the row opens this one


# The window's settings (it makes a tool runner of them to look at an external subtitle file), and what it says.
CONFIG = types.SimpleNamespace(settings=AppSettings())
SAID: list[str] = []

ASS_TEXT = """[Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 480

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,28,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,Hello.
"""
SUB_FILES = {
    "a.srt": "1\n00:00:01,000 --> 00:00:03,000\nHello.\n",
    "b.ass": ASS_TEXT,
    "Näme with spaces.srt": "1\n00:00:01,000 --> 00:00:02,000\nSecond file.\n",
    "c.vtt": "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\nHello.\n",
    "old.ssa": "[Script Info]\nScriptType: v4.00\n\n[V4 Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, TertiaryColour, "
               "BackColour, Bold, Italic, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, AlphaLevel, Encoding\n"
               "Style: Default,Arial,20,16777215,65535,65535,0,0,0,1,1,1,2,10,10,10,0,1\n\n[Events]\n"
               "Format: Marked, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\nDialogue: Marked=0,0:00:01.00,0:00:03.00,Default,,0,0,0,,Hi.\n",
    "empty.srt": "",
    "notes.txt": "These are notes, not subtitles.\n" * 20,
}


def make_subs() -> None:
    SUBS.mkdir(parents=True)
    for name, text in SUB_FILES.items():
        (SUBS / name).write_text(text, encoding="utf-8")


def sub(name: str) -> str:
    return str(SUBS / name)


def ffprobe_says(file: str) -> str:
    """What ffprobe prints for the question the window asks of an external subtitle file ("" when it fails)."""
    done = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "s:0", "-show_entries",
                           "stream=codec_name,codec_long_name,codec_type:stream_tags=language", "-of", "json", file], capture_output=True, text=True)
    return done.stdout if done.returncode == 0 else ""


class DrivenSource(source_settings_module.SourceSettingsDialog):
    """The source settings window with a user's hands on it: it sets what `pending` names instead of waiting."""

    pending: dict = {}
    done = False

    def exec(self) -> int:
        wanted = DrivenSource.pending
        own, other = ("correlation_ref_track", "correlation_source_track") if self.is_source1 else ("correlation_source_track", "correlation_ref_track")
        if other in wanted or (self.is_source1 and "use_source_separation" in wanted):
            return 0  # the window has no control for it
        if wanted.get("reset"):
            self._reset_to_defaults()
        if own in wanted:
            combo = self.source_track_combo
            index = next((i for i in range(combo.count()) if combo.itemData(i) == wanted[own]), -1)
            if index < 0:
                return 0
            combo.setCurrentIndex(index)
        if "use_source_separation" in wanted:
            self.use_separation_cb.setChecked(wanted["use_source_separation"])
        DrivenSource.done = True
        return 1


source_settings_module.SourceSettingsDialog = DrivenSource  # the set-up window opens this one


def source_has_settings(dialog: ManualSelectionDialog, source: str) -> bool:
    """As the source's menu decides whether to offer "Clear Source Settings" (_show_source_context_menu)."""
    current = dialog.source_settings.get(source, {})
    if source == "Source 1":
        return current.get("correlation_ref_track") is not None
    return bool(current.get("correlation_source_track") is not None or current.get("use_source_separation"))


def allowed_options(w) -> list[str]:
    """The settings a user can change in the track settings of a row."""
    codec = (w.codec_id or "").upper()
    names = ["custom_lang", "custom_name"]
    if w.track_type == "audio" and "A_FLAC" not in codec and any(p in codec for p in ("A_PCM", "A_MS/ACM", "A_TRUEHD", "A_MLP", "A_DTS")):
        names.append("convert_to_flac")
    if w.track_type == "subtitles":
        names += ["rescale", "size_multiplier"]
        if "VOBSUB" in codec or "PGS" in codec:
            names.append("perform_ocr")
        if "S_TEXT/UTF8" in codec:
            names.append("convert_to_ass")
    return names


def widgets_of(dialog: ManualSelectionDialog) -> list:
    return [dialog.final_list.itemWidget(dialog.final_list.item(i)) for i in range(dialog.final_list.count())]


def shown(dialog: ManualSelectionDialog) -> list:
    """The rows as the window shows them: which track, and the three boxes."""
    return [[w.track_data.get("source"), w.track_type, w.track_data.get("id"), w.cb_default.isChecked(),
             w.cb_forced.isChecked() if w.track_type == "subtitles" else False, w.cb_name.isChecked(),
             None if w.sync_to_combo.isHidden() else w.sync_to_combo.currentData(), bool(w.track_data.get("is_generated"))] for w in widgets_of(dialog)]


def default_click_is_as_native(dialog: ManualSelectionDialog, row: int) -> bool:
    """Would Python's window do with this click what a click plainly means (the ticked row gets it)?"""
    rows = widgets_of(dialog)
    w = rows[row]
    if w.cb_default.isChecked():
        return False  # unticking: Python ticks it again
    return not any(o.cb_default.isChecked() for o in rows[:row] if o.track_type == w.track_type)


def forced_click_is_as_native(dialog: ManualSelectionDialog, row: int) -> bool:
    rows = widgets_of(dialog)
    w = rows[row]
    if w.cb_forced.isChecked():
        return True  # unticking works
    return not any(o.cb_forced.isChecked() for o in rows[:row] if o.track_type == "subtitles")


def do_step(dialog: ManualSelectionDialog, step: dict) -> bool:
    """One step done in the window as a user does it. False: it cannot be done there."""
    (what, to), = step.items()
    rows = widgets_of(dialog)
    if what == "add":
        source, tid = to
        lst = dialog.source_lists.get(source)
        if source == "External":  # a file of the external list, by its place there (each is track 0 of its own file)
            item = dialog.external_list.item(tid) if 0 <= tid < dialog.external_list.count() else None
        else:
            item = next((lst.item(i) for i in range(lst.count()) if lst.item(i).data(Qt.ItemDataRole.UserRole)["id"] == tid), None) if lst else None
        if item is None or not (item.flags() & Qt.ItemFlag.ItemIsEnabled):
            return False
        dialog._on_double_clicked_source(item)
    elif what == "external":
        # "Add External Subtitle(s)...": the file picked, the window looks at it with ffprobe and lists it (or says why not)
        before = dialog.external_list.count()
        dialog_ui.QFileDialog.getOpenFileNames = staticmethod(lambda *a, **k: ([to], ""))
        dialog._add_external_subtitles()
        if dialog.external_list.count() == before:
            return False
    elif what == "sync-to":
        row, source = to
        if not 0 <= row < len(rows) or rows[row].sync_to_combo.isHidden():
            return False  # the list is shown for an external subtitle only
        index = rows[row].sync_to_combo.findData(source)
        if index < 0:
            return False
        rows[row].sync_to_combo.setCurrentIndex(index)
    elif what == "signs":
        source, tid = to
        if source == "External":
            item = dialog.external_list.item(tid) if 0 <= tid < dialog.external_list.count() else None
        else:
            lst = dialog.source_lists.get(source)
            item = next((lst.item(i) for i in range(lst.count()) if lst.item(i).data(Qt.ItemDataRole.UserRole)["id"] == tid), None) if lst else None
        track = item.data(Qt.ItemDataRole.UserRole) if item is not None else None
        # the menu has "Create Signs Track..." for a text subtitle track only (SourceList._show_context_menu)
        if track is None or track.get("type") != "subtitles" or track.get("codec_id", "").upper() not in ("S_TEXT/UTF8", "S_TEXT/ASS", "S_TEXT/SSA"):
            return False
        dialog_ui.QMessageBox.information = staticmethod(lambda *a, **k: None)  # (the window tells of it in a message box)
        dialog._create_generated_track(track)
    elif what in ("default", "forced", "name", "remove"):
        if not 0 <= to < len(rows):
            return False
        if what == "default":
            assert default_click_is_as_native(dialog, to), "a step the native app does otherwise: see python_defects"
            rows[to].cb_default.click()
        elif what == "forced":
            if rows[to].track_type != "subtitles":
                return False  # the box is not shown
            assert forced_click_is_as_native(dialog, to), "a step the native app does otherwise: see python_defects"
            rows[to].cb_forced.click()
        elif what == "name":
            rows[to].cb_name.click()
        else:
            dialog.final_list.takeItem(to)  # the Delete key, the menu's Delete
    elif what == "move":
        row, by = to
        if not 0 <= row < len(rows) or by not in (-1, 1):
            return False
        if 0 <= row + by < len(rows):  # as a drag moves a row
            assert dialog.final_list.model().moveRow(QModelIndex(), row, QModelIndex(), row - 1 if by < 0 else row + 2)
    elif what == "options":
        row, options = to
        if not 0 <= row < len(rows):
            return False
        # the row's "Settings..." button: Python's own track settings window opens, the controls are set as a user
        # sets them, OK; then the row takes the window's answer (TrackWidget._open_settings_dialog, all of it)
        DrivenSettings.pending, DrivenSettings.done = options, False
        rows[row]._open_settings_dialog()
        if not DrivenSettings.done:
            return False  # a control that is greyed out or not shown, or a language the list has not
    elif what == "attachments":
        for source, box in dialog.attachment_checkboxes.items():
            box.setChecked(source in to)
    elif what == "chapters":
        combo = dialog.chapter_source_combo
        index = next((i for i in range(combo.count()) if combo.itemData(i) == to), -1)
        if index < 0 or not (combo.model().item(index).flags() & Qt.ItemFlag.ItemIsEnabled):
            return False
        combo.setCurrentIndex(index)
    elif what == "source-settings":
        source = to["source"]
        if source not in dialog.track_info:
            return False
        # "Configure Correlation Settings..." on the source: Python's own source settings window opens, its controls
        # are set as a user sets them, OK; then the set-up window keeps the answer (_open_source_settings_dialog)
        DrivenSource.pending, DrivenSource.done = to, False
        dialog._open_source_settings_dialog(source)
        if not DrivenSource.done:
            return False  # a track the source has not, or a control the window has not for this kind of source
    elif what == "clear-source-settings":
        if to not in dialog.track_info or not source_has_settings(dialog, to):
            return False  # the menu has "Clear Source Settings" only for a source that has settings
        dialog._clear_source_settings(to)
    else:
        raise AssertionError(what)
    APP.processEvents()
    return True


def run_setup(manager: JobLayoutManager, name: str, info: dict, steps: list, saved: dict | None = None, probes: dict | None = None,
              sources: dict | None = None) -> dict:
    """What the queue does when a job is set up: the window opened (on the saved layout, when there is one), the steps, OK, the layout saved."""
    PROBES.clear()
    PROBES.update({path: probe_of(p) for path, p in (probes or {}).items()})
    sources = sources or sources_of(info)
    job_id = manager.generate_job_id(sources)
    manager.delete_layout(job_id)
    logic = JobQueueLogic.__new__(JobQueueLogic)
    previous = logic._convert_enhanced_to_dialog_format(copy.deepcopy(saved["enhanced_layout"])) if saved else []
    dialog = ManualSelectionDialog(copy.deepcopy(info), config=CONFIG, log_callback=SAID.append, previous_layout=previous,
                                   previous_attachment_sources=saved.get("attachment_sources", []) if saved else [],
                                   previous_source_settings=copy.deepcopy(saved.get("source_settings", {})) if saved else {},
                                   previous_chapter_source=saved.get("chapter_source", "Source 1") if saved else "Source 1")
    dialog.show()
    APP.processEvents()
    combo = dialog.chapter_source_combo
    opened = {"listed": dialog.available_sources, "rows": shown(dialog),
              "attachments": [key for key, box in dialog.attachment_checkboxes.items() if box.isChecked()],
              "chapter_source": combo.currentData(),
              "chapter_choices": [[combo.itemData(i), bool(combo.model().item(i).flags() & Qt.ItemFlag.ItemIsEnabled), combo.itemText(i)] for i in range(combo.count())]}
    refused = [i for i, step in enumerate(steps) if not do_step(dialog, step)]
    before_ok = shown(dialog)
    dialog.accept()
    layout, attachments, source_settings = dialog.get_manual_layout_and_attachment_sources()
    chapter_source = dialog.get_chapter_source()
    file = None
    if layout:  # the queue saves nothing for a window accepted with no row
        assert manager.save_job_layout(job_id, layout, attachments, sources, info, source_settings=source_settings, chapter_source=chapter_source)
        file = json.loads((manager.layouts_dir / f"{job_id}.json").read_text(encoding="utf-8"))
        assert LayoutValidator().validate(file) == (True, "Valid")
        del file["saved_timestamp"]
    dialog.deleteLater()
    APP.processEvents()
    return {"name": name, "sources": pairs(sources), "tracks": pairs(info), "saved": saved, "probes": probes or {}, "steps": steps, "opened": opened,
            "refused": refused, "before_ok": before_ok, "file": file}


BASE = [("Source 1", [("video", "V_MPEG4/ISO/AVC"), ("audio", "A_AC3", "jpn"), ("audio", "A_DTS", "eng"), ("subtitles", "S_TEXT/ASS", "eng", "Full"),
                      ("subtitles", "S_TEXT/UTF8", "eng", "Signs")]),
        ("Source 2", [("video", "V_MPEG2"), ("audio", "A_TRUEHD", "eng"), ("subtitles", "S_HDMV/PGS", "eng"), ("subtitles", "S_VOBSUB", "ger")]),
        ("Source 3", [("audio", "A_FLAC", "jpn", "Commentary")])]


def every(info: dict) -> list:
    """Every track that can be taken, added in the sources' order."""
    return [{"add": [source, t["id"]]} for source, tracks in info.items() for t in tracks if not (t["type"] == "video" and source != "Source 1")]


def random_steps(info: dict, count: int) -> list:
    """Steps picked at random, each one that the Python window does as a click plainly means (the others are python_defects)."""
    PROBES.clear()
    dialog = ManualSelectionDialog(copy.deepcopy(info), config=CONFIG, log_callback=SAID.append)
    dialog.show()
    APP.processEvents()
    steps = []
    takeable = [[source, t["id"]] for source, tracks in info.items() for t in tracks]
    for _ in range(count):
        rows = widgets_of(dialog)
        kind = RNG.choice(["add"] * 5 + ["default", "default", "forced", "forced", "name", "move", "move", "remove", "options", "attachments", "source-settings"])
        externals = dialog.external_list.count()
        if kind == "add" and RNG.random() < 0.08:
            step = {"external": sub(RNG.choice(list(SUB_FILES)))}
        elif kind == "add" and externals and RNG.random() < 0.25:
            step = {"add": ["External", RNG.randrange(externals + 1)]}
        elif kind == "add" and RNG.random() < 0.12:
            step = {"signs": RNG.choice(takeable + ([["External", RNG.randrange(externals)]] if externals else []))}
        elif kind == "name" and rows and RNG.random() < 0.4:
            step = {"sync-to": [RNG.randrange(len(rows)), RNG.choice(list(info) + ["Source 9"])]}
        elif kind == "add" and takeable:
            step = {"add": RNG.choice(takeable)}
        elif kind in ("default", "forced", "name", "remove") and rows:
            row = RNG.randrange(len(rows))
            if kind == "default" and not default_click_is_as_native(dialog, row):
                continue
            if kind == "forced" and rows[row].track_type == "subtitles" and not forced_click_is_as_native(dialog, row):
                continue
            step = {kind: row}
        elif kind == "move" and rows:
            step = {"move": [RNG.randrange(len(rows)), RNG.choice([-1, 1])]}
        elif kind == "options" and rows:
            row = RNG.randrange(len(rows))
            every_name = ["perform_ocr", "convert_to_ass", "convert_to_flac", "rescale", "size_multiplier", "custom_lang", "custom_name"]
            can = allowed_options(rows[row])
            names = RNG.sample(can, RNG.randint(1, min(4, len(can))))
            if RNG.random() < 0.15:
                names.append(RNG.choice(every_name))  # now and then one the row's kind may not have
            values = {"size_multiplier": RNG.choice([1.0, 0.5, 1.25, 2.0, 0.333, 9.999, 10.0, 0.1, 1.005, 0.0, 12.5, -3.0]),
                      "custom_lang": RNG.choice(["", "eng", "jpn", "und", "deu", "fra", "pt-BR"] if RNG.random() < 0.3 else ["", "eng", "jpn", "und", "deu", "fra"]),
                      "custom_name": RNG.choice(["", "Signs", "Full “Subs”", "日本語", "  spaced  ", " "])}
            step = {"options": [row, {n: values.get(n, RNG.random() < 0.6) for n in dict.fromkeys(names)}]}
        elif kind == "attachments":
            step = {"attachments": RNG.sample(list(info), RNG.randint(0, len(info)))}
        elif kind == "source-settings":
            source = RNG.choice(list(info))
            audio = sum(1 for t in info[source] if t["type"] == "audio")
            # mostly a track the source has; now and then one it has not
            track = RNG.choice([None, *range(audio), *range(audio)] + ([audio] if RNG.random() < 0.15 else []))
            if RNG.random() < 0.15:
                step = {"clear-source-settings": source}
            elif source == "Source 1":
                step = {"source-settings": {"source": source, "correlation_ref_track": track}}
            else:
                step = {"source-settings": {"source": source, **({"correlation_source_track": track} if RNG.random() < 0.8 else {}),
                                            **({"use_source_separation": RNG.random() < 0.5} if RNG.random() < 0.8 else {}),
                                            **({"reset": True} if RNG.random() < 0.1 else {})}}
        else:
            continue
        do_step(dialog, step)
        steps.append(step)
    dialog.deleteLater()
    APP.processEvents()
    return steps


# A subtitle file added in the window (ManualSelectionDialog._add_external_subtitles makes the track; it has no
# channel count and no description), as a saved layout holds it.
EXTERNAL_ROW = {"source": "External", "original_path": "/subs/extra.srt", "id": 0, "type": "subtitles", "codec_id": "S_TEXT/UTF8", "lang": "eng", "name": "extra", "is_default": False, "apply_track_name": True, "is_forced_display": False, "perform_ocr": False, "convert_to_ass": True, "convert_to_flac": False, "rescale": False, "size_multiplier": 1.0, "style_patch": None, "font_replacements": None, "sync_to": "Source 2", "custom_lang": "", "custom_name": "", "is_generated": False, "source_track_id": None, "filter_config": None, "original_style_list": [], "sync_exclusion_styles": [], "sync_exclusion_mode": "exclude", "sync_exclusion_original_style_list": [], "user_order_index": 8, "position_in_source_type": 0}


def setup_cases(manager: JobLayoutManager) -> list[dict]:
    cases = []
    base = info_of(*BASE)
    s = sources_of(base)
    good = {s["Source 1"]: GOOD, s["Source 2"]: GOOD, s["Source 3"]: GOOD}

    def case(name, info, steps, **more):
        cases.append(run_setup(manager, name, info, steps, **more))
        return cases[-1]

    case("nothing taken", base, [])
    case("every track in order", base, every(base))
    case("video of another source is not taken", base, [{"add": ["Source 2", 0]}, {"add": ["Source 1", 0]}])
    case("a track that is not there", base, [{"add": ["Source 1", 9]}, {"add": ["Source 4", 0]}, {"add": ["Source 1", 1]}])
    case("the same track twice", base, [{"add": ["Source 1", 1]}, {"add": ["Source 1", 1]}, {"add": ["Source 1", 3]}])
    case("no audio marked Default: the first gets it", base, [{"add": ["Source 1", 3]}, {"add": ["Source 1", 2]}, {"add": ["Source 2", 1]}])
    case("no subtitle marked Default: none gets it", base, [{"add": ["Source 1", 3]}, {"add": ["Source 1", 4]}])
    case("no audio at all", base, [{"add": ["Source 1", 0]}, {"add": ["Source 1", 3]}])
    case("Default ticked on the second audio and the first subtitle", base, every(base) + [{"default": 2}, {"default": 3}])
    case("Default moved up", base, every(base) + [{"default": 5}, {"default": 2}, {"default": 1}])
    case("Default on video", base, every(base) + [{"default": 0}])
    case("Forced on one subtitle, taken off again, put on another", base, every(base) + [{"forced": 4}, {"forced": 4}, {"forced": 3}])
    case("Forced on a row that is no subtitle", base, every(base) + [{"forced": 1}, {"forced": 0}, {"forced": 6}])
    case("Set Name on rows", base, every(base) + [{"name": 0}, {"name": 3}, {"name": 3}, {"name": 5}])
    case("rows moved", base, every(base) + [{"move": [0, 1]}, {"move": [7, -1]}, {"move": [3, -1]}, {"move": [3, -1]}, {"move": [0, -1]}, {"move": [7, 1]}])
    case("rows removed", base, every(base) + [{"remove": 0}, {"remove": 6}, {"remove": 2}, {"remove": 40}])
    case("a row that is not there", base, [{"add": ["Source 1", 1]}, {"default": 3}, {"name": 1}, {"move": [5, 1]}, {"options": [2, {"rescale": True}]}])
    case("the first audio removed after it was Default", base, every(base) + [{"default": 1}, {"remove": 1}])
    # rows after every(base): 0 video, 1 AC-3, 2 DTS, 3 ASS, 4 SRT, 5 TrueHD, 6 PGS, 7 VobSub, 8 FLAC
    case("track settings: what each kind of track can have", base, every(base) + [
        {"options": [0, {"custom_lang": "jpn", "custom_name": "Main feature"}]},
        {"options": [2, {"convert_to_flac": True, "custom_lang": "eng", "custom_name": "  Main  "}]}, {"options": [5, {"convert_to_flac": True}]},
        {"options": [3, {"rescale": True, "size_multiplier": 1.5, "custom_name": "Full"}]}, {"options": [4, {"convert_to_ass": True, "custom_lang": "und"}]},
        {"options": [6, {"perform_ocr": True, "rescale": True}]}, {"options": [7, {"perform_ocr": True, "size_multiplier": 0.85}]}])
    case("track settings: what a kind of track cannot have", base, every(base) + [
        {"options": [1, {"convert_to_flac": True}]}, {"options": [8, {"convert_to_flac": True}]},  # AC-3 is no lossless codec; FLAC is FLAC already
        {"options": [0, {"convert_to_flac": True}]}, {"options": [3, {"convert_to_flac": True}]},  # video, subtitles
        {"options": [3, {"perform_ocr": True}]}, {"options": [4, {"perform_ocr": True}]}, {"options": [2, {"perform_ocr": True}]},  # no image track
        {"options": [3, {"convert_to_ass": True}]}, {"options": [6, {"convert_to_ass": True}]}, {"options": [0, {"convert_to_ass": False}]},  # no SRT
        {"options": [1, {"rescale": True}]}, {"options": [0, {"size_multiplier": 1.2}]}, {"options": [5, {"size_multiplier": 1.0}]},
        {"options": [2, {"custom_lang": "fre"}]}, {"options": [3, {"custom_lang": "pt-BR"}]}, {"options": [3, {"custom_lang": "ENG"}]},  # not in the list
        {"options": [2, {"convert_to_flac": True, "rescale": True}]},  # one of two cannot be had: neither is set
        {"options": [6, {"perform_ocr": True, "convert_to_flac": False}]}])
    case("track settings on every kind of row, all at once", base, every(base) + [
        {"options": [row, {"perform_ocr": True, "convert_to_ass": True, "convert_to_flac": True, "rescale": True, "size_multiplier": 1.5,
                           "custom_lang": "fra", "custom_name": "Renamed"}]} for row in range(9)])
    case("track settings taken back", base, every(base) + [
        {"options": [6, {"perform_ocr": True, "rescale": True, "custom_lang": "deu", "custom_name": "X"}]},
        {"options": [6, {"perform_ocr": False, "rescale": False, "custom_lang": "", "custom_name": "   "}]},
        {"options": [2, {"convert_to_flac": True}]}, {"options": [2, {"convert_to_flac": False}]}])
    case("track settings: a name with space around it, a name of nothing but space", base, every(base) + [
        {"options": [3, {"custom_name": "\t Signs & Songs \n"}]}, {"options": [4, {"custom_name": " \u3000 "}]}, {"options": [1, {"custom_name": "a  b"}]}])
    for size in (0.1, 0.09, 0.0, -1.0, 10.0, 10.004, 10.01, 99.0, 1.005, 1.004999, 2.675, 0.125, 0.135, 3.14159, 1.0, 0.105, 7.995):
        case(f"a subtitle's size of {size}", base, [{"add": ["Source 1", 1]}, {"add": ["Source 1", 3]}, {"options": [1, {"size_multiplier": size}]},
                                                    {"options": [0, {"size_multiplier": size}]}])
    case("attachments from two sources", base, every(base) + [{"attachments": ["Source 3", "Source 1"]}])
    case("attachments set and unset", base, every(base) + [{"attachments": ["Source 2"]}, {"attachments": []}])
    case("attachments from a source the job has not", base, every(base) + [{"attachments": ["Source 9", "Source 2"]}])
    case("chapters: no video can be looked at", base, every(base) + [{"chapters": "Source 2"}, {"chapters": "Source 3"}])
    case("chapters: none", base, every(base) + [{"chapters": "None"}], probes=good)
    case("chapters from another source", base, every(base) + [{"chapters": "Source 2"}], probes=good)
    case("chapters from another source and back", base, every(base) + [{"chapters": "Source 3"}, {"chapters": "Source 1"}], probes=good)
    case("chapters from a source the job has not", base, every(base) + [{"chapters": "Source 7"}], probes=good)
    case("chapters: a DVD cannot give them", base, every(base) + [{"chapters": "Source 2"}, {"chapters": "Source 3"}],
         probes={**good, s["Source 2"]: {**GOOD, "codec_name": "mpeg2video", "width": 720, "height": 480}})
    case("chapters: Source 1 has no video to look at", base, every(base) + [{"chapters": "Source 2"}], probes={s["Source 2"]: GOOD, s["Source 3"]: GOOD})
    case("source settings", base, every(base) + [
        {"source-settings": {"source": "Source 1", "correlation_ref_track": 1}},
        {"source-settings": {"source": "Source 2", "correlation_source_track": 0, "use_source_separation": True}},
        {"source-settings": {"source": "Source 3", "correlation_source_track": None, "use_source_separation": True}}])
    case("source settings set back to none", base, every(base) + [
        {"source-settings": {"source": "Source 1", "correlation_ref_track": 1}}, {"source-settings": {"source": "Source 1", "correlation_ref_track": None}},
        {"source-settings": {"source": "Source 2", "correlation_source_track": 0, "use_source_separation": False}},
        {"source-settings": {"source": "Source 2", "correlation_source_track": None, "use_source_separation": False}},
        {"source-settings": {"source": "Source 3", "correlation_source_track": 0}}])
    case("source settings of a source the job has not", base, every(base) + [{"source-settings": {"source": "Source 5", "correlation_source_track": 0}}])
    # (Source 1 has two audio tracks, 0 and 1; Source 2 and Source 3 one each)
    case("source settings: what a source cannot have", base, every(base) + [
        {"source-settings": {"source": "Source 1", "correlation_ref_track": 2}}, {"source-settings": {"source": "Source 1", "correlation_ref_track": -1}},
        {"source-settings": {"source": "Source 2", "correlation_source_track": 1}}, {"source-settings": {"source": "Source 3", "correlation_source_track": 9,
                                                                                                            "use_source_separation": True}},
        {"source-settings": {"source": "Source 1", "use_source_separation": True}}, {"source-settings": {"source": "Source 1", "correlation_source_track": 0}},
        {"source-settings": {"source": "Source 2", "correlation_ref_track": 0}}, {"source-settings": {"source": "Source 2", "correlation_ref_track": None}},
        {"clear-source-settings": "Source 1"}, {"clear-source-settings": "Source 9"}])
    case("source settings: one thing changed, the other left", base, every(base) + [
        {"source-settings": {"source": "Source 2", "correlation_source_track": 0}}, {"source-settings": {"source": "Source 2", "use_source_separation": True}},
        {"source-settings": {"source": "Source 3", "use_source_separation": True}}, {"source-settings": {"source": "Source 3", "correlation_source_track": 0}},
        {"source-settings": {"source": "Source 3", "use_source_separation": False}}])
    case("source settings: Reset, and cleared from the menu", base, every(base) + [
        {"source-settings": {"source": "Source 1", "correlation_ref_track": 1}}, {"source-settings": {"source": "Source 2", "correlation_source_track": 0,
                                                                                                         "use_source_separation": True}},
        {"source-settings": {"source": "Source 3", "use_source_separation": True}},
        {"source-settings": {"source": "Source 2", "reset": True}}, {"source-settings": {"source": "Source 3", "reset": True, "correlation_source_track": 0}},
        {"clear-source-settings": "Source 1"}, {"clear-source-settings": "Source 1"}, {"clear-source-settings": "Source 2"}])

    # ---- subtitle files that are in no source; tracks made of another's lines ----
    case("external subtitles: files added and taken", base, every(base) + [
        {"external": sub("a.srt")}, {"external": sub("b.ass")}, {"external": sub("Näme with spaces.srt")}, {"external": sub("old.ssa")},
        {"add": ["External", 0]}, {"add": ["External", 1]}, {"add": ["External", 1]}, {"add": ["External", 2]}, {"add": ["External", 3]},
        {"sync-to": [10, "Source 2"]}, {"sync-to": [11, "Source 3"]}, {"sync-to": [11, "Source 1"]}, {"sync-to": [12, "Source 2"]},
        {"default": 9}, {"forced": 12}, {"name": 10}, {"move": [9, -1]}])
    case("external subtitles: what cannot be done", base, every(base) + [
        {"external": sub("notes.txt")}, {"external": sub("empty.srt")}, {"external": sub("missing.srt")}, {"add": ["External", 0]},
        {"external": sub("a.srt")}, {"add": ["External", 1]}, {"add": ["External", -1]}, {"add": ["External", 0]},
        {"sync-to": [3, "Source 2"]}, {"sync-to": [1, "Source 2"]}, {"sync-to": [9, "Source 9"]}, {"sync-to": [30, "Source 2"]}])
    case("external subtitles: a file of another kind (WebVTT)", base, [{"external": sub("c.vtt")}, {"add": ["External", 0]}, {"add": ["Source 1", 1]}])
    case("external subtitles: their track settings", base, every(base) + [
        {"external": sub("a.srt")}, {"external": sub("b.ass")}, {"add": ["External", 0]}, {"add": ["External", 1]},
        {"options": [9, {"convert_to_ass": True, "custom_lang": "eng", "custom_name": "Extra"}]}, {"options": [10, {"rescale": True, "size_multiplier": 1.2}]},
        {"options": [10, {"convert_to_ass": True}]}, {"options": [9, {"perform_ocr": True}]}])
    case("only an external subtitle taken", base, [{"external": sub("b.ass")}, {"add": ["External", 0]}])
    case("signs tracks", base, every(base) + [
        {"signs": ["Source 1", 3]}, {"signs": ["Source 1", 4]}, {"signs": ["Source 1", 3]},
        {"default": 9}, {"forced": 10}, {"name": 9}, {"options": [9, {"rescale": True, "custom_name": "Signs"}]}, {"move": [11, -1]}])
    case("signs tracks: what cannot be done", base, every(base) + [
        {"signs": ["Source 1", 1]}, {"signs": ["Source 1", 0]}, {"signs": ["Source 2", 2]}, {"signs": ["Source 2", 3]}, {"signs": ["Source 1", 9]},
        {"signs": ["Source 7", 0]}, {"signs": ["External", 0]}])
    case("a signs track of an external subtitle", base, every(base) + [
        {"external": sub("b.ass")}, {"external": sub("c.vtt")}, {"signs": ["External", 0]}, {"signs": ["External", 1]}, {"add": ["External", 0]},
        {"sync-to": [9, "Source 2"]}, {"sync-to": [10, "Source 3"]}])
    case("a signs track without the track it is made of", base, [{"add": ["Source 1", 1]}, {"signs": ["Source 1", 3]}])

    empty_source = info_of(("Source 1", [("video", "V_MPEG4/ISO/AVC"), ("audio", "A_AC3", "jpn")]), ("Source 2", []))
    case("a source with no track", empty_source, every(empty_source) + [{"attachments": ["Source 2"]}, {"chapters": "Source 2"}])
    many = info_of(*[(f"Source {n}", [("audio", "A_AC3", "eng"), ("subtitles", "S_TEXT/ASS", "eng")]) for n in (1, 2, 10, 3)])
    case("sources listed by their number", many, every(many) + [{"attachments": ["Source 10", "Source 3", "Source 2"]}])
    odd = info_of(("Source 1", [("video", "V_AVC"), ("audio", 'A_"x"\\y', "日本語", "Näme “q”\t!"), ("subtitles", "S_TEXT/ASS", "é", "😀 line\\n")]))
    case("text that needs care in the file", odd, every(odd) + [{"options": [2, {"custom_name": "𝒳 \"quoted\" \\ back/slash\u0001", "custom_lang": "und"}]}])
    for n in range(40):
        info = random_info(RNG.randint(1, 3))
        case(f"random {n}", info, random_steps(info, RNG.randint(4, 30)))

    # ---- a job set up before, opened again ----
    full = case("saved: every track, some boxes", base, every(base) + [
        {"default": 2}, {"default": 4}, {"forced": 3}, {"name": 1}, {"name": 6},
        {"options": [3, {"rescale": True, "size_multiplier": 1.25, "custom_name": "Dialogue"}]}, {"options": [4, {"convert_to_ass": True}]},
        {"options": [2, {"convert_to_flac": True, "custom_lang": "eng"}]}, {"options": [6, {"perform_ocr": True}]},
        {"move": [7, -1]}, {"attachments": ["Source 1", "Source 2"]}, {"chapters": "Source 2"},
        {"source-settings": {"source": "Source 2", "correlation_source_track": 0, "use_source_separation": True}}], probes=good)["file"]
    case("reopened as it is", base, [], saved=full, probes=good)
    case("reopened and changed", base, [{"remove": 0}, {"default": 0}, {"forced": 2}, {"forced": 3}, {"add": ["Source 1", 0]}, {"move": [8, -1]},
                                        {"attachments": ["Source 3"]}, {"chapters": "None"}], saved=full, probes=good)
    case("reopened: the chapter source can no longer give them", base, [], saved=full)
    case("reopened: the file has fewer tracks now", info_of(BASE[0], ("Source 2", BASE[1][1][:2]), BASE[2]), [], saved=full, probes=good)
    case("reopened: a source's file has no tracks now", info_of(BASE[0], ("Source 2", []), BASE[2]), [], saved=full, probes=good)
    case("reopened: a source is gone", info_of(BASE[0], BASE[2]), [], saved=full, probes=good)
    case("reopened: the tracks are other tracks now",
         info_of(("Source 1", [("audio", "A_OPUS", "ger"), ("video", "V_MPEGH/ISO/HEVC"), ("subtitles", "S_HDMV/PGS", "jpn"), ("audio", "A_AAC", "fre"),
                               ("subtitles", "S_TEXT/ASS", "eng")]), BASE[1], BASE[2]), [], saved=full, probes=good)
    case("reopened: nothing of it is left", info_of(("Source 1", [])), [], saved=full, probes=good)

    def edited(change) -> dict:
        saved = copy.deepcopy(full)
        change(saved["enhanced_layout"], saved)
        return saved

    def reorder(rows, saved):
        for row in rows:
            row["user_order_index"] = 8 - row["user_order_index"]
    case("reopened: the rows by their place, not by the file's order", base, [], saved=edited(reorder), probes=good)

    def blocked(rows, saved):
        rows[0]["source"] = "Source 2"  # video of another source in a saved layout is not taken
    case("reopened: video of another source in the saved layout", base, [], saved=edited(blocked), probes=good)

    def odd_values(rows, saved):
        rows[1].update(is_forced_display=True, perform_ocr=True, convert_to_ass=True, rescale=True, size_multiplier=3.0, sync_to="Source 2")  # an audio row
        rows[3].update(convert_to_flac=True, size_multiplier=0.0, sync_to="Source 3")
        rows[4].update(size_multiplier=25.0, is_default=True)  # a second Default subtitle
        rows[5].update(size_multiplier=1.23456)
        rows[2].update(is_default=True)
        rows[1].update(is_default=True)  # two Default audio rows
        rows[6].update(is_forced_display=True)  # a second Forced subtitle
    case("reopened: values a window does not give", base, [], saved=edited(odd_values), probes=good)

    def odd_settings(rows, saved):
        rows[1].update(convert_to_flac=True, custom_lang="pt-BR")  # AC-3 cannot be FLAC; a language the list has not
        rows[3].update(perform_ocr=True, convert_to_ass=True, custom_lang="tlh")  # ASS: neither can be ticked there
        rows[2].update(custom_lang="jpn", custom_name="kept")
        rows[4].update(sync_exclusion_mode="include", sync_exclusion_original_style_list=["Default"])  # no styles named
    case("reopened: settings a window does not give, and the track settings opened on them", base, [
        {"options": [1, {"custom_name": "one"}]}, {"options": [3, {"custom_name": "three"}]}, {"options": [2, {"custom_name": ""}]},
        {"options": [4, {"rescale": True}]}], saved=edited(odd_settings), probes=good)
    case("reopened: settings a window does not give, left alone", base, [], saved=edited(odd_settings), probes=good)

    def odd_source_settings(rows, saved):
        saved["source_settings"] = {"Source 1": {"correlation_ref_track": 7}, "Source 2": {"correlation_source_track": 4, "use_source_separation": True},
                                    "Source 3": {"correlation_source_track": None, "use_source_separation": False}}
    case("reopened: source settings for tracks the sources have not, left alone", base, [], saved=edited(odd_source_settings), probes=good)
    case("reopened: source settings for tracks the sources have not, their windows opened and OK pressed", base, [
        {"source-settings": {"source": "Source 1"}}, {"source-settings": {"source": "Source 2"}}, {"clear-source-settings": "Source 3"}],
        saved=edited(odd_source_settings), probes=good)

    def kept_extras(rows, saved):
        rows[3].update(user_modified_path="/tmp/edited.ass", style_patch={"Default": {"fontsize": 48.5, "bold": True, "primarycolor": "&H00FFFFFF"}},
                       font_replacements={"Default": {"original_font": "Arial", "new_font_name": "Noto Sans", "font_file_path": "/fonts/Noto.ttf"}},
                       sync_exclusion_styles=["Signs", "OP"], sync_exclusion_mode="include", sync_exclusion_original_style_list=["Default", "OP", "Signs"],
                       pasted_warnings=["style X missing"], needs_configuration=False)
    case("reopened: what the editors left on a row is kept", base, [{"name": 3}], saved=edited(kept_extras), probes=good)

    def generated(rows, saved):
        made = dict(rows[3], is_generated=True, source_track_id=3, custom_name="Signs only", original_style_list=["Default", "Signs"],
                    filter_config={"filter_mode": "include", "filter_styles": ["Signs"], "forced_include": [4, 9], "forced_exclude": [], "kept_indices": [1, 2]})
        gone = dict(made, source_track_id=77, custom_name="made of a track that is not there")
        no_id = dict(made, source_track_id=None, custom_name="made of no track")
        rows[4:4] = [made, gone, no_id]
        for index, row in enumerate(rows):
            row["user_order_index"] = index
    case("reopened: generated tracks", base, [], saved=edited(generated), probes=good)

    def external(rows, saved):
        rows.append(dict(EXTERNAL_ROW))
    case("reopened: an external subtitle in the saved layout", base, [], saved=edited(external), probes=good)

    def lean(rows, saved):
        for row in rows:  # a file that holds only what a layout must
            for key in list(row):
                if key not in ("source", "id", "type", "user_order_index", "original_path", "codec_id", "lang", "name", "audio_channels", "description"):
                    del row[key]
        del saved["attachment_sources"], saved["source_settings"], saved["chapter_source"]
    case("reopened: a file with only what a layout must hold", base, [], saved=edited(lean), probes=good)

    # what the window saved with external subtitles and signs tracks in it, opened again
    for name in ("external subtitles: files added and taken", "signs tracks", "a signs track of an external subtitle",
                 "a signs track without the track it is made of"):
        saved = next(c for c in cases if c["name"] == name)["file"]
        case(f"reopened: {name}", base, [], saved=saved, probes=good)
        case(f"reopened and gone on with: {name}", base, [{"signs": ["Source 1", 4]}, {"external": sub("a.srt")}, {"add": ["External", 0]}, {"name": 1}],
             saved=saved, probes=good)

    for n in range(25):
        info = random_info(RNG.randint(1, 3))
        first = run_setup(manager, "", info, random_steps(info, RNG.randint(6, 30)))["file"]
        if first is None:
            continue
        now = copy.deepcopy(info)
        for tracks in now.values():  # the files are not quite what they were
            if tracks and RNG.random() < 0.4:
                del tracks[RNG.randrange(len(tracks))]
            if RNG.random() < 0.3:
                RNG.shuffle(tracks)
        case(f"random reopened {n}", now, [], saved=first)
    return cases


def defect_cases() -> list[dict]:
    """What the Python window does where the native app does not follow it."""
    base = info_of(*BASE)
    out = []

    def run(name: str, steps: list, act) -> None:
        PROBES.clear()
        dialog = ManualSelectionDialog(copy.deepcopy(base), config=CONFIG, log_callback=SAID.append)
        dialog.show()
        APP.processEvents()
        for step in every(base):
            do_step(dialog, step)
        for step in steps[len(every(base)):]:
            act(dialog, step)
            APP.processEvents()
        rows = [None if w is None else [w.track_data["id"], w.cb_default.isChecked(), w.cb_forced.isChecked()] for w in widgets_of(dialog)]
        try:
            dialog.accept()
            accepted = True
        except AttributeError:
            accepted = False
        out.append({"name": name, "sources": pairs(sources_of(base)), "tracks": pairs(base), "steps": steps, "python_rows": rows, "python_ok": accepted})
        dialog.deleteLater()
        APP.processEvents()

    def click(dialog, step):
        (what, row), = step.items()
        getattr(widgets_of(dialog)[row], "cb_default" if what == "default" else "cb_forced").click()

    def menu_move(dialog, step):
        row, by = step["move"]
        dialog.final_list.setCurrentRow(row)
        dialog.final_list._move_by(by)

    run("Default ticked below the row that has it", every(base) + [{"default": 1}, {"default": 2}], click)
    run("the Default unticked", every(base) + [{"default": 1}, {"default": 1}], click)
    run("Forced ticked below the subtitle that has it", every(base) + [{"forced": 3}, {"forced": 4}], click)
    run("Move Up from the menu", every(base) + [{"move": [2, -1]}], menu_move)
    return out


# ---------------------------------------------------------------- paste

def paste_cases(manager: JobLayoutManager, setups: list[dict]) -> list[dict]:
    by_name = {c["name"]: c for c in setups}
    logic = JobQueueLogic.__new__(JobQueueLogic)
    out = []

    def paste(name: str, copied: dict, target_info: dict, target_sources: dict | None = None) -> None:
        target_sources = target_sources or {source: path.replace("Show - 01", "Show - 02") for source, path in sources_of(target_info).items()}
        target_info = copy.deepcopy(target_info)
        for source, tracks in target_info.items():
            for t in tracks:
                t["original_path"] = target_sources[source]
        target_sig = manager.signature_gen.generate_structure_signature(target_info)
        compatible = bool(manager.signature_gen.structures_are_compatible(copied["structure_signature"], target_sig))
        file = None
        if compatible:
            new_layout = logic._replace_paths_in_layout(copied["enhanced_layout"], target_sources)
            target_id = manager.generate_job_id(target_sources)
            assert manager.save_job_layout(target_id, new_layout, copied["attachment_sources"], target_sources, target_info,
                                           source_settings=copied.get("source_settings", {}), chapter_source=copied.get("chapter_source", "Source 1"))
            file = json.loads((manager.layouts_dir / f"{target_id}.json").read_text(encoding="utf-8"))
            del file["saved_timestamp"]
        out.append({"name": name, "copied": copied, "target_sources": pairs(target_sources), "target_tracks": pairs(target_info), "compatible": compatible,
                    "file": file})

    base = info_of(*BASE)
    full = by_name["saved: every track, some boxes"]["file"]
    paste("onto a job with the same tracks", full, base)
    paste("onto itself", full, base, sources_of(base))

    def changed(change) -> dict:
        info = copy.deepcopy(base)
        change(info)
        return info

    paste("another codec", full, changed(lambda i: i["Source 1"][1].update(codec_id="A_EAC3")))
    paste("another language", full, changed(lambda i: i["Source 2"][2].update(lang="jpn")))
    paste("another track id", full, changed(lambda i: i["Source 1"][4].update(id=7)))
    paste("another name and description only", full, changed(lambda i: i["Source 1"][3].update(name="Other", description="other", audio_channels=6)))
    paste("one track more", full, changed(lambda i: i["Source 3"].append(track("Source 3", 1, "audio", "A_AC3", "eng"))))
    paste("one track fewer", full, changed(lambda i: i["Source 2"].pop()))
    paste("one source fewer", full, changed(lambda i: i.pop("Source 3")))
    paste("one source more", full, changed(lambda i: i.update({"Source 4": []})))
    paste("the same tracks in another order between kinds", full, changed(lambda i: i["Source 1"].insert(0, i["Source 1"].pop(3))))
    paste("two audio tracks the other way round", full, changed(lambda i: i["Source 1"].insert(1, i["Source 1"].pop(2))))
    paste("a kind of track that is none of the three, more", full, changed(lambda i: i["Source 1"].append(track("Source 1", 5, "buttons", "B_VOBBTN"))))
    paste("what the editors left on rows", by_name["reopened: what the editors left on a row is kept"]["file"], base)
    paste("generated tracks", by_name["reopened: generated tracks"]["file"], base)
    external = copy.deepcopy(full)
    external["enhanced_layout"].append(dict(EXTERNAL_ROW))
    paste("an external subtitle keeps its file", external, base)
    for name in ("external subtitles: files added and taken", "signs tracks", "a signs track of an external subtitle"):
        paste(f"{name}, pasted", by_name[name]["file"], base)
    lean = copy.deepcopy(full)
    del lean["source_settings"], lean["chapter_source"]
    paste("a copied layout without source settings and chapter source", lean, base)
    no_hash = copy.deepcopy(full)
    no_hash["structure_signature"]["hash"] = ""
    paste("a copied layout with no hash", no_hash, base)
    for c in setups:
        if c["name"].startswith("random ") and c["file"] is not None and RNG.random() < 0.5:
            info = {source: tracks for source, tracks in c["tracks"]}
            if RNG.random() < 0.3 and any(info.values()):
                source = RNG.choice([s for s, tracks in info.items() if tracks])
                info = copy.deepcopy(info)
                RNG.choice(info[source])["lang"] = "xxx"
            paste(f"{c['name']} pasted", c["file"], info)
    return out


# ---------------------------------------------------------------- refusals

def refusal_cases(setups: list[dict]) -> list[dict]:
    good = next(c["file"] for c in setups if c["name"] == "saved: every track, some boxes")
    good = dict(good, saved_timestamp="2026-12-02T10:00:00.123456")
    texts = [json.dumps(good), "[]", '"text"', "12", "null", "{}"]
    for field in ("job_id", "sources", "enhanced_layout", "track_signature", "structure_signature"):
        texts.append(json.dumps({k: v for k, v in good.items() if k != field}))
    for value in ({}, "rows", 5, None):
        texts.append(json.dumps(dict(good, enhanced_layout=value)))
    for field in ("source", "id", "type", "user_order_index"):
        for index in (0, 5):
            rows = copy.deepcopy(good["enhanced_layout"])
            del rows[index][field]
            texts.append(json.dumps(dict(good, enhanced_layout=rows)))
    for item in ([], {}, "text"):
        texts.append(json.dumps(dict(good, enhanced_layout=good["enhanced_layout"][:2] + [item])))
    texts.append(json.dumps(dict(good, enhanced_layout=[])))
    texts.append(json.dumps({k: v for k, v in good.items() if k not in ("attachment_sources", "source_settings", "chapter_source", "saved_timestamp")}))
    texts.append(json.dumps(dict(good, copied_from="abc", more={"x": [1, 2.5, None]})))
    out = []
    for text in texts:
        ok, reason = LayoutValidator().validate(json.loads(text))
        out.append({"text": text, "valid": ok, "reason": reason})
    for text in ("", "{", "not json", '{"job_id": }'):
        out.append({"text": text, "valid": False, "reason": None})  # not JSON: the Python app says it cannot load the file
    return out


# ---------------------------------------------------------------- chapters

def chapter_cases() -> dict:
    class Done:
        def __init__(self, code, text):
            self.returncode, self.stdout = code, text

    outputs = [
        (0, json.dumps({"streams": [{"codec_name": "h264", "r_frame_rate": "24000/1001", "field_order": "progressive", "width": 1920, "height": 1080}]})),
        (0, json.dumps({"streams": [{"codec_name": "mpeg2video", "r_frame_rate": "30000/1001", "field_order": "tt", "width": 720, "height": 480}]})),
        (0, json.dumps({"streams": [{"codec_name": "hevc", "r_frame_rate": "25/1", "field_order": "TB", "width": 3840, "height": 2160}, {"codec_name": "mjpeg"}]})),
        (0, json.dumps({"streams": [{}]})),
        (0, json.dumps({"streams": [{"codec_name": None, "r_frame_rate": None, "field_order": None, "width": None, "height": None}]})),
        (0, json.dumps({"streams": [{"codec_name": "", "r_frame_rate": "", "field_order": "", "width": 0, "height": 0}]})),
        (0, json.dumps({"streams": []})), (0, json.dumps({})), (0, json.dumps({"streams": None})), (0, ""), (0, "not json"), (0, "{"),
        (1, json.dumps({"streams": [{"codec_name": "h264", "r_frame_rate": "24/1", "field_order": "progressive", "width": 2, "height": 2}]})),
    ]
    for rate in ("24/0", "0/0", "abc/1", "24/x", "25", "23.976", "29.97", "1e2", "x", " 30 / 1 ", "24000/1001/2", "-24/1", "+24/+1", "2_4/1", "/", "24/", "/24",
                 "0.0005", "0.0015", "٢٤/١"):
        outputs.append((0, json.dumps({"streams": [{"codec_name": "h264", "r_frame_rate": rate, "field_order": "progressive", "width": 640, "height": 480}]})))
    outputs.append((0, json.dumps({"streams": [{"codec_name": "vp9", "r_frame_rate": "60/1", "field_order": "Progressive", "width": "1280", "height": " 720 "}]})))
    outputs.append((0, json.dumps({"streams": [{"codec_name": 7, "r_frame_rate": 24, "field_order": 3, "width": 12.9, "height": 7.2}]})))
    probes = []
    real_run = compat.subprocess.run
    try:
        for code, text in outputs:
            compat.subprocess.run = lambda *a, _c=code, _t=text, **k: Done(_c, _t)
            p = compat._run_ffprobe("/x.mkv")
            probes.append({"exit": code, "output": text, "probe": {"codec_name": p.codec_name, "fps_num": p.fps_num, "fps_den": p.fps_den,
                                                                    "field_order": p.field_order, "width": p.width, "height": p.height, "ok": p.ok}})
    finally:
        compat.subprocess.run = real_run

    kinds = [GOOD, FAILED, {**GOOD, "codec_name": "mpeg2video"}, {**GOOD, "codec_name": "mpeg1video", "width": 352, "height": 240},
             {**GOOD, "codec_name": "mpeg2video", "width": 720, "height": 576}, {**GOOD, "width": 720, "height": 480}, {**GOOD, "field_order": "tt"},
             {**GOOD, "field_order": "unknown"}, {**GOOD, "fps_num": 24, "fps_den": 1}, {**GOOD, "fps_num": 48000, "fps_den": 2002},
             {**GOOD, "fps_num": 30000, "fps_den": 1001}, {**GOOD, "fps_num": 0, "fps_den": 0}, {**GOOD, "fps_num": 25, "fps_den": 0},
             {**GOOD, "codec_name": "hevc", "width": 704, "height": 480}, {**GOOD, "fps_num": 2, "fps_den": 3}, {**GOOD, "fps_num": 1, "fps_den": 800}]
    checks = []
    for a in kinds:
        for b in kinds:
            ok, reason = compat.is_donor_compatible(probe_of(a), probe_of(b))
            assert ok == (reason is None)
            checks.append({"source1": a, "donor": b, "reason": reason})
    return {"probes": probes, "checks": checks}


# ---------------------------------------------------------------- track settings, saved names

def track_settings_cases() -> dict:
    """What Python's track settings window shows for a kind of track, and what it opens with."""
    def offer(ttype: str, codec) -> dict:
        d = TrackSettingsDialog(track_type=ttype, codec_id=codec, track_data={})
        subs, audio = not d.subtitle_group.isHidden(), not d.audio_group.isHidden()
        return {"saved_names": not d.saved_names_btn.isHidden(), "audio_options": audio, "to_flac": audio and d.cb_flac.isEnabled(),
                "subtitle_options": subs, "ocr": subs and d.cb_ocr.isEnabled(), "to_ass": subs and d.cb_convert.isEnabled(),
                "sync_exclusions": subs and not d.sync_exclusion_btn.isHidden()}

    d = TrackSettingsDialog(track_type="video", codec_id="V_X", track_data={})
    languages, line = [], False
    for i in range(d.lang_combo.count()):
        if d.lang_combo.itemData(i, Qt.ItemDataRole.AccessibleDescriptionRole) == "separator":
            line = True
            continue
        languages.append([d.lang_combo.itemText(i), d.lang_combo.itemData(i), line])
        line = False
    codecs = ["V_MPEG4/ISO/AVC", "A_AC3", "A_EAC3", "A_DTS", "a_dts", "A_TRUEHD", "A_MLP", "A_FLAC", "A_PCM/INT/LIT", "A_PCM/FLOAT/IEEE", "A_MS/ACM", "A_AAC",
              "A_OPUS", "A_VORBIS", "X_A_PCM_Y", "A_FLAC/A_PCM", "S_TEXT/ASS", "S_TEXT/SSA", "S_TEXT/UTF8", "s_text/utf8", "S_HDMV/PGS", "S_VOBSUB",
              "S_TEXT/WEBVTT", "S_HDMV/TEXTST", "S_KATE", "", "N/A"]
    offers = [{"type": t, "codec_id": c, "offer": offer(t, c)} for t in ("video", "audio", "subtitles", "buttons") for c in codecs]
    return {"languages": languages, "offers": offers}


def source_settings_cases() -> list[dict]:
    """What Python's source settings window offers for a source's audio tracks, and what it opens with."""
    def bare(source: str, index: int, **facts) -> dict:
        # a track nothing is said of (no description): the window puts its line together from what is known
        return {"source": source, "original_path": "/x.mkv", "id": index + 1, "type": "audio", "codec_id": facts.get("codec_id", ""),
                "lang": facts.get("lang", "und"), "name": facts.get("name", ""), "audio_channels": facts.get("audio_channels", ""), "description": ""}

    base = info_of(*BASE)
    named = {"Source 1": [track("Source 1", 0, "video", "V_X"), bare("Source 1", 0, lang="jpn", name="Main", audio_channels=6, codec_id="A_PCM/INT/LIT"),
                          bare("Source 1", 1), bare("Source 1", 2, lang="und", codec_id="A_AC3"), bare("Source 1", 3, lang="eng", audio_channels=2),
                          bare("Source 1", 4, name='a "quoted" name', codec_id="A_DTS"), bare("Source 1", 5, codec_id="XA_YA_Z/A_W"),
                          bare("Source 1", 6, lang="", name="", audio_channels=0, codec_id="A_")],
             "Source 2": [track("Source 2", 0, "subtitles", "S_TEXT/ASS")], "Source 3": []}
    out = []
    for info, source, current in [
            (base, "Source 1", None), (base, "Source 2", None), (base, "Source 3", None),
            (base, "Source 1", {"correlation_ref_track": 1}), (base, "Source 1", {"correlation_ref_track": 2}), (base, "Source 1", {"correlation_ref_track": -1}),
            (base, "Source 2", {"correlation_source_track": 0, "use_source_separation": True}), (base, "Source 2", {"correlation_source_track": 3}),
            (base, "Source 2", {"use_source_separation": True}), (base, "Source 3", {"correlation_source_track": None, "use_source_separation": False}),
            (named, "Source 1", {"correlation_ref_track": 6}), (named, "Source 2", None), (named, "Source 3", {"correlation_source_track": 0})]:
        audio = [t for t in info[source] if t["type"] == "audio"]
        window = source_settings_module.SourceSettingsDialog.__mro__[1](source_key=source, source_audio_tracks=audio, source1_audio_tracks=[],
                                                                       current_settings=current)
        combo = window.source_track_combo
        out.append({"tracks": pairs(info), "source": source, "current": current, "title": window.windowTitle(),
                    "choices": [[combo.itemText(i), combo.itemData(i)] for i in range(combo.count())],
                    "separation": hasattr(window, "use_separation_cb"),
                    "opened": {"track": combo.currentData(), "separation": window.use_separation_cb.isChecked() if hasattr(window, "use_separation_cb") else False}})
    return out


def external_cases() -> list[dict]:
    """Every made file handed to the window's "Add External Subtitle(s)...": the track it lists for it, or what it says."""
    out = []
    for name in [*SUB_FILES, "missing.srt"]:
        SAID.clear()
        dialog = ManualSelectionDialog(info_of(*BASE), config=CONFIG, log_callback=SAID.append)
        dialog_ui.QFileDialog.getOpenFileNames = staticmethod(lambda *a, _f=sub(name), **k: ([_f], ""))
        dialog._add_external_subtitles()
        listed = [dialog.external_list.item(i).data(Qt.ItemDataRole.UserRole) for i in range(dialog.external_list.count())]
        out.append({"file": sub(name), "ffprobe": ffprobe_says(sub(name)), "track": listed[0] if listed else None,
                    "said": [line for line in SAID if line.startswith(("[WARN]", "[ERROR]"))], "group_shown": not dialog.ext_group.isHidden()})
        dialog.deleteLater()
    return out


def track_names_cases() -> dict:
    """vsg_core/track_names.py on a list that is built up and changed, the file after each step; the window's search; files as they may be found."""
    folder = WORK / "names"
    shutil.rmtree(folder, ignore_errors=True)
    file = folder / "track_names.json"
    manager = TrackNamesManager(folder)
    steps = []
    for op in [["add", "Signs & Songs"], ["add", "  Full Subtitles  "], ["add", "signs & songs"], ["add", ""], ["add", "   "], ["add", "Straße"], ["add", "STRASSE"],
               ["add", "日本語"], ["add", "Ωmega"], ["add", "ωMEGA"], ["add", "apple"], ["add", "Banana"], ["add", "cherry"], ["add", "[SubsPlease] Dialogue"],
               ["add", "Ǆ"], ["add", "ǆ"], ["add", "a\tb"], ["add", "Éclair"], ["add", "eclair"], ["add", "zebra"], ["add", "_under"], ["add", "10"], ["add", "9"],
               ["rename", "apple", "Apple"], ["rename", "Apple", "banana"], ["rename", "Apple", "  Apricot "], ["rename", "missing", "x"], ["rename", "cherry", ""],
               ["rename", "cherry", "   "], ["rename", "Banana", "BANANA"], ["rename", "zebra", "STRAßE"], ["rename", "zebra", "zebra"],
               ["remove", "9"], ["remove", "9"], ["remove", "banana"], ["remove", "BANANA"], ["remove", " Full Subtitles"], ["remove", "Full Subtitles"]]:
        done = getattr(manager, op[0])(*op[1:])
        steps.append({"op": op, "done": done, "shown": manager.get_all(), "file": file.read_text(encoding="utf-8") if file.exists() else None})
    # the window's search over that list (TrackNamesDialog._refresh_list)
    dialog = TrackNamesDialog.__new__(TrackNamesDialog)
    searches = []
    for query in ["", "  ", "s", "S", "SONGS", " songs ", "ss", "ß", "STRASSE", "ω", "Ω", "日", "é", "E", "[", "zzz", "\t", "a\tb", "1", "&"]:
        folded = query.strip().casefold()
        searches.append({"query": query, "found": [n for n in manager.get_all() if not folded or folded in n.casefold()]})
    del dialog
    # files as they may be found
    files = []
    for text in ['{"version": 1, "names": ["b", "A", "c"]}', '{"names": ["x", 5, "", "   ", null, "y", ["z"], " kept "]}', '{"version": 1}', "{}",
                 '{"names": []}', "not json", "", '{"names": ["only"], "more": 1}']:
        file.write_text(text, encoding="utf-8")
        loaded = TrackNamesManager(folder)
        files.append({"text": text, "names": loaded._names})
    return {"start": steps, "searches": searches, "files": files}


# ---------------------------------------------------------------- real files

MEDIA_CASES = [
    # name, the files of Source 1, 2, ..., the steps (after every track is taken)
    ("three sources", ["ref.mkv", "later.mkv", "two_tracks.mkv"],
     [{"default": 3}, {"name": 1}, {"options": [2, {"convert_to_flac": True}]}, {"move": [4, -1]}, {"attachments": ["Source 1", "Source 3"]},
      {"chapters": "Source 2"}, {"source-settings": {"source": "Source 3", "correlation_source_track": 1, "use_source_separation": True}}]),
    ("a source without pictures", ["ref.mkv", "audio_only.mka"], [{"chapters": "Source 2"}, {"attachments": ["Source 2"]}]),
    ("a source that is no media file", ["ref.mkv", "no_media.mkv"], [{"chapters": "Source 2"}]),
    ("the reference without sound", ["no_audio.mkv", "later.mkv"], [{"chapters": "None"}]),
]


def media_cases(manager: JobLayoutManager) -> list[dict]:
    """The same on real (made) files: the tracks as the Python app lists them with mkvmerge and ffprobe, the videos looked at for the chapters."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import analyze_media
    from vsg_core.extraction.tracks import get_track_info_for_dialog
    from vsg_core.io.runner import CommandRunner
    from vsg_core.models.settings import AppSettings

    # ours first, as the native app runs its own ffprobe
    media = WORK / "media"
    analyze_media.build(media, ROOT / "dist" / "debug" / "ffmpeg")
    runner = CommandRunner(AppSettings(), lambda message: None)
    tools = {t: shutil.which(t) for t in ["mkvmerge", "mkvextract", "ffmpeg", "ffprobe"]}
    dialog_ui.quick_probe = compat.quick_probe  # the real one
    out = []
    try:
        for name, files, steps in MEDIA_CASES:
            sources = {f"Source {i + 1}": str(media / file) for i, file in enumerate(files)}
            info = get_track_info_for_dialog(sources, runner, tools)
            done = run_setup(manager, name, info, every(info) + steps, sources=sources)
            out.append(json.loads(json.dumps(dict(done, files=files)).replace(str(media), "{MEDIA}")))
    finally:
        dialog_ui.quick_probe = fake_quick_probe
    return out


def main() -> None:
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    make_subs()
    manager = JobLayoutManager(str(WORK), log_callback=lambda message: None)
    setups = setup_cases(manager)
    data = {"job_ids": job_id_cases(manager), "signatures": signature_cases(manager), "setups": setups, "python_defects": defect_cases(),
            "pastes": paste_cases(manager, setups), "refusals": refusal_cases(setups), "chapters": chapter_cases(), "media": media_cases(manager),
            "track_settings": track_settings_cases(), "track_names": track_names_cases(),
            "source_settings": source_settings_cases(), "externals": external_cases()}
    out = ROOT / "tests" / "data" / "layouts.json"
    # (the made subtitle files' folder is this machine's: written as {SUBS})
    out.write_text(json.dumps(data, ensure_ascii=False, indent=1).replace(str(SUBS), "{SUBS}") + "\n", encoding="utf-8")
    saved = sum(1 for c in setups if c["file"] is not None)
    print(f"{out}: {len(data['job_ids'])} job ids, {len(data['signatures'])} signatures, {len(setups)} set-ups ({saved} saved), "
          f"{len(data['pastes'])} pastes ({sum(1 for p in data['pastes'] if p['compatible'])} done), {len(data['refusals'])} files read, "
          f"{len(data['chapters']['probes'])} probes, {len(data['chapters']['checks'])} chapter checks")


if __name__ == "__main__":
    main()
