"""Reference for src/ocr/dict_edit (the OCR dictionary editor's rules: what
its tabs show of an OCR folder and what every button does to the folder's
files): the Python app's own window gives the answers.

    cd tests/reference && QT_QPA_PLATFORM=offscreen <python with the app's packages> gen_ocr_dict_edit.py

Writes tests/data/ocr_dict_edit.json. For every case an OCR folder is made
(build/reference-work/ocr_dict_edit/<n>/ocr), the Python app's "OCR
Dictionary Editor" (python/vsg_qt/ocr_dictionary_dialog) is opened on it off
screen, and the case's steps are done on that window the way a user does
them: texts typed into its boxes, rows picked, its buttons' own functions
called. A question the window asks ("Delete rule ...?") is answered Yes, a
file it asks for is the step's. After the opening and after every step this
is recorded:

  messages  the message boxes the window showed (kind, title, text)
  changed   the files of the folder that are new or different (base64), or
            gone (null); the folders that are new
  written   the file an export wrote
  view      what a window opened anew on the folder shows: the rules table
            (and what picking each row puts into the form), the two word
            lists (whole, and under the case's filter texts), the Subtitle
            Edit tab, the Word Lists tab

The view is taken from a window opened anew, because the native rules hold
nothing between two calls. Where the window the steps are done on shows
something else at that moment (it keeps what it read at its start: the word
counts of the Word Lists tab, Subtitle Edit's rules), the script counts it
and says so at its end; the plan records it.

Two things are set so that the answers are the same on every run:
Subtitle Edit's files are taken in the order of their names (the Python
app takes them as the file system lists them), and no case holds two words
that differ only in case (Python then writes them in an order that changes
from run to run).
"""

import base64
import json
import os
import shutil
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from PySide6.QtCore import Qt  # noqa: E402
from PySide6.QtWidgets import QApplication, QCheckBox, QFileDialog, QMessageBox  # noqa: E402

from vsg_core.subtitles.ocr import subtitle_edit  # noqa: E402
from vsg_qt.ocr_dictionary_dialog import ui  # noqa: E402

OUT = ROOT / "tests" / "data" / "ocr_dict_edit.json"
WORK = ROOT / "build" / "reference-work" / "ocr_dict_edit"
BOM = b"\xef\xbb\xbf"
XML = '<?xml version="1.0" encoding="utf-8"?>\n'

# ---- the window's questions and messages, answered and written down ----
MESSAGES: list = []
NEXT_FILE: list = []


def _box(kind):
    def show(_parent, title, text, *_more):
        MESSAGES.append([kind, title, text])
        return QMessageBox.StandardButton.Yes

    return show


QMessageBox.warning = staticmethod(_box("warning"))
QMessageBox.information = staticmethod(_box("information"))
QMessageBox.question = staticmethod(lambda *_a, **_k: QMessageBox.StandardButton.Yes)
QFileDialog.getOpenFileName = staticmethod(lambda *_a, **_k: (NEXT_FILE[0], ""))
QFileDialog.getSaveFileName = staticmethod(lambda *_a, **_k: (NEXT_FILE[0], ""))

# Subtitle Edit's files in the order of their names
_available = subtitle_edit.SubtitleEditParser.get_available_files


def _sorted_available(self):
    return {kind: sorted(paths) for kind, paths in _available(self).items()}


subtitle_edit.SubtitleEditParser.get_available_files = _sorted_available


# ---- what a window shows ----
def cells(table) -> list:
    return [[table.item(r, c).text() if table.item(r, c) is not None else None for c in range(table.columnCount())]
            for r in range(table.rowCount())]


def rules_view(tab) -> dict:
    labels = {}
    for key in ("user", "se", "all"):
        tab.source_filter.setCurrentIndex(tab.source_filter.findData(key))
        labels[key] = tab.rules_count_label.text()
    rows = []
    shown = cells(tab.table)
    for r in range(tab.table.rowCount()):
        first = tab.table.item(r, 0)
        rule = first.data(Qt.ItemDataRole.UserRole)
        is_user = bool(first.data(Qt.ItemDataRole.UserRole + 1))
        tab.table.clearSelection()
        tab.edit_widget.clear()
        tab.table.selectRow(r)
        form = tab.edit_widget
        # (a rule whose type the list does not have leaves the list as it was)
        type_known = not is_user or form.type_combo.findData(rule.rule_type) >= 0
        rows.append({
            "user": is_user,
            "cells": shown[r],
            "form": {"pattern": form.pattern_edit.text(), "replacement": form.replacement_edit.text(),
                     "type": form.type_combo.currentData() if type_known else None,
                     "gated": form.confidence_gated.isChecked(), "description": form.description_edit.text()},
            "can_change": tab.update_btn.isEnabled() and tab.delete_btn.isEnabled(),
        })
    tab.table.clearSelection()
    tab.edit_widget.clear()
    tab.source_filter.setCurrentIndex(0)
    return {"labels": labels, "rows": rows}


def words_view(tab, filters: list) -> dict:
    count = tab.list_widget.count()
    out = {"words": [tab.list_widget.item(i).text() for i in range(count)], "filtered": []}
    for text in ["", *filters]:
        tab.filter_edit.setText(text)
        tab._apply_filter()
        out["filtered"].append({"filter": text, "stats": tab.stats_label.text(),
                                "shown": [i for i in range(count) if not tab.list_widget.item(i).isHidden()]})
    tab.filter_edit.setText("")
    return out


SE_BOXES = (("ocr_fix", "ocr_fix_check"), ("names", "names_check"), ("no_break", "no_break_check"),
            ("spell_words", "spell_words_check"), ("interjections", "interjections_check"),
            ("word_split", "word_split_check"))


def se_view(tab, folder: Path) -> dict:
    return {"folder": tab.folder_label.text().replace(str(folder), "<ocr>"),
            "types": {kind: getattr(tab, box).isChecked() for kind, box in SE_BOXES},
            "files": cells(tab.files_table), "stats": tab.stats_label.text()}


def lists_view(tab) -> dict:
    rows = []
    for r in range(tab.table.rowCount()):
        ticks = [tab.table.cellWidget(r, c).findChild(QCheckBox).isChecked() for c in (4, 5, 6)]
        rows.append({"cells": [tab.table.item(r, c).text() for c in range(4)], "validates": ticks[0],
                     "protects": ticks[1], "accept": ticks[2]})
    return {"rows": rows, "status": tab.status_label.text()}


def view_of(dialog, folder: Path, filters: list) -> dict:
    return {"rules": rules_view(dialog.replacements_tab), "user": words_view(dialog.user_dict_tab, filters),
            "names": words_view(dialog.names_tab, filters), "se": se_view(dialog.subtitle_edit_tab, folder),
            "lists": lists_view(dialog.word_lists_tab)}


# ---- the folder ----
def snapshot(folder: Path) -> dict:
    files = {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*")) if p.is_file()}
    dirs = sorted(p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_dir())
    return {"files": files, "dirs": dirs}


def changes(before: dict, after: dict) -> dict:
    out = {}
    for name in sorted(set(before["files"]) | set(after["files"])):
        if before["files"].get(name) != after["files"].get(name):
            data = after["files"].get(name)
            out[name] = None if data is None else base64.b64encode(data).decode()
    return {"files": out, "new_folders": [d for d in after["dirs"] if d not in before["dirs"]]}


# ---- a step done on the window ----
def fill_form(form, step: dict) -> None:
    if "pattern" in step:
        form.pattern_edit.setText(step["pattern"])
    if "replacement" in step:
        form.replacement_edit.setText(step["replacement"])
    if "type" in step:
        form.type_combo.setCurrentIndex(form.type_combo.findData(step["type"]))
    if "gated" in step:
        form.confidence_gated.setChecked(step["gated"])
    if "description" in step:
        form.description_edit.setText(step["description"])


def pick_rule(tab, step: dict) -> None:
    tab.source_filter.setCurrentIndex(tab.source_filter.findData(step.get("filter", "user")))
    tab.table.clearSelection()
    tab.edit_widget.clear()
    tab.table.selectRow(step["row"])


def do_step(dialog, step: dict, outside: Path) -> dict:
    """Does the step; gives back the step as it was done (a list of words in the order they were deleted)."""
    done = dict(step)
    what = step["do"]
    rules = dialog.replacements_tab
    words = dialog.names_tab if step.get("list") == "names" else dialog.user_dict_tab
    if "file" in step:
        NEXT_FILE[:] = [str(outside / step["file"])]
    if what == "add_rule":
        rules.edit_widget.clear()
        fill_form(rules.edit_widget, step)
        rules._add_rule()
    elif what == "update_rule":
        pick_rule(rules, step)
        fill_form(rules.edit_widget, step)
        rules._update_rule()
    elif what == "delete_rule":
        pick_rule(rules, step)
        rules._delete_rule()
    elif what == "import_rules":
        rules._import_rules()
    elif what == "export_rules":
        rules._export_rules()
    elif what == "reset_rules":
        rules._reset_defaults()
    elif what == "add_word":
        words.add_edit.setText(step["word"])
        words._add_word()
    elif what == "delete_words":
        words.list_widget.clearSelection()
        for word in step["words"]:
            for i in range(words.list_widget.count()):
                if words.list_widget.item(i).text() == word:
                    words.list_widget.item(i).setSelected(True)
        done["words"] = [item.text() for item in words.list_widget.selectedItems()]
        words._delete_selected()
    elif what == "import_words":
        words._import_words()
    elif what == "export_words":
        words._export_words()
    elif what == "clear_words":
        words._clear_all()
    elif what == "se_type":
        getattr(dialog.subtitle_edit_tab, dict(SE_BOXES)[step["kind"]]).setChecked(step["on"])
    elif what == "list_flag":
        tab = dialog.word_lists_tab
        column = {"validates": 4, "protects": 5, "accept": 6}[step["flag"]]
        tab.table.cellWidget(step["row"], column).findChild(QCheckBox).setChecked(step["on"])
    elif what == "move_list":
        tab = dialog.word_lists_tab
        tab._load_data()
        tab.table.setCurrentCell(step["row"], 0)
        tab._move_up() if step["up"] else tab._move_down()
    elif what == "reset_lists":
        dialog.word_lists_tab._reset_defaults()
    else:
        raise ValueError(what)
    return done


# ---- the cases ----
def rule(pattern, replacement, kind="literal", gated=False, enabled=True, description=""):
    return {"pattern": pattern, "replacement": replacement, "type": kind, "confidence_gated": gated,
            "enabled": enabled, "description": description}


def rules_file(*rules) -> str:
    return json.dumps({"version": 1, "rules": list(rules)}, indent=2, ensure_ascii=False)


FIX_LIST = XML + """<OCRFixReplaceList>
  <WholeWords>
    <Word from="vou" to="you" />
    <Word from="lt's" to="It's" />
  </WholeWords>
  <PartialWordsAlways>
    <WordPart from="¤" to="o" />
  </PartialWordsAlways>
  <PartialWords>
    <WordPart from="IVI" to="M" />
  </PartialWords>
  <PartialLines>
    <LinePart from=" l " to=" I " />
  </PartialLines>
  <PartialLinesAlways>
    <LinePart from=",," to="," />
  </PartialLinesAlways>
  <BeginLines>
    <Beginning from="lt " to="It " />
  </BeginLines>
  <EndLines>
    <Ending from=" i" to=" I" />
  </EndLines>
  <WholeLines>
    <Line from="H ey." to="Hey." />
  </WholeLines>
  <RegularExpressions>
    <RegEx find="([a-z])'II" replaceWith="$1'll" />
  </RegularExpressions>
</OCRFixReplaceList>
"""
SE_FILES = {
    "subtitleedit/eng_OCRFixReplaceList.xml": FIX_LIST,
    "subtitleedit/deu_OCRFixReplaceList.xml": XML + '<OCRFixReplaceList><WholeWords><Word from="lch" to="Ich" /></WholeWords></OCRFixReplaceList>',
    "subtitleedit/en_names.xml": XML + "<names><name>Tanaka</name><name>Satō</name><blacklist><name>Bill</name></blacklist></names>",
    "subtitleedit/en_US_se.xml": XML + "<words><word>okay</word><word>nope</word><word>yeah</word></words>",
    "subtitleedit/en_interjections_se.xml": XML + "<interjections><word>Ugh</word><word>Hmm</word></interjections>",
    "subtitleedit/eng_NoBreakAfterList.xml": XML + "<NoBreakAfterList><Item>Dr.</Item></NoBreakAfterList>",
    "subtitleedit/eng_WordSplitList.txt": "the\nand\nsplitword\n",
    "subtitleedit/readme.txt": "not a list\n",
}
USUAL = {
    "replacements.json": rules_file(rule("|'ve", "I've"), rule("vou", "you", "word", description="a v for a y"),
                                    rule("rn", "m", "word_middle", gated=True), rule("l", "I", "word_start", enabled=False),
                                    rule("é", "e", "word_end"), rule("(?<!\\.)\\.\\.(?!\\.)", "...", "regex", description="two dots")),
    "user_dictionary.txt": "# User Dictionary - one word per line\n# Words here won't be flagged as unknown\nSenpai\nkohai\nÉclair\nzzyzx\nApple\n",
    "names.txt": "# Names Dictionary - one name per line\nTanaka\nSatō\nmarie\nBill\n",
    "romaji_dictionary.txt": "# Romaji\narigatou\nsugoi\nbaka\n",
    **SE_FILES,
}
OWN_LISTS = json.dumps({"word_lists": [
    {"name": "Names", "source": "user", "enabled": True, "validates_known": True, "protects_from_fix": False,
     "accepts_as_fix_result": True, "order": 5, "file_path": "names.txt"},
    {"name": "System Dictionary", "source": "system", "enabled": True, "validates_known": True,
     "protects_from_fix": True, "accepts_as_fix_result": True, "order": 0, "file_path": None},
    {"name": "Extra Ünï", "source": "user", "enabled": False, "validates_known": False, "protects_from_fix": True,
     "accepts_as_fix_result": False, "order": 5, "file_path": "extra.txt"},
    {"name": "User Dictionary", "source": "user", "order": 40, "file_path": "user_dictionary.txt"},
    {"name": "SE Names", "source": "se", "order": 12, "file_path": "subtitleedit/en_names.xml"},
    {"name": "Names", "source": "user", "order": 90, "file_path": "missing.txt"},
]}, indent=2)

IMPORT_RULES = "\n".join([
    "# rules to bring in", "", "l'm|I'm|literal|false", "  teh|the|word|TRUE  ", "vou|you|word|false", "vou|you|literal",
    "onlypattern", "a|b|nosuchtype|false", "tbe|the", "x|y|regex|true|more|parts", "|empty pattern|literal", "é|e|word_end|false",
    "naïve|naive|word_start|yes", "dup|1", "dup|2", "﻿bom|line|literal", "tab\there|tab|word_middle|false",
])
IMPORT_WORDS = "\n".join(["# words", "", "  Onee  ", "chan", "senpai", "Kohai", "new word", "#hidden", "Zzyzx", "ÉCLAIR", "ünï", "chan", "İstanbul"])

FILTERS = ["a", "SEN", "é", "zz", "nothing has this"]


def cases() -> list:
    out = []

    def case(name, files, steps, outside=None):
        out.append({"name": name, "files": files, "outside": outside or {}, "steps": steps})

    # --- the rules ---
    case("an empty folder: its files are made; a rule added, another, the first again", {}, [
        {"do": "add_rule", "pattern": "  l'm ", "replacement": "I'm", "description": "  typed with spaces  "},
        {"do": "add_rule", "pattern": "teh", "replacement": "the", "type": "word", "gated": True},
        {"do": "add_rule", "pattern": "l'm", "replacement": "other"},
        {"do": "add_rule", "pattern": "l'm", "replacement": "I am", "type": "word"},
        {"do": "add_rule", "pattern": "   ", "replacement": "nothing"},
        {"do": "add_rule", "pattern": "", "replacement": ""},
        {"do": "add_rule", "pattern": "gone", "replacement": ""},
        {"do": "add_rule", "pattern": "naïve “quoted” \\ back\"slash", "replacement": "tab\there", "type": "regex",
         "description": "é ü 日本語"},
    ])
    case("the usual folder: every kind of rule added", USUAL, [
        {"do": "add_rule", "pattern": "a1", "replacement": "b", "type": kind} for kind in
        ("literal", "word", "word_start", "word_end", "word_middle", "regex")
    ])
    case("a rule changed: the picked row's, its pattern too; an SE row cannot be", USUAL, [
        {"do": "update_rule", "row": 1, "replacement": "YOU"},
        {"do": "update_rule", "row": 0, "pattern": "|'ll", "replacement": "I'll", "type": "word", "gated": True,
         "description": "changed"},
        {"do": "update_rule", "row": 3, "description": "was off: comes out on"},
        {"do": "update_rule", "row": 2, "pattern": "  "},
        {"do": "update_rule", "filter": "se", "row": 0, "replacement": "no"},
        {"do": "update_rule", "filter": "all", "row": 7, "replacement": "no"},
        {"do": "update_rule", "filter": "all", "row": 5, "replacement": "…"},
    ])
    case("two rules with one pattern: the change goes to the first of them", {
        "replacements.json": rules_file(rule("vou", "you", "word"), rule("x", "y"), rule("vou", "You", "literal"))}, [
        {"do": "update_rule", "row": 2, "replacement": "changed"},
        {"do": "update_rule", "row": 2, "pattern": "vou2"},
        {"do": "delete_rule", "row": 2},
        {"do": "delete_rule", "row": 0},
    ])
    case("rules deleted: by pattern and type; an SE row cannot be", USUAL, [
        {"do": "delete_rule", "row": 1},
        {"do": "delete_rule", "row": 0},
        {"do": "delete_rule", "filter": "se", "row": 2},
        {"do": "delete_rule", "filter": "all", "row": 3},
        {"do": "delete_rule", "row": 0},
        {"do": "delete_rule", "row": 0},
        {"do": "delete_rule", "row": 0},
    ])
    case("rules brought in from a file: added, there already, wrong lines", USUAL, [
        {"do": "import_rules", "file": "rules.txt"},
        {"do": "import_rules", "file": "rules.txt"},
        {"do": "export_rules", "file": "out.txt"},
    ], {"rules.txt": IMPORT_RULES})
    case("rules brought in: one new rule, none, a file that is not there, one that is no text", USUAL, [
        {"do": "import_rules", "file": "one.txt"},
        {"do": "import_rules", "file": "none.txt"},
        {"do": "import_rules", "file": "missing.txt"},
        {"do": "import_rules", "file": "latin1.txt"},
        {"do": "import_rules", "file": "many_errors.txt"},
    ], {"one.txt": "only|one\r\nvou|you|word\r\n", "none.txt": "# nothing\n\n", "latin1.txt": b"caf\xe9|cafe\n",
        "many_errors.txt": "\n".join(f"bad line {i}" for i in range(13)) + "\nok|fine\n"})
    case("rules written to a file: the ones that are on; then all taken away", USUAL, [
        {"do": "export_rules", "file": "out.txt"},
        {"do": "reset_rules"},
        {"do": "export_rules", "file": "empty.txt"},
        {"do": "reset_rules"},
        {"do": "add_rule", "pattern": "after", "replacement": "reset"},
    ])
    case("a rule file that is no JSON: read as no rules, written over by the first rule", {
        "replacements.json": "{ not json", "user_dictionary.txt": "word\n"}, [
        {"do": "add_rule", "pattern": "first", "replacement": "1"},
        {"do": "add_rule", "pattern": "second", "replacement": "2"},
    ])
    case("a rule file with a rule of an unknown type, of few keys, and with other keys", {
        "replacements.json": json.dumps({"version": 7, "note": "mine", "rules": [
            {"pattern": "odd", "replacement": "type", "type": "fuzzy"}, {"pattern": "bare"},
            {"pattern": "extra", "replacement": "keys", "type": "word", "more": [1, 2]}]})}, [
        {"do": "update_rule", "row": 0, "replacement": "kept type?"},
        {"do": "add_rule", "pattern": "bare", "replacement": "again"},
        {"do": "delete_rule", "row": 1},
    ])
    case("no Subtitle Edit folder: the SE filter shows nothing", {"replacements.json": rules_file(rule("a", "b"))}, [
        {"do": "delete_rule", "filter": "all", "row": 0},
    ])

    # --- the two word lists ---
    for which in ("user", "names"):
        case(f"words added to the {which} list: typed with spaces, there already in another case, empty", USUAL, [
            {"do": "add_word", "list": which, "word": "  Onee-chan  "},
            {"do": "add_word", "list": which, "word": "SENPAI" if which == "user" else "TANAKA"},
            {"do": "add_word", "list": which, "word": "   "},
            {"do": "add_word", "list": which, "word": "two words"},
            {"do": "add_word", "list": which, "word": "ÉCLAIR" if which == "user" else "satō"},
            {"do": "add_word", "list": which, "word": "日本語"},
            {"do": "add_word", "list": which, "word": "apple pie"},
            {"do": "add_word", "list": which, "word": "Zebra"},
            {"do": "add_word", "list": which, "word": "\U0001F600smile"},
            {"do": "add_word", "list": which, "word": "Ａwide"},
            # (last: the file gets the line, and from then on it is a comment; the Python window, which keeps
            # its words in memory, would go on writing it with every later save until it is closed)
            {"do": "add_word", "list": which, "word": "#hash"},
        ])
        case(f"words deleted from the {which} list: one, several, all that are left", USUAL, [
            {"do": "delete_words", "list": which, "words": ["Senpai"] if which == "user" else ["Tanaka"]},
            {"do": "delete_words", "list": which, "words": ["zzyzx", "Apple"] if which == "user" else ["marie", "Bill"]},
            {"do": "delete_words", "list": which, "words": []},
            {"do": "delete_words", "list": which, "words": ["kohai", "Éclair"] if which == "user" else ["Satō"]},
            {"do": "add_word", "list": which, "word": "back"},
        ])
        case(f"words brought into the {which} list from a file, and written to one", USUAL, [
            {"do": "import_words", "list": which, "file": "words.txt"},
            {"do": "import_words", "list": which, "file": "words.txt"},
            {"do": "export_words", "list": which, "file": "out.txt"},
            {"do": "import_words", "list": which, "file": "missing.txt"},
            {"do": "import_words", "list": which, "file": "one.txt"},
            {"do": "import_words", "list": which, "file": "none.txt"},
            {"do": "import_words", "list": which, "file": "latin1.txt"},
            {"do": "import_words", "list": which, "file": "bom.txt"},
        ], {"words.txt": IMPORT_WORDS, "one.txt": "justone\r\n", "none.txt": "# nothing\n", "latin1.txt": b"caf\xe9\n",
            "bom.txt": BOM + "bomfirst\nsecond\n".encode()})
        case(f"the {which} list cleared, written out empty, and a word added after", USUAL, [
            {"do": "clear_words", "list": which},
            {"do": "export_words", "list": which, "file": "empty.txt"},
            {"do": "clear_words", "list": which},
            {"do": "add_word", "list": which, "word": "first"},
        ])
    case("a word list that is not UTF-8: read as empty, written over by the first word", {
        "user_dictionary.txt": b"caf\xe9\nword\n", "names.txt": BOM + "bomname\nOther\n".encode()}, [
        {"do": "add_word", "list": "user", "word": "new"},
        {"do": "add_word", "list": "names", "word": "bomname"},
        {"do": "add_word", "list": "names", "word": "Third"},
    ])
    case("a word list with odd lines: line ends, spaces, comments in the middle", {
        "user_dictionary.txt": "first\r\n  spaced  \r# a comment\rmiddle\n\n#tag\nlast", "names.txt": ""}, [
        {"do": "add_word", "list": "user", "word": "added"},
        {"do": "add_word", "list": "names", "word": "only"},
    ])

    # --- Subtitle Edit ---
    case("Subtitle Edit's kinds turned off and on", USUAL, [
        {"do": "se_type", "kind": "names", "on": False},
        {"do": "se_type", "kind": "ocr_fix", "on": False},
        {"do": "se_type", "kind": "word_split", "on": False},
        {"do": "se_type", "kind": "names", "on": True},
        {"do": "se_type", "kind": "names", "on": True},
        {"do": "se_type", "kind": "interjections", "on": False},
        {"do": "se_type", "kind": "spell_words", "on": False},
        {"do": "se_type", "kind": "no_break", "on": False},
    ])
    case("Subtitle Edit's settings file there already, with other keys; no files in the folder", {
        "subtitle_edit_config.json": json.dumps({"names_enabled": False, "mine": 1, "word_split_enabled": False})}, [
        {"do": "se_type", "kind": "names", "on": False},
        {"do": "se_type", "kind": "ocr_fix", "on": False},
        {"do": "se_type", "kind": "word_split", "on": True},
    ])
    case("Subtitle Edit's settings file that is no JSON", {"subtitle_edit_config.json": "nope", **SE_FILES}, [
        {"do": "se_type", "kind": "spell_words", "on": False},
    ])

    # --- the word lists' settings ---
    case("the word lists: ticks changed (the settings file is made at the first)", USUAL, [
        {"do": "list_flag", "row": 6, "flag": "accept", "on": True},
        {"do": "list_flag", "row": 0, "flag": "validates", "on": False},
        {"do": "list_flag", "row": 1, "flag": "protects", "on": False},
        {"do": "list_flag", "row": 1, "flag": "protects", "on": False},
        {"do": "list_flag", "row": 7, "flag": "validates", "on": True},
        {"do": "reset_lists"},
        {"do": "reset_lists"},
    ])
    case("the word lists: moved up and down, the first up, the last down", USUAL, [
        {"do": "move_list", "row": 2, "up": True},
        {"do": "move_list", "row": 1, "up": True},
        {"do": "move_list", "row": 0, "up": True},
        {"do": "move_list", "row": 0, "up": False},
        {"do": "move_list", "row": 7, "up": False},
        {"do": "move_list", "row": 6, "up": False},
        {"do": "move_list", "row": 7, "up": True},
        {"do": "list_flag", "row": 3, "flag": "accept", "on": False},
        {"do": "reset_lists"},
    ])
    case("the word lists: an own settings file (two of one name, two of one order, a list that is off, a file that is missing)",
         {**USUAL, "ocr_config.json": OWN_LISTS, "extra.txt": "one\ntwo\nTwo\n# three\n"}, [
        {"do": "list_flag", "row": 5, "flag": "validates", "on": False},
        {"do": "list_flag", "row": 2, "flag": "accept", "on": True},
        {"do": "move_list", "row": 2, "up": True},
        {"do": "move_list", "row": 1, "up": False},
        {"do": "move_list", "row": 4, "up": False},
        {"do": "move_list", "row": 5, "up": True},
        {"do": "reset_lists"},
    ])
    case("the word lists: a settings file that is no JSON, and one with no lists", {
        **USUAL, "ocr_config.json": "{ nope"}, [
        {"do": "list_flag", "row": 2, "flag": "protects", "on": False},
    ])
    case("the word lists: a settings file with no lists", {**USUAL, "ocr_config.json": "{}"}, [
        {"do": "reset_lists"},
        {"do": "move_list", "row": 3, "up": False},
    ])
    case("the word counts follow the files: a word added, a name deleted, a kind of Subtitle Edit's turned off", USUAL, [
        {"do": "add_word", "list": "user", "word": "counted"},
        {"do": "delete_words", "list": "names", "words": ["Bill"]},
        {"do": "se_type", "kind": "names", "on": False},
        {"do": "add_rule", "pattern": "x", "replacement": "y"},
    ])
    return out


def main() -> None:
    app = QApplication.instance() or QApplication([])
    if WORK.exists():
        shutil.rmtree(WORK)
    stale = 0
    results = []
    for number, case in enumerate(cases()):
        folder = WORK / str(number) / "ocr"
        outside = WORK / str(number) / "outside"
        folder.mkdir(parents=True)
        outside.mkdir(parents=True)
        for where, files in ((folder, case["files"]), (outside, case["outside"])):
            for name, data in files.items():
                path = where / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))
        before = snapshot(folder)
        dialog = ui.OCRDictionaryDialog(config_dir=folder)
        after = snapshot(folder)
        opened = {"changed": changes(before, after), "view": view_of(ui.OCRDictionaryDialog(config_dir=folder), folder, FILTERS)}
        steps = []
        for step in case["steps"]:
            before = snapshot(folder)
            outside_before = snapshot(outside)
            MESSAGES.clear()
            done = do_step(dialog, step, outside)
            after = snapshot(folder)
            written = changes(outside_before, snapshot(outside))["files"]
            answer = {"step": done,
                      "messages": [[kind, title, text.replace(str(outside), "<outside>")] for kind, title, text in MESSAGES],
                      "changed": changes(before, after), "written": written,
                      "view": view_of(ui.OCRDictionaryDialog(config_dir=folder), folder, FILTERS)}
            # what the window the steps were done on shows at this moment
            kept = view_of(dialog, folder, FILTERS)
            if kept != answer["view"]:
                stale += 1
                answer["window_kept"] = sorted(key for key in kept if kept[key] != answer["view"][key])
            steps.append(answer)
        results.append({"name": case["name"],
                        "files": {n: base64.b64encode(d if isinstance(d, bytes) else d.encode("utf-8")).decode()
                                  for n, d in case["files"].items()},
                        "outside": {n: base64.b64encode(d if isinstance(d, bytes) else d.encode("utf-8")).decode()
                                    for n, d in case["outside"].items()},
                        "opened": opened, "steps": steps})
        dialog.deleteLater()
    app.processEvents()
    OUT.write_text(json.dumps({"filters": FILTERS, "cases": results}, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    count = sum(len(c["steps"]) for c in results)
    print(f"{len(results)} cases, {count} steps -> {OUT}")
    print(f"{stale} steps after which the window the steps were done on showed something else than one opened anew")


if __name__ == "__main__":
    main()
