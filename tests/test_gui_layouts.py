"""The queue and the jobs' layouts in the main window (src/gui/MainWindow):
a job that has a saved layout says "Configured" as soon as it is in the
queue, a layout is copied from one job of a batch and pasted onto others of
that batch (Engine::layout, layout_paste), and a job's layout goes when the
job is removed, all of them when the queue is cleared or the window closes
(Engine::layout_remove, layout_clear).

The window is driven as in tests/test_gui_window.py. The files are the made
ones of tests/reference/analyze_media.py, as three episodes in two folders:
the first two with the same tracks, the third with an audio track more.
What a paste writes must be what `vsg layout-paste` writes."""

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG_GUI, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import analyze_media  # noqa: E402

STATE = {"do": "state"}
NEEDS, CONFIGURED = "Needs Configuration", "Configured"
STEPS = [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"add": ["Source 1", 1]}, {"default": 1}, {"name": 2}]


@pytest.fixture(scope="module")
def files(tmp_path_factory) -> Path:
    root = tmp_path_factory.mktemp("gui_layouts")
    analyze_media.build(root / "media", FFMPEG)
    for folder in ("BD", "DVD", "Other BD", "Other DVD"):
        (root / folder).mkdir()
    for name, first, second in (("Ep 1.mkv", "ref.mkv", "later.mkv"), ("Ep 2.mkv", "ref_container.mkv", "earlier.mkv"),
                                ("Ep 3.mkv", "ref_two_tracks.mkv", "later.mkv")):
        os.link(root / "media" / first, root / "BD" / name)
        os.link(root / "media" / second, root / "DVD" / name)
    # another show with the same file names: its own jobs
    for folder in ("BD", "DVD"):
        (root / "Again" / folder).mkdir(parents=True)
        for file in (root / folder).iterdir():
            os.link(file, root / "Again" / folder / file.name)
    for name in ("Film 1.mkv", "Film 2.mkv"):
        os.link(root / "media" / "ref.mkv", root / "Other BD" / name)
        os.link(root / "media" / "later.mkv", root / "Other DVD" / name)
    return root


def command(work: Path, *args: str):
    return vsg(work / "vsg.toml", "--set", f"paths.temp_root={work / 'temp'}", "--set", f"paths.output_folder={work / 'out'}", *args)


def set_up(work: Path, *sources, job: int = 0) -> Path:
    """A job set up from the command line; its layout's file."""
    work.mkdir(parents=True, exist_ok=True)
    (work / "set.json").write_text(json.dumps({"steps": STEPS}), encoding="utf-8")
    done = command(work, *(["--job", str(job)] if job else []), "--steps", str(work / "set.json"), "setup", *[str(s) for s in sources])
    assert done.status == "ok", done.events
    return Path(done.one("layout")["file"])


def window(work: Path, steps: list[dict]) -> list[dict]:
    work.mkdir(parents=True, exist_ok=True)
    states = 0
    for step in steps:
        if step["do"] == "state":
            step["file"] = str(work / f"state{states}.json")
            states += 1
    script = work / "steps.json"
    script.write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), "--set", f"paths.output_folder={work / 'out'}", "--set",
                           f"paths.temp_root={work / 'temp'}", "--test-script", str(script)], capture_output=True, text=True, timeout=300,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8")) for i in range(states)]


def drop(*paths) -> list[dict]:
    return [{"do": "drop", "paths": [str(p) for p in paths]}, {"do": "find"}]


def select(*rows) -> dict:
    return {"do": "select", "rows": [list(r) for r in rows]}


def menu(text: str) -> dict:
    return {"do": "menu", "text": text}


def statuses(state: dict, entry: int = 0) -> list:
    row = state["tree"][entry]
    return [job["cells"][1] for job in row["children"]] if "(batch)" in row["cells"][0] else [row["cells"][1]]


def held(path: Path) -> dict:
    return {k: v for k, v in json.loads(path.read_text(encoding="utf-8")).items() if k != "saved_timestamp"}


def test_a_job_that_has_a_layout_says_so_when_it_is_added(files, tmp_path):
    set_up(tmp_path, files / "BD", files / "DVD", job=2)
    plain, added = window(tmp_path, [*drop(files / "Other BD", files / "Other DVD"), dict(STATE), *drop(files / "BD", files / "DVD"), select([1, 1]), dict(STATE)])
    assert statuses(plain) == [NEEDS, NEEDS] and plain["tree"][0]["cells"][1] == "2 job(s)"
    assert "have a saved layout" not in plain["log"]
    assert statuses(added, 1) == [NEEDS, CONFIGURED, NEEDS] and added["tree"][1]["cells"][1] == "3 job(s), 1 configured"
    assert "1 of 3 job(s) have a saved layout" in added["log"]
    assert added["details"].split("\n")[:2] == ["Job: Ep 2.mkv", f"Status: {CONFIGURED}"]


def test_a_layout_is_copied_and_pasted_inside_its_batch(files, tmp_path):
    gui, cli = tmp_path / "gui", tmp_path / "cli"
    first = set_up(gui, files / "BD", files / "DVD", job=1)
    states = window(gui, [
        *drop(files / "BD", files / "DVD"), select([0, 1]), dict(STATE),                 # 0: a job with no layout: nothing to copy
        select([0, 0]), dict(STATE), menu("Copy Layout"), dict(STATE),                  # 1, 2
        select([0, 1], [0, 2]), dict(STATE), menu("Paste Layout"), dict(STATE),         # 3, 4: the second fits, the third has other tracks
        select([0, 2]), menu("Paste Layout"), dict(STATE),                              # 5: onto the one that does not fit alone
        {"do": "double-click", "rows": [[0, 1]]}, dict(STATE), {"do": "setup-cancel"},  # 6: the pasted layout, in the job's set-up
        select([0]), dict(STATE),                                                       # 7: the batch's own row: every job of it
        menu("Paste Layout"), dict(STATE),                                              # 8
    ])
    assert states[0]["actions"] == {"configure": True, "copy_layout": False, "paste_layout": False} and states[0]["copied"] is None
    assert states[1]["actions"]["copy_layout"] is True and states[1]["actions"]["paste_layout"] is False
    assert states[2]["copied"] == "Ep 1.mkv" and "[Queue] Copied layout from Ep 1.mkv." in states[2]["log"]
    assert states[2]["actions"]["paste_layout"] is True  # (onto itself: allowed, as in the Python app)
    assert states[3]["actions"] == {"configure": False, "copy_layout": False, "paste_layout": True}
    assert statuses(states[3]) == [CONFIGURED, NEEDS, NEEDS]
    assert statuses(states[4]) == [CONFIGURED, CONFIGURED, NEEDS] and states[4]["tree"][0]["cells"][1] == "3 job(s), 2 configured"
    assert states[4]["status"] == "Layout of Ep 1.mkv pasted onto 1 job(s)."
    assert "Skipped pasting to Ep 3.mkv: Incompatible track structure." in states[4]["log"]
    assert "Successfully pasted layout to 1 job(s)." in states[4]["log"]
    assert statuses(states[5]) == [CONFIGURED, CONFIGURED, NEEDS]
    assert states[5]["status"] == "Could not paste layout to any selected jobs due to incompatible track structures."
    assert [[r["default"], r["name"]] for r in states[6]["setup"]["rows"]] == [[False, False], [True, False], [False, True]]
    assert [r["summary"].split("] [")[0] + "]" for r in states[6]["setup"]["rows"]] == ["[Source 1]", "[Source 2]", "[Source 1]"]
    assert states[7]["actions"]["paste_layout"] is True and states[7]["actions"]["copy_layout"] is False
    # (onto itself and the second episode; the third is skipped again)
    assert states[8]["status"] == "Layout of Ep 1.mkv pasted onto 2 job(s)." and statuses(states[8]) == [CONFIGURED, CONFIGURED, NEEDS]

    # what the window pasted is what the command pastes
    set_up(cli, files / "BD", files / "DVD", job=1)
    by_command = command(cli, "--from", "1", "--to", "2", "layout-paste", str(files / "BD"), str(files / "DVD"))
    pasted = Path(by_command.one("layout")["file"])
    assert held(gui / "temp" / "job_layouts" / pasted.name) == held(pasted)
    assert sorted(p.name for p in (gui / "temp" / "job_layouts").iterdir()) == sorted([first.name, pasted.name])


def test_a_layout_is_not_copied_or_pasted_outside_its_batch(files, tmp_path):
    set_up(tmp_path, files / "BD", files / "DVD", job=1)
    set_up(tmp_path, files / "media" / "ref.mkv", files / "media" / "later.mkv")
    states = window(tmp_path, [
        # another batch, a job added alone, the batch the layout is copied in, and the first episode's two files added alone as well
        *drop(files / "Other BD", files / "Other DVD"), *drop(files / "media" / "ref.mkv", files / "media" / "later.mkv"), *drop(files / "BD", files / "DVD"),
        *drop(files / "BD" / "Ep 1.mkv", files / "DVD" / "Ep 1.mkv"),
        select([1]), dict(STATE),                                              # 0: a configured job that was added alone: nothing to copy
        select([2, 0]), menu("Copy Layout"), select([1]), dict(STATE),         # 1: a layout copied; a job added alone selected
        select([0, 0]), dict(STATE), select([0]), dict(STATE),                 # 2, 3: a job of another batch, that batch's own row
        select([0, 0], [2, 1]), dict(STATE), select([2, 1], [0, 0]), dict(STATE),  # 4, 5: jobs of two batches, selected either way round
        select([3]), dict(STATE),                                              # 6: the same two files as the copied job, but added alone
        menu("Paste Layout"), dict(STATE),                                     # 7: the entry is off: nothing happens
        select([2, 1]), dict(STATE),                                           # 8: a job of the layout's own batch
    ])
    assert statuses(states[0], 1) == [CONFIGURED] and states[0]["actions"] == {"configure": True, "copy_layout": False, "paste_layout": False}
    assert states[1]["copied"] == "Ep 1.mkv"
    for state in states[1:8]:
        assert state["actions"]["paste_layout"] is False
    # (the job added alone is the same files as the batch's first: one layout, so it says Configured too)
    assert statuses(states[6], 3) == [CONFIGURED] and states[6]["actions"]["copy_layout"] is False
    assert statuses(states[7], 2) == [CONFIGURED, NEEDS, NEEDS] and statuses(states[7], 0) == [NEEDS, NEEDS]
    assert states[8]["actions"]["paste_layout"] is True


def test_two_batches_with_the_same_file_names_do_not_share_their_layouts(files, tmp_path):
    """The usual case: every batch's files are named alike (1.mkv, 2.mkv, ...; s1e1, s1e2, ...)."""
    file = set_up(tmp_path, files / "BD", files / "DVD", job=1)
    again = [files / "Again" / "BD", files / "Again" / "DVD"]
    added, other, removed = window(tmp_path, [
        *drop(files / "BD", files / "DVD"), *drop(*again), dict(STATE),
        select([0, 0]), menu("Copy Layout"), select([1, 0]), dict(STATE),   # a layout copied in the first; the other's first episode selected
        select([1]), {"do": "press", "button": "remove"}, dict(STATE),      # the other batch removed
    ])
    assert [c["cells"][0] for c in added["tree"][1]["children"]] == ["Ep 1.mkv", "Ep 2.mkv", "Ep 3.mkv"]
    assert statuses(added, 0) == [CONFIGURED, NEEDS, NEEDS] and statuses(added, 1) == [NEEDS, NEEDS, NEEDS]
    assert other["copied"] == "Ep 1.mkv" and other["actions"]["paste_layout"] is False
    assert statuses(removed, 0) == [CONFIGURED, NEEDS, NEEDS] and len(removed["tree"]) == 1
    assert [p.name for p in (tmp_path / "temp" / "job_layouts").iterdir()] == [file.name]


def test_a_layout_goes_with_its_job_and_all_go_with_the_queue(files, tmp_path):
    one = set_up(tmp_path, files / "BD", files / "DVD", job=1)
    two = set_up(tmp_path, files / "BD", files / "DVD", job=2)
    alone = set_up(tmp_path, files / "media" / "ref.mkv", files / "media" / "later.mkv")
    folder = tmp_path / "temp" / "job_layouts"

    # a job removed from the queue: its layout with it; the others stay
    (shown,) = window(tmp_path, [*drop(files / "BD", files / "DVD"), *drop(files / "media" / "ref.mkv", files / "media" / "later.mkv"), select([0, 1]),
                                 {"do": "press", "button": "remove"}, dict(STATE)])
    assert statuses(shown) == [CONFIGURED, NEEDS] and [c["cells"][0] for c in shown["tree"][0]["children"]] == ["Ep 1.mkv", "Ep 3.mkv"]
    assert statuses(shown, 1) == [CONFIGURED]
    assert sorted(p.name for p in folder.iterdir()) == sorted([one.name, alone.name]) and not two.exists()

    # a batch removed: every layout of its jobs
    window(tmp_path, [*drop(files / "BD", files / "DVD"), select([0]), {"do": "press", "button": "remove"}, dict(STATE)])
    assert [p.name for p in folder.iterdir()] == [alone.name]

    # the queue cleared: every layout there is
    set_up(tmp_path, files / "BD", files / "DVD", job=1)
    (cleared,) = window(tmp_path, [*drop(files / "BD", files / "DVD"), {"do": "press", "button": "clear"}, dict(STATE)])
    assert cleared["tree"] == [] and not folder.exists()
    assert "[LayoutPersistence] Cleaned up all temporary layout files." in cleared["log"]


def test_the_layouts_go_when_the_window_closes(files, tmp_path):
    set_up(tmp_path, files / "BD", files / "DVD", job=1)
    folder = tmp_path / "temp" / "job_layouts"
    # a window that only ends (a test's) leaves them; one that is closed takes them along
    window(tmp_path, [*drop(files / "BD", files / "DVD"), dict(STATE)])
    assert len(list(folder.iterdir())) == 1
    (before,) = window(tmp_path, [*drop(files / "BD", files / "DVD"), dict(STATE), {"do": "close"}])
    assert statuses(before) == [CONFIGURED, NEEDS, NEEDS]
    assert not folder.exists()
