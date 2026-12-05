"""The romaji rules (src/ocr/romaji.h: kana written in Latin letters, the
JMdict file read, the romaji list made of it, what the dictionary editor's
Romaji tab shows) against the Python app's romaji_dictionary.py and its
window's Romaji tab (tests/reference/gen_romaji.py, tests/data/romaji.json).

Compared: 4,180 texts through the kana table (every entry of it alone,
after a small tsu, before a long vowel mark, and 3,000 mixed ones), with
the word each makes for the list; 18 OCR folders through a build (what the
JMdict file reads as, the build's answer and its progress, the list file
byte for byte, what the tab shows after); 15 folders as the tab shows them.

Not Python's: the words of a fault that is not the XML's own (a file that
is no gzip file, is cut short, has a wrong checksum, holds text that is not
UTF-8): there the build must fail and leave the folder as it was, and the
answer begins "Error: " as Python's does. An XML fault is said in the same
words ("mismatched tag: line 4, column 23"). And a folder without the
JMdict file: the Python code then downloads it; fetching is not built
in the rule itself: the command fetches it first (the tests of that are
below, against a server the test starts on this machine; no test fetches
from the JMdict project's servers).
"""

import base64
import hashlib
import json
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import VSG, VSG_UNIT, vsg

sys.path.insert(0, str(Path(__file__).parent / "reference"))
from romaji_samples import cache_bytes, gzipped  # noqa: E402
from web_server import Site, closed_port  # noqa: E402

REFERENCE = json.loads((Path(__file__).parent / "data" / "romaji.json").read_text(encoding="utf-8"))
CONVERT, BUILDS, STATUS = REFERENCE["convert"], REFERENCE["builds"], REFERENCE["status"]
XML_FAULTS = ("mismatched tag", "no element found", "undefined entity")


def files_of(folder: Path) -> dict:
    return {p.relative_to(folder).as_posix(): base64.b64encode(p.read_bytes()).decode() for p in sorted(folder.rglob("*")) if p.is_file()}


def short(value):
    """As the reference shortens a long list of words or a large file: its size and its SHA-256."""
    if isinstance(value, list) and len(value) > 200:
        return {"count": len(value), "sha256": hashlib.sha256("\n".join(value).encode("utf-8")).hexdigest()}
    if isinstance(value, str) and len(value) > 20000:
        data = base64.b64decode(value)
        return {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
    return value


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    work = tmp_path_factory.mktemp("romaji")
    request = {"convert": [c[0] for c in CONVERT], "builds": [], "status": []}
    before = {"builds": [], "status": []}
    for kind, cases in (("builds", BUILDS), ("status", STATUS)):
        for number, case in enumerate(cases):
            folder = work / kind / str(number)
            folder.mkdir(parents=True)
            for name, data in case["files"].items():
                (folder / name).write_bytes(base64.b64decode(data))
            if case.get("cache") is not None:
                (folder / "JMdict_e.gz").write_bytes(cache_bytes(case["cache"]))
            before[kind].append(files_of(folder))
            request[kind].append(str(folder))
    (work / "request.json").write_text(json.dumps(request), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "romaji", str(work / "request.json")], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    result = json.loads(out.stdout)
    for kind in ("builds", "status"):
        for number, answer in enumerate(result[kind]):
            folder = Path(request[kind][number])
            after = files_of(folder)
            answer["folder"] = str(folder)
            answer["changed"] = {n: after.get(n) for n in sorted(set(before[kind][number]) | set(after)) if before[kind][number].get(n) != after.get(n)}
    return result


def test_the_reference_is_whole():
    assert REFERENCE["kana"] == 266 and REFERENCE["extra_words"] == 118
    assert len(CONVERT) == 4180 and len(BUILDS) == 18 and len(STATUS) == 15
    assert sum(1 for c in CONVERT if c[2] is not None) > 3000 and sum(1 for c in CONVERT if c[2] is None) > 800
    assert sum(1 for b in BUILDS if b["ok"]) == 9
    assert {b["labels"]["status"] for b in BUILDS} | {s["labels"]["status"] for s in STATUS} == {"Ready", "Empty (needs rebuild)", "Not built yet"}
    assert {s["labels"]["config"] for s in STATUS} == {"Validates, Protects, No Fix Accept", "No Fix Accept", "Validates, Protects, Accept Fix",
                                                       "Protects, No Fix Accept", "Validates, Accept Fix", "Not configured"}
    assert any(len(b["progress"]) == 4 for b in BUILDS)


def test_kana_are_written_in_latin_letters_as_python_writes_them(native):
    wrong = [(text, got, [romaji, word]) for (text, romaji, word), got in zip(CONVERT, native["convert"], strict=True) if got != [romaji, word]]
    assert not wrong, f"{len(wrong)} of {len(CONVERT)} differ, the first: {wrong[:5]}"


def labels_as_compared(labels: dict, folder: str | None = None) -> dict:
    out = {k: labels[k] for k in ("status", "button", "words", "path", "cache", "config")}
    if folder is not None:
        out["path"] = out["path"].replace(folder, "<ocr>")
    return out


@pytest.mark.parametrize("number", range(len(BUILDS)), ids=[b["name"][:60] for b in BUILDS])
def test_a_list_is_built_as_python_builds_it(native, number):
    case, got = BUILDS[number], native["builds"][number]
    # (the window opened on the folder afterwards makes its other files; the reference's labels were read so too)
    made = {"names.txt", "replacements.json", "user_dictionary.txt"} - set(case["files"])
    changed = {n: short(v) for n, v in got["changed"].items() if n not in made}
    if case["cache"] is None:
        # (the Python code downloads here; the native rule is given the file by its caller)
        assert not got["ok"] and not case["ok"] and changed == case["changed"] == {}
        return
    assert got["ok"] == case["ok"]
    if case["ok"]:
        assert short(got["read"]["words"]) == case["read"]
        assert got["message"] == case["message"] and got["progress"] == case["progress"]
    else:
        assert "error" in got["read"] and got["message"].startswith("Error: ")
        if any(fault in case["message"] for fault in XML_FAULTS):
            assert got["message"] == case["message"] and got["read"]["error"][0] == 850
        else:
            assert got["read"]["error"][0] in (515, 850), got["read"]
        assert got["progress"] == case["progress"]
    assert changed == case["changed"]
    assert labels_as_compared(got["labels"], got["folder"]) == case["labels"]


@pytest.mark.parametrize("number", range(len(STATUS)), ids=[s["name"][:60] for s in STATUS])
def test_the_romaji_tab_shows_a_folder_as_pythons_does(native, number):
    case, got = STATUS[number], native["status"][number]
    assert labels_as_compared(got, got["folder"]) == case["labels"]
    assert got["state"] == {"Ready": "ready", "Empty (needs rebuild)": "empty", "Not built yet": "none"}[case["labels"]["status"]]
    assert sorted(set(got["changed"]) - {"subtitleedit"}) == case["made"]


# ---- the command: vsg romaji ----
def test_the_command_says_what_a_new_folder_has(config, tmp_path):
    ocr = tmp_path / "ocr"
    run = vsg(config, "--set", f"ocr.config_dir={ocr}", "romaji")
    assert run.status == "ok"
    assert run.one("romaji") == {"event": "romaji", "folder": str(ocr), "built": False, "ok": False, "message": "", "status": {
        "list_exists": False, "words": 0, "jmdict_cached": False, "state": "none", "status": "Not built yet",
        "button": "Build Dictionary (Download JMdict)", "word_count": "0", "list_path": str(ocr / "romaji_dictionary.txt"),
        "cache": "Not downloaded", "validation": "Validates, Protects, No Fix Accept"}}
    assert not ocr.exists()  # asking makes nothing


def test_the_command_builds_the_list_from_the_folders_jmdict(config, tmp_path):
    ocr = tmp_path / "ocr"
    ocr.mkdir()
    (ocr / "JMdict_e.gz").write_bytes(cache_bytes(BUILDS[6]["cache"]))
    run = vsg(config, "--set", f"ocr.config_dir={ocr}", "romaji", "build")
    assert run.status == "ok"
    said = [e["text"] for e in run.of("log") if e["level"] == "info"]
    assert said[:4] == ["Parsing JMdict...", "Parsing... 10000 entries", "Parsing... 20000 entries", "Saving dictionary..."]
    built = run.one("romaji")
    assert built["built"] and built["ok"] and built["message"] == BUILDS[6]["message"] == "Built romaji dictionary with 25596 words"
    assert built["status"]["status"] == "Ready" and built["status"]["word_count"] == "25,596" and built["status"]["cache"] == "Cached"
    assert short(base64.b64encode((ocr / "romaji_dictionary.txt").read_bytes()).decode()) == BUILDS[6]["changed"]["romaji_dictionary.txt"]
    # the editor's view has the tab too, and an OCR run's word lists read the new list
    shown = vsg(config, "--set", f"ocr.config_dir={ocr}", "ocr-dict").one("ocr_dictionaries")
    assert shown["romaji"]["word_count"] == "25,596" and shown["romaji"]["state"] == "ready"
    assert next(r for r in shown["word_lists"]["rows"] if r["name"] == "Romaji")["words"] == "25,596"


# ---- the JMdict file fetched (from a server the test starts on this machine: web_server.py) ----
@pytest.fixture(scope="module")
def site():
    site = Site()
    site.routes.update({"/JMdict_e.gz": ("body", cache_bytes(BUILDS[1]["cache"])), "/other/JMdict_e.gz": ("body", cache_bytes(BUILDS[5]["cache"])),
                        "/broken/JMdict_e.gz": ("body", b"this is no gzip file"), "/moved": ("redirect", "/JMdict_e.gz")})
    yield site
    site.close()


def romaji(config, ocr, *args):
    return vsg(config, "--set", f"ocr.config_dir={ocr}", "romaji", *args)


def list_of(number: int) -> bytes:
    return base64.b64decode(BUILDS[number]["changed"]["romaji_dictionary.txt"])


def test_a_build_fetches_the_jmdict_file_when_it_is_not_there(config, tmp_path, site):
    ocr = tmp_path / "ocr"
    site.requests.clear()
    run = romaji(config, ocr, "build", site.url("/JMdict_e.gz"))
    assert run.status == "ok"
    built = run.one("romaji")
    assert built["ok"] and built["message"] == "Built romaji dictionary with 135 words" and built["status"]["cache"] == "Cached"
    assert (ocr / "JMdict_e.gz").read_bytes() == cache_bytes(BUILDS[1]["cache"]) and (ocr / "romaji_dictionary.txt").read_bytes() == list_of(1)
    assert sorted(p.name for p in ocr.iterdir()) == ["JMdict_e.gz", "romaji_dictionary.txt"]
    progress = [e for e in run.of("progress") if e["task"] == "Downloading JMdict..."]
    assert progress[0]["done"] == 0 and progress[-1]["done"] == 1
    said = [e["text"] for e in run.of("log") if e["level"] == "info"]
    assert said[0].startswith(f"Downloading {site.url('/JMdict_e.gz')} (libcurl/") and said[2:4] == ["Parsing JMdict...", "Saving dictionary..."]
    # a second build uses the file that is there now: nothing is fetched
    asked = len(site.requests)
    assert romaji(config, ocr, "build", site.url("/other/JMdict_e.gz")).one("romaji")["message"] == "Built romaji dictionary with 135 words"
    assert len(site.requests) == asked == 1


def test_the_next_address_is_tried_when_one_fails(config, tmp_path, site):
    ocr = tmp_path / "ocr"
    run = romaji(config, ocr, "build", f"http://127.0.0.1:{closed_port()}/JMdict_e.gz", site.url("/nothing"), site.url("/moved"))
    assert run.status == "ok" and run.one("romaji")["ok"]
    warned = [e for e in run.log(870) if e["level"] == "warning"]
    assert len(warned) == 2 and "404" in warned[1]["text"]
    assert (ocr / "romaji_dictionary.txt").read_bytes() == list_of(1)


def test_a_build_without_the_file_and_without_a_server_fails_and_leaves_the_list(config, tmp_path, site):
    ocr = tmp_path / "ocr"
    ocr.mkdir()
    (ocr / "romaji_dictionary.txt").write_text("furui\n", encoding="utf-8")
    run = romaji(config, ocr, "build", f"http://127.0.0.1:{closed_port()}/JMdict_e.gz", site.url("/nothing"))
    assert run.status == "failed" and [e["text"] for e in run.log(864)] == ["Failed to download JMdict"]
    assert len(run.log(870)) == 2
    built = run.one("romaji")
    assert built["built"] and not built["ok"] and built["message"] == "Failed to download JMdict"
    assert built["status"]["words"] == 1 and built["status"]["status"] == "Ready" and built["status"]["cache"] == "Not downloaded"
    assert sorted(p.name for p in ocr.iterdir()) == ["romaji_dictionary.txt"]
    assert (ocr / "romaji_dictionary.txt").read_text(encoding="utf-8") == "furui\n"


def test_a_fetched_file_that_cannot_be_read_is_not_kept(config, tmp_path, site):
    ocr = tmp_path / "ocr"
    run = romaji(config, ocr, "build", site.url("/broken/JMdict_e.gz"))
    assert run.status == "failed" and len(run.log(865)) == 1 and run.one("romaji")["message"].startswith("Error: ")
    assert sorted(p.name for p in ocr.iterdir()) == []


def test_rebuild_fetches_anew_and_makes_the_list_of_the_new_file(config, tmp_path, site):
    ocr = tmp_path / "ocr"
    assert romaji(config, ocr, "build", site.url("/JMdict_e.gz")).status == "ok"
    run = romaji(config, ocr, "rebuild", site.url("/other/JMdict_e.gz"))
    assert run.status == "ok" and run.one("romaji")["message"] == BUILDS[5]["message"] == "Built romaji dictionary with 119 words"
    assert (ocr / "JMdict_e.gz").read_bytes() == cache_bytes(BUILDS[5]["cache"]) and (ocr / "romaji_dictionary.txt").read_bytes() == list_of(5)
    assert sorted(p.name for p in ocr.iterdir()) == ["JMdict_e.gz", "romaji_dictionary.txt"]


@pytest.mark.parametrize("address, number", [("/nothing", 864), ("/broken/JMdict_e.gz", 865)])
def test_a_rebuild_that_fails_leaves_the_folder_as_it_was(config, tmp_path, site, address, number):
    ocr = tmp_path / "ocr"
    assert romaji(config, ocr, "build", site.url("/JMdict_e.gz")).status == "ok"
    run = romaji(config, ocr, "rebuild", site.url(address))
    assert run.status == "failed" and len(run.log(number)) == 1
    assert run.one("romaji")["status"]["word_count"] == "135"
    assert (ocr / "JMdict_e.gz").read_bytes() == cache_bytes(BUILDS[1]["cache"]) and (ocr / "romaji_dictionary.txt").read_bytes() == list_of(1)
    assert sorted(p.name for p in ocr.iterdir()) == ["JMdict_e.gz", "romaji_dictionary.txt"]


def test_the_addresses_the_dictionary_is_fetched_from_are_the_projects_own():
    # (said by the command's help; no test fetches from them)
    out = subprocess.run([str(VSG), "--help"], capture_output=True, text=True, timeout=60)
    assert "romaji [build | rebuild] [<address> ...]" in out.stdout


def test_a_build_that_fails_leaves_the_list_and_says_why(config, tmp_path):
    ocr = tmp_path / "ocr"
    ocr.mkdir()
    (ocr / "romaji_dictionary.txt").write_text("furui\n", encoding="utf-8")
    (ocr / "JMdict_e.gz").write_bytes(gzipped(b"<JMdict><entry></JMdict>"))
    run = vsg(config, "--set", f"ocr.config_dir={ocr}", "romaji", "build")
    assert run.status == "failed"
    assert [e["text"] for e in run.log(865)] == ["Error: mismatched tag: line 1, column 17"]
    assert run.one("romaji")["message"] == "Error: mismatched tag: line 1, column 17"
    assert (ocr / "romaji_dictionary.txt").read_text(encoding="utf-8") == "furui\n"
    assert sorted(p.name for p in ocr.iterdir()) == ["JMdict_e.gz", "romaji_dictionary.txt"]


def test_the_command_takes_nothing_build_or_rebuild(config, tmp_path):
    out = subprocess.run([str(VSG), "--config", str(config), "romaji", "refresh"], capture_output=True, text=True, timeout=60)
    assert out.returncode != 0 and "romaji takes nothing, or build or rebuild" in out.stderr


def test_the_command_in_words(config, tmp_path):
    ocr = tmp_path / "ocr"
    ocr.mkdir()
    (ocr / "JMdict_e.gz").write_bytes(cache_bytes(BUILDS[1]["cache"]))
    out = subprocess.run([str(VSG), "--config", str(config), "--set", f"ocr.config_dir={ocr}", "romaji", "build"],
                         capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr
    lines = out.stdout.split("\n")
    assert "Built romaji dictionary with 135 words" in lines and "the romaji list: Ready" in lines and "  words: 135" in lines
    assert f"  file: {ocr / 'romaji_dictionary.txt'}" in lines and "  JMdict: Cached" in lines
    assert "  used for: Validates, Protects, No Fix Accept" in lines
