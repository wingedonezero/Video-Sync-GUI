"""A job's set-up and its layout from the command line (`vsg setup`,
`layout`, `layout-states`, `layout-paste`, `layout-remove`, `layout-clear`:
src/engine/setup.cpp) on real files, the made ones of
tests/reference/analyze_media.py.

Against the Python app ("media" in tests/data/layouts.json, where its own
track listing, its set-up window and its layout manager ran on the same
files): what the set-up opens with, and the layout file that is saved.

On its own: a job's layout shown again, a set-up reopened from its layout,
a layout pasted inside a batch (and only there, and only onto a job whose
tracks are the same), layouts removed, what is refused and with which
message number."""

import json
import os
import re
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, vsg

sys.path.insert(0, str(Path(__file__).parent / "reference"))
import analyze_media  # noqa: E402

REFERENCE = json.loads((Path(__file__).parent / "data" / "layouts.json").read_text(encoding="utf-8"))
MEDIA_CASES = REFERENCE["media"]

UNREADABLE, REFUSED, INCOMPATIBLE, NONE, NOT_IN_BATCH, STEP_UNKNOWN, EMPTY, JOB_UNCLEAR = 570, 571, 573, 574, 575, 580, 581, 582


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("layout_commands") / "media"
    analyze_media.build(folder, FFMPEG)
    return folder


class App:
    """One set-up of the app: its settings file and its temp folder (where the layouts are kept)."""

    def __init__(self, work: Path) -> None:
        self.work = work
        self.temp = work / "temp"
        self.layouts = self.temp / "job_layouts"

    def run(self, *args: str):
        return vsg(self.work / "vsg.toml", "--set", f"paths.temp_root={self.temp}", "--set", f"paths.output_folder={self.work / 'out'}", *args)

    def steps(self, steps: list) -> str:
        path = self.work / "steps.json"
        path.write_text(json.dumps({"steps": steps}), encoding="utf-8")
        return str(path)


@pytest.fixture
def app(tmp_path) -> App:
    return App(tmp_path)


def label_of(choice: dict) -> str:
    if choice["source"] == "Source 1":
        return "Source 1 (default)"
    if choice["source"] == "None":
        return "None (no chapters)"
    if choice["usable"]:
        return choice["source"]
    return f"{choice['source']} (incompatible: {choice['why_not']})" if choice["probed"] else f"{choice['source']} (probe unavailable)"


def shown(rows: list) -> list:
    # (and, for an external subtitle, the source its "Sync to" list stands on; whether the row is a generated track)
    return [[r["source"], r["type"], r["id"], r["is_default"], r["type"] == "subtitles" and r["is_forced_display"], r["apply_track_name"],
             (r["sync_to"] or "Source 1") if r["type"] == "subtitles" and r["source"] == "External" else None, r["is_generated"]] for r in rows]


def in_place(value, media: Path):
    return json.loads(json.dumps(value).replace("{MEDIA}", str(media)))


def test_the_reference_is_whole():
    assert [c["name"] for c in MEDIA_CASES] == ["three sources", "a source without pictures", "a source that is no media file", "the reference without sound"]
    assert [len(c["refused"]) for c in MEDIA_CASES] == [1, 1, 1, 0]
    assert all(c["file"] is not None for c in MEDIA_CASES)


@pytest.mark.parametrize("index", range(len(MEDIA_CASES)), ids=[c["name"] for c in MEDIA_CASES])
def test_a_set_up_on_real_files_is_the_python_apps(app, media, index):
    case = in_place(MEDIA_CASES[index], media)
    sources = [str(media / file) for file in case["files"]]

    # as the window opens: the tracks, nothing taken, which sources can give the chapters
    opened = app.run("setup", *sources)
    assert opened.status == "ok"
    setup = opened.one("setup")
    assert setup["sources"] == case["sources"]
    assert setup["listed"] == case["opened"]["listed"]
    assert [[s["source"], s["tracks"]] for s in setup["tracks"]] == case["tracks"]
    assert setup["rows"] == [] and not setup["from_saved"]
    assert [[c["source"], c["usable"], label_of(c)] for c in setup["chapter_choices"]] == case["opened"]["chapter_choices"]
    assert not app.layouts.exists() or not list(app.layouts.iterdir())

    # a step that cannot be done ends the command, and nothing is saved
    steps = case["steps"]
    if case["refused"]:
        failed = app.run("--steps", app.steps(steps), "setup", *sources)
        assert failed.status == "failed" and not failed.of("layout")
        first = case["refused"][0]
        assert any(e["text"].startswith(f"step {first + 1}: ") for e in failed.of("log") if e["level"] == "error")
        steps = [step for number, step in enumerate(steps) if number not in case["refused"]]

    done = app.run("--steps", app.steps(steps), "setup", *sources)
    assert done.status == "ok", done.events
    assert shown(done.one("setup")["rows"]) == case["before_ok"]
    saved = done.one("layout")
    assert saved["what"] == "saved"
    file = Path(saved["file"])
    # (the job's id is this app's own, of the sources' whole paths: everything else in the file is the Python app's)
    job_id = saved["layout"]["job_id"]
    assert job_id != case["file"]["job_id"] and len(job_id) == 16
    case["file"]["job_id"] = job_id
    assert file == app.layouts / f"{job_id}.json" and file.is_file()
    assert [p.name for p in app.layouts.iterdir()] == [file.name]  # the file written beside it first is gone
    held = json.loads(file.read_text(encoding="utf-8"))
    assert re.fullmatch(r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d(\.\d{6})?", held.pop("saved_timestamp"))
    assert held == case["file"]
    assert {k: v for k, v in saved["layout"].items() if k != "saved_timestamp"} == case["file"]

    # the layout shown, and the set-up opened again on it
    again = app.run("layout", *sources)
    assert again.status == "ok" and again.one("layout")["what"] == "shown" and again.one("layout")["layout"] == saved["layout"]
    assert [j["configured"] for j in app.run("layout-states", *sources).one("layout_states")["jobs"]] == [True]
    reopened = app.run("setup", *sources).one("setup")
    assert reopened["from_saved"]
    rows = sorted(case["file"]["enhanced_layout"], key=lambda r: r["user_order_index"])
    assert reopened["rows"] == rows
    assert reopened["attachment_sources"] == case["file"]["attachment_sources"] and reopened["chapter_source"] == case["file"]["chapter_source"]
    assert {s["source"]: {k: v for k, v in s.items() if k in case["file"]["source_settings"].get(s["source"], {})} for s in reopened["source_settings"]} == \
        case["file"]["source_settings"]

    # saved again with nothing changed: the same layout
    same = app.run("--steps", app.steps([]), "setup", *sources)
    assert {k: v for k, v in same.one("layout")["layout"].items() if k != "saved_timestamp"} == case["file"]


def test_what_is_not_a_set_up_is_refused(app, media):
    sources = [str(media / "ref.mkv"), str(media / "later.mkv")]
    # nothing taken: nothing saved
    empty = app.run("--steps", app.steps([]), "setup", *sources)
    assert empty.status == "failed" and len(empty.log(EMPTY)) == 1 and not empty.of("layout")
    assert app.run("layout", *sources).log(NONE) and app.run("layout", *sources).status == "failed"
    assert [j["configured"] for j in app.run("layout-states", *sources).one("layout_states")["jobs"]] == [False]
    # steps that are none
    for steps in ([{"paint": 1}], [{"add": ["Source 1"]}], [{"add": ["Source 1", 0], "default": 0}], [{"options": [0, {"colour": "red"}]}], [{"move": [0, 3]}]):
        bad = app.run("--steps", app.steps([{"add": ["Source 1", 0]}, *steps]), "setup", *sources)
        assert bad.status == "failed" and len(bad.log(STEP_UNKNOWN)) == 1 and bad.log(STEP_UNKNOWN)[0]["text"].startswith("step 2: "), steps
    (app.work / "steps.json").write_text("not json", encoding="utf-8")
    assert app.run("--steps", str(app.work / "steps.json"), "setup", *sources).log(STEP_UNKNOWN)
    assert app.run("--steps", str(app.work / "none.json"), "setup", *sources).log(STEP_UNKNOWN)
    assert not app.layouts.exists() or not list(app.layouts.iterdir())


def test_a_layout_file_that_cannot_be_used_is_said_and_the_set_up_opens_empty(app, media):
    sources = [str(media / "ref.mkv"), str(media / "later.mkv")]
    done = app.run("--steps", app.steps([{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}]), "setup", *sources)
    file = Path(done.one("layout")["file"])
    held = json.loads(file.read_text(encoding="utf-8"))
    for text, code in (("{ not json", UNREADABLE), (json.dumps({k: v for k, v in held.items() if k != "track_signature"}), REFUSED),
                       (json.dumps(dict(held, enhanced_layout=[dict(held["enhanced_layout"][0], id="zero")])), REFUSED)):
        file.write_text(text, encoding="utf-8")
        opened = app.run("setup", *sources)
        assert opened.status == "ok" and len(opened.log(code)) == 1 and opened.log(code)[0]["level"] == "warning"
        assert opened.one("setup")["rows"] == [] and not opened.one("setup")["from_saved"]
        shown_again = app.run("layout", *sources)
        assert shown_again.status == "failed" and len(shown_again.log(code)) == 1 and str(file) in shown_again.log(code)[0]["text"]
    # a new set-up takes the broken file's place
    assert app.run("--steps", app.steps([{"add": ["Source 1", 1]}]), "setup", *sources).status == "ok"
    assert [r["id"] for r in json.loads(file.read_text(encoding="utf-8"))["enhanced_layout"]] == [1]


@pytest.fixture
def batch(media, tmp_path) -> tuple[Path, Path]:
    """Two folders of three episodes: the first two with the same tracks, the third with an audio track more."""
    one, two = tmp_path / "Show" / "BD", tmp_path / "Show" / "DVD"
    one.mkdir(parents=True)
    two.mkdir(parents=True)
    for name, first, second in (("Ep 1.mkv", "ref.mkv", "later.mkv"), ("Ep 2.mkv", "ref_container.mkv", "earlier.mkv"),
                                ("Ep 3.mkv", "ref_two_tracks.mkv", "later.mkv")):
        os.link(media / first, one / name)
        os.link(media / second, two / name)
    return one, two


STEPS = [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"add": ["Source 1", 1]}, {"default": 1}, {"name": 2}, {"options": [1, {"convert_to_flac": True}]},
         {"attachments": ["Source 2"]}, {"source-settings": {"source": "Source 2", "use_source_separation": True}}]


def test_a_layout_is_pasted_inside_a_batch(app, batch):
    one, two = batch
    folders = [str(one), str(two)]
    # which job, among several
    unclear = app.run("--steps", app.steps(STEPS), "setup", *folders)
    assert unclear.status == "failed" and len(unclear.log(JOB_UNCLEAR)) == 1
    assert app.run("--job", "4", "setup", *folders).log(JOB_UNCLEAR)
    first = app.run("--job", "1", "--steps", app.steps(STEPS), "setup", *folders)
    assert first.status == "ok"
    copied = first.one("layout")["layout"]
    assert [j["configured"] for j in app.run("layout-states", *folders).one("layout_states")["jobs"]] == [True, False, False]
    assert [j["name"] for j in app.run("layout-states", *folders).one("layout_states")["jobs"]] == ["Ep 1.mkv", "Ep 2.mkv", "Ep 3.mkv"]

    # onto every other job: the one with the same tracks gets it, the one with other tracks is skipped
    pasted = app.run("--from", "1", "layout-paste", *folders)
    assert pasted.status == "ok"
    got = pasted.one("layout")
    assert got["what"] == "pasted" and got["sources"] == [["Source 1", str(one / "Ep 2.mkv")], ["Source 2", str(two / "Ep 2.mkv")]]
    skipped = pasted.log(INCOMPATIBLE)
    assert len(skipped) == 1 and skipped[0]["level"] == "warning" and skipped[0]["text"] == "Skipped pasting to Ep 3.mkv: Incompatible track structure."
    assert any(e["text"] == "Successfully pasted layout to 1 job(s)." for e in pasted.of("log"))
    assert [j["configured"] for j in app.run("layout-states", *folders).one("layout_states")["jobs"]] == [True, True, False]

    # the pasted layout: the copied one's rows on the other job's files, with that job's id, sources and prints
    layout = app.run("--job", "2", "layout", *folders).one("layout")["layout"]
    assert layout == got["layout"]
    assert layout["job_id"] != copied["job_id"] and layout["sources"] == {"Source 1": str(one / "Ep 2.mkv"), "Source 2": str(two / "Ep 2.mkv")}
    assert layout["structure_signature"] == copied["structure_signature"] and layout["track_signature"] == copied["track_signature"]
    assert [r["original_path"] for r in layout["enhanced_layout"]] == [str(one / "Ep 2.mkv"), str(two / "Ep 2.mkv"), str(one / "Ep 2.mkv")]
    without_path = lambda rows: [{k: v for k, v in r.items() if k != "original_path"} for r in rows]  # noqa: E731
    assert without_path(layout["enhanced_layout"]) == without_path(copied["enhanced_layout"])
    assert (layout["attachment_sources"], layout["source_settings"], layout["chapter_source"]) == \
        (copied["attachment_sources"], copied["source_settings"], copied["chapter_source"])

    # onto the job with other tracks alone: nothing is pasted
    none = app.run("--from", "1", "--to", "3", "layout-paste", *folders)
    assert none.status == "failed" and not none.of("layout") and len(none.log(INCOMPATIBLE)) == 2  # the job skipped, and that none was done
    # from a job that has no layout, from a job there is not, onto a job there is not
    assert app.run("--from", "3", "layout-paste", *folders).log(NONE)
    assert app.run("--from", "7", "layout-paste", *folders).log(JOB_UNCLEAR)
    onto_none = app.run("--from", "1", "--to", "2,9", "layout-paste", *folders)
    assert onto_none.status == "ok" and len(onto_none.log(JOB_UNCLEAR)) == 1 and len(onto_none.of("layout")) == 1

    # removed again, each and all
    removed = app.run("layout-remove", *folders)
    assert removed.status == "ok" and [j["configured"] for j in removed.one("layout_states")["jobs"]] == [False, False, False]
    assert not list(app.layouts.iterdir())
    assert app.run("--job", "2", "--steps", app.steps(STEPS), "setup", *folders).status == "ok"
    assert app.run("layout-clear").status == "ok" and not app.layouts.exists()
    assert app.run("layout-clear").status == "ok"  # nothing there: nothing to do


def test_two_batches_with_the_same_file_names_are_jobs_of_their_own(app, batch, tmp_path):
    """The usual case: every batch's files are named 1.mkv, 2.mkv, ... A layout belongs to the files in their folders."""
    one, two = batch
    again = tmp_path / "Again"
    for folder in (one, two):
        (again / folder.name).mkdir(parents=True)
        for file in folder.iterdir():
            os.link(file, again / folder.name / file.name)
    first, second = [str(one), str(two)], [str(again / one.name), str(again / two.name)]
    assert app.run("--job", "1", "--steps", app.steps(STEPS), "setup", *first).status == "ok"
    states = lambda folders: app.run("layout-states", *folders).one("layout_states")["jobs"]  # noqa: E731
    assert [j["configured"] for j in states(first)] == [True, False, False]
    assert [j["configured"] for j in states(second)] == [False, False, False]
    assert not {j["job_id"] for j in states(first)} & {j["job_id"] for j in states(second)}
    # the other batch's first episode has no layout to show, and removing its layouts leaves the first batch's
    assert app.run("--job", "1", "layout", *second).log(NONE)
    assert app.run("layout-remove", *second).status == "ok"
    assert [j["configured"] for j in states(first)] == [True, False, False]
    # the same files named another way are the same job
    assert [j["configured"] for j in states([str(one) + "/", str(two / ".." / two.name)])] == [True, False, False]


def test_a_layout_is_not_pasted_between_jobs_added_one_by_one(app, batch):
    one, two = batch
    files = [str(one / "Ep 1.mkv"), str(two / "Ep 1.mkv")]
    assert app.run("--steps", app.steps(STEPS), "setup", *files).status == "ok"
    alone = app.run("--from", "1", "--to", "1", "layout-paste", *files)
    assert alone.status == "failed" and len(alone.log(NOT_IN_BATCH)) == 1 and not alone.of("layout")
