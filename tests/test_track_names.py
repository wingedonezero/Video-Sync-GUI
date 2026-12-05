"""The saved track names from the command line (`vsg track-names`,
Engine::track_names): the list kept beside the settings file, a name added,
renamed, removed, the names that hold a text.

The rules themselves (which names count as one, the order, the file's
layout) are checked against the Python app's own code in
tests/test_layouts.py; here it is the command: what it reports, what it
writes, and what it says when nothing is done."""

import json

from helpers import vsg

REFUSED, UNREADABLE = 585, 583


def names(run) -> list:
    return run.one("track_names")["names"]


def test_the_list_is_kept_beside_the_settings_file_as_the_python_app_writes_it(tmp_path):
    config = tmp_path / "vsg.toml"
    file = tmp_path / "track_names.json"
    start = vsg(config, "track-names")
    assert start.status == "ok" and names(start) == [] and start.one("track_names")["file"] == str(file) and not file.exists()

    for name in ("Signs & Songs", "  dialogue  ", "Älteste [日本語]", "Banana"):
        added = vsg(config, "track-names", "add", name)
        assert added.status == "ok" and added.one("track_names")["changed"] is True
    kept = ["Signs & Songs", "dialogue", "Älteste [日本語]", "Banana"]  # in the order added, without the space around a name
    assert file.read_text(encoding="utf-8") == json.dumps({"version": 1, "names": kept}, indent=2, ensure_ascii=False)
    # shown without regard to case (as Python's sorted(key=str.casefold) orders them)
    assert names(vsg(config, "track-names")) == sorted(kept, key=str.casefold) == ["Banana", "dialogue", "Signs & Songs", "Älteste [日本語]"]

    # the same name in another case, an empty one: not added, and said
    for name in ("SIGNS & SONGS", "   ", "banana"):
        again = vsg(config, "track-names", "add", name)
        assert again.status == "ok" and again.one("track_names")["changed"] is False and len(again.log(REFUSED)) == 1
    assert json.loads(file.read_text(encoding="utf-8"))["names"] == kept

    # renamed: to a new name, to its own name in another case; not to another name of the list, not a name that is not there
    assert names(vsg(config, "track-names", "rename", "dialogue", " Dialogue (full) ")) == ["Banana", "Dialogue (full)", "Signs & Songs", "Älteste [日本語]"]
    assert vsg(config, "track-names", "rename", "Banana", "BANANA").one("track_names")["changed"] is True
    for old, new in (("BANANA", "signs & songs"), ("missing", "x"), ("BANANA", "")):
        refused = vsg(config, "track-names", "rename", old, new)
        assert refused.one("track_names")["changed"] is False and len(refused.log(REFUSED)) == 1
    # the names that hold a text, without regard to case
    assert names(vsg(config, "track-names", "find", "AN")) == ["BANANA"]
    assert names(vsg(config, "track-names", "find", " s ")) == ["Signs & Songs", "Älteste [日本語]"]  # (the space around it does not count)
    assert names(vsg(config, "track-names", "find", "zzz")) == []
    # removed by its exact text
    assert vsg(config, "track-names", "remove", "banana").log(REFUSED)
    assert names(vsg(config, "track-names", "remove", "BANANA")) == ["Dialogue (full)", "Signs & Songs", "Älteste [日本語]"]
    assert json.loads(file.read_text(encoding="utf-8")) == {"version": 1, "names": ["Signs & Songs", "Dialogue (full)", "Älteste [日本語]"]}


def test_a_file_that_is_no_list_is_said_and_stays_until_a_name_is_saved(tmp_path):
    config, file = tmp_path / "vsg.toml", tmp_path / "track_names.json"
    file.write_text("{ not json", encoding="utf-8")
    shown = vsg(config, "track-names")
    assert shown.status == "ok" and names(shown) == [] and len(shown.log(UNREADABLE)) == 1 and shown.log(UNREADABLE)[0]["level"] == "warning"
    assert file.read_text(encoding="utf-8") == "{ not json"
    assert names(vsg(config, "track-names", "add", "first")) == ["first"]
    assert json.loads(file.read_text(encoding="utf-8")) == {"version": 1, "names": ["first"]}


def test_what_is_not_a_way_to_change_the_list_is_refused(tmp_path):
    config = tmp_path / "vsg.toml"
    assert vsg(config, "track-names", "paint", "x").status == "failed"
    for args in (["add"], ["rename", "a"], ["remove"], ["find"], ["add", "a", "b"]):
        assert vsg(config, "track-names", *args).code == 2, args
