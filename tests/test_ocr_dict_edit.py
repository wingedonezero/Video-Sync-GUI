"""The OCR dictionary editor's rules (src/ocr/dict_edit.h) against the Python
app's own window (python/vsg_qt/ocr_dictionary_dialog), which
tests/reference/gen_ocr_dict_edit.py opened off screen on made OCR folders
and worked through each case's steps (tests/data/ocr_dict_edit.json).

Compared for the opening of every folder and after every step: the files of
the folder that are new, different or gone, byte for byte (the rule file,
the word lists, their backups, the two settings files); the file an export
wrote; the message boxes the step answers with; and what the window shows:
the rules table with what a picked row puts into the form, the two word
lists whole and under five filter texts with their count lines, the
Subtitle Edit tab, the Word Lists tab.

Two things are not the Python window's:
  - the order a word list is shown in. The Python window's list widget
    sorts by the machine's language rules; the native list is in the order
    the file is written in (by the words' lower case), which the test
    checks against Python's own sorted(key=str.lower);
  - the words of an error that says why a file could not be read (the
    Python exception's text): compared up to "Error reading file:".

And one is Qt's: a text that starts with the character U+FEFF (a word or a
pattern brought in from a file that starts with a byte order mark) is in
the files with it, as in Python's, and a Qt control shows it without. The
native rules give the text as the file has it; the comparison takes the
character off, as the control does.
"""

import base64
import json
import subprocess
from pathlib import Path

import pytest

from helpers import VSG, VSG_UNIT, vsg

REFERENCE = json.loads((Path(__file__).parent / "data" / "ocr_dict_edit.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
FILTERS = REFERENCE["filters"]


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


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    work = tmp_path_factory.mktemp("ocr_dict_edit")
    request = {"filters": FILTERS, "cases": []}
    starts = []
    for number, case in enumerate(CASES):
        ocr, outside = work / str(number) / "ocr", work / str(number) / "outside"
        for folder, files in ((ocr, case["files"]), (outside, case["outside"])):
            folder.mkdir(parents=True)
            for name, data in files.items():
                (folder / name).parent.mkdir(parents=True, exist_ok=True)
                (folder / name).write_bytes(base64.b64decode(data))
        starts.append((snapshot(ocr), snapshot(outside)))
        request["cases"].append({"ocr": str(ocr), "outside": str(outside), "snap": str(work / str(number) / "snap"),
                                 "steps": [s["step"] for s in case["steps"]]})
    (work / "request.json").write_text(json.dumps(request), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "ocr-dict-edit", str(work / "request.json")], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    for number, result in enumerate(results):
        # the folders as they were after the opening (0) and after every step, from the copies the run made
        snaps = work / str(number) / "snap"
        before_ocr, before_outside = starts[number]
        result["folders"] = []
        for k in range(len(CASES[number]["steps"]) + 1):
            after_ocr, after_outside = snapshot(snaps / str(k) / "ocr"), snapshot(snaps / str(k) / "outside")
            result["folders"].append({"changed": changes(before_ocr, after_ocr), "written": changes(before_outside, after_outside)["files"]})
            before_ocr, before_outside = after_ocr, after_outside
        result["ocr"], result["outside"] = str(work / str(number) / "ocr"), str(work / str(number) / "outside")
    return results


def as_a_control_shows_it(value):
    """Every text without a U+FEFF at its start: a Qt control does not take that character over from a text it is given."""
    if isinstance(value, str):
        return value.removeprefix("\ufeff")
    if isinstance(value, list):
        return [as_a_control_shows_it(v) for v in value]
    if isinstance(value, dict):
        return {k: as_a_control_shows_it(v) for k, v in value.items()}
    return value


def words_as_compared(view: dict) -> dict:
    """A word list without the order it is shown in: the words, and under each filter its count line and the words left."""
    words = as_a_control_shows_it(view["words"])
    return {"words": sorted(words),
            "filtered": [{"filter": f["filter"], "stats": f["stats"], "shown": sorted(words[i] for i in f["shown"])}
                         for f in view["filtered"]]}


def view_as_compared(view: dict, ocr: str | None = None) -> dict:
    out = as_a_control_shows_it(json.loads(json.dumps(view)))
    out["user"], out["names"] = words_as_compared(view["user"]), words_as_compared(view["names"])
    if ocr is not None:
        out["se"]["folder"] = out["se"]["folder"].replace(ocr, "<ocr>")
    return out


def messages_as_compared(messages: list, outside: str | None = None) -> list:
    out = []
    for kind, title, text in messages:
        if outside is not None:
            text = text.replace(outside, "<outside>")
        cut = text.find("Error reading file:")
        out.append([kind, title, text if cut < 0 else text[:cut + len("Error reading file:")]])
    return out


def differing(a, b, path="") -> list[str]:
    """Where two JSON values differ, as paths (the first few)."""
    if type(a) is not type(b):
        return [f"{path}: {a!r} != {b!r}"]
    if isinstance(a, dict):
        out = []
        for key in sorted(set(a) | set(b)):
            if key not in a or key not in b:
                out.append(f"{path}/{key}: only in {'the native one' if key in a else 'the reference'}")
            else:
                out += differing(a[key], b[key], f"{path}/{key}")
        return out[:8]
    if isinstance(a, list):
        if len(a) != len(b):
            return [f"{path}: {len(a)} items != {len(b)}: {a!r} != {b!r}"[:600]]
        out = []
        for i, (x, y) in enumerate(zip(a, b)):
            out += differing(x, y, f"{path}/{i}")
        return out[:8]
    return [] if a == b else [f"{path}: {a!r} != {b!r}"]


def test_the_reference_is_whole():
    assert len(CASES) == 30 and sum(len(c["steps"]) for c in CASES) == 154
    done = {s["step"]["do"] for c in CASES for s in c["steps"]}
    assert done == {"add_rule", "update_rule", "delete_rule", "import_rules", "export_rules", "reset_rules", "add_word",
                    "delete_words", "import_words", "export_words", "clear_words", "se_type", "list_flag", "move_list", "reset_lists"}
    titles = {m[1] for c in CASES for s in c["steps"] for m in s["messages"]}
    assert titles == {"Invalid Rule", "Error", "Cannot Edit", "Cannot Delete", "Import Complete", "Export Complete"}
    changed = {name for c in CASES for s in c["steps"] for name in s["changed"]["files"]}
    assert changed == {"replacements.json", "replacements.json.bak", "user_dictionary.txt", "user_dictionary.txt.bak", "names.txt",
                       "names.txt.bak", "subtitle_edit_config.json", "ocr_config.json"}
    # steps that change nothing are there too, and files that go
    assert sum(1 for c in CASES for s in c["steps"] if not s["changed"]["files"]) > 30
    assert any(v is None for c in CASES for s in c["steps"] for v in s["changed"]["files"].values())


@pytest.mark.parametrize("number", range(len(CASES)), ids=[c["name"][:60] for c in CASES])
def test_a_folder_opened_and_changed_as_the_python_window_does(native, number):
    case, got = CASES[number], native[number]
    wrong = []
    # the opening
    wrong += [f"opened, files{d}" for d in differing(got["folders"][0]["changed"], case["opened"]["changed"])]
    wrong += [f"opened, view{d}" for d in differing(view_as_compared(got["opened"], got["ocr"]), view_as_compared(case["opened"]["view"]))]
    for k, (expected, answer) in enumerate(zip(case["steps"], got["steps"])):
        said = f"step {k} ({json.dumps(expected['step'], ensure_ascii=False)[:90]})"
        assert "error" not in answer, f"{said}: {answer.get('error')}"
        wrong += [f"{said}, messages{d}" for d in differing(messages_as_compared(answer["messages"], got["outside"]),
                                                             messages_as_compared(expected["messages"]))]
        folders = got["folders"][k + 1]
        wrong += [f"{said}, files{d}" for d in differing(folders["changed"], expected["changed"])]
        wrong += [f"{said}, written{d}" for d in differing(folders["written"], expected["written"])]
        wrong += [f"{said}, view{d}" for d in differing(view_as_compared(answer["view"], got["ocr"]), view_as_compared(expected["view"]))]
    assert not wrong, "\n".join(wrong[:12])


def test_a_word_list_is_shown_in_the_order_its_file_is_written_in(native):
    seen = 0
    for got in native:
        for answer in [got["opened"], *(s["view"] for s in got["steps"])]:
            for which in ("user", "names"):
                words = answer[which]["words"]
                assert words == sorted(words, key=lambda w: (w.lower(), w.encode("utf-8")))
                seen += len(words) > 3
    assert seen > 100


@pytest.mark.parametrize("step, why", [
    ({"do": "nothing_like_it"}, "no step"),
    ({"pattern": "a"}, "\"do\""),
    ({"do": "add_rule", "pattern": "a", "type": "fuzzy"}, "type"),
    ({"do": "add_rule", "pattern": 5}, "texts"),
    ({"do": "update_rule", "row": 99, "pattern": "a"}, "no row 99"),
    ({"do": "delete_rule", "row": -1}, "row"),
    ({"do": "delete_rule", "filter": "mine", "row": 0}, "user, se or all"),
    ({"do": "add_word", "list": "other", "word": "a"}, "\"user\" or \"names\""),
    ({"do": "add_word", "list": "user"}, "\"word\""),
    ({"do": "delete_words", "list": "user", "words": "a"}, "\"words\""),
    ({"do": "se_type", "kind": "fonts", "on": True}, "no kind"),
    ({"do": "se_type", "kind": "names", "on": "yes"}, "true or false"),
    ({"do": "list_flag", "row": 0, "flag": "enabled", "on": True}, "ticks"),
    ({"do": "list_flag", "row": 8, "flag": "accept", "on": True}, "no row 8"),
    ({"do": "move_list", "row": 0}, "\"up\""),
    ({"do": "import_rules"}, "\"file\""),
])
def test_a_step_that_cannot_be_done_is_refused_and_changes_nothing(tmp_path, step, why):
    ocr, outside = tmp_path / "ocr", tmp_path / "outside"
    for name, data in CASES[1]["files"].items():
        (ocr / name).parent.mkdir(parents=True, exist_ok=True)
        (ocr / name).write_bytes(base64.b64decode(data))
    outside.mkdir()
    request = {"filters": [], "cases": [{"ocr": str(ocr), "outside": str(outside), "snap": str(tmp_path / "snap"), "steps": [step]}]}
    (tmp_path / "request.json").write_text(json.dumps(request), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "ocr-dict-edit", str(tmp_path / "request.json")], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr[-3000:]
    answer = json.loads(out.stdout)["steps"][0]
    assert answer["error"][0] == 863 and why in answer["error"][1], answer
    assert snapshot(tmp_path / "snap" / "1" / "ocr") == snapshot(tmp_path / "snap" / "0" / "ocr")


# ---- the command: vsg ocr-dict ----
def ocr_dict(config, ocr, request=None):
    args = ["--set", f"ocr.config_dir={ocr}"]
    if request is not None:
        steps = config.parent / "steps.json"
        steps.write_text(json.dumps(request), encoding="utf-8")
        args += ["--steps", str(steps)]
    return vsg(config, *args, "ocr-dict")


def test_the_command_shows_a_new_folder_and_makes_its_files(config, tmp_path):
    ocr = tmp_path / "ocr"
    run = ocr_dict(config, ocr)
    assert run.status == "ok"
    shown = run.one("ocr_dictionaries")
    assert shown["folder"] == str(ocr) and shown["answers"] == []
    assert shown["rules"] == {"filter": "user", "count": "0 user rules", "rows": []}
    assert shown["user"] == {"filter": "", "words": [], "shown": [], "stats": "0 words"} and shown["names"] == shown["user"]
    assert shown["subtitle_edit"]["folder"] == str(ocr / "subtitleedit") and shown["subtitle_edit"]["files"] == []
    assert shown["subtitle_edit"]["types"] == {k: True for k in ("ocr_fix", "names", "no_break", "spell_words", "interjections", "word_split")}
    assert [r["name"] for r in shown["word_lists"]["rows"]] == ["System Dictionary", "User Dictionary", "Names", "SE Spell Words", "SE Names",
                                                                "SE Interjections", "Romaji", "SE Word Split"]
    assert shown["word_lists"]["status"] == "8 word lists configured, 0 total words"
    assert sorted(p.name for p in ocr.iterdir()) == ["names.txt", "replacements.json", "subtitleedit", "user_dictionary.txt"]


def test_the_command_does_a_files_steps_and_says_what_each_answered(config, tmp_path):
    ocr = tmp_path / "ocr"
    for name, data in CASES[1]["files"].items():
        (ocr / name).parent.mkdir(parents=True, exist_ok=True)
        (ocr / name).write_bytes(base64.b64decode(data))
    request = {"steps": [{"do": "add_rule", "pattern": " teh ", "replacement": "the", "type": "word"},
                         {"do": "add_rule", "pattern": "teh", "replacement": "other", "type": "word"},
                         {"do": "add_word", "list": "names", "word": "Kyon"},
                         {"do": "se_type", "kind": "names", "on": False},
                         {"do": "export_words", "list": "names", "file": str(tmp_path / "names_out.txt")}],
               "show": {"rules": "all", "user_filter": "SEN", "names_filter": "zzz"}}
    run = ocr_dict(config, ocr, request)
    assert run.status == "ok"
    shown = run.one("ocr_dictionaries")
    assert shown["answers"] == [[], [{"kind": "warning", "title": "Error", "text": "Rule for pattern 'teh' already exists"}], [], [],
                                [{"kind": "information", "title": "Export Complete", "text": f"Words exported to {tmp_path / 'names_out.txt'}"}]]
    assert shown["rules"]["filter"] == "all" and shown["rules"]["count"] == "7 user + 11 SE rules"
    assert [r["pattern"] for r in shown["rules"]["rows"] if r["user"]][-1] == "teh"
    assert shown["rules"]["rows"][8]["form"] == {"pattern": "H ey.", "replacement": "Hey.", "type": "literal", "gated": False,
                                                 "description": "(SE: whole_line)"}
    assert shown["user"]["filter"] == "SEN" and shown["user"]["stats"] == "Showing 1 of 5 words"
    assert [w for w, s in zip(shown["user"]["words"], shown["user"]["shown"]) if s] == ["Senpai"]
    assert shown["names"]["stats"] == "Showing 0 of 5 words" and "Kyon" in shown["names"]["words"]
    assert shown["subtitle_edit"]["types"]["names"] is False and shown["subtitle_edit"]["stats"] == "6 of 7 files enabled"
    assert (tmp_path / "names_out.txt").read_text(encoding="utf-8") == "# Names Dictionary\n\nBill\nKyon\nmarie\nSatō\nTanaka"
    # the same folder shown again holds what the steps left
    again = ocr_dict(config, ocr, {"show": {"rules": "user"}}).one("ocr_dictionaries")
    assert again["answers"] == [] and again["rules"]["count"] == "7 user rules" and "Kyon" in again["names"]["words"]


def test_the_command_stops_at_a_step_it_refuses(config, tmp_path):
    ocr = tmp_path / "ocr"
    run = ocr_dict(config, ocr, {"steps": [{"do": "add_word", "list": "user", "word": "first"},
                                           {"do": "delete_rule", "row": 4},
                                           {"do": "add_word", "list": "user", "word": "third"}]})
    assert run.status == "failed"
    assert [e["text"] for e in run.log(863)] == ["step 2: the rules table has no row 4 (it has 0)"]
    shown = run.one("ocr_dictionaries")
    assert shown["answers"] == [[]] and shown["user"]["words"] == ["first"]


@pytest.mark.parametrize("text, why", [("{ nope", "a steps file is a JSON object"), ('{"steps": 5}', '"steps" is a list'),
                                       ('{"show": {"rules": "mine"}}', "user, se or all"), ('{"show": {"user_filter": 1}}', "texts")])
def test_a_steps_file_that_is_none_is_refused(config, tmp_path, text, why):
    steps = tmp_path / "steps.json"
    steps.write_text(text, encoding="utf-8")
    run = vsg(config, "--set", f"ocr.config_dir={tmp_path / 'ocr'}", "--steps", str(steps), "ocr-dict")
    assert run.status == "failed" and why in run.log(863)[0]["text"]
    assert not run.of("ocr_dictionaries") and not (tmp_path / "ocr").exists()


def test_the_command_in_words(config, tmp_path):
    ocr = tmp_path / "ocr"
    for name, data in CASES[1]["files"].items():
        (ocr / name).parent.mkdir(parents=True, exist_ok=True)
        (ocr / name).write_bytes(base64.b64decode(data))
    steps = tmp_path / "steps.json"
    steps.write_text(json.dumps({"steps": [{"do": "add_rule", "pattern": "", "replacement": "x"}, {"do": "reset_lists"}]}), encoding="utf-8")
    out = subprocess.run([str(VSG), "--config", str(config), "--set", f"ocr.config_dir={ocr}", "--steps", str(steps), "ocr-dict"],
                         capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr
    lines = out.stdout.split("\n")
    assert f"the OCR dictionaries in {ocr}" in lines[0]
    assert '  step 1: warning "Invalid Rule": Pattern cannot be empty.' in lines and "  step 2: done" in lines
    assert "  replacement rules: 6 user rules" in lines and "    User  word  vou -> you  # a v for a y" in lines
    assert "    User  word_middle  rn -> m  (only when the reading is unsure)" in lines
    assert "  user dictionary: 5 words" in lines and "  names: 4 words" in lines
    assert f"  Subtitle Edit's files ({ocr / 'subtitleedit'}): 7 of 7 files enabled" in lines
    assert "    Enabled  OCR Fix List  deu_OCRFixReplaceList.xml" in lines
    assert "  word lists: 8 word lists configured, 22 total words" in lines
    assert "      60  Romaji  (built, 3 words)  validates  protects" in lines
