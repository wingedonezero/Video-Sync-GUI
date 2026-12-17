"""The fonts folder kept as a library (src/subtitles/font_library.h): `vsg
fonts tidy` and `vsg fonts add`, on the small fonts of
tests/data/font_library/in/ (made by tests/reference/gen_font_library.py).

Nothing of this is a port, so the reference is of two kinds: what a font
says of itself is read there with fontTools, and the library's rules are
written there a second time in Python. Both are in
tests/data/font_library.json; the native plan must equal them. The places
of the telling cases are also stated here outright.

That the tidy moves no font's bytes, loses none and writes over none is
checked on the folder itself: the sums of the files before and after.
"""

import hashlib
import json
import shutil
from pathlib import Path

import pytest

from helpers import vsg

DATA = Path(__file__).parent / "data"
IN = DATA / "font_library" / "in"
REFERENCE = json.loads((DATA / "font_library.json").read_text(encoding="utf-8"))
DETAILS = ("family", "subfamily", "typographic_family", "typographic_subfamily", "postscript_name", "version_text", "date", "glyphs", "valid")
ENDINGS = (".ttf", ".otf", ".ttc", ".woff", ".woff2")


@pytest.fixture
def config(tmp_path):
    return tmp_path / "vsg.toml"


@pytest.fixture
def folder(tmp_path):
    """The made fonts folder, copied: a test may move its files."""
    return Path(shutil.copytree(IN, tmp_path / "fonts"))


def sums(root: Path) -> dict[str, str]:
    """Every file below a folder: its path there and the sum of its bytes."""
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(root.rglob("*")) if p.is_file()}


def tidy(config, root: Path, *more: str):
    run = vsg(config, *more, "fonts", "tidy", str(root))  # (options come before the command)
    return run, run.one("font_library")


def shape(event: dict, root: Path) -> dict:
    """A native plan as the reference writes one: paths below the folder."""
    def below(path):
        return Path(path).relative_to(root).as_posix()
    return {"fonts": [{"path": below(f["path"]), "place": f["place"], "style": f["style"], "version": f["version"], "versions": f["versions"],
                       "in_place": f["in_place"]} for f in event["fonts"]],
            "duplicates": [{"path": below(d["path"]), "same_as": below(d["same_as"])} for d in event["duplicates"]],
            "unread": [below(p) for p in event["unread"]]}


def test_the_reference_is_whole():
    fonts, plan = REFERENCE["fonts"], REFERENCE["plan"]
    assert len(fonts) == 59 and len(plan["fonts"]) == 54 and len(plan["duplicates"]) == 2 and len(plan["unread"]) == 3
    assert sum(f["versions"] > 1 for f in plan["fonts"]) == 15 and sum(f["in_place"] for f in plan["fonts"]) == 1
    assert sum(not f["date"] for f in fonts if f["valid"]) == 7 and sum(not f["version_text"] for f in fonts if f["valid"]) == 3


def test_a_font_says_of_itself_what_fonttools_reads(config, folder):
    _, event = tidy(config, folder)
    want = {f["rel"]: {k: f[k] for k in DETAILS} for f in REFERENCE["fonts"] if f["valid"]}
    got = {Path(f["path"]).relative_to(folder).as_posix(): {k: f[k] for k in DETAILS} for f in event["fonts"]}
    # (of the files that are there twice the plan names one; the others' details are the same file's)
    assert got == {rel: want[rel] for rel in got} and len(got) == 54
    assert all(f["sha256"] == hashlib.sha256(Path(f["path"]).read_bytes()).hexdigest() and f["bytes"] == Path(f["path"]).stat().st_size for f in event["fonts"])


def test_the_plan_is_the_reference_one(config, folder):
    run, event = tidy(config, folder)
    assert run.status == "ok" and event["there"] and not event["applied"]
    assert shape(event, folder) == REFERENCE["plan"]


PLACES = {
    # the wider family's folder; two versions, the newer first, each with its version
    "Roboto-Medium.ttf": "Roboto/RobotoMedium-Regular (v2.138).ttf",
    "roboto/Roboto-Medium.ttf": "Roboto/RobotoMedium-Regular (v1.100141).ttf",
    # a font there once has no version in its name; of the same bytes three times one is kept
    "ROBOTO_0.TTF": "Roboto/Roboto-Regular.ttf",
    "ARIALBD_0.TTF": "Arial/Arial-BoldMT (v7.00).ttf",
    "arialbd.ttf": "Arial/Arial-BoldMT (v6.89).ttf",
    "arialbd_1.ttf": "Arial/Arial-BoldMT (v2.82).ttf",
    # a version text that names a program: the date
    "AdLibRg.ttf": "AdLib BT/AdLibBT-Regular (v2.001).ttf",
    "AdLibBT.ttf": "AdLib BT/AdLibBT-Regular (1992-04-30).ttf",
    # one version, two dates
    "same_version_b.ttf": "Twice Dated/TwiceDated-Regular (v1.00, 2004-05-06).ttf",
    "same_version_a.ttf": "Twice Dated/TwiceDated-Regular (v1.00, 2001-02-03).ttf",
    "ten.ttf": "Numbered/Numbered-Regular (v1.10).ttf",
    "nine.ttf": "Numbered/Numbered-Regular (v1.9).ttf",
    "no_ps.ttf": "No Post Script/NoPostScript-BoldItalic.ttf",
    "unsafe.ttf": "A_B_ Font_ _x___y__/A_B_Font_.ttf",
    "dots.ttf": "Ends In Dots/EndsInDots.ttf",
    "case_a.ttf": "DejaVu Sans/DejaVuSans-Bold.ttf",
    "case_b.ttf": "DejaVu Sans/DejavuSans-Oblique.ttf",
    "CAPITAL.TTF": "Capital Ending/CapitalEnding-Regular.ttf",
    "cff.OTF": "Cff Font/CffFont-Regular.otf",
    "german_first.ttf": "English Family/EnglishFamily-Regular.ttf",
    "spaces.ttf": "Spaced Out/SpacedOut-Regular.ttf",
    "collection.ttc": "Collected/Collected-One.ttc",
    "Solo/Solo-Regular.ttf": "Solo/Solo-Regular.ttf",
    "Swap/SwapA-Regular.ttf": "Swap/SwapB-Regular.ttf",
    "Swap/SwapB-Regular.ttf": "Swap/SwapA-Regular.ttf",
}


def test_the_telling_cases_go_where_the_rules_say(config, folder):
    _, event = tidy(config, folder)
    places = {Path(f["path"]).relative_to(folder).as_posix(): f["place"] for f in event["fonts"]}
    assert {path: places.get(path) for path in PLACES} == PLACES
    order = [f["place"] for f in event["fonts"]]
    newest_first = [("Arial/Arial-BoldMT (v7.00).ttf", "Arial/Arial-BoldMT (v6.89).ttf", "Arial/Arial-BoldMT (v2.82).ttf"),
                    ("Numbered/Numbered-Regular (v1.10).ttf", "Numbered/Numbered-Regular (v1.9).ttf")]
    for versions in newest_first:
        at = [order.index(place) for place in versions]
        assert at == list(range(at[0], at[0] + len(at)))
    by_sum = {f["sha256"][:6]: f["glyphs"] for f in event["fonts"] if f["place"].startswith("Bare/")}
    bare = [f["place"] for f in event["fonts"] if f["place"].startswith("Bare/")]
    assert bare == [f"Bare/Bare-Regular ({s}).ttf" for s, _ in sorted(by_sum.items(), key=lambda x: -x[1])]  # more glyphs first
    assert {d["path"].rsplit("/", 1)[-1] for d in event["duplicates"]} == {"Roboto-Regular.ttf", "copy of Roboto-Regular.ttf"}
    assert sorted(Path(p).name for p in event["unread"]) == ["cut.otf", "garbage.ttf", "web.woff"]


def test_a_look_moves_nothing(config, folder):
    before = sums(folder)
    tidy(config, folder)
    assert sums(folder) == before


def test_the_tidy_moves_every_font_to_its_place_and_loses_none(config, folder):
    before = sums(folder)
    run, event = tidy(config, folder, "--apply")
    assert run.status == "ok" and event["applied"] and event["moved"] == 53 and event["removed"] == 0
    after = sums(folder)
    # every file's bytes are still there, as often as before
    assert sorted(after.values()) == sorted(before.values())
    planned = {f["place"]: f["sha256"] for f in event["fonts"]}
    assert {place: after[place] for place in planned} == planned
    # what is no font, what was not read and the files there twice are where they were
    kept_where = {d["path"] for d in REFERENCE["plan"]["duplicates"]} | set(REFERENCE["plan"]["unread"]) | {"info.txt", "ENIGRG_.FON"}
    assert set(after) == set(planned) | kept_where
    assert not list(folder.rglob(".moving-*"))
    # and a second look finds nothing to do
    run, again = tidy(config, folder)
    assert all(f["in_place"] for f in again["fonts"]) and [f["place"] for f in again["fonts"]] == [f["place"] for f in event["fonts"]]
    assert len(again["duplicates"]) == 2


def test_the_files_there_twice_go_only_when_asked(config, folder):
    before = sums(folder)
    run, event = tidy(config, folder, "--apply", "--delete-duplicates")
    assert run.status == "ok" and event["removed"] == 2 and event["moved"] == 53
    after = sums(folder)
    assert set(after.values()) == set(before.values())  # no font's bytes are gone
    assert len(after) == len(before) - 2
    assert not (folder / "roboto").exists()  # a folder the tidy emptied is removed
    _, again = tidy(config, folder)
    assert again["duplicates"] == [] and all(f["in_place"] for f in again["fonts"])


def test_a_place_taken_by_something_else_stops_the_tidy_and_loses_nothing(config, folder):
    blocker = folder / "Arial" / "Arial-BoldMT (v7.00).ttf"
    blocker.parent.mkdir()
    blocker.mkdir()  # (a folder of that name: no font file, so the plan does not know it)
    before = sums(folder)
    run, _ = tidy(config, folder, "--apply")
    assert run.status == "failed" and len(run.log(880)) == 1 and "is there already" in run.log(880)[0]["text"]
    # every file is back where it was, none left set aside
    assert sums(folder) == before and not list(folder.rglob(".moving-*"))
    # and with the place free again a tidy goes through
    blocker.rmdir()
    run, event = tidy(config, folder, "--apply")
    assert run.status == "ok" and event["moved"] == 53


def test_no_folder(config, tmp_path):
    run = vsg(config, "fonts", "tidy", str(tmp_path / "nowhere"))
    assert run.status == "failed" and len(run.log(881)) == 1 and not run.one("font_library")["there"]


# ---- fonts added ----

def add(config, library: Path, *sources: Path):
    run = vsg(config, "--library", str(library), "fonts", "add", *[str(s) for s in sources])
    return run, run.one("fonts_added") if run.of("fonts_added") else None


def outcomes(event: dict) -> dict[str, tuple[str, str]]:
    return {Path(f["from"]).name: (f["outcome"], f["place"]) for f in event["files"]}


def test_fonts_added_to_an_empty_library_land_at_the_tidy_places(config, folder, tmp_path):
    library = tmp_path / "library"
    run, event = add(config, library, folder)
    assert run.status == "ok" and event["applied"] and event["renames"] == []
    got = sums(library)
    # as the tidy would lay them out, but for the two fonts that are there in one version with other bytes: of
    # those the first that came is taken, and so has no need of a label
    want = {f["place"]: hashlib.sha256((folder / f["path"]).read_bytes()).hexdigest() for f in REFERENCE["plan"]["fonts"]
            if not f["place"].startswith(("Bare/", "Same All/"))}
    want |= {"Bare/Bare-Regular.ttf": hashlib.sha256((folder / "bare_a.ttf").read_bytes()).hexdigest(),
             "Same All/SameAll-Regular.ttf": hashlib.sha256((folder / "same_all_a.ttf").read_bytes()).hexdigest()}
    assert got == want
    counts = [f["outcome"] for f in event["files"]]
    assert {o: counts.count(o) for o in set(counts)} == {"added": 46, "new_version": 6, "already_there": 2, "same_version": 2, "unread": 3}
    left_out = {Path(f["from"]).name: Path(f["beside"]).relative_to(library).as_posix() for f in event["files"] if f["outcome"] == "same_version"}
    assert left_out == {"bare_b.ttf": "Bare/Bare-Regular.ttf", "same_all_b.ttf": "Same All/SameAll-Regular.ttf"}
    # the same again: nothing is taken, nothing changes
    run, again = add(config, library, folder)
    assert run.status == "ok" and {f["outcome"] for f in again["files"]} == {"already_there", "same_version", "unread"}
    assert sums(library) == got


def test_a_new_version_gives_the_one_there_its_version_too(config, folder, tmp_path):
    library = tmp_path / "library"
    _, first = add(config, library, folder / "arialbd.ttf", folder / "roboto" / "Roboto-Regular.ttf")
    assert outcomes(first) == {"arialbd.ttf": ("added", "Arial/Arial-BoldMT.ttf"), "Roboto-Regular.ttf": ("added", "Roboto/Roboto-Regular.ttf")}
    run, second = add(config, library, folder / "ARIALBD_0.TTF", folder / "ROBOTO_0.TTF")
    assert run.status == "ok"
    assert outcomes(second) == {"ARIALBD_0.TTF": ("new_version", "Arial/Arial-BoldMT (v7.00).ttf"), "ROBOTO_0.TTF": ("already_there", "")}
    assert [(Path(r["from"]).relative_to(library).as_posix(), r["place"]) for r in second["renames"]] == [("Arial/Arial-BoldMT.ttf", "Arial/Arial-BoldMT (v6.89).ttf")]
    assert sorted(sums(library)) == ["Arial/Arial-BoldMT (v6.89).ttf", "Arial/Arial-BoldMT (v7.00).ttf", "Roboto/Roboto-Regular.ttf"]
    assert sums(library)["Arial/Arial-BoldMT (v6.89).ttf"] == hashlib.sha256((folder / "arialbd.ttf").read_bytes()).hexdigest()


def test_the_same_version_in_other_bytes_is_not_taken(config, folder, tmp_path):
    library = tmp_path / "library"
    add(config, library, folder / "same_all_a.ttf")
    before = sums(library)
    run, event = add(config, library, folder / "same_all_b.ttf")
    assert run.status == "ok" and outcomes(event) == {"same_all_b.ttf": ("same_version", "")}
    assert Path(event["files"][0]["beside"]).relative_to(library).as_posix() == "Same All/SameAll-Regular.ttf"
    assert sums(library) == before


def test_a_library_file_not_at_its_place_is_left_alone(config, folder, tmp_path):
    library = tmp_path / "library"
    library.mkdir()
    shutil.copyfile(folder / "arialbd.ttf", library / "my arial bold.ttf")
    run, event = add(config, library, folder / "arialbd_1.ttf")
    assert run.status == "ok" and event["renames"] == []
    assert outcomes(event) == {"arialbd_1.ttf": ("new_version", "Arial/Arial-BoldMT (v2.82).ttf")}
    assert sorted(sums(library)) == ["Arial/Arial-BoldMT (v2.82).ttf", "my arial bold.ttf"]


def test_what_is_no_font_is_named_and_not_taken(config, folder, tmp_path):
    library = tmp_path / "library"
    run, event = add(config, library, folder / "garbage.ttf", folder / "Solo" / "Solo-Regular.ttf")
    assert run.status == "ok" and outcomes(event) == {"garbage.ttf": ("unread", ""), "Solo-Regular.ttf": ("added", "Solo/Solo-Regular.ttf")}
    assert sorted(sums(library)) == ["Solo/Solo-Regular.ttf"]
    run, _ = add(config, library, tmp_path / "nowhere.ttf")
    assert run.status == "failed" and len(run.log(881)) == 1


def test_the_text_says_what_a_tidy_would_do(config, folder):
    import subprocess
    from helpers import VSG
    out = subprocess.run([str(VSG), "--config", str(config), "fonts", "tidy", str(folder)], capture_output=True, text=True, timeout=120).stdout
    assert "54 font(s), 53 not at their place, 2 file(s) there twice, 3 not read" in out
    assert "    Arial-BoldMT (v7.00).ttf  [Bold; Version 7.00; 2018-01-17; 12 glyphs]" in out
    assert "nothing was moved (--apply moves the fonts to their places" in out


# ---- a font in several versions, where a font is picked by its name ----

def test_the_style_editors_list_names_the_versions_newest_first(config):
    shown = [c["shown"] for c in vsg(config, "fonts", str(IN)).one("fonts")["choices"]]
    assert [s for s in shown if s.startswith("Arial Bold")] == ["Arial Bold  [v7.00]", "Arial Bold  [v6.89]", "Arial Bold  [v2.82]"]
    assert [s for s in shown if s.startswith("AdLib BT")] == ["AdLib BT Regular  [v2.001]", "AdLib BT Regular  [1992-04-30]"]
    # one version, two dates: the date as well
    assert [s for s in shown if s.startswith("Twice Dated")] == ["Twice Dated Regular  [v1.00, 2004-05-06]", "Twice Dated Regular  [v1.00, 2001-02-03]"]
    # a font there once, and the same file there three times: named as ever
    assert "Solo Regular" in shown and shown.count("Roboto Regular") == 3


def test_a_font_asked_for_by_name_is_its_newest_version(tmp_path):
    import subprocess
    from helpers import VSG_UNIT
    request = tmp_path / "request.json"
    request.write_text(json.dumps({"files": [], "find": [["Arial Bold", str(IN)], ["AdLib BT Regular", str(IN)], ["Twice Dated Regular", str(IN)], ["Solo Regular", str(IN)], ["Nowhere", str(IN)]]}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "font-files", str(request)], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr[-2000:]
    found = json.loads(out.stdout.strip().split("\n")[-1])["find"]
    assert [f and Path(f).relative_to(IN).as_posix() for f in found] == ["ARIALBD_0.TTF", "AdLibRg.ttf", "same_version_b.ttf", "Solo/Solo-Regular.ttf", None]  # (the 2nd and 3rd are not the first in path order)
