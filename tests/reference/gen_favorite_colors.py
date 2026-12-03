"""Reference for the favourite colours (src/jobs/favorite_colors, `vsg favorite-colors`): the Python app's own
FavoriteColorsManager, and what its two windows show of the list, give the answers.

    cd python && QT_QPA_PLATFORM=offscreen <python with the app's packages> ../tests/reference/gen_favorite_colors.py

Writes tests/data/favorite_colors.json:

  * files: a favorite_colors.json as it may be found (none, a good one, entries that are not favourites, text that is
    no JSON), and the list the manager then has; then the file after one colour is added to it.
  * sessions: lists built up and changed (add, update, remove), with after every step whether it was done, the list,
    the file's text, and what the windows show: the entries of the Styles tab's "load from favourites" menu (the real
    tab, its menu caught before it would open) and the rows of the "Manage Favorite Colors" window (the real window).

  * typed: what the windows make of a name that was typed: the Styles tab's star (its prompt answered with the name:
    the favourite that is saved, or none, and the star afterwards) and the manage window's Save; and the name each
    colour's star offers to start with.

An id is a random UUID and `created` the time of the run: the test puts a place holder for both, in both apps' files,
and checks their form apart.

Not in the reference: a file whose top is no object, whose "favorites" is no list, that holds an entry that is a
number, or that is no UTF-8. The Python manager stops with an error on those (its window does not open); the native
rule reads the first two and the last as a file that cannot be used, and passes over an entry that is no object.
"""

import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from PySide6.QtCore import Qt  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

app = QApplication.instance() or QApplication([])

import vsg_qt.subtitle_editor.tabs.styles_tab as styles_tab  # noqa: E402
from vsg_core.favorite_colors import FavoriteColorsManager  # noqa: E402
from vsg_qt.favorites_dialog import FavoritesManagerDialog  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "favorite_colors"

GOOD = {"version": 1, "favorites": [
    {"id": "11111111-1111-4111-8111-111111111111", "name": "Sky", "hex": "#FF80C0FF", "created": "2026-01-02T03:04:05.000006"},
    {"id": "22222222-2222-4222-8222-222222222222", "name": "Ünïcödé 字幕 \"quoted\"", "hex": "#00FF00", "created": "2026-01-02T03:04:05"},
]}
FILES = [
    ("no file", None),
    ("a good file", json.dumps(GOOD, indent=2, ensure_ascii=False)),
    ("written on one line, with other things in it", json.dumps({"favorites": GOOD["favorites"], "version": 7, "theme": "dark"})),
    ("entries that are no favourites", json.dumps({"version": 1, "favorites": [
        {"name": "no id", "hex": "#FFFFFFFF"}, {"id": "a", "hex": "#FFFFFFFF"}, {"id": "b", "name": "no colour"},
        {"id": "c", "name": "colour is a number", "hex": 16777215}, {"id": "d", "name": "no hash", "hex": "FFFFFF"},
        {"id": "e", "name": "colour is nothing", "hex": None}, {"id": "f", "name": "empty colour", "hex": ""},
        {"id": "kept-1", "name": "small letters", "hex": "#80ff00aa"}, {"id": "kept-2", "name": "not a colour, but kept", "hex": "#zebra"},
        {"id": "kept-3", "name": "", "hex": "#", "note": "an empty name and a bare hash", "weight": 1.5, "tags": ["a", {"b": None}], "on": True},
        {"id": "kept-4", "name": "nine letters that are no digits", "hex": "#ÄÖÜäöüß1"},
    ]}, indent=2)),
    ("no favourites in it", json.dumps({"version": 1})),
    ("an empty list", json.dumps({"version": 1, "favorites": []})),
    ("not JSON", "{\"version\": 1, \"favorites\": [\n"),
    ("an empty file", ""),
    ("a byte order mark before it", "\ufeff" + json.dumps(GOOD)),
    ("an entry that is a text", json.dumps({"version": 1, "favorites": ["plain text", GOOD["favorites"][0], ["a", "list"]]})),
]

# a session: the file it starts with (None: no file), then steps. add: (name as typed, colour); update: (number of the
# favourite in the list, name or None, colour or None); remove: (number). A number past the list: an id nobody has.
SESSIONS = [
    ("built up from nothing", None, [
        ("add", "Sky", "#ff80c0ff"), ("add", "  Padded name  ", "#FF000000"), ("add", "Ünïcödé 字幕", "#80FFFFFF"), ("add", "no hash", "00ff00"),
        ("add", "six digits", "#abcdef"), ("add", "   ", "#FF112233"), ("add", "Sky", "#FF80C0FF"),
        ("update", 0, "Sky at night", None), ("update", 1, None, "#ff0a0b0c"), ("update", 2, "  both  ", "ffffffff"), ("update", 3, "", None),
        ("update", 4, "   ", None), ("update", 99, "nobody", "#FF000000"), ("update", 5, None, None),
        ("remove", 0), ("remove", 99), ("remove", 2), ("remove", 0), ("remove", 0), ("remove", 0), ("remove", 0), ("remove", 0), ("remove", 0),
    ]),
    ("a file that was there", json.dumps(GOOD, indent=2, ensure_ascii=False), [
        ("update", 1, "renamed", None), ("add", "Third", "#FFAABBCC"), ("remove", 0), ("update", 0, None, "#11223344"),
    ]),
    ("a file with more in it than the app writes", FILES[3][1], [
        ("update", 0, "small letters, renamed", None), ("update", 1, None, None), ("update", 2, "named now", None), ("add", "after them", "#FF010203"),
        ("remove", 1),
    ]),
    ("a file that is no JSON", "{\"version\": 1, \"favorites\": [\n", [("remove", 0), ("update", 0, "x", None), ("add", "first", "#FFFFFFFF")]),
]


class CaughtMenu(styles_tab.QMenu):
    """The Styles tab's menu of favourites: what it holds, instead of opening it."""

    held: list = []

    def exec_(self, *where):  # noqa: N802
        CaughtMenu.held = [{"text": action.text(), "enabled": action.isEnabled(), "separator": action.isSeparator(), "data": action.data()}
                           for action in self.actions()]
        return None


styles_tab.QMenu = CaughtMenu


def shown(folder: Path) -> dict:
    """What the two windows show of the folder's favourites."""
    tab = styles_tab.StylesTab()
    tab._favorites_manager = FavoriteColorsManager(folder)
    tab._show_favorites_menu("primarycolor")
    menu = CaughtMenu.held
    tab.deleteLater()
    window = FavoritesManagerDialog(FavoriteColorsManager(folder))
    rows = []
    for i in range(window.favorites_list.count()):
        item = window.favorites_list.item(i)
        tint = item.background().color()
        rows.append({"text": item.text(), "id": item.data(Qt.ItemDataRole.UserRole), "tint": [tint.red(), tint.green(), tint.blue(), tint.alpha()]})
    window.deleteLater()
    return {"menu": menu, "rows": rows}


TYPED = ["", " ", "  Sky  ", "Sky", "\t\n", "\u00a0night\u3000", "Ünï  cödé"]


def typed_cases() -> dict:
    """The real windows, with their prompts answered."""
    cases = []
    offered = {}
    for number, typed in enumerate(TYPED):
        folder = WORK / f"typed_{number}"
        folder.mkdir(parents=True)
        tab = styles_tab.StylesTab()
        tab._favorites_manager = FavoriteColorsManager(folder)

        def prompt(parent, title, label, text="", **more):
            offered[prompt.key] = {"title": title, "label": label, "text": text}
            return prompt.answer, True

        styles_tab.QInputDialog.getText = staticmethod(prompt)
        prompt.key, prompt.answer = "primarycolor", typed
        tab._save_to_favorites("primarycolor")
        starred = FavoriteColorsManager(folder).get_all()
        star = tab._favorite_save_btns["primarycolor"].text()
        if number == 0:
            for key in ("secondarycolor", "outlinecolor", "backcolor"):
                prompt.key, prompt.answer = key, ""
                tab._save_to_favorites(key)
        tab.deleteLater()
        # the manage window's Save, on a list of one
        other = WORK / f"typed_{number}_save"
        other.mkdir(parents=True)
        FavoriteColorsManager(other).add("before", "#FF000000")
        window = FavoritesManagerDialog(FavoriteColorsManager(other))
        window.favorites_list.setCurrentRow(0)
        window.name_edit.setText(typed)
        window._on_save_edit()
        saved = FavoriteColorsManager(other).get_all()[0]["name"]
        window.deleteLater()
        cases.append({"typed": typed, "starred": starred[0]["name"] if starred else None, "starred_hex": starred[0]["hex"] if starred else None,
                      "star": star, "saved": saved})
    return {"cases": cases, "offered": offered}


def text_of(file: Path):
    return file.read_text(encoding="utf-8") if file.exists() else None


def main() -> None:
    shutil.rmtree(WORK, ignore_errors=True)
    files = []
    for number, (name, text) in enumerate(FILES):
        folder = WORK / f"file_{number}"
        folder.mkdir(parents=True)
        file = folder / "favorite_colors.json"
        if text is not None:
            file.write_text(text, encoding="utf-8")
        manager = FavoriteColorsManager(folder)
        listed = manager.get_all()
        windows = shown(folder)
        kept = text_of(file)  # (reading changes nothing)
        manager.add("added", "#ff010203")
        files.append({"name": name, "text": text, "favorites": listed, "shown": windows, "text_after_reading": kept, "text_after_add": text_of(file)})
    sessions = []
    for number, (name, start, steps) in enumerate(SESSIONS):
        folder = WORK / f"session_{number}"
        folder.mkdir(parents=True)
        file = folder / "favorite_colors.json"
        if start is not None:
            file.write_text(start, encoding="utf-8")
        done = []
        for step in steps:
            # as the app does it: every window has a manager of its own, read from the file when it opens
            manager = FavoriteColorsManager(folder)
            ids = [fav["id"] for fav in manager.get_all()]
            who = lambda n: ids[n] if n < len(ids) else "00000000-0000-4000-8000-000000000000"  # noqa: E731
            if step[0] == "add":
                # (the Styles tab's star: the name as typed, nothing saved when it is empty, else without the space around it)
                made = bool(step[1]) and bool(manager.add(step[1].strip(), step[2]))
            elif step[0] == "update":
                made = manager.update(who(step[1]), name=step[2], hex_color=step[3])
            else:
                made = manager.remove(who(step[1]))
            done.append({"step": list(step), "done": made, "favorites": FavoriteColorsManager(folder).get_all(), "text": text_of(file), "shown": shown(folder)})
        sessions.append({"name": name, "start": start, "steps": done})
    out = ROOT / "tests" / "data" / "favorite_colors.json"
    typed = typed_cases()
    out.write_text(json.dumps({"files": files, "sessions": sessions, "typed": typed}, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    print(f"{out}: {len(files)} files, {len(sessions)} sessions ({sum(len(s['steps']) for s in sessions)} steps)")


if __name__ == "__main__":
    main()
