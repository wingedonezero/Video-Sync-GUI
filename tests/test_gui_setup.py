"""The window a job is set up in (src/gui/SetupDialog): opened by a double
click on a job's row, it shows the set-up the engine gives (Engine::setup),
changes it only through the engine's rules, and OK saves it as the job's
layout (Engine::setup_save); the job's row then says "Configured".

The window is driven as in tests/test_gui_window.py (steps a user would do,
and `state`: what the window shows). The files are the made ones of
tests/reference/analyze_media.py. What the window ends up saving must be
what `vsg --steps ... setup` saves for the same steps: the two front ends go
through the same calls.

The rules themselves are checked against the Python app in
tests/test_layouts.py; here it is the window: that every control does its
step, shows what the set-up holds, and that what is not built yet is there
and switched off. (A row's "Settings..." is tests/test_gui_track_settings.py.)"""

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
PREPOPULATED = "✅ Pre-populated with the layout from the previous file."


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("gui_setup") / "media"
    analyze_media.build(folder, FFMPEG)
    return folder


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


def open_first() -> dict:
    return {"do": "double-click", "rows": [[0]]}


def add(source: str, track: int) -> dict:
    return {"do": "setup-add", "source": source, "id": track}


def click(row: int, box: str) -> dict:
    return {"do": "setup-click", "row": row, "box": box}


def boxes(state: dict) -> list:
    """Every row of the output as [summary's start, Default, Forced, Set Name]."""
    return [[r["summary"].split("] ")[0] + "] " + r["summary"].split("] ")[1] + "]", r["default"], r["forced"], r["name"]] for r in state["setup"]["rows"]]


def test_a_double_click_opens_the_set_up_with_the_jobs_tracks(media, tmp_path):
    before, opened = window(tmp_path, [*drop(media / "ref_two_tracks.mkv", media / "two_tracks.mkv", media / "audio_only.mka"), dict(STATE), open_first(),
                                       dict(STATE), {"do": "snapshot", "of": "setup", "file": str(tmp_path / "setup.png")}])
    assert before["setup"] is None and before["tree"][0]["cells"][1] == "Needs Configuration"
    setup = opened["setup"]
    assert setup["title"] == "Manual Track Selection" and setup["info"] == ""
    assert [s["title"] for s in setup["sources"]] == ["Source 1 (Reference) Tracks ('ref_two_tracks.mkv')", "Source 2 Tracks ('two_tracks.mkv')",
                                                      "Source 3 Tracks ('audio_only.mka')"]
    # every track as the engine lists it; video of another source than Source 1 cannot be taken
    listed = vsg(tmp_path / "vsg.toml", "setup", str(media / "ref_two_tracks.mkv"), str(media / "two_tracks.mkv"), str(media / "audio_only.mka")).one("setup")
    for shown, source in zip(setup["sources"], listed["tracks"], strict=True):
        assert [t["text"] for t in shown["tracks"]] == [f"[{t['type'][0].upper()}-{t['id']}] {t['description']}" for t in source["tracks"]]
        assert [t["enabled"] for t in shown["tracks"]] == [not (t["type"] == "video" and source["source"] != "Source 1") for t in source["tracks"]]
    assert setup["rows"] == [] and setup["current_row"] == -1
    assert setup["attachments"] == [{"source": s, "on": False} for s in ("Source 1", "Source 2", "Source 3")]
    assert setup["chapters"] == "Source 1 (default)"
    assert [c["text"] for c in setup["chapter_choices"]] == ["Source 1 (default)", *[next(f"{c['source']} (incompatible: {c['why_not']})" for c in
                                                                                         listed["chapter_choices"] if c["source"] == s)
                                                                                    for s in ("Source 2", "Source 3")], "None (no chapters)"]
    assert [c["enabled"] for c in setup["chapter_choices"]] == [True, False, False, True]
    assert setup["add_external"] is True and setup["ok"] is True  # (external subtitles: tests/test_gui_external.py)
    assert setup["external"] == {"shown": False, "files": []}
    assert (tmp_path / "setup.png").stat().st_size > 5000
    assert "Set-up of ref_two_tracks.mkv: 7 track(s) in 3 source(s)" in opened["log"]


# (Source 2's video is greyed out: the double click on it does nothing)
STEPS = [add("Source 1", 0), add("Source 2", 0), add("Source 2", 1), add("Source 1", 2), add("Source 2", 2), add("Source 3", 0), add("Source 1", 1)]


def test_every_control_does_its_step(media, tmp_path):
    sources = [str(media / "ref_two_tracks.mkv"), str(media / "two_tracks.mkv"), str(media / "audio_only.mka")]
    states = window(tmp_path, [
        *drop(*sources), open_first(), *STEPS, dict(STATE),
        click(3, "default"), click(1, "name"), dict(STATE),                       # 1
        click(1, "default"), dict(STATE),                                         # 2: a tick on a row above: that row has it now
        click(3, "default"), dict(STATE),                                         # 3: and below: the ticked row has it (not as the Python window)
        click(3, "default"), dict(STATE),                                         # 4: unticked: none has it
        click(0, "forced"), dict(STATE),                                          # 5: video has no Forced box
        {"do": "setup-key", "row": 4, "key": "up"}, dict(STATE),                  # 6
        {"do": "setup-key", "row": 0, "key": "up"}, {"do": "setup-key", "row": 4, "key": "down"}, dict(STATE),  # 7: at the ends a row stays
        {"do": "setup-drag", "row": 0, "to": 3}, dict(STATE),                     # 8
        {"do": "setup-key", "row": 1, "key": "delete"}, dict(STATE),              # 9
        {"do": "setup-menu", "row": 2, "text": "Make Default"}, {"do": "setup-menu", "row": 2, "text": "Make Default"}, dict(STATE),  # 10
        {"do": "setup-menu", "row": 3, "text": "Move Up"}, {"do": "setup-menu", "row": 0, "text": "Delete"}, dict(STATE),  # 11
        {"do": "setup-menu", "row": 0, "text": "✂️ Copy Style Edits"}, {"do": "setup-attachments", "source": "Source 2"},
        {"do": "setup-attachments", "source": "Source 1"}, {"do": "setup-chapters", "source": "Source 2"}, {"do": "setup-chapters", "source": "None"},
        dict(STATE),                                                              # 12
        {"do": "setup-attachments", "source": "Source 2"}, {"do": "setup-chapters", "source": "Source 1"}, dict(STATE),  # 13
    ])
    order = lambda state: [r["summary"].split("] [")[0][1:] + " " + r["summary"].split("] [")[1].split("]")[0] for r in state["setup"]["rows"]]  # noqa: E731
    defaults = lambda state: [r["default"] for r in state["setup"]["rows"]]  # noqa: E731
    start = ["Source 1 V-0", "Source 2 A-1", "Source 1 A-2", "Source 2 A-2", "Source 3 A-0", "Source 1 A-1"]
    assert order(states[0]) == start  # Source 2's video was not taken (its row is greyed out)
    assert all(r == {**r, "default": False, "forced": None, "name": False, "badges": "", "options": "", "settings": True, "style_editor": None}
               for r in states[0]["setup"]["rows"])
    assert states[0]["setup"]["rows"][0]["summary"].startswith("[Source 1] [V-0] MPEG")
    assert states[0]["setup"]["current_row"] == 5  # the row just added
    assert defaults(states[1]) == [False, False, False, True, False, False] and [r["name"] for r in states[1]["setup"]["rows"]] == [False, True, False, False, False, False]
    assert states[1]["setup"]["rows"][3]["badges"] == "Default"
    assert defaults(states[2]) == [False, True, False, False, False, False]
    assert defaults(states[3]) == [False, False, False, True, False, False]
    assert defaults(states[4]) == [False] * 6
    assert states[5]["setup"]["rows"] == states[4]["setup"]["rows"]
    assert order(states[6]) == [*start[:3], start[4], start[3], start[5]] and states[6]["setup"]["current_row"] == 3
    assert order(states[7]) == [start[0], start[1], start[2], start[4], start[5], start[3]] and states[7]["setup"]["current_row"] == 5
    assert order(states[8]) == [start[1], start[2], start[4], start[0], start[5], start[3]] and states[8]["setup"]["current_row"] == 3
    assert order(states[9]) == [start[1], start[4], start[0], start[5], start[3]]
    assert [r["name"] for r in states[9]["setup"]["rows"]] == [True, False, False, False, False]  # what is ticked moves with its row
    assert defaults(states[10]) == [False, False, True, False, False]  # made Default twice: still Default
    assert order(states[11]) == [start[4], start[5], start[0], start[3]]
    last = states[12]["setup"]
    assert last["attachments"] == [{"source": "Source 1", "on": True}, {"source": "Source 2", "on": True}, {"source": "Source 3", "on": False}]
    assert last["chapters"] == "None (no chapters)"  # (Source 2 cannot give them: its choice is greyed out and takes no click)
    assert states[13]["setup"]["attachments"][1]["on"] is False and states[13]["setup"]["chapters"] == "Source 1 (default)"
    assert all(s["setup"]["info"] == "" for s in states)


def test_ok_saves_the_layout_the_command_line_saves_for_the_same_steps(media, tmp_path):
    sources = [str(media / "ref_two_tracks.mkv"), str(media / "two_tracks.mkv"), str(media / "audio_only.mka")]
    gui, cli = tmp_path / "gui", tmp_path / "cli"
    more = [click(3, "default"), click(1, "name"), {"do": "setup-key", "row": 4, "key": "up"}, {"do": "setup-key", "row": 0, "key": "delete"},
            {"do": "setup-attachments", "source": "Source 3"}, {"do": "setup-attachments", "source": "Source 1"}, {"do": "setup-chapters", "source": "None"}]
    saved, again, cancelled = window(gui, [*drop(*sources), open_first(), *STEPS, *more, {"do": "setup-ok"}, dict(STATE),
                                            open_first(), dict(STATE), click(0, "default"), {"do": "setup-key", "row": 1, "key": "delete"},
                                            {"do": "setup-cancel"}, open_first(), dict(STATE)])
    assert saved["setup"] is None and saved["tree"][0]["cells"][1] == "Configured"
    assert "[LayoutManager] Saved layout for job" in saved["log"] and "layout of ref_two_tracks.mkv saved: 5 track(s)" in saved["log"]

    cli.mkdir()
    steps = [{"add": [s["source"], s["id"]]} for s in STEPS if (s["source"], s["id"]) != ("Source 2", 0)] + [{"default": 3}, {"name": 1}, {"move": [4, -1]}, {"remove": 0},
                                                               {"attachments": ["Source 3", "Source 1"]}, {"chapters": "None"}]
    (cli / "steps.json").write_text(json.dumps({"steps": steps}), encoding="utf-8")
    by_command = vsg(cli / "vsg.toml", "--set", f"paths.temp_root={cli / 'temp'}", "--steps", str(cli / "steps.json"), "setup", *sources)
    assert by_command.status == "ok"
    file = Path(by_command.one("layout")["file"])
    held = lambda path: {k: v for k, v in json.loads(path.read_text(encoding="utf-8")).items() if k != "saved_timestamp"}  # noqa: E731
    assert held(gui / "temp" / "job_layouts" / file.name) == held(file)
    assert len(held(file)["enhanced_layout"]) == 5 and held(file)["chapter_source"] == "None" and held(file)["attachment_sources"] == ["Source 1", "Source 3"]

    # opened again: the saved layout put back; a window that is cancelled changes nothing
    assert again["setup"]["info"] == PREPOPULATED
    rows = sorted(held(file)["enhanced_layout"], key=lambda r: r["user_order_index"])
    assert [[r["default"], r["name"]] for r in again["setup"]["rows"]] == [[r["is_default"], r["apply_track_name"]] for r in rows]
    assert [r["summary"] for r in again["setup"]["rows"]] == [f"[{r['source']}] [{r['type'][0].upper()}-{r['id']}] {r['description']}" for r in rows]
    assert [a["on"] for a in again["setup"]["attachments"]] == [True, False, True] and again["setup"]["chapters"] == "None (no chapters)"
    assert cancelled["setup"]["rows"] == again["setup"]["rows"] and cancelled["tree"][0]["cells"][1] == "Configured"


def test_ok_with_no_track_saves_nothing(media, tmp_path):
    (state,) = window(tmp_path, [*drop(media / "ref.mkv", media / "later.mkv"), open_first(), {"do": "setup-ok"}, dict(STATE)])
    assert state["setup"] is None and state["tree"][0]["cells"][1] == "Needs Configuration"
    assert "no track is in the output" in state["log"]
    assert not (tmp_path / "temp" / "job_layouts").exists() or not list((tmp_path / "temp" / "job_layouts").iterdir())


def test_a_job_of_a_batch_is_set_up_by_its_own_row(media, tmp_path):
    one, two = tmp_path / "BD", tmp_path / "DVD"
    one.mkdir()
    two.mkdir()
    for name, first, second in (("Ep 1.mkv", "ref.mkv", "later.mkv"), ("Ep 2.mkv", "ref_container.mkv", "earlier.mkv")):
        os.link(media / first, one / name)
        os.link(media / second, two / name)
    on_batch, opened, saved = window(tmp_path / "w", [*drop(one, two), {"do": "double-click", "rows": [[0]]}, dict(STATE),
                                                      {"do": "double-click", "rows": [[0, 1]]}, dict(STATE), add("Source 1", 1), add("Source 2", 1),
                                                      {"do": "setup-ok"}, dict(STATE)])
    assert on_batch["setup"] is None  # the batch's own row is no job
    assert opened["setup"]["sources"][0]["title"] == "Source 1 (Reference) Tracks ('Ep 2.mkv')"
    assert [job["cells"][:2] for job in saved["tree"][0]["children"]] == [["Ep 1.mkv", "Needs Configuration"], ["Ep 2.mkv", "Configured"]]
    assert saved["tree"][0]["cells"][1] != "Configured"
