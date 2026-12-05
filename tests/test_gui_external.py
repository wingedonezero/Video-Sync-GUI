"""Subtitle files that are in no source, and signs tracks, in a job's set-up
(src/gui/SetupDialog): "Add External Subtitle(s)..." has the engine look at
the files (Engine::external_subtitles) and lists those that are subtitles;
one taken into the output can be timed to a source of choice ("Sync to
Source"); "Create Signs Track..." on a text subtitle track adds a second row
made of it, marked as still to be configured (its styles are chosen in the
style editor, which is not built yet).

The window is driven as in tests/test_gui_window.py, on a made file with an
ASS and an SRT track and on made subtitle files. What the window ends up
saving must be what `vsg --steps ... setup` saves for the same steps.

The rules are checked against the Python app's own window in
tests/test_layouts.py."""

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG_GUI, vsg
from test_gui_track_settings import ASS

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import analyze_media  # noqa: E402

STATE = {"do": "state"}
REFUSED = 588
NEEDS_CONFIG = "🔗 Generated ⚠️ Needs Config"
CREATED = "✅ Generated track created. Use Style Editor to configure filtering."


@pytest.fixture(scope="module")
def files(tmp_path_factory) -> dict:
    """Source 1: video (0), PCM (1), ASS (2), SRT (3); Source 2: video, PCM. And subtitle files beside them."""
    root = tmp_path_factory.mktemp("gui_external")
    media = root / "media"
    analyze_media.build(media, FFMPEG)
    subs = root / "subs"
    subs.mkdir()
    (subs / "a.srt").write_text("1\n00:00:01,000 --> 00:00:03,000\nHello.\n", encoding="utf-8")
    (subs / "b.ass").write_text(ASS, encoding="utf-8")
    (subs / "notes.txt").write_text("These are notes, not subtitles.\n" * 20, encoding="utf-8")
    first = root / "Show - 01.mkv"
    done = subprocess.run(["mkvmerge", "-q", "-o", str(first), str(media / "ref.mkv"), "--language", "0:eng", "--track-name", "0:Full", str(subs / "b.ass"),
                           "--language", "0:eng", str(subs / "a.srt")], capture_output=True, text=True)
    assert done.returncode in (0, 1), done.stdout
    return {"sources": [first, media / "later.mkv"], "subs": subs}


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


def opened(files: dict) -> list[dict]:
    """The job added, its set-up opened, Source 1's video and audio taken (rows 0 and 1)."""
    return [{"do": "drop", "paths": [str(s) for s in files["sources"]]}, {"do": "find"}, {"do": "double-click", "rows": [[0]]},
            {"do": "setup-add", "source": "Source 1", "id": 0}, {"do": "setup-add", "source": "Source 1", "id": 1}]


def add(source: str, track: int) -> dict:
    return {"do": "setup-add", "source": source, "id": track}


def held(path: Path) -> dict:
    return {k: v for k, v in json.loads(path.read_text(encoding="utf-8")).items() if k != "saved_timestamp"}


def by_command(work: Path, files: dict, steps: list) -> Path:
    work.mkdir()
    (work / "steps.json").write_text(json.dumps({"steps": steps}), encoding="utf-8")
    done = vsg(work / "vsg.toml", "--set", f"paths.temp_root={work / 'temp'}", "--steps", str(work / "steps.json"), "setup", *[str(s) for s in files["sources"]])
    assert done.status == "ok", done.events
    return Path(done.one("layout")["file"])


def test_subtitle_files_are_added_taken_and_timed_to_a_source(files, tmp_path):
    subs = files["subs"]
    asked = [str(subs / name) for name in ("a.srt", "notes.txt", "b.ass", "missing.srt")]
    start, listed, taken, timed, saved = window(tmp_path / "gui", [
        *opened(files), dict(STATE), {"do": "setup-external", "paths": asked}, dict(STATE),
        add("External", 0), add("External", 1), add("External", 1), dict(STATE),
        {"do": "setup-sync", "row": 3, "source": "Source 2"}, {"do": "setup-sync", "row": 1, "source": "Source 2"},  # (row 1 is audio: it has no such list)
        {"do": "setup-click", "row": 2, "box": "forced"}, {"do": "snapshot", "of": "setup", "file": str(tmp_path / "external.png")}, dict(STATE),
        {"do": "setup-ok"}, dict(STATE)])
    assert start["setup"]["external"] == {"shown": False, "files": []} and start["setup"]["add_external"] is True
    # the two that are subtitle files are listed, by their file names; of the others the window and the log say so
    assert listed["setup"]["external"] == {"shown": True, "files": [{"text": "[S-0] a.srt  (S_TEXT/UTF8, und)", "signs": True},
                                                                    {"text": "[S-0] b.ass  (S_TEXT/ASS, und)", "signs": True}]}
    assert listed["setup"]["info"] == "2 of 4 file(s) have no subtitle stream and were not added: see the log."
    assert "[WARN] No subtitle streams found in notes.txt" in listed["log"] and "[WARN] ffprobe found no subtitle stream in missing.srt" in listed["log"]
    rows = taken["setup"]["rows"]
    assert [r["summary"] for r in rows[2:]] == ["[External] [S-0] a.srt", "[External] [S-0] b.ass", "[External] [S-0] b.ass"]  # (the same file twice)
    assert [r["sync_to"] for r in rows] == [None, None, "Source 1", "Source 1", "Source 1"]
    assert all(r["forced"] is False and r["style_editor"] is True for r in rows[2:])  # (the style editor is for every subtitle row)
    assert [r["sync_to"] for r in timed["setup"]["rows"]] == [None, None, "Source 1", "Source 2", "Source 1"] and timed["setup"]["rows"][2]["forced"] is True
    assert saved["setup"] is None and saved["tree"][0]["cells"][1] == "Configured"
    assert (tmp_path / "external.png").stat().st_size > 5000

    file = by_command(tmp_path / "cli", files, [
        {"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"external": str(subs / "a.srt")}, {"external": str(subs / "b.ass")},
        {"add": ["External", 0]}, {"add": ["External", 1]}, {"add": ["External", 1]}, {"sync-to": [3, "Source 2"]}, {"forced": 2}])
    assert held(tmp_path / "gui" / "temp" / "job_layouts" / file.name) == held(file)
    rows = held(file)["enhanced_layout"]
    assert [(r["source"], Path(r["original_path"]).name, r["codec_id"], r["sync_to"], r["name"]) for r in rows[2:]] == [
        ("External", "a.srt", "S_TEXT/UTF8", "Source 1", "a"), ("External", "b.ass", "S_TEXT/ASS", "Source 2", "b"),
        ("External", "b.ass", "S_TEXT/ASS", "Source 1", "b")]
    assert all("description" not in r and "audio_channels" not in r for r in rows[2:])  # as the Python app's rows for such files


def test_the_command_looks_at_subtitle_files_and_a_step_refuses_what_is_none(files, tmp_path):
    subs = files["subs"]
    looked = vsg(tmp_path / "vsg.toml", "external-subtitles", str(subs / "b.ass"), str(subs / "notes.txt"), str(subs / "a.srt"))
    assert looked.status == "ok" and len(looked.log(REFUSED)) == 1 and looked.log(REFUSED)[0]["level"] == "warning"
    assert [(t["source"], t["id"], t["type"], t["codec_id"], t["lang"], t["name"], Path(t["original_path"]).name)
            for t in looked.one("external_subtitles")["tracks"]] == [("External", 0, "subtitles", "S_TEXT/ASS", "und", "b", "b.ass"),
                                                                     ("External", 0, "subtitles", "S_TEXT/UTF8", "und", "a", "a.srt")]
    for step, code in (({"external": str(subs / "notes.txt")}, REFUSED), ({"sync-to": [0, "Source 2"]}, 579), ({"signs": ["Source 1", 1]}, 579)):
        (tmp_path / "steps.json").write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, step]}), encoding="utf-8")
        refused = vsg(tmp_path / "vsg.toml", "--set", f"paths.temp_root={tmp_path / 'temp'}", "--steps", str(tmp_path / "steps.json"), "setup",
                      *[str(s) for s in files["sources"]])
        assert refused.status == "failed" and len(refused.log(code)) == 1 and refused.log(code)[0]["text"].startswith("step 2: "), step


def test_a_signs_track_is_made_of_a_text_subtitle_track(files, tmp_path):
    subs = files["subs"]
    start, made, more, saved, again = window(tmp_path / "gui", [
        *opened(files), add("Source 1", 2), dict(STATE),
        {"do": "setup-signs", "source": "Source 1", "id": 2}, dict(STATE),
        {"do": "setup-signs", "source": "Source 1", "id": 1}, {"do": "setup-signs", "source": "Source 1", "id": 0},   # audio, video: no such entry
        {"do": "setup-signs", "source": "Source 1", "id": 3}, {"do": "setup-external", "paths": [str(subs / "b.ass")]},
        {"do": "setup-signs", "source": "External", "id": 0}, {"do": "setup-click", "row": 3, "box": "default"}, dict(STATE),
        {"do": "snapshot", "of": "setup", "file": str(tmp_path / "signs.png")},
        {"do": "setup-ok"}, dict(STATE), {"do": "double-click", "rows": [[0]]}, dict(STATE)])
    # the menu entry is a text subtitle track's: the ASS and the SRT track of Source 1, none of Source 2
    assert [[t["signs"] for t in s["tracks"]] for s in start["setup"]["sources"]] == [[False, False, True, True], [False, False]]
    row = made["setup"]["rows"][3]
    assert made["setup"]["info"] == CREATED and made["setup"]["current_row"] == 3
    assert row["summary"].startswith("[Source 1] [S-2] ") and row["summary"].endswith(" [Generated from Source 1 Track 2]")
    assert row["badges"] == NEEDS_CONFIG and row["options"] == "└ ⚙ Excluding: " and row["style_editor"] is True
    rows = more["setup"]["rows"]
    assert len(rows) == 6 and [r["badges"] for r in rows[3:]] == [NEEDS_CONFIG + " | Default", NEEDS_CONFIG, NEEDS_CONFIG]
    assert rows[4]["summary"].endswith(" [Generated from Source 1 Track 3]") and rows[5]["summary"] == "[External] [S-0] b.ass [Generated from External Track 0]"
    assert rows[5]["sync_to"] == "Source 1"
    assert saved["setup"] is None and saved["tree"][0]["cells"][1] == "Configured"
    # opened again: the signs tracks of the source's own tracks are put back; the one of the file is gone with the file
    assert again["setup"]["info"] == "✅ Pre-populated with the layout from the previous file."
    assert [r["badges"] for r in again["setup"]["rows"]] == ["", "Default", "", NEEDS_CONFIG + " | Default", NEEDS_CONFIG]
    assert (tmp_path / "signs.png").stat().st_size > 5000

    file = by_command(tmp_path / "cli", files, [
        {"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"add": ["Source 1", 2]}, {"signs": ["Source 1", 2]}, {"signs": ["Source 1", 3]},
        {"external": str(subs / "b.ass")}, {"signs": ["External", 0]}, {"default": 3}])
    assert held(tmp_path / "gui" / "temp" / "job_layouts" / file.name) == held(file)
    made_rows = [r for r in held(file)["enhanced_layout"] if r["is_generated"]]
    assert [(r["source"], r["id"], r["source_track_id"], r["needs_configuration"], r["filter_config"]) for r in made_rows] == [
        ("Source 1", 2, 2, True, None), ("Source 1", 3, 3, True, None), ("External", 0, 0, True, None)]
