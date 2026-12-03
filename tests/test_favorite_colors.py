"""The favourite colours (src/jobs/favorite_colors, `vsg favorite-colors`) against the Python app's own manager and
windows (tests/reference/gen_favorite_colors.py): the file as it is read and written, a colour added, changed and
removed, what the windows make of a typed name and show of the list.

An id is a random UUID and `created` the time it was made: both get a place holder before two files are compared, in
both apps' files alike, and their form is checked apart.
"""

import json
import re
import subprocess
from pathlib import Path

import pytest

from helpers import ROOT, VSG_UNIT, vsg

DATA = ROOT / "tests" / "data" / "favorite_colors.json"
REFERENCE = json.loads(DATA.read_text(encoding="utf-8"))
FILES, SESSIONS, TYPED = REFERENCE["files"], REFERENCE["sessions"], REFERENCE["typed"]

UNREADABLE, REFUSED = 597, 599
UUID = r"[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}"
TIME = r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d(\.\d{6})?"


def plain(text: str | None) -> str | None:
    """A file's text with a place holder for every id that is a UUID and every time."""
    if text is None:
        return None
    return re.sub(f'"created": "{TIME}"', '"created": "<time>"', re.sub(f'"id": "{UUID}"', '"id": "<id>"', text))


def menu_of(shown: dict) -> list[dict]:
    """The favourites of the Python tab's menu (without the line and "Manage Favorites..." below them, and without the one greyed entry of an empty list)."""
    entries = shown["menu"]
    assert [e["text"] for e in entries[-2:]] == ["", "Manage Favorites..."] and entries[-2]["separator"] is True
    if [e["text"] for e in entries[:-2]] == ["No favorites saved"]:
        assert entries[0]["enabled"] is False
        return []
    return [{"text": e["text"], "data": e["data"]} for e in entries[:-2]]


@pytest.fixture(scope="module")
def native(tmp_path_factory) -> dict:
    out = subprocess.run([str(VSG_UNIT), "favorite-colors", str(DATA), str(tmp_path_factory.mktemp("favorite_colors"))], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    assert out.stderr == ""
    return json.loads(out.stdout)


def test_the_reference_covers_the_rules():
    assert len(FILES) == 10 and len(SESSIONS) == 4 and sum(len(s["steps"]) for s in SESSIONS) == 35 and len(TYPED["cases"]) == 7
    steps = [s for session in SESSIONS for s in session["steps"]]
    assert {s["step"][0] for s in steps} == {"add", "update", "remove"} and any(not s["done"] for s in steps)
    # entries that are no favourites are passed over, and what a favourite holds beside its own four is kept
    odd = next(f for f in FILES if f["name"] == "entries that are no favourites")
    assert [f["id"] for f in odd["favorites"]] == ["kept-1", "kept-2", "kept-3", "kept-4"] and '"weight": 1.5' in odd["text_after_add"]
    assert odd["shown"]["rows"][3]["text"] == "nine letters that are no digits  (#Üäöüß1)"  # (nine characters: the first three go)
    assert [f["name"] for f in FILES if not f["favorites"]] == ["no file", "no favourites in it", "an empty list", "not JSON", "an empty file", "a byte order mark before it"]


@pytest.mark.parametrize("index", range(len(FILES)), ids=lambda i: FILES[i]["name"].replace(" ", "_"))
def test_a_file_is_read_and_added_to_as_python_does(native, index):
    want, got = FILES[index], native["files"][index]
    assert [(f["id"], f["name"], f["hex"]) for f in got["favorites"]] == [(f["id"], f["name"], f["hex"]) for f in want["favorites"]]
    assert got["menu"] == menu_of(want["shown"])
    assert got["rows"] == [{"text": r["text"], "id": r["id"]} for r in want["shown"]["rows"]]
    # reading writes nothing; a file that cannot be used is said so, and is replaced when a colour is saved
    assert got["text_after_reading"] == want["text_after_reading"] == want["text"]
    assert got.get("code") == (UNREADABLE if want["name"] in ("not JSON", "an empty file", "a byte order mark before it") else None)
    assert plain(got["text_after_add"]) == plain(want["text_after_add"])
    added = json.loads(got["text_after_add"])["favorites"][-1]
    assert re.fullmatch(UUID, added["id"]) and re.fullmatch(TIME, added["created"]) and list(added) == ["id", "name", "hex", "created"]


@pytest.mark.parametrize("index", range(len(SESSIONS)), ids=lambda i: SESSIONS[i]["name"].replace(" ", "_"))
def test_colours_are_added_changed_and_removed_as_python_does(native, index):
    want, got = SESSIONS[index], native["sessions"][index]
    assert len(got) == len(want["steps"])
    ids_before: list[str] | None = None  # (not known before the first step: the file the session starts with has its own)
    for number, (step, mine) in enumerate(zip(want["steps"], got)):
        where = f"step {number}: {step['step']}"
        assert mine["done"] == step["done"], where
        assert [(f["name"], f["hex"]) for f in mine["favorites"]] == [(f["name"], f["hex"]) for f in step["favorites"]], where
        assert plain(mine["text"]) == plain(step["text"]), where
        assert [m["text"] for m in mine["menu"]] == [m["text"] for m in menu_of(step["shown"])], where
        assert [m["data"] for m in mine["menu"]] == [f["hex"] for f in step["favorites"]], where
        assert [r["text"] for r in mine["rows"]] == [r["text"] for r in step["shown"]["rows"]], where
        # an id stays its favourite's: a change keeps it, and no two favourites have one
        ids = [f["id"] for f in mine["favorites"]]
        assert len(set(ids)) == len(ids), where
        if step["step"][0] == "update" and ids_before is not None:
            assert ids == ids_before, where
        elif step["step"][0] == "add" and step["done"]:
            assert (ids_before is None or ids[:-1] == ids_before) and re.fullmatch(UUID, ids[-1]), where
        ids_before = ids


def test_a_typed_name_is_what_the_python_windows_make_of_it(native):
    for want, got in zip(TYPED["cases"], native["names"], strict=True):
        assert got["typed"] == want["typed"]
        assert got["starred"] == want["starred"], repr(want["typed"])  # the star: nothing saved for an empty name
        assert got["saved"] == want["saved"], repr(want["typed"])      # the manage window's Save
    assert [c["starred"] for c in TYPED["cases"][:2]] == [None, "Unnamed Color"]


def warnings(run) -> list[int]:
    return [e["code"] for e in run.of("log") if e["level"] == "warning"]


def colors(run) -> list[tuple[str, str]]:
    return [(c["name"], c["hex"]) for c in run.one("favorite_colors")["colors"]]


def test_the_command_keeps_the_list(config, tmp_path):
    file = config.parent / "favorite_colors.json"
    start = vsg(config, "favorite-colors")
    assert start.status == "ok" and start.one("favorite_colors") == {"event": "favorite_colors", "file": str(file), "colors": [], "changed": False, "touched": None}
    assert not file.exists()
    sky = vsg(config, "favorite-colors", "add", "  Sky  ", "#ff80c0ff").one("favorite_colors")
    assert sky["changed"] is True and re.fullmatch(UUID, sky["touched"]) and sky["colors"] == [
        {"id": sky["touched"], "name": "Sky", "hex": "#FF80C0FF", "menu": "Sky (#80C0FF)", "row": "Sky  (#80C0FF)"}]
    six = vsg(config, "favorite-colors", "add", "six", "abcdef").one("favorite_colors")
    assert [(c["name"], c["hex"], c["menu"]) for c in six["colors"]] == [("Sky", "#FF80C0FF", "Sky (#80C0FF)"), ("six", "#ABCDEF", "six (#ABCDEF)")]
    # the file is the Python app's: its layout, its keys in their order
    held = json.loads(file.read_text(encoding="utf-8"))
    assert list(held) == ["version", "favorites"] and held["version"] == 1 and [list(f) for f in held["favorites"]] == [["id", "name", "hex", "created"]] * 2
    assert file.read_text(encoding="utf-8").startswith('{\n  "version": 1,\n  "favorites": [\n    {\n      "id": "') and not file.read_text(encoding="utf-8").endswith("\n")
    assert all(re.fullmatch(TIME, f["created"]) for f in held["favorites"])
    # changed: the name as the manage window's Save takes it; the colour kept when none is given
    renamed = vsg(config, "favorite-colors", "update", sky["touched"], "  night sky ").one("favorite_colors")
    assert renamed["changed"] is True and renamed["touched"] == sky["touched"] and [(c["name"], c["hex"]) for c in renamed["colors"]] == [("night sky", "#FF80C0FF"), ("six", "#ABCDEF")]
    both = vsg(config, "favorite-colors", "update", sky["touched"], " ", "#11223344")
    assert colors(both) == [("Unnamed Color", "#11223344"), ("six", "#ABCDEF")]
    assert json.loads(file.read_text(encoding="utf-8"))["favorites"][0]["created"] == held["favorites"][0]["created"]
    gone = vsg(config, "favorite-colors", "remove", sky["touched"])
    assert gone.one("favorite_colors")["changed"] is True and gone.one("favorite_colors")["touched"] is None and colors(gone) == [("six", "#ABCDEF")]
    assert colors(vsg(config, "favorite-colors")) == [("six", "#ABCDEF")]


def test_what_the_command_refuses(config):
    file = config.parent / "favorite_colors.json"
    vsg(config, "favorite-colors", "add", "one", "#FF000000")
    before = file.read_text(encoding="utf-8")
    one = json.loads(before)["favorites"][0]["id"]
    for args in (["add", "", "#FF000000"], ["add", "no colour", "zebra"], ["add", "short", "#FFF"], ["add", "long", "#FF00000000"],
                 ["update", "00000000-0000-4000-8000-000000000000", "nobody"], ["update", one, "not a colour", "#zebra"],
                 ["remove", "00000000-0000-4000-8000-000000000000"]):
        run = vsg(config, "favorite-colors", *args)
        assert run.status == "ok" and warnings(run) == [REFUSED], args
        event = run.one("favorite_colors")
        assert event["changed"] is False and event["touched"] is None and [c["name"] for c in event["colors"]] == ["one"], args
        assert file.read_text(encoding="utf-8") == before, args
    unknown = vsg(config, "favorite-colors", "paint", "x")
    assert unknown.status == "failed" and [e["code"] for e in unknown.of("log") if e["level"] == "error"] == [REFUSED]
    for args in (["add", "name"], ["update", one], ["remove"], ["remove", one, "more"]):
        assert vsg(config, "favorite-colors", *args).code == 2, args
    assert file.read_text(encoding="utf-8") == before


def test_a_file_that_cannot_be_used_is_said_and_stays_until_a_colour_is_saved(config):
    file = config.parent / "favorite_colors.json"
    file.parent.mkdir(parents=True, exist_ok=True)
    for text in ("{\"version\": 1, \"favorites\": [\n", "[]", "{\"favorites\": {}}", "{\"favorites\": null}", "\ufeff{}", "\xff\xfe"):
        file.write_bytes(text.encode("utf-8") if text != "\xff\xfe" else b"\xff\xfe{}")
        kept = file.read_bytes()
        run = vsg(config, "favorite-colors")
        assert run.status == "ok" and warnings(run) == [UNREADABLE] and run.one("favorite_colors")["colors"] == [], text
        assert file.read_bytes() == kept
    added = vsg(config, "favorite-colors", "add", "first", "#FFFFFFFF")
    assert warnings(added) == [UNREADABLE] and colors(added) == [("first", "#FFFFFFFF")]
    assert warnings(vsg(config, "favorite-colors")) == [] and len(json.loads(file.read_text(encoding="utf-8"))["favorites"]) == 1
