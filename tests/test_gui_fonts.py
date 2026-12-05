"""The Fonts window (src/gui/FontsDialog): the fonts folder as a library,
opened from the Tools menu and from the settings window's fonts button.

The window holds no rule: what it lists is the engine's answer, the same
`vsg fonts tidy` gives (tests/test_font_library.py holds the rules against
their reference). Here: that the window shows that answer, and that its
buttons do to the folder what the commands do.
"""

import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import VSG_GUI, vsg

IN = Path(__file__).parent / "data" / "font_library" / "in"
STATE = {"do": "state"}
FROM_MENU = [{"do": "menu", "text": "Fonts…"}]
FROM_SETTINGS = [{"do": "press", "button": "settings"}, {"do": "settings-tab", "title": "OCR"}, {"do": "press", "button": "manage-fonts"}]


class Setup:
    def __init__(self, tmp_path) -> None:
        self.work, self.fonts = tmp_path / "run", Path(shutil.copytree(IN, tmp_path / "fonts"))
        self.runs = 0

    def window(self, steps: list, opened: list = FROM_MENU) -> list:
        """Opens the Fonts window and runs the steps; the window's states asked for, in order."""
        work = self.work / str(self.runs)
        self.runs += 1
        work.mkdir(parents=True)
        steps = [dict(s) for s in [*opened, *steps]]
        states = 0
        for step in steps:
            if step["do"] == "state":
                step["file"] = str(work / f"state{states}.json")
                states += 1
        (work / "steps.json").write_text(json.dumps(steps), encoding="utf-8")
        done = subprocess.run([str(VSG_GUI), "--config", str(self.work / "vsg.toml"), "--set", f"fonts.directory={self.fonts}", "--test-script", str(work / "steps.json")],
                              capture_output=True, text=True, timeout=600, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
        assert done.returncode == 0, done.stderr[-3000:]
        return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8"))["fonts"] for i in range(states)]

    def engine(self) -> dict:
        return vsg(self.work / "vsg.toml", "fonts", "tidy", str(self.fonts)).one("font_library")

    def sums(self) -> dict:
        return {p.relative_to(self.fonts).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(self.fonts.rglob("*")) if p.is_file()}


@pytest.fixture
def setup(tmp_path) -> Setup:
    return Setup(tmp_path)


def rows_of(state: dict) -> list:
    return [(f["family"], row[0]) for f in state["families"] if f["family"] != "Not part of the library" for row in f["rows"]]


def test_the_window_shows_the_engines_answer(setup):
    (opened,) = setup.window([dict(STATE), {"do": "snapshot", "of": "fonts", "file": str(setup.work / "fonts.png")}])
    engine = setup.engine()
    assert opened["title"] == "Fonts" and opened["folder"] == str(setup.fonts) and not opened["working"]
    assert opened["summary"] == "54 font(s); 53 not at their place; 2 file(s) there twice; 3 not read"
    assert rows_of(opened) == [(f["folder"], f["name"]) for f in engine["fonts"]]
    arial = next(f for f in opened["families"] if f["family"] == "Arial")["rows"]
    # a font's versions, the newest first: name, style, version, date, glyphs, where it is now
    assert arial == [["Arial-BoldMT (v7.00).ttf", "Bold", "Version 7.00", "2018-01-17", "12", "ARIALBD_0.TTF"],
                     ["Arial-BoldMT (v6.89).ttf", "Bold", "Version 6.89", "2015-12-14", "10", "arialbd.ttf"],
                     ["Arial-BoldMT (v2.82).ttf", "Bold", "Version 2.82", "2000-05-09", "5", "arialbd_1.ttf"]]
    assert next(f for f in opened["families"] if f["family"] == "Solo")["rows"] == [["Solo-Regular.ttf", "Regular", "Version 1.000", "2010-01-02", "5", ""]]
    other = next(f for f in opened["families"] if f["family"] == "Not part of the library")["rows"]
    assert [(r[0], r[1]) for r in other] == [("roboto/Roboto-Regular.ttf", "there twice"), ("roboto/copy of Roboto-Regular.ttf", "there twice"),
                                             ("cut.otf", "not read"), ("garbage.ttf", "not read"), ("web.woff", "not read")]
    assert opened["buttons"] == {"tidy": True, "remove_duplicates": True, "add": True, "rescan": True, "use_for_ocr": False}
    assert opened["picked"] == "" and opened["sample"] == {"text": "Pick a font to see it.", "family": opened["sample"]["family"], "shown": False}
    assert opened["ocr_font"] == "OCR font: (none)"
    assert (setup.work / "fonts.png").stat().st_size > 10_000


def test_it_opens_from_the_settings_window_too(setup):
    (opened,) = setup.window([dict(STATE)], opened=FROM_SETTINGS)
    assert opened["title"] == "Fonts" and len(rows_of(opened)) == 54


def test_tidy_up_moves_the_fonts_and_removes_nothing(setup):
    before = setup.sums()
    (tidied,) = setup.window([{"do": "fonts-tidy"}, dict(STATE)])
    after = setup.sums()
    assert sorted(after.values()) == sorted(before.values())
    assert tidied["summary"] == "54 font(s); 0 not at their place; 2 file(s) there twice; 3 not read"
    assert tidied["doing"] == "Tidied: 53 font(s) moved to their places."
    assert all(row[5] == "" for f in tidied["families"] if f["family"] != "Not part of the library" for row in f["rows"])
    assert tidied["buttons"]["tidy"] is False and tidied["buttons"]["remove_duplicates"] is True and tidied["messages"] == []
    assert all(f["in_place"] for f in setup.engine()["fonts"])


def test_the_duplicates_go_only_after_a_yes(setup):
    before = setup.sums()
    asked, = setup.window([{"do": "fonts-remove-duplicates", "sure": False}, dict(STATE)])
    assert setup.sums() == before and len(asked["messages"]) == 1
    kind, title, question = asked["messages"][0]
    assert (kind, title) == ("question", "Remove Duplicates") and question.startswith("2 file(s) are byte for byte a font the folder already has. Remove them?")
    assert "roboto/copy of Roboto-Regular.ttf" in question
    removed, = setup.window([{"do": "fonts-remove-duplicates", "sure": True}, dict(STATE)])
    after = setup.sums()
    assert set(after.values()) == set(before.values()) and len(after) == len(before) - 2
    assert removed["summary"] == "54 font(s); 0 not at their place; 0 file(s) there twice; 3 not read"
    assert removed["doing"] == "Tidied: 53 font(s) moved to their places, 2 file(s) removed."
    assert removed["buttons"]["remove_duplicates"] is False


def test_fonts_are_added_from_files_and_a_folder(setup, tmp_path):
    library = tmp_path / "empty"
    library.mkdir()
    setup.fonts, source = library, setup.fonts
    first, second = setup.window([{"do": "fonts-add", "from": [str(source / "arialbd.ttf"), str(source / "garbage.ttf")]}, dict(STATE),
                                  {"do": "fonts-add", "from": [str(source)]}, dict(STATE)])
    assert first["summary"] == "1 font(s); 0 not at their place; 0 file(s) there twice; 0 not read"
    assert first["doing"] == "Added 1 font(s), 0 of them another version of one that was there. Left out: 0 already there, 0 in a version that was there, 1 not a font that can be read."
    assert rows_of(first) == [("Arial", "Arial-BoldMT.ttf")]
    assert second["summary"] == "52 font(s); 0 not at their place; 0 file(s) there twice; 0 not read"
    assert second["doing"] == "Added 51 font(s), 6 of them another version of one that was there. Left out: 3 already there, 2 in a version that was there, 3 not a font that can be read."
    assert [name for family, name in rows_of(second) if family == "Arial"] == ["Arial-BoldMT (v7.00).ttf", "Arial-BoldMT (v6.89).ttf", "Arial-BoldMT (v2.82).ttf"]
    assert second["buttons"]["tidy"] is False


def test_a_picked_font_is_shown_in_itself_and_can_be_made_the_ocr_font(setup):
    picked, typed, used = setup.window([{"do": "fonts-select", "place": "Arial/Arial-BoldMT (v7.00).ttf"}, dict(STATE),
                                        {"do": "fonts-sample", "text": "Signs & Songs 123"}, dict(STATE),
                                        {"do": "fonts-use-for-ocr"}, dict(STATE)])
    assert picked["picked"] == "Arial/Arial-BoldMT (v7.00).ttf" and picked["buttons"]["use_for_ocr"] is True
    # drawn in the font of the picked file (Qt knows it by its family), with the sample text
    assert picked["sample"] == {"text": "The quick brown fox jumps over the lazy dog. 0123456789 ?!…", "family": "Arial", "shown": True}
    assert typed["sample"] == {"text": "Signs & Songs 123", "family": "Arial", "shown": True}
    # the setting is the name a style names the font by, stored by the engine
    assert used["ocr_font"] == "OCR font: Arial Bold" and used["doing"] == "The OCR font is now Arial Bold."
    assert used["picked"] == "Arial/Arial-BoldMT (v7.00).ttf" and used["messages"] == []
    values = {s["name"]: s["value"] for s in vsg(setup.work / "vsg.toml", "settings").of("setting")}
    assert values["ocr.font_name"] == "Arial Bold"


def test_the_settings_window_offers_the_fonts_and_follows_the_fonts_window(setup):
    """The settings window's "Default Font" is a list of the folder's fonts, and a font made the OCR font in the
    fonts window opened from it is the list's pick at once."""
    work = setup.work / "settings"
    work.mkdir(parents=True)
    steps = [{"do": "press", "button": "settings"}, {"do": "settings-tab", "title": "OCR"}, {"do": "state", "file": str(work / "before.json")},
             {"do": "press", "button": "manage-fonts"}, {"do": "fonts-select", "place": "Solo/Solo-Regular.ttf"}, {"do": "fonts-use-for-ocr"},
             {"do": "fonts-close"}, {"do": "state", "file": str(work / "after.json")},
             {"do": "set-value", "name": "ocr.font_size_ratio", "value": "7.5"}, {"do": "state", "file": str(work / "sized.json")},
             {"do": "set-value", "name": "ocr.font_name", "value": "Arial Bold"}, {"do": "save-settings"},
             {"do": "state", "file": str(work / "saved.json")}]
    (work / "steps.json").write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(setup.work / "vsg.toml"), "--set", f"fonts.directory={setup.fonts}", "--test-script", str(work / "steps.json")],
                          capture_output=True, text=True, timeout=300, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]

    def rows(name: str) -> dict:
        state = json.loads((work / name).read_text(encoding="utf-8"))["settings"]
        return {r["native"]: r for t in state["tabs"] for r in t["rows"] if r["native"]}

    font = rows("before.json")["ocr.font_name"]
    assert font["value"] == "" and font["shown"] == "(none)" and font["offered"][0] == "(none)"
    # every font once by the name a style names it by: the three Arial Bold files are one entry
    assert font["offered"].count("Arial Bold") == 1 and "Solo Regular" in font["offered"] and len(font["offered"]) == len(set(font["offered"]))
    assert "Arial" in font["drawn_in"] and "Solo" in font["drawn_in"]  # drawn in the fonts themselves
    size = rows("before.json")["ocr.font_size_ratio"]
    assert size["line_below"] == "480p: 28  |  720p: 42  |  1080p: 63" and "At 5.80 %: 480p -> 28, 720p -> 42, 1080p -> 63." in size["tooltip"]
    assert "From 3.0 to 10.0" in size["tooltip"]
    after = rows("after.json")["ocr.font_name"]
    assert after["value"] == "Solo Regular" and after["shown"] == "Solo Regular"
    assert rows("sized.json")["ocr.font_size_ratio"]["line_below"] == "480p: 36  |  720p: 54  |  1080p: 81"
    values = {s["name"]: s["value"] for s in vsg(setup.work / "vsg.toml", "settings").of("setting")}
    assert values["ocr.font_name"] == "Arial Bold" and float(values["ocr.font_size_ratio"]) == 7.5
