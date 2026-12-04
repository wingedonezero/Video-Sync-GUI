"""The OCR dictionary editor's window (src/gui/OcrDictionaryDialog), opened
from the settings window's "Edit Dictionaries..." button.

The window holds no rule: what it shows is the engine's answer and every
button sends a step (tests/test_ocr_dict_edit.py holds those to the Python
window). Here the window itself is held to the Python window: each of the 30
cases the reference ran on the Python app's own window
(tests/data/ocr_dict_edit.json, 154 steps) is done again on this one, the
way a user does it (texts typed, rows picked, buttons pressed), and at the
end the folder's files must be the Python window's byte for byte, the
message boxes the same ones in the same order, and the tabs must show what
a Python window opened on that folder shows.

Then what is the window's own: what picking a row does to the form and the
buttons, what stays typed after a refusal, the filter of a word list, the
Romaji tab's build (from a server the test starts on this machine: nothing
is fetched from outside), the Word Lists tab's selection after a move.
"""

import base64
import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import VSG_GUI

sys.path.insert(0, str(Path(__file__).parent / "reference"))
from romaji_samples import cache_bytes  # noqa: E402
from web_server import Site, closed_port  # noqa: E402

REFERENCE = json.loads((Path(__file__).parent / "data" / "ocr_dict_edit.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
ROMAJI = json.loads((Path(__file__).parent / "data" / "romaji.json").read_text(encoding="utf-8"))["builds"]

OPEN = [{"do": "press", "button": "settings"}, {"do": "settings-tab", "title": "OCR"}, {"do": "press", "button": "edit-dictionaries"}]
STATE = {"do": "state"}


def window(work: Path, ocr: Path, steps: list[dict]) -> list[dict]:
    """Opens the editor on the OCR folder and runs the steps; the editor's states asked for, in order."""
    work.mkdir(parents=True, exist_ok=True)
    steps = [dict(s) for s in OPEN + steps]
    states = 0
    for step in steps:
        if step["do"] == "state":
            step["file"] = str(work / f"state{states}.json")
            states += 1
    script = work / "steps.json"
    script.write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), "--set", f"ocr.config_dir={ocr}", "--test-script", str(script)],
                          capture_output=True, text=True, timeout=600, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8"))["ocr_dictionaries"] for i in range(states)]


def put(folder: Path, files: dict) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(base64.b64decode(data))


def files_of(folder: Path) -> dict:
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*")) if p.is_file()}


# ---- the Python window's cases, done on this window ----
def as_clicks(step: dict, outside: Path) -> list[dict]:
    """A step of the reference as what is done in the window for it."""
    what = step["do"]
    form = {k: step[k] for k in ("pattern", "replacement", "type", "gated", "description") if k in step}
    file = str(outside / step["file"]) if "file" in step else None
    if what == "add_rule":
        return [{"do": "dict-rule-clear"}, {"do": "dict-rule-form", **form}, {"do": "dict-rule-add"}]
    if what in ("update_rule", "delete_rule"):
        picked = [{"do": "dict-rules-filter", "value": step.get("filter", "user")}, {"do": "dict-rule-clear"}, {"do": "dict-rule-select", "row": step["row"]}]
        if what == "delete_rule":
            return [*picked, {"do": "dict-rule-delete"}]
        return [*picked, {"do": "dict-rule-form", **form}, {"do": "dict-rule-update"}]
    if what in ("import_rules", "export_rules"):
        return [{"do": f"dict-rules-{what.split('_')[0]}", "file": file}]
    if what == "reset_rules":
        return [{"do": "dict-rules-reset"}]
    if what == "add_word":
        return [{"do": "dict-word-add", "list": step["list"], "text": step["word"]}]
    if what == "delete_words":
        return [{"do": "dict-word-delete", "list": step["list"], "words": step["words"]}]
    if what in ("import_words", "export_words"):
        return [{"do": f"dict-words-{what.split('_')[0]}", "list": step["list"], "file": file}]
    if what == "clear_words":
        return [{"do": "dict-words-clear", "list": step["list"]}]
    if what == "se_type":
        return [{"do": "dict-se-type", "kind": step["kind"], "on": step["on"]}]
    if what == "list_flag":
        return [{"do": "dict-list-flag", "row": step["row"], "flag": step["flag"], "on": step["on"]}]
    if what == "move_list":
        return [{"do": "dict-list-select", "row": step["row"]}, {"do": "dict-list-up" if step["up"] else "dict-list-down"}]
    if what == "reset_lists":
        return [{"do": "dict-lists-reset"}]
    raise ValueError(what)


def python_files(case: dict, kind: str) -> dict:
    """The files the Python window left: the case's own, with every step's changes."""
    files = {name: base64.b64decode(data) for name, data in case["files" if kind == "ocr" else "outside"].items()}
    changes = [case["opened"]["changed"]["files"]] if kind == "ocr" else []
    changes += [s["changed"]["files"] if kind == "ocr" else s["written"] for s in case["steps"]]
    for changed in changes:
        for name, data in changed.items():
            if data is None:
                files.pop(name, None)
            else:
                files[name] = base64.b64decode(data)
    return files


def messages_as_compared(messages: list, outside: str | None = None) -> list:
    out = []
    for kind, title, text in messages:
        if outside is not None:
            text = text.replace(outside, "<outside>")
        cut = text.find("Error reading file:")
        out.append([kind, title, text if cut < 0 else text[:cut + len("Error reading file:")]])
    return out


@pytest.mark.parametrize("number", range(len(CASES)), ids=[c["name"][:60] for c in CASES])
def test_the_window_does_what_the_python_window_does(tmp_path, number):
    case = CASES[number]
    ocr, outside = tmp_path / "ocr", tmp_path / "outside"
    put(ocr, case["files"])
    put(outside, case["outside"])
    clicks = [click for s in case["steps"] for click in as_clicks(s["step"], outside)]
    (state,) = window(tmp_path / "run", ocr, [*clicks, {"do": "dict-rules-filter", "value": "all"}, dict(STATE)])

    # the folder, and the files written elsewhere
    assert files_of(ocr) == python_files(case, "ocr")
    assert files_of(outside) == python_files(case, "outside")
    # every message box, in order
    said = [m for s in case["steps"] for m in s["messages"]]
    assert messages_as_compared(state["messages"], str(outside)) == messages_as_compared(said)
    # what the tabs show at the end
    view = case["steps"][-1]["view"]
    assert state["rules"]["count"] == view["rules"]["labels"]["all"]
    assert [r["cells"] for r in state["rules"]["rows"]] == [r["cells"] for r in view["rules"]["rows"]]
    assert [r["grey"] for r in state["rules"]["rows"]] == [not r["user"] for r in view["rules"]["rows"]]
    for which in ("user", "names"):
        # (the order of a word list is this app's: tests/test_ocr_dict_edit.py)
        assert sorted(state[which]["words"]) == sorted(view[which]["words"]) and state[which]["stats"] == view[which]["filtered"][0]["stats"]
    se = view["se"]
    assert state["subtitle_edit"] == {"folder": se["folder"].replace("<ocr>", str(ocr)), "types": se["types"], "files": se["files"], "stats": se["stats"]}
    assert state["lists"]["rows"] == view["lists"]["rows"] and state["lists"]["status"] == view["lists"]["status"]


# ---- the window's own ----
USUAL = CASES[1]["files"]


@pytest.fixture
def usual(tmp_path) -> Path:
    put(tmp_path / "ocr", USUAL)
    return tmp_path / "ocr"


def test_the_window_as_it_opens(tmp_path, usual):
    (opened,) = window(tmp_path / "run", usual, [dict(STATE), {"do": "snapshot", "of": "dictionaries", "file": str(tmp_path / "editor.png")}])
    assert opened["title"] == "OCR Dictionary Editor" and opened["folder"] == str(usual)
    assert opened["tabs"] == ["Replacements", "User Dictionary", "Names", "Subtitle Edit", "Romaji", "Word Lists"]
    assert opened["tab"] == "Replacements" and opened["help"].startswith("Replacements: Pattern-based corrections")
    rules = opened["rules"]
    assert rules["filter"] == "user" and rules["count"] == "6 user rules" and len(rules["rows"]) == 6 and rules["selected"] == -1
    assert rules["rows"][1] == {"cells": ["User", "vou", "you", "word", "No", "a v for a y"], "grey": False}
    assert not rules["can_update"] and not rules["can_delete"]
    assert rules["form"] == {"pattern": "", "replacement": "", "type": "literal", "gated": False, "description": ""}
    assert opened["user"] == {"filter": "", "words": ["Apple", "kohai", "Senpai", "zzyzx", "Éclair"], "selected": [], "add": "", "stats": "5 words"}
    assert opened["names"]["stats"] == "4 words"
    assert opened["subtitle_edit"]["stats"] == "7 of 7 files enabled" and all(opened["subtitle_edit"]["types"].values())
    assert opened["romaji"] == {"status": "Ready", "style": "color: green; font-weight: bold;", "words": "3", "path": str(usual / "romaji_dictionary.txt"),
                                "cache": "Not downloaded", "config": "Validates, Protects, No Fix Accept", "button": "Update Dictionary",
                                "can_build": True, "building": False, "doing": "Ready"}
    assert [r["cells"][1] for r in opened["lists"]["rows"]][6] == "Romaji" and opened["lists"]["status"] == "8 word lists configured, 22 total words"
    assert opened["messages"] == []
    assert (tmp_path / "editor.png").stat().st_size > 5000


def test_every_tab_has_its_help_line(tmp_path, usual):
    states = window(tmp_path / "run", usual, [step for title in ("User Dictionary", "Names", "Subtitle Edit", "Romaji", "Word Lists")
                                              for step in ({"do": "dict-tab", "title": title}, dict(STATE))])
    assert [s["help"].split(":")[0] for s in states] == ["User Dictionary", "Names", "Subtitle Edit", "Romaji", "Word Lists"]


def test_a_picked_row_fills_the_form_and_turns_the_buttons_on(tmp_path, usual):
    own, gated, theirs, none = window(tmp_path / "run", usual, [
        {"do": "dict-rules-filter", "value": "all"}, {"do": "dict-rule-select", "row": 1}, dict(STATE), {"do": "dict-rule-select", "row": 2}, dict(STATE),
        {"do": "dict-rule-select", "row": 10}, dict(STATE), {"do": "dict-rules-filter", "value": "se"}, dict(STATE)])
    assert own["rules"]["form"] == {"pattern": "vou", "replacement": "you", "type": "word", "gated": False, "description": "a v for a y"}
    assert own["rules"]["selected"] == 1 and own["rules"]["can_update"] and own["rules"]["can_delete"]
    assert gated["rules"]["form"] == {"pattern": "rn", "replacement": "m", "type": "word_middle", "gated": True, "description": ""}
    # one of Subtitle Edit's: shown in the form as the nearest of our types, and not to be changed
    assert theirs["rules"]["rows"][10] == {"cells": ["SE", "lt ", "It ", "begin_line", "No", ""], "grey": True}
    assert theirs["rules"]["form"] == {"pattern": "lt ", "replacement": "It ", "type": "word_start", "gated": False, "description": "(SE: begin_line)"}
    assert not theirs["rules"]["can_update"] and not theirs["rules"]["can_delete"]
    # another filter: the table is drawn anew, nothing is picked, what was typed stays
    assert none["rules"]["count"] == "11 SE rules (read-only)" and none["rules"]["selected"] == -1 and not none["rules"]["can_update"]
    assert none["rules"]["form"]["pattern"] == "lt "


def test_the_form_is_cleared_after_a_rule_is_added_and_kept_after_a_refusal(tmp_path, usual):
    added, refused, emptied = window(tmp_path / "run", usual, [
        {"do": "dict-rule-form", "pattern": "teh", "replacement": "the", "type": "word", "gated": True, "description": "typo"}, {"do": "dict-rule-add"}, dict(STATE),
        {"do": "dict-rule-form", "pattern": "vou", "replacement": "other", "type": "word"}, {"do": "dict-rule-add"}, dict(STATE),
        {"do": "dict-rule-clear"}, {"do": "dict-rule-add"}, dict(STATE)])
    assert added["rules"]["count"] == "7 user rules" and added["rules"]["rows"][6]["cells"] == ["User", "teh", "the", "word", "Yes", "typo"]
    assert added["rules"]["form"] == {"pattern": "", "replacement": "", "type": "literal", "gated": False, "description": ""} and added["messages"] == []
    assert refused["messages"] == [["warning", "Error", "Rule for pattern 'vou' already exists"]]
    assert refused["rules"]["form"]["pattern"] == "vou" and refused["rules"]["form"]["replacement"] == "other" and refused["rules"]["count"] == "7 user rules"
    assert emptied["messages"][-1] == ["warning", "Invalid Rule", "Pattern cannot be empty."]


def test_a_deleted_rule_empties_the_form_and_an_updated_one_keeps_it(tmp_path, usual):
    updated, deleted = window(tmp_path / "run", usual, [
        {"do": "dict-rule-select", "row": 1}, {"do": "dict-rule-form", "replacement": "YOU"}, {"do": "dict-rule-update"}, dict(STATE),
        {"do": "dict-rule-select", "row": 0}, {"do": "dict-rule-delete"}, dict(STATE)])
    assert updated["rules"]["rows"][1]["cells"][2] == "YOU" and updated["rules"]["form"]["replacement"] == "YOU" and updated["rules"]["selected"] == -1
    assert deleted["rules"]["count"] == "5 user rules" and deleted["rules"]["form"]["pattern"] == "" and deleted["rules"]["rows"][0]["cells"][1] == "vou"


def test_a_word_list_is_filtered_as_it_is_typed(tmp_path, usual):
    some, none, cleared, other = window(tmp_path / "run", usual, [
        {"do": "dict-tab", "title": "User Dictionary"}, {"do": "dict-word-filter", "list": "user", "text": "E"}, dict(STATE),
        {"do": "dict-word-filter", "list": "user", "text": "nothing has this"}, dict(STATE), {"do": "dict-word-filter", "list": "user", "text": ""}, dict(STATE),
        {"do": "dict-word-filter", "list": "names", "text": "Ō"}, dict(STATE)])
    assert some["user"]["words"] == ["Apple", "Senpai"] and some["user"]["stats"] == "Showing 2 of 5 words" and some["names"]["stats"] == "4 words"
    assert none["user"]["words"] == [] and none["user"]["stats"] == "Showing 0 of 5 words"
    assert cleared["user"]["words"] == ["Apple", "kohai", "Senpai", "zzyzx", "Éclair"] and cleared["user"]["stats"] == "5 words"
    assert other["names"]["words"] == ["Satō"] and other["names"]["stats"] == "Showing 1 of 4 words"


def test_words_are_added_under_a_filter_and_the_picked_ones_deleted(tmp_path, usual):
    added, again, picked, gone = window(tmp_path / "run", usual, [
        {"do": "dict-word-filter", "list": "user", "text": "a"}, {"do": "dict-word-add", "list": "user", "text": "  Banana "}, dict(STATE),
        {"do": "dict-word-add", "list": "user", "text": "BANANA"}, dict(STATE),
        {"do": "dict-word-select", "list": "user", "words": ["Banana", "Apple"]}, dict(STATE), {"do": "dict-word-delete", "list": "user"}, dict(STATE)])
    # the list stays filtered, the new word is in it, and the box is empty again
    assert added["user"]["words"] == ["Apple", "Banana", "kohai", "Senpai", "Éclair"] and added["user"]["stats"] == "Showing 5 of 6 words" and added["user"]["add"] == ""
    assert again["messages"] == [["warning", "Error", "Word 'BANANA' already exists"]] and again["user"]["add"] == "BANANA"
    assert picked["user"]["selected"] == ["Apple", "Banana"]
    assert gone["user"]["words"] == ["kohai", "Senpai", "Éclair"] and gone["user"]["stats"] == "Showing 3 of 4 words"
    assert (usual / "user_dictionary.txt").read_text(encoding="utf-8") == "# User Dictionary - one word per line\n\nkohai\nSenpai\nzzyzx\nÉclair"
    # (the picked words go in the order the list shows them: the backup holds the list without the first of them)
    assert (usual / "user_dictionary.txt.bak").read_text(encoding="utf-8") == "# User Dictionary - one word per line\n\nBanana\nkohai\nSenpai\nzzyzx\nÉclair"


def test_a_kind_of_subtitle_edits_files_is_turned_off_and_the_rules_follow(tmp_path, usual):
    off, shown = window(tmp_path / "run", usual, [{"do": "dict-tab", "title": "Subtitle Edit"}, {"do": "dict-se-type", "kind": "ocr_fix", "on": False}, dict(STATE),
                                                  {"do": "dict-refresh"}, dict(STATE)])
    assert off["subtitle_edit"]["types"]["ocr_fix"] is False and off["subtitle_edit"]["stats"] == "5 of 7 files enabled"
    assert [f[2] for f in off["subtitle_edit"]["files"]][:3] == ["Disabled", "Disabled", "Enabled"]
    assert shown["subtitle_edit"] == off["subtitle_edit"]
    assert json.loads((usual / "subtitle_edit_config.json").read_text())["ocr_fix_enabled"] is False


def test_a_tick_of_a_word_list_changes_that_list(tmp_path, usual):
    before, ticked, unticked = window(tmp_path / "run", usual, [
        {"do": "dict-tab", "title": "Word Lists"}, dict(STATE), {"do": "dict-list-flag", "row": 6, "flag": "accept", "on": True}, dict(STATE),
        {"do": "dict-list-flag", "row": 2, "flag": "protects", "on": False}, dict(STATE)])
    rows = lambda state: [(r["cells"][1], r["validates"], r["protects"], r["accept"]) for r in state["lists"]["rows"]]  # noqa: E731
    assert rows(before)[6] == ("Romaji", True, True, False) and rows(before)[2] == ("Names", True, True, True)
    assert rows(ticked)[6] == ("Romaji", True, True, True) and rows(ticked)[:6] + rows(ticked)[7:] == rows(before)[:6] + rows(before)[7:]
    assert rows(unticked)[2] == ("Names", True, False, True) and rows(unticked)[3:] == rows(ticked)[3:]
    kept = {l["name"]: l for l in json.loads((usual / "ocr_config.json").read_text())["word_lists"]}
    assert kept["Romaji"]["accepts_as_fix_result"] is True and kept["Names"]["protects_from_fix"] is False and kept["SE Word Split"]["validates_known"] is False


def test_a_moved_word_list_stays_picked(tmp_path, usual):
    up, down, first = window(tmp_path / "run", usual, [
        {"do": "dict-tab", "title": "Word Lists"}, {"do": "dict-list-select", "row": 6}, {"do": "dict-list-up"}, dict(STATE), {"do": "dict-list-down"},
        {"do": "dict-list-down"}, dict(STATE), {"do": "dict-list-select", "row": 0}, {"do": "dict-list-up"}, dict(STATE)])
    assert [r["cells"][1] for r in up["lists"]["rows"]][5:7] == ["Romaji", "SE Interjections"] and up["lists"]["selected"] == 5
    assert [r["cells"][1] for r in down["lists"]["rows"]][5:8] == ["SE Interjections", "SE Word Split", "Romaji"] and down["lists"]["selected"] == 7
    assert first["lists"]["selected"] == 0 and [r["cells"][1] for r in first["lists"]["rows"]] == [r["cells"][1] for r in down["lists"]["rows"]]


# ---- the Romaji tab's build (the JMdict file from a server the test starts on this machine) ----
@pytest.fixture(scope="module")
def site():
    site = Site()
    site.routes["/JMdict_e.gz"] = ("body", cache_bytes(ROMAJI[6]["cache"]))  # 20,500 entries
    site.routes["/small/JMdict_e.gz"] = ("body", cache_bytes(ROMAJI[1]["cache"]))
    yield site
    site.close()


def test_the_romaji_list_is_built_from_the_window(tmp_path, site):
    ocr = tmp_path / "ocr"
    before, built, lists = window(tmp_path / "run", ocr, [
        {"do": "dict-tab", "title": "Romaji"}, dict(STATE), {"do": "dict-romaji-build", "addresses": [site.url("/JMdict_e.gz")]}, dict(STATE),
        {"do": "dict-tab", "title": "Word Lists"}, dict(STATE)])
    assert before["romaji"]["status"] == "Not built yet" and before["romaji"]["button"] == "Build Dictionary (Download JMdict)"
    assert before["romaji"]["style"] == "color: gray;" and before["romaji"]["cache"] == "Not downloaded"
    assert built["messages"] == [["information", "Build Complete", "Built romaji dictionary with 25596 words"]]
    assert built["romaji"]["status"] == "Ready" and built["romaji"]["words"] == "25,596" and built["romaji"]["cache"] == "Cached"
    assert built["romaji"]["button"] == "Update Dictionary" and built["romaji"]["can_build"] and not built["romaji"]["building"]
    assert built["romaji"]["doing"] == "Saving dictionary..."  # the last thing the build said it was doing
    assert next(r for r in lists["lists"]["rows"] if r["cells"][1] == "Romaji")["cells"][3] == "25,596"
    assert (ocr / "JMdict_e.gz").read_bytes() == cache_bytes(ROMAJI[6]["cache"])


def test_a_build_that_cannot_fetch_says_so_and_a_rebuild_takes_a_new_file(tmp_path, site):
    ocr = tmp_path / "ocr"
    failed, built, rebuilt = window(tmp_path / "run", ocr, [
        {"do": "dict-romaji-build", "addresses": [f"http://127.0.0.1:{closed_port()}/JMdict_e.gz"]}, dict(STATE),
        {"do": "dict-romaji-build", "addresses": [site.url("/small/JMdict_e.gz")]}, dict(STATE),
        {"do": "dict-romaji-rebuild", "addresses": [site.url("/JMdict_e.gz")]}, dict(STATE)])
    assert failed["messages"] == [["warning", "Build Failed", "Failed to download JMdict"]]
    assert failed["romaji"]["status"] == "Not built yet" and failed["romaji"]["can_build"]
    assert built["messages"][-1] == ["information", "Build Complete", "Built romaji dictionary with 135 words"] and built["romaji"]["words"] == "135"
    assert rebuilt["messages"][-1] == ["information", "Build Complete", "Built romaji dictionary with 25596 words"] and rebuilt["romaji"]["words"] == "25,596"


def test_the_settings_window_has_the_button_and_stays_open_behind_the_editor(tmp_path, usual):
    work = tmp_path / "run"
    work.mkdir()
    steps = [*OPEN, {"do": "state", "file": str(work / "open.json")}, {"do": "dict-close"}, {"do": "state", "file": str(work / "closed.json")}]
    (work / "steps.json").write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), "--set", f"ocr.config_dir={usual}", "--test-script", str(work / "steps.json")],
                          capture_output=True, text=True, timeout=300, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    opened, closed = (json.loads((work / name).read_text(encoding="utf-8")) for name in ("open.json", "closed.json"))
    assert opened["ocr_dictionaries"] is not None and opened["settings"] is not None
    assert closed["ocr_dictionaries"] is None and closed["settings"] is not None
