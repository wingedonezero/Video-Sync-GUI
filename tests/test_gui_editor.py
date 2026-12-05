"""The style editor's window (src/gui/StyleEditorDialog; opened from a
subtitle row of a job's set-up): the preview, the lines table and the
Styles tab.

The window is driven as in tests/test_gui_window.py (`vsg-gui
--test-script`). What it shows must be what the engine's commands give for
the same track:

  * the lines and the styles: `vsg edit-track`;
  * a control that is changed: the same step done by `vsg --steps ...
    edit-track` (the controls then hold what the rule made of the value, and
    the style changes OK puts on the row are that command's);
  * the preview's picture: the bytes `vsg sub-frame` gives for the script
    and the frame, gone to directly or played to.

The files are the made ones of tests/reference/edit_media.py."""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG_GUI, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import edit_media  # noqa: E402

STATE = {"do": "state"}
OPEN = {"do": "double-click", "rows": [[0]]}
WIDTH, HEIGHT, FRAMES = 320, 240, 48


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("gui_editor")
    edit_media.build(folder, FFMPEG)
    return folder


def temp(work: Path) -> list[str]:
    return ["--set", f"paths.temp_root={work / 'temp'}", "--set", f"paths.output_folder={work / 'out'}"]


@pytest.fixture(scope="module")
def fonts(tmp_path_factory) -> Path:
    """A fonts folder of the user's: made fonts, some in subfolders, two of one name, a file that is no font, and "Test Sans" (no machine has it)."""
    folder = tmp_path_factory.mktemp("gui_editor_fonts") / "fonts"
    shutil.copytree(ROOT / "tests" / "data" / "fonts" / "find", folder)
    for name in ("basic.ttf", "medium.ttf"):
        shutil.copy(ROOT / "tests" / "data" / "fonts" / name, folder / name)
    return folder


def window(work: Path, steps: list[dict], fonts: Path | None = None) -> list[dict]:
    work.mkdir(parents=True, exist_ok=True)
    states = 0
    for step in steps:
        if step["do"] == "state":
            step["file"] = str(work / f"state{states}.json")
            states += 1
    script = work / "steps.json"
    script.write_text(json.dumps(steps), encoding="utf-8")
    folder = ["--set", f"fonts.directory={fonts}"] if fonts else []
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), *temp(work), *folder, "--test-script", str(script)], capture_output=True, text=True, timeout=600,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8")) for i in range(states)]


def sources(media: Path) -> list[str]:
    return [str(media / "plain.mkv"), str(media / "subs.mkv")]


def opened(media: Path, *tracks: int) -> list[dict]:
    """The job's set-up opened, with Source 1's video and these subtitle tracks of Source 2 taken."""
    return [{"do": "drop", "paths": sources(media)}, {"do": "find"}, dict(OPEN), {"do": "setup-add", "source": "Source 1", "id": 0},
            *[{"do": "setup-add", "source": "Source 2", "id": track} for track in tracks]]


def set_control(key: str, value) -> dict:
    return {"do": "editor-set", "key": key, "value": value}


def pixels(picture: Path) -> bytes:
    done = subprocess.run([str(FFMPEG), "-v", "error", "-i", str(picture), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True)
    assert len(done.stdout) == WIDTH * HEIGHT * 3
    return done.stdout


def by_command(media: Path, work: Path, steps: list[dict], *frame: str, track: int = 1, file: Path | None = None, video: str = "subs.mkv") -> tuple[dict, bytes]:
    """What `vsg edit-track` gives for the track (a track of subs.mkv, or a subtitle file) after these editor steps, and the frame `vsg sub-frame` draws of its
    script on the video (with the fonts the track's file carries and the fonts put in styles' places, as the editor has them)."""
    work.mkdir(parents=True, exist_ok=True)
    config = work / "vsg.toml"
    steps_file = work / "steps_cli.json"
    steps_file.write_text(json.dumps({"steps": steps}), encoding="utf-8")
    of = [str(file)] if file else [str(media / "subs.mkv"), str(track)]
    run = vsg(config, *temp(work), "--folder", str(work / "taken"), *(["--steps", str(steps_file)] if steps else []), "edit-track", *of)
    assert run.status == "ok", run.events[-3:]
    event = run.one("edit_track")
    script = work / "script.ass"
    script.write_bytes(event["script"].encode("utf-8"))
    out = work / "cli.png"
    replacements = [option for file in event["preview_fonts"] for option in ("--font-file", file)]
    drawn = vsg(config, *temp(work), "--fonts", event["fonts_folder"], *replacements, *frame, "sub-frame", str(media / video), str(script), str(out))
    assert drawn.status == "ok", drawn.events[-3:]
    return event, pixels(out)


def test_the_editor_opens_on_a_rows_track(media, tmp_path):
    before, state = window(tmp_path / "w", [*opened(media, 1), dict(STATE), {"do": "setup-style", "row": 1}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "p.png")}])
    rows = before["setup"]["rows"]
    assert rows[0]["style_editor"] is None and rows[1]["style_editor"] is True  # the button: on a subtitle row only, and on
    editor = state["style_editor"]
    event, picture = by_command(media, tmp_path / "c", [], "--frame", "0")
    assert editor["title"] == "Subtitle Editor" and editor["ready"] is True and editor["note"] == ""
    assert editor["styles"] == [s["name"] for s in event["styles"]] == ["Default", "Signs", "OP Romaji", "Ünïcödé 字幕", "Unused"]
    assert editor["style"] == "Default" and editor["lines"] == len(event["lines"]) == 17 and editor["line"] == -1
    first = event["lines"][0]
    assert editor["first_line"] == [str(first["number"]), str(first["layer"]), first["start"], first["end"], first["cps"], first["style"], first["actor"], first["text"]]
    form = editor["form"]
    assert (form["fontname"], form["fontsize"], form["bold"], form["italic"], form["outline"], form["shadow"]) == ("Open Sans Semibold", 52.5, True, False, 2.4, 1)
    assert (form["marginl"], form["marginr"], form["marginv"], form["primarycolor"], form["backcolor"]) == (60, 60, 45, "#FFFFFFFF", "#7F000000")
    assert editor["panel"] == "Styles"
    assert editor["panels"] == [{"name": "Styles", "enabled": True}, {"name": "Filtering", "enabled": True}, {"name": "Fonts", "enabled": True}]
    # the preview: the first frame, as the command draws it
    assert (editor["frame"], editor["frames"], editor["picture"]) == (0, FRAMES, {"width": WIDTH, "height": HEIGHT})
    assert editor["time"] == "0:00:00.00 / 0:00:01.95   Frame 0 / 47" and editor["playing"] is False and editor["play"] == "Play"
    assert pixels(tmp_path / "p.png") == picture
    assert "Track made ready for the style editor: 17 line(s), 5 style(s), 4 font(s)" in state["log"]
    assert state["status"] == "Ready"  # the preview's pictures do not make the window "Working…"


def test_a_click_on_a_line_shows_its_first_frame_its_style_and_what_overlaps_it(media, tmp_path):
    comment, hello, sign, plain = window(tmp_path / "w", [*opened(media, 1), {"do": "setup-style", "row": 1}, {"do": "editor-line", "line": 0}, dict(STATE),
                                                {"do": "editor-line", "line": 2}, dict(STATE),
                                                {"do": "editor-picture", "file": str(tmp_path / "line.png")}, {"do": "editor-line", "line": 3}, dict(STATE),
                                                {"do": "editor-line", "line": 7}, dict(STATE)])
    # the first line of the table starts at 1.20 s, between two frames (1167 and 1208 ms): the later one is the first it is on
    assert (comment["style_editor"]["line"], comment["style_editor"]["frame"], comment["style_editor"]["time_ms"]) == (0, 29, 1208)
    editor = hello["style_editor"]
    # line 3 of the table starts at 1.00 s: frame 24 is the first from then on; the lines before and after it are on screen with it
    assert (editor["line"], editor["frame"], editor["time_ms"], editor["overlapping"]) == (2, 24, 1000, [1, 3])
    assert editor["warning"].startswith("⚠️ This line contains inline style tags")
    _, picture = by_command(media, tmp_path / "c", [], "--start", "1000")
    assert pixels(tmp_path / "line.png") == picture
    # a line of another style: that style in the panel, with its values
    editor = sign["style_editor"]
    assert (editor["line"], editor["style"], editor["form"]["fontname"], editor["form"]["fontsize"], editor["form"]["italic"]) == (3, "Signs", "Arial", 40, True)
    # (the line of no length at 3.00 s is inside its time, so it counts as on screen with it: Python's rule)
    assert editor["overlapping"] == [1, 2, 4] and editor["frame"] == FRAMES - 1  # it starts at 2.00 s, after the last frame: the last frame
    editor = plain["style_editor"]
    assert editor["line"] == 7 and editor["warning"] == "" and editor["overlapping"] == []


def test_a_changed_control_is_the_engines_step(media, tmp_path):
    steps = [{"style": ["Default", {"fontsize": 30}]}, {"style": ["Default", {"primarycolor": "#FF00FFFF"}]}, {"style": ["Default", {"bold": False}]},
             {"style": ["Default", {"marginv": 20}]}, {"style": ["Default", {"fontname": "Sans"}]}, {"style": ["Signs", {"outline": 25}]},
             {"style": ["Signs", {"fontsize": 600}]}]
    drive = [{"do": "editor-seek", "frame": 30}]
    for step in steps:
        (name, controls), = step.values()
        drive.append({"do": "editor-pick", "style": name})
        drive += [set_control(key, value) for key, value in controls.items()]
    changed, = window(tmp_path / "w", [*opened(media, 1), {"do": "setup-style", "row": 1}, *drive, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "p.png")}])
    editor = changed["style_editor"]
    event, picture = by_command(media, tmp_path / "c", steps, "--frame", "30")
    signs = next(s for s in event["styles"] if s["name"] == "Signs")["values"]
    # the controls hold what the rule made of the values: a border of 25 is 20, a size of 600 is 500
    assert (editor["style"], editor["form"]["outline"], editor["form"]["fontsize"]) == ("Signs", signs["outline"], signs["fontsize"]) == ("Signs", 20, 500)
    assert editor["frame"] == 30 and pixels(tmp_path / "p.png") == picture
    # Reset gives the style back as the file has it
    reset, = window(tmp_path / "r", [*opened(media, 1), {"do": "setup-style", "row": 1}, set_control("fontsize", 30), set_control("italic", True), {"do": "editor-reset"},
                                    dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "r.png")}])
    assert (reset["style_editor"]["form"]["fontsize"], reset["style_editor"]["form"]["italic"]) == (52.5, False)
    assert pixels(tmp_path / "r.png") == by_command(media, tmp_path / "d", [], "--frame", "0")[1]


def test_frame_by_frame_the_slider_and_playing(media, tmp_path):
    on, back, slid, played, again = window(tmp_path / "w", [
        *opened(media, 1), {"do": "setup-style", "row": 1}, {"do": "editor-seek", "frame": 12}, {"do": "editor-step", "by": 1}, dict(STATE),
        {"do": "editor-step", "by": -1}, {"do": "editor-step", "by": -1}, dict(STATE), {"do": "editor-seek", "frame": 24}, dict(STATE),
        {"do": "editor-picture", "file": str(tmp_path / "jumped.png")}, {"do": "editor-seek", "frame": 12}, {"do": "editor-play"}, dict(STATE),
        {"do": "editor-picture", "file": str(tmp_path / "played.png")}, {"do": "editor-play"}, dict(STATE)])
    assert (on["style_editor"]["frame"], on["style_editor"]["time"]) == (13, "0:00:00.54 / 0:00:01.95   Frame 13 / 47")
    assert (back["style_editor"]["frame"], back["style_editor"]["time_ms"]) == (11, 458)
    assert slid["style_editor"]["frame"] == 24
    # played from frame 12 to the end: the last frame, and the button says Play again
    editor = played["style_editor"]
    assert (editor["frame"], editor["playing"], editor["play"]) == (FRAMES - 1, False, "Play")
    assert editor["pictures"] > slid["style_editor"]["pictures"] + 1
    # a line keeps the place it was given while the video plays: the picture is the one played to, not the one gone to
    _, to_end = by_command(media, tmp_path / "c", [], "--frame", "47", "--play-from", "12")
    assert pixels(tmp_path / "played.png") == to_end
    _, gone_to = by_command(media, tmp_path / "d", [], "--frame", "24")
    assert pixels(tmp_path / "jumped.png") == gone_to
    # Play at the end starts from the first frame, and ends at the last again
    assert (again["style_editor"]["frame"], again["style_editor"]["playing"]) == (FRAMES - 1, False)
    assert again["style_editor"]["pictures"] > editor["pictures"] + 2


def test_a_frame_gone_to_is_laid_out_afresh_and_one_played_to_keeps_its_lines(media, tmp_path):
    """A script with a line that ends while the line stacked above it stays (the one of tests/test_sub_frame.py), as a subtitle file that is in no source: at
    1000 ms the upper line is alone. Gone to, it is at the bottom; reached by stepping on frame by frame from where both were on screen, it is still up."""
    from test_sub_frame import SCRIPT
    outside = tmp_path / "stacked.ass"
    outside.write_bytes(SCRIPT.encode("utf-8"))
    files = [{"do": "drop", "paths": [str(media / "plain.mkv")]}, {"do": "find"}, dict(OPEN), {"do": "setup-add", "source": "Source 1", "id": 0},
             {"do": "setup-external", "paths": [str(outside)]}, {"do": "setup-add", "source": "External", "id": 0}, {"do": "setup-style", "row": 1}]
    gone, stepped = window(tmp_path / "w", [
        *files, {"do": "editor-seek", "frame": 12}, {"do": "editor-seek", "frame": 24}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "gone.png")},
        {"do": "editor-seek", "frame": 12}, *[{"do": "editor-step", "by": 1} for _ in range(12)], dict(STATE),
        {"do": "editor-picture", "file": str(tmp_path / "stepped.png")}])
    assert gone["style_editor"]["frame"] == stepped["style_editor"]["frame"] == 24
    _, fresh = by_command(media, tmp_path / "c", [], "--frame", "24", file=outside, video="plain.mkv")
    _, played = by_command(media, tmp_path / "d", [], "--frame", "24", "--play-from", "12", file=outside, video="plain.mkv")
    assert fresh != played
    assert pixels(tmp_path / "gone.png") == fresh
    assert pixels(tmp_path / "stepped.png") == played


def test_ok_puts_the_style_changes_on_the_row_and_cancel_does_not(media, tmp_path):
    steps = [{"style": ["Default", {"fontsize": 30}]}, {"style": ["Default", {"italic": True}]}]
    work = tmp_path / "w"
    cancelled, styled, reopened, both = window(work, [
        *opened(media, 1), {"do": "setup-style", "row": 1}, set_control("fontsize", 30), {"do": "editor-cancel"}, dict(STATE),
        {"do": "setup-style", "row": 1}, set_control("fontsize", 30), {"do": "editor-ok"}, dict(STATE),
        # a second visit: the first one's change is in the controls, and stays when another is made
        {"do": "setup-style", "row": 1}, dict(STATE), set_control("italic", True), {"do": "editor-ok"}, dict(STATE), {"do": "setup-ok"}])
    assert cancelled["style_editor"] is None and cancelled["setup"]["rows"][1]["badges"] == ""
    assert styled["style_editor"] is None and styled["setup"]["rows"][1]["badges"] == "Styled"
    assert (reopened["style_editor"]["form"]["fontsize"], reopened["style_editor"]["form"]["italic"]) == (30, False)
    assert both["setup"]["rows"][1]["badges"] == "Styled"
    event, _ = by_command(media, tmp_path / "c", steps, "--frame", "0")
    saved = vsg(work / "vsg.toml", *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"][1]
    assert saved["style_patch"] == event["style_patch"] == {"Default": {"fontsize": 30.0, "italic": -1}}
    assert saved["font_replacements"] is None and saved["filter_config"] == event["filter_config"]


def test_style_edits_are_copied_and_pasted_from_a_rows_menu(media, tmp_path):
    copy, paste = {"do": "setup-menu", "text": "✂️ Copy Style Edits"}, {"do": "setup-menu", "text": "📋 Paste Style Edits"}
    work = tmp_path / "w"
    bare, copied, pasted = window(work, [
        *opened(media, 1, 2), dict(copy, row=1), dict(paste, row=2), dict(STATE),  # nothing to copy yet: both entries are off
        {"do": "setup-style", "row": 1}, set_control("fontsize", 30), {"do": "editor-pick", "style": "Signs"}, set_control("bold", True), {"do": "editor-ok"},
        dict(copy, row=1), dict(STATE), dict(paste, row=2), dict(STATE), {"do": "setup-ok"}])
    assert [row["badges"] for row in bare["setup"]["rows"]] == ["", "", ""]
    assert copied["setup"]["info"] == "✅ Copied 2 style patch(es) to clipboard."
    # the SSA track has a Default style and no Signs
    assert pasted["setup"]["info"] == "✅ Applied 1 style patch(es). (1 skipped)"
    assert [row["badges"] for row in pasted["setup"]["rows"]] == ["", "Styled", "Styled"]
    rows = vsg(work / "vsg.toml", *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"]
    assert rows[1]["style_patch"] == {"Default": {"fontsize": 30.0}, "Signs": {"bold": -1}} and rows[2]["style_patch"] == {"Default": {"fontsize": 30.0}}


SIGNS = {"do": "setup-signs", "source": "Source 2", "id": 1}
EDIT_SIGNS = {"do": "setup-menu", "row": 1, "text": "Edit Generated Track..."}


def filter_of(state: dict) -> dict:
    return state["style_editor"]["filter"]


def test_the_filtering_panel_is_where_a_signs_track_is_set_up(media, tmp_path):
    steps = [{"filter-mode": "include"}, {"filter-styles": ["Signs"]}, {"filter-styles": ["Signs", "OP Romaji"]}]
    work = tmp_path / "w"
    made, opened_on, ticked, saved = window(work, [
        *opened(media), dict(SIGNS), dict(STATE), dict(EDIT_SIGNS), dict(STATE), {"do": "editor-filter-mode", "mode": "include"},
        {"do": "editor-filter-style", "style": "Signs"}, {"do": "editor-filter-style", "style": "OP Romaji"}, dict(STATE), {"do": "editor-ok"}, dict(STATE),
        {"do": "setup-ok"}])
    assert made["setup"]["rows"][1]["badges"] == "🔗 Generated ⚠️ Needs Config"
    # "Edit Generated Track..." opens the editor on its Filtering panel, on the track the signs track is made of
    event, _ = by_command(media, tmp_path / "c", [], "--frame", "0")
    editor = opened_on["style_editor"]
    assert editor["panel"] == "Filtering" and editor["lines"] == 17
    assert editor["panels"] == [{"name": "Styles", "enabled": True}, {"name": "Filtering", "enabled": True}, {"name": "Fonts", "enabled": True}]
    assert filter_of(opened_on)["mode"] == "exclude"
    assert [t["label"] for t in filter_of(opened_on)["styles"]] == [f"{s['name']} ({s['lines']} lines)" for s in event["styles"]]
    assert not any(t["on"] for t in filter_of(opened_on)["styles"])
    assert filter_of(opened_on)["said"] == event["filter_said"] == "Result: 16 events kept, 0 events removed (total: 16)"
    # the mode and the ticks are the engine's steps: the count line is the command's
    after, _ = by_command(media, tmp_path / "d", steps, "--frame", "0")
    assert filter_of(ticked)["mode"] == "include" and [t["on"] for t in filter_of(ticked)["styles"]] == [False, True, True, False, False]
    assert filter_of(ticked)["said"] == after["filter_said"] == "Result: 3 events included, 13 events removed (total: 16)"
    # OK: the row is configured, and says what it keeps
    row = saved["setup"]["rows"][1]
    assert saved["style_editor"] is None and row["badges"] == "🔗 Generated" and row["options"] == "└ ⚙ Including: Signs, OP Romaji"
    held = vsg(work / "vsg.toml", *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"][1]
    assert held["filter_config"] == after["filter_config"] and held["is_generated"] is True and "needs_configuration" not in held
    # ... and the styles its source's lines use now, for the queue's check later
    assert held["original_style_list"] == sorted(["Default", "Signs", "OP Romaji", "Ünïcödé 字幕", "Missing Style"])


def test_the_table_shows_what_the_filter_drops_and_flags_what_looks_like_a_sign(media, tmp_path):
    steps = [{"filter-mode": "include"}, {"filter-styles": ["Default"]}]
    plain, shown, first, second, third, forced, excluded, cleared, off = window(tmp_path / "w", [
        *opened(media), dict(SIGNS), dict(EDIT_SIGNS), {"do": "editor-filter-mode", "mode": "include"}, {"do": "editor-filter-style", "style": "Default"}, dict(STATE),
        {"do": "editor-filter-preview"}, {"do": "editor-filter-flag"}, dict(STATE),
        {"do": "editor-next-flagged"}, dict(STATE), {"do": "editor-next-flagged"}, dict(STATE), {"do": "editor-next-flagged"}, dict(STATE),
        {"do": "editor-line-menu", "line": 3, "text": "Force include (keep)"}, dict(STATE),
        {"do": "editor-line-menu", "line": 1, "text": "Force exclude (remove)"}, dict(STATE),
        {"do": "editor-line-menu", "line": 3, "text": "Clear filter override"}, {"do": "editor-line-menu", "line": 1, "text": "Clear filter override"}, dict(STATE),
        {"do": "editor-filter-preview", "on": False}, {"do": "editor-filter-flag", "on": False}, dict(STATE)])
    event, _ = by_command(media, tmp_path / "c", steps, "--frame", "0")
    dropped = [line for line in range(17) if line not in event["kept_lines"]]
    # nothing is shown of the filter until its boxes are ticked
    assert (filter_of(plain)["dimmed"], filter_of(plain)["flagged"], filter_of(plain)["found"], filter_of(plain)["next"]) == ([], [], "", False)
    assert filter_of(plain)["numbers"] == [str(n + 1) for n in range(17)]
    # the lines the filter drops are greyed; those of them with effect tags get the mark, and are counted
    assert filter_of(shown)["dimmed"] == dropped == [3, 4, 5, 6, 14]
    assert filter_of(shown)["flagged"] == event["flagged_lines"] == [3, 5] and filter_of(shown)["found"] == "(2 found)" and filter_of(shown)["next"] is True
    assert filter_of(shown)["numbers"] == [f"⚠️ {n + 1}" if n in (3, 5) else str(n + 1) for n in range(17)]
    # "Next": the first flagged line, the next one, and from the last the first again
    assert [state["style_editor"]["line"] for state in (first, second, third)] == [3, 5, 3]
    assert first["style_editor"]["frame"] == FRAMES - 1 and [t["bold"] for t in filter_of(first)["styles"]] == [False, True, False, False, False]
    # a row's colour: a line on screen with the picked one is marked as that, also when the filter drops it; the other dropped lines are greyed
    assert first["style_editor"]["overlapping"] == [1, 2, 4]
    assert filter_of(first)["marks"] == ["", "overlap", "overlap", "dropped", "overlap", "dropped", "dropped", *[""] * 7, "dropped", "", ""]
    assert filter_of(plain)["marks"] == [""] * 17
    # a line's own menu: forced in, it is kept whatever its style; forced out, it is dropped
    assert (filter_of(forced)["dimmed"], filter_of(forced)["flagged"], filter_of(forced)["found"]) == ([4, 5, 6, 14], [5], "(1 found)")
    assert filter_of(forced)["said"] == "Result: 12 events included, 4 events removed (total: 16)"
    assert filter_of(excluded)["dimmed"] == [1, 4, 5, 6, 14] and filter_of(excluded)["said"] == "Result: 11 events included, 5 events removed (total: 16)"
    assert (filter_of(cleared)["dimmed"], filter_of(cleared)["flagged"]) == (dropped, [3, 5])
    assert (filter_of(off)["dimmed"], filter_of(off)["flagged"], filter_of(off)["found"], filter_of(off)["next"]) == ([], [], "", False)
    assert filter_of(off)["numbers"] == [str(n + 1) for n in range(17)]


def test_select_all_select_none_and_a_filter_that_is_opened_again(media, tmp_path):
    work = tmp_path / "w"
    everything, nothing, again, by_button = window(work, [
        *opened(media), dict(SIGNS), dict(EDIT_SIGNS), {"do": "editor-filter-all"}, dict(STATE), {"do": "editor-filter-none"}, dict(STATE),
        {"do": "editor-filter-mode", "mode": "include"}, {"do": "editor-filter-style", "style": "Signs"}, {"do": "editor-line-menu", "line": 0, "text": "Force exclude (remove)"},
        {"do": "editor-line-menu", "line": 7, "text": "Force include (keep)"}, {"do": "editor-ok"},
        # opened again: the filter is as it was left; by the row's button the editor is on its Styles panel
        dict(EDIT_SIGNS), dict(STATE), {"do": "editor-cancel"}, {"do": "setup-style", "row": 1}, dict(STATE)])
    assert all(t["on"] for t in filter_of(everything)["styles"]) and filter_of(everything)["said"] == "Result: 1 events kept, 15 events removed (total: 16)"
    assert not any(t["on"] for t in filter_of(nothing)["styles"]) and filter_of(nothing)["said"] == "Result: 16 events kept, 0 events removed (total: 16)"
    assert again["style_editor"]["panel"] == "Filtering" and filter_of(again)["mode"] == "include"
    assert [t["on"] for t in filter_of(again)["styles"]] == [False, True, False, False, False]
    assert filter_of(again)["said"] == "Result: 3 events included, 13 events removed (total: 16)"  # two of Signs, and the line forced in
    assert by_button["style_editor"]["panel"] == "Styles" and filter_of(by_button)["mode"] == "include"
    assert again["setup"]["rows"][1]["options"] == "└ ⚙ Including: Signs"


def test_a_source_without_pictures_and_a_track_that_cannot_be_read(media, tmp_path):
    # Source 2 is subtitles alone: the editor opens, says why there is no picture, and the styles can still be changed
    files = [str(media / "plain.mkv"), str(media / "subs_only.mks")]
    work = tmp_path / "w"
    state, after = window(work, [{"do": "drop", "paths": files}, {"do": "find"}, dict(OPEN), {"do": "setup-add", "source": "Source 1", "id": 0},
                                 {"do": "setup-add", "source": "Source 2", "id": 0}, {"do": "setup-style", "row": 1}, dict(STATE), set_control("fontsize", 30),
                                 {"do": "editor-ok"}, dict(STATE)])
    editor = state["style_editor"]
    assert editor["ready"] is True and editor["picture"] is None and editor["note"].startswith("No picture: ") and editor["lines"] == 17
    assert after["setup"]["rows"][1]["badges"] == "Styled"
    # a WebVTT track of a Matroska file is one neither app can open in the editor: the set-up window says so, and stays as it is
    refused, = window(tmp_path / "v", [*opened(media, 4), {"do": "setup-style", "row": 1}, dict(STATE)])
    assert refused["style_editor"] is None and "Failed to load subtitle file" in refused["setup"]["info"]


def test_what_the_editor_took_out_goes_when_the_set_up_closes(media, tmp_path):
    work = tmp_path / "w"
    folder = work / "temp" / "style_editor"
    marker = work / "seen.json"
    window(work, [*opened(media, 1), {"do": "setup-style", "row": 1}, {"do": "editor-picture", "file": str(work / "p.png")}, {"do": "editor-cancel"}, dict(STATE),
                  {"do": "setup-cancel"}, dict(STATE)])
    # (while the set-up was open the track's file and the fonts were there; after it closed the folder of that visit is gone)
    assert folder.is_dir() and [path for path in folder.rglob("*") if path.is_file()] == []
    assert not marker.exists()
    # the frame index stays: it is the video's, for the next time
    assert [path.suffix for path in (work / "temp" / "vs_indexes").iterdir()] == [".ffindex"]
    # ... and when the window itself is closed with the set-up open
    other = tmp_path / "x"
    window(other, [*opened(media, 1), {"do": "setup-style", "row": 1}, {"do": "editor-cancel"}, {"do": "close"}])
    assert [path for path in (other / "temp" / "style_editor").rglob("*") if path.is_file()] == []


# ---------------------------------------------------------------- the Fonts panel

FONTS_PANEL = {"do": "editor-panel", "name": "Fonts"}


def pick_font(style: str, **entry) -> dict:
    return {"do": "editor-font", "style": style, **entry}


def replaced(style: str, original: str, name: str, file: Path | None) -> dict:
    """A replacement as an editor step names it."""
    return {"style": style, "original_font": original, "new_font_name": name, **({"font_file_path": str(file)} if file else {})}


def test_the_fonts_panel_lists_the_styles_and_the_folders_fonts(media, fonts, tmp_path):
    state, = window(tmp_path / "w", [*opened(media, 1), {"do": "setup-style", "row": 1}, dict(FONTS_PANEL), dict(STATE)], fonts)
    editor = state["style_editor"]
    assert editor["panel"] == "Fonts" and editor["panels"] == [{"name": name, "enabled": True} for name in ("Styles", "Filtering", "Fonts")]
    panel = editor["fonts"]
    event, _ = by_command(media, tmp_path / "c", [], "--frame", "0")
    listed = vsg(tmp_path / "c" / "vsg.toml", "fonts", str(fonts)).one("fonts")
    assert panel["folder"] == f"Fonts folder: {fonts}" and panel["drawn_with"] == []
    # a row for every style that names a font, each with the folder's fonts as `vsg fonts` lists them
    named = [(s["name"], s["values"]["fontname"]) for s in event["styles"] if s["values"]["fontname"]]
    assert [(r["number"], r["style"], r["original"]) for r in panel["rows"]] == [(str(i + 1), *one) for i, one in enumerate(named)] and len(named) == 5
    shown = [c["shown"] for c in listed["choices"]]
    assert shown == ["(none)", "broken", "Find Alpha", "Find Beta Medium", "Find Gamma", "Find Twin", "Find Twin", "Test Sans", "Test Sans Medium"]
    for row in panel["rows"]:
        assert row["choices"] == shown and (row["picked"], row["index"]) == ("(none)", 0)
        # every font is shown in its own typeface: the file's member of its family; a file that is no font in a name's
        faces = row["faces"]
        assert faces[2] == "Find Alpha|Regular" and faces[7] == "Test Sans|Regular" and faces[8] == "Test Sans|Medium" and faces[1] == "broken"
        assert faces[3].startswith("Find Beta") and faces[5].startswith("Find Twin") and "Find" not in faces[0] and "Test" not in faces[0]


def test_apply_puts_a_font_in_a_styles_place_and_the_preview_is_drawn_with_it(media, fonts, tmp_path):
    work = tmp_path / "w"
    picked, applied, done = window(work, [
        *opened(media, 1), {"do": "setup-style", "row": 1}, dict(FONTS_PANEL), {"do": "editor-seek", "frame": 12},
        {"do": "editor-picture", "file": str(tmp_path / "before.png")},
        # a font picked is not yet a replacement: nothing changes until Apply
        pick_font("Default", shown="Test Sans"), dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "picked.png")},
        {"do": "editor-fonts-apply"}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "applied.png")},
        {"do": "editor-ok"}, dict(STATE), {"do": "setup-ok"}], fonts)
    font = fonts / "basic.ttf"
    steps = [{"fonts": [replaced("Default", "Open Sans Semibold", "Test Sans", font)]}]
    _, plain = by_command(media, tmp_path / "p", [], "--frame", "12")
    event, drawn = by_command(media, tmp_path / "c", steps, "--frame", "12")
    assert event["preview_fonts"] == [str(font)]
    before, unapplied, after = (pixels(tmp_path / f"{name}.png") for name in ("before", "picked", "applied"))
    editor = picked["style_editor"]
    assert editor["fonts"]["rows"][0]["picked"] == "Test Sans" and editor["fonts"]["drawn_with"] == []
    assert before == unapplied == plain
    editor = applied["style_editor"]
    assert [(r["picked"], r["index"]) for r in editor["fonts"]["rows"]] == [("Test Sans", 7), *[("(none)", 0)] * 4]
    assert editor["fonts"]["drawn_with"] == [str(font)] and editor["form"]["fontname"] == "Test Sans" and editor["note"] == ""
    assert after == drawn and after != before  # the picture is the command's, drawn with the font's file
    # OK: the replacement is the row's, and the layout's
    assert done["style_editor"] is None and done["setup"]["rows"][1]["badges"] == "Styled | Fonts: 1"
    saved = vsg(work / "vsg.toml", *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"][1]
    assert saved["font_replacements"] == event["font_replacements"] == {
        "Default": {"original_font": "Open Sans Semibold", "new_font_name": "Test Sans", "font_file_path": str(font)}}
    # (the font's name is a style change too, as in the Python app: the style no longer has the file's)
    assert saved["style_patch"] == event["style_patch"] == {"Default": {"fontname": "Test Sans"}}


def test_refresh_drops_what_was_not_applied_and_clear_all_takes_every_replacement_away(media, fonts, tmp_path):
    two, refreshed, cleared = window(tmp_path / "w", [
        *opened(media, 1), {"do": "setup-style", "row": 1}, dict(FONTS_PANEL), {"do": "editor-seek", "frame": 12},
        pick_font("Default", shown="Test Sans"), pick_font("Signs", shown="Find Alpha"), pick_font("OP Romaji", shown="Test Sans"), {"do": "editor-fonts-apply"},
        dict(STATE),
        pick_font("Signs", index=0), pick_font("Unused", shown="Find Gamma"), {"do": "editor-fonts-refresh"}, dict(STATE),
        {"do": "editor-fonts-clear"}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "cleared.png")}], fonts)
    picks = lambda state: [r["picked"] for r in state["style_editor"]["fonts"]["rows"]]  # noqa: E731
    both = [str(fonts / "basic.ttf"), str(fonts / "alpha.ttf")]  # each file once, though two styles have the one
    assert picks(two) == ["Test Sans", "Find Alpha", "Test Sans", "(none)", "(none)"] and two["style_editor"]["fonts"]["drawn_with"] == both
    # the folder read again: the lists are the document's once more
    assert picks(refreshed) == picks(two) and refreshed["style_editor"]["fonts"]["drawn_with"] == both
    assert refreshed["style_editor"]["fonts"]["rows"][0]["choices"] == two["style_editor"]["fonts"]["rows"][0]["choices"]
    assert picks(cleared) == ["(none)"] * 5 and cleared["style_editor"]["fonts"]["drawn_with"] == []
    assert cleared["style_editor"]["form"]["fontname"] == "Open Sans Semibold"
    _, plain = by_command(media, tmp_path / "c", [], "--frame", "12")
    assert pixels(tmp_path / "cleared.png") == plain


def test_a_replacement_is_shown_again_by_its_own_file_and_drawn_at_once(media, fonts, tmp_path):
    work = tmp_path / "w"
    # two fonts of one name: the second of them is picked
    first, again = window(work, [
        *opened(media, 1), {"do": "setup-style", "row": 1}, dict(FONTS_PANEL), pick_font("Default", index=6), {"do": "editor-fonts-apply"}, dict(STATE),
        {"do": "editor-ok"}, {"do": "setup-style", "row": 1}, dict(FONTS_PANEL), {"do": "editor-seek", "frame": 12}, dict(STATE),
        {"do": "editor-picture", "file": str(tmp_path / "again.png")}, {"do": "editor-ok"}, {"do": "setup-ok"}], fonts)
    listed = vsg(work / "vsg.toml", "fonts", str(fonts)).one("fonts")["choices"]
    assert [c["shown"] for c in listed[5:7]] == ["Find Twin", "Find Twin"] and listed[5]["path"] != listed[6]["path"]
    twin = listed[6]["path"]
    for state in (first, again):
        editor = state["style_editor"]
        assert (editor["fonts"]["rows"][0]["picked"], editor["fonts"]["rows"][0]["index"]) == ("Find Twin", 6)
        assert editor["fonts"]["drawn_with"] == [twin] and editor["form"]["fontname"] == "Find Twin"
    event, drawn = by_command(media, tmp_path / "c", [{"fonts": [replaced("Default", "Open Sans Semibold", "Find Twin", Path(twin))]}], "--frame", "12")
    assert pixels(tmp_path / "again.png") == drawn
    saved = vsg(work / "vsg.toml", *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"][1]
    assert saved["font_replacements"] == event["font_replacements"] and saved["font_replacements"]["Default"]["font_file_path"] == twin


def test_a_replacement_that_is_in_no_file_of_the_folder_and_a_folder_without_fonts(media, fonts, tmp_path):
    # a layout that names a font the folder does not have (the folder was another when it was made)
    work = tmp_path / "w"
    work.mkdir()
    steps_file = work / "row.json"
    steps_file.write_text(json.dumps({"steps": [{"fonts": [replaced("Signs", "Arial", "Somewhere Else", None)]}]}), encoding="utf-8")
    config = work / "vsg.toml"
    add = work / "setup.json"
    add.write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}]}), encoding="utf-8")
    made = vsg(config, *temp(work), "--steps", str(add), "setup", *sources(media))
    assert made.status == "ok", made.events[-3:]
    put = vsg(config, *temp(work), "--row", "1", "--steps", str(steps_file), "edit-row", *sources(media))
    assert put.status == "ok" and put.one("edit_track")["saved"] is True, put.events[-3:]
    state, applied = window(work, [{"do": "drop", "paths": sources(media)}, {"do": "find"}, dict(OPEN), {"do": "setup-style", "row": 1}, dict(FONTS_PANEL), dict(STATE),
                                   {"do": "editor-fonts-apply"}, dict(STATE), {"do": "editor-ok"}, {"do": "setup-ok"}], fonts)
    for one in (state, applied):
        row = one["style_editor"]["fonts"]["rows"][1]
        assert row["style"] == "Signs" and row["choices"][-1] == "Somewhere Else" and len(row["choices"]) == 10
        assert (row["picked"], row["index"]) == ("Somewhere Else", 9) and one["style_editor"]["fonts"]["drawn_with"] == []
        assert len(one["style_editor"]["fonts"]["rows"][0]["choices"]) == 9  # (the entry is that row's alone)
    saved = vsg(config, *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"][1]
    assert saved["font_replacements"] == {"Signs": {"original_font": "Arial", "new_font_name": "Somewhere Else", "font_file_path": None}}
    # a fonts folder with no font in it: the rows are there, with nothing to pick
    empty = tmp_path / "empty"
    empty.mkdir()
    none, = window(tmp_path / "n", [*opened(media, 1), {"do": "setup-style", "row": 1}, dict(FONTS_PANEL), dict(STATE)], empty)
    panel = none["style_editor"]["fonts"]
    assert panel["folder"] == f"Fonts folder: {empty}" and [r["choices"] for r in panel["rows"]] == [["(none)"]] * 5


# ---------------------------------------------------------------- the favourite colours

FAVORITES = json.loads((ROOT / "tests" / "data" / "favorite_colors.json").read_text(encoding="utf-8"))  # the Python app's manager and windows
MANAGE = {"do": "editor-favorite-menu", "key": "primarycolor", "text": "Manage Favorites..."}


def favorites_of(work: Path) -> list[tuple[str, str]]:
    return [(c["name"], c["hex"]) for c in vsg(work / "vsg.toml", "favorite-colors").one("favorite_colors")["colors"]]


def test_a_colour_is_kept_as_a_favourite_and_taken_from_the_favourites(media, tmp_path):
    work = tmp_path / "w"
    star = lambda key, name: {"do": "editor-favorite-save", "key": key, "name": name}  # noqa: E731
    none, kept, unnamed, taken, done = window(work, [
        *opened(media, 1), {"do": "setup-style", "row": 1}, dict(STATE),
        # the star beside a colour: the colour as the control holds it, under the name typed
        set_control("primarycolor", "#80112233"), star("primarycolor", "  Mine  "), dict(STATE),
        star("outlinecolor", ""), dict(STATE),  # no name: nothing is saved, and the star stays empty
        # the menu beside the star gives a favourite to any colour of any style
        {"do": "editor-pick", "style": "Signs"}, {"do": "editor-favorite-menu", "key": "backcolor", "text": "Mine (#112233)"}, dict(STATE),
        {"do": "editor-ok"}, dict(STATE), {"do": "setup-ok"}])
    empty = next(f for f in FAVORITES["files"] if f["name"] == "no file")["shown"]["menu"]
    assert none["style_editor"]["favorites"]["stars"] == dict.fromkeys(("primarycolor", "secondarycolor", "outlinecolor", "backcolor"), "☆")
    assert none["style_editor"]["favorites"]["menu"] == empty
    # the name each star offers to start with is the Python tab's
    assert none["style_editor"]["favorites"]["offered"] == {key: asked["text"] for key, asked in FAVORITES["typed"]["offered"].items()}
    assert none["style_editor"]["favorites"]["offered"]["backcolor"] == "Back"
    assert [e["text"] for e in empty] == ["No favorites saved", "", "Manage Favorites..."] and empty[0]["enabled"] is False
    assert kept["style_editor"]["favorites"]["stars"] == {"primarycolor": "★", "secondarycolor": "☆", "outlinecolor": "☆", "backcolor": "☆"}
    menu = kept["style_editor"]["favorites"]["menu"]
    assert menu == [{"text": "Mine (#112233)", "enabled": True, "separator": False, "data": "#80112233"}, *empty[1:]]
    assert unnamed["style_editor"]["favorites"] == kept["style_editor"]["favorites"]
    assert taken["style_editor"]["style"] == "Signs" and taken["style_editor"]["form"]["backcolor"] == "#80112233"
    # the list is the engine's, in its file beside the settings; the colours are style changes like any picked colour
    assert favorites_of(work) == [("Mine", "#80112233")] and (work / "favorite_colors.json").is_file()
    event, _ = by_command(media, tmp_path / "c", [{"style": ["Default", {"primarycolor": "#80112233"}]}, {"style": ["Signs", {"backcolor": "#80112233"}]}], "--frame", "0")
    saved = vsg(work / "vsg.toml", *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"][1]
    assert done["style_editor"] is None and saved["style_patch"] == event["style_patch"] and set(saved["style_patch"]) == {"Default", "Signs"}


def test_manage_favorite_colors_looks_after_the_list(media, tmp_path):
    work = tmp_path / "w"
    work.mkdir()
    good = next(f for f in FAVORITES["files"] if f["name"] == "a good file")
    (work / "favorite_colors.json").write_text(good["text"], encoding="utf-8")
    manage = lambda what, **more: {"do": f"favorites-{what}", **more}  # noqa: E731
    states = window(work, [
        *opened(media, 1), {"do": "setup-style", "row": 1}, dict(STATE), dict(MANAGE), dict(STATE),
        manage("pick", row=1), dict(STATE), manage("name", text="  renamed  "), dict(STATE), manage("save"), dict(STATE),
        manage("color", hex="#40102030"), dict(STATE), manage("save"), dict(STATE),
        manage("add", hex="#ffabcdef"), dict(STATE), manage("name", text="Third"), manage("save"), dict(STATE),
        manage("pick", row=0), manage("delete", confirm=False), dict(STATE), manage("delete", confirm=True), dict(STATE),
        manage("close"), dict(STATE),
        dict(MANAGE), manage("pick", row=0), manage("delete", confirm=True), manage("pick", row=0), manage("delete", confirm=True), dict(STATE), manage("close"),
        {"do": "editor-cancel"}, {"do": "setup-cancel"}])
    opened_on, listed, picked, typed, renamed, recoloured, saved, added, third, asked, deleted, closed, emptied = states
    # the menu and the window's rows are the Python windows' for the same file
    assert opened_on["favorite_colors"] is None and opened_on["style_editor"]["favorites"]["menu"] == good["shown"]["menu"]
    window_ = listed["favorite_colors"]
    assert window_["title"] == "Manage Favorite Colors" and window_["rows"] == good["shown"]["rows"]
    # (the list has the keyboard when the window opens, and Qt then stands on its first row: the first favourite is picked)
    assert (window_["row"], window_["name"], window_["swatch"], window_["save"], window_["delete"]) == (0, "Sky", "#80c0ff", False, True)
    window_ = picked["favorite_colors"]
    assert (window_["row"], window_["name"], window_["swatch"], window_["save"], window_["delete"]) == (1, 'Ünïcödé 字幕 "quoted"', "#00ff00", False, True)
    assert typed["favorite_colors"]["save"] is True and typed["favorite_colors"]["rows"] == good["shown"]["rows"]  # (nothing is changed before Save)
    window_ = renamed["favorite_colors"]
    assert window_["rows"][1]["text"] == "renamed  (#00FF00)" and window_["rows"][1]["id"] == good["shown"]["rows"][1]["id"]
    assert (window_["row"], window_["name"], window_["save"], window_["delete"]) == (1, "renamed", False, True)  # it is stood on again
    assert (recoloured["favorite_colors"]["swatch"], recoloured["favorite_colors"]["save"]) == ("#102030", True)
    assert recoloured["favorite_colors"]["rows"][1]["tint"] == [0, 255, 0, 60]
    assert saved["favorite_colors"]["rows"][1] == {"text": "renamed  (#102030)", "id": good["shown"]["rows"][1]["id"], "tint": [16, 32, 48, 60]}
    # a colour added is stood on, its name ready to be typed over
    window_ = added["favorite_colors"]
    assert [r["text"] for r in window_["rows"]] == ["Sky  (#80C0FF)", "renamed  (#102030)", "New Color  (#ABCDEF)"]
    assert (window_["row"], window_["name"], window_["name_selected"], window_["swatch"], window_["delete"]) == (2, "New Color", "New Color", "#abcdef", True)
    assert third["favorite_colors"]["rows"][2]["text"] == "Third  (#ABCDEF)" and third["favorite_colors"]["row"] == 2
    # Delete asks first
    assert len(asked["favorite_colors"]["rows"]) == 3
    window_ = deleted["favorite_colors"]
    assert [r["text"] for r in window_["rows"]] == ["renamed  (#102030)", "Third  (#ABCDEF)"] and (window_["row"], window_["save"], window_["delete"]) == (-1, False, False)
    assert closed["favorite_colors"] is None
    assert [e["text"] for e in closed["style_editor"]["favorites"]["menu"]] == ["renamed (#102030)", "Third (#ABCDEF)", "", "Manage Favorites..."]
    assert [e["data"] for e in closed["style_editor"]["favorites"]["menu"]] == ["#40102030", "#FFABCDEF", None, None]
    # the last one gone: the line is empty again
    window_ = emptied["favorite_colors"]
    assert (window_["rows"], window_["name"], window_["swatch"], window_["save"], window_["delete"]) == ([], "", "#ffffff", False, False)
    assert favorites_of(work) == [] and json.loads((work / "favorite_colors.json").read_text(encoding="utf-8")) == {"version": 1, "favorites": []}


def test_a_favourite_whose_colour_is_no_colour_is_listed_and_can_be_renamed(media, tmp_path):
    """A file changed by hand: the rows are the Python window's for it, and Save with only another name leaves the colour as it is."""
    work = tmp_path / "w"
    work.mkdir()
    odd = next(f for f in FAVORITES["files"] if f["name"] == "entries that are no favourites")
    (work / "favorite_colors.json").write_text(odd["text"], encoding="utf-8")
    listed, renamed = window(work, [*opened(media, 1), {"do": "setup-style", "row": 1}, dict(MANAGE), dict(STATE), {"do": "favorites-pick", "row": 1},
                                    {"do": "favorites-name", "text": "still kept"}, {"do": "favorites-save"}, dict(STATE), {"do": "favorites-close"},
                                    {"do": "editor-cancel"}, {"do": "setup-cancel"}])
    assert listed["favorite_colors"]["rows"] == odd["shown"]["rows"] and len(odd["shown"]["rows"]) == 4
    assert listed["style_editor"]["favorites"]["menu"] == odd["shown"]["menu"]
    assert [r["text"] for r in renamed["favorite_colors"]["rows"]][:2] == ["small letters  (#ff00aa)", "still kept  (#ZEBRA)"] and renamed["favorite_colors"]["row"] == 1
    assert favorites_of(work)[1] == ("still kept", "#ZEBRA")


# ---------------------------------------------------------------- the script itself: Resample, Strip Tags, a line's style

def saved_row(work: Path, media: Path) -> dict:
    return vsg(work / "vsg.toml", *temp(work), "layout", *sources(media)).one("layout")["layout"]["enhanced_layout"][1]


def test_strip_tags_takes_the_tags_out_of_the_selected_lines_and_they_can_be_given_back(media, tmp_path):
    work = tmp_path / "w"
    none, both, stripped, again, restored, done = window(work, [
        *opened(media, 1), {"do": "setup-style", "row": 1}, {"do": "editor-strip"}, dict(STATE),
        # two lines selected: one with tags, one without
        {"do": "editor-lines", "lines": [1, 2]}, {"do": "editor-seek", "frame": 30}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "before.png")},
        {"do": "editor-strip"}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "stripped.png")},
        {"do": "editor-strip"}, dict(STATE),
        {"do": "editor-line-menu", "line": 2, "text": "Restore stripped tags"}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "restored.png")},
        {"do": "editor-lines", "lines": [2]}, {"do": "editor-strip"}, {"do": "editor-ok"}, dict(STATE), {"do": "setup-ok"}])
    event, drawn = by_command(media, tmp_path / "c", [{"strip-tags": [1, 2]}], "--frame", "30")
    plain, undrawn = by_command(media, tmp_path / "p", [], "--frame", "30")
    editor = none["style_editor"]
    assert (editor["warning"], editor["warning_done"]) == ("No lines selected. Select lines in the Events table first.", False) and editor["selected"] == []
    editor = both["style_editor"]
    assert editor["selected"] == [1, 2] and editor["line"] == 1 and editor["script"]["edits"] is None
    assert [r["text"] for r in editor["rows"]] == [line["text"] for line in plain["lines"]]
    editor = stripped["style_editor"]
    assert (editor["warning"], editor["warning_done"]) == ("✓ Stripped tags from 1 line(s).", True) and editor["selected"] == [1, 2]
    assert editor["script"]["edits"] == event["script_edits"] == {"stripped_lines": [2]}
    assert [r["text"] for r in editor["rows"]] == [line["text"] for line in event["lines"]] and editor["rows"][2]["text"] == "An overlapping line\\Nin two rows"
    before, after, back = (pixels(tmp_path / f"{name}.png") for name in ("before", "stripped", "restored"))
    assert before == undrawn and after == drawn and after != before  # the line is no longer in italics, as the command draws it
    assert (again["style_editor"]["warning"], again["style_editor"]["warning_done"]) == ("No lines with style tags in selection.", False)
    # the line's menu gives the tags back
    editor = restored["style_editor"]
    assert editor["script"]["edits"] is None and editor["rows"][2]["text"] == plain["lines"][2]["text"] and back == before
    assert editor["warning"].startswith("⚠️ This line contains inline style tags.") and editor["warning"].endswith("Click 'Strip Tags' to remove them.")
    # OK: the stripped line is the row's, and the layout's
    assert done["style_editor"] is None and done["setup"]["rows"][1]["badges"] == "Line edits: 1"
    assert saved_row(work, media)["script_edits"] == {"stripped_lines": [2]} and saved_row(work, media)["style_patch"] is None


def test_a_line_is_given_another_style_and_the_script_another_resolution(media, tmp_path):
    work = tmp_path / "w"
    steps = [{"line-style": [1, "Signs"]}, {"resample": [1920, 1080]}, {"style": ["Signs", {"fontsize": 66}]}]
    styled, asked, from_video, cancelled, resampled, done, reopened = window(work, [
        *opened(media, 1), {"do": "setup-style", "row": 1},
        {"do": "editor-line-style", "line": 1, "style": "Signs"}, dict(STATE),
        # "Resample...": the script's size to start with, the video's size at a click, nothing done at Cancel
        {"do": "editor-resample-open"}, dict(STATE), {"do": "editor-resample-video"}, dict(STATE), {"do": "editor-resample-cancel"}, dict(STATE),
        {"do": "editor-resample-open"}, {"do": "editor-resample-set", "width": 1920, "height": 1080}, {"do": "editor-resample-ok"},
        {"do": "editor-seek", "frame": 12}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "resampled.png")},
        set_control("fontsize", 66), {"do": "editor-ok"}, dict(STATE),
        # opened again from the row: the same track
        {"do": "setup-style", "row": 1}, {"do": "editor-seek", "frame": 12}, dict(STATE), {"do": "editor-picture", "file": str(tmp_path / "again.png")},
        {"do": "editor-cancel"}, {"do": "setup-ok"}], )
    one, _ = by_command(media, tmp_path / "c1", steps[:1], "--frame", "12")
    two, drawn = by_command(media, tmp_path / "c2", steps[:2], "--frame", "12")
    three, final = by_command(media, tmp_path / "c3", steps, "--frame", "12")
    # the line has its new style: in the table, in the panel that follows the picked line, and in the filter's counts
    editor = styled["style_editor"]
    assert editor["rows"][1]["style"] == "Signs" and editor["style"] == "Signs" and editor["script"]["edits"] == {"line_styles": {"1": "Signs"}}
    assert [t["label"] for t in editor["filter"]["styles"]] == [f"{s['name']} ({s['lines']} lines)" for s in one["styles"]]
    assert editor["script"]["said"] == "Script: 1280x720" and editor["script"]["size"] == [1280, 720]
    assert asked["style_editor"]["resample_window"] == {"title": "Resample Resolution", "width": 1280, "height": 720, "from_video": True}
    assert (from_video["style_editor"]["resample_window"]["width"], from_video["style_editor"]["resample_window"]["height"]) == (WIDTH, HEIGHT)
    assert cancelled["style_editor"]["resample_window"] is None and cancelled["style_editor"]["script"] == styled["style_editor"]["script"]
    editor = resampled["style_editor"]
    assert editor["script"] == {"size": [1920, 1080], "said": "Script: 1920x1080 (resampled from 1280x720)", "edits": two["script_edits"]}
    assert two["script_edits"] == {"resample": [1920, 1080], "line_styles": {"1": "Signs"}}
    assert editor["form"]["fontsize"] == next(s for s in two["styles"] if s["name"] == "Signs")["values"]["fontsize"] == 60.0
    assert pixels(tmp_path / "resampled.png") == drawn
    # OK: on the row and in the layout; the style change is the one that was made, at the resampled size
    assert done["setup"]["rows"][1]["badges"] == "Styled | Resampled 1920x1080 | Line edits: 1"
    saved = saved_row(work, media)
    assert saved["script_edits"] == three["script_edits"] == two["script_edits"] and saved["style_patch"] == three["style_patch"] == {"Signs": {"fontsize": 66.0}}
    editor = reopened["style_editor"]
    assert editor["script"]["edits"] == saved["script_edits"] and editor["script"]["size"] == [1920, 1080] and editor["rows"][1]["style"] == "Signs"
    assert [r["text"] for r in editor["rows"]] == [line["text"] for line in three["lines"]]
    assert pixels(tmp_path / "again.png") == final

