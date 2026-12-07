"""A track's settings in a job's set-up (src/gui/TrackSettingsDialog) and
the saved track names (src/gui/TrackNamesDialog): a row's "Settings..."
opens the window, which shows what the engine's rules offer for that kind
of track (engine/setup.h: track_settings_offer, track_settings_of), and OK
puts its values onto the row (set_track_settings). The saved names are the
engine's list (Engine::track_names), shown in a window of their own.

The window is driven as in tests/test_gui_window.py. The file is a made
one with every kind of track a made file can have: video, PCM and AC-3
audio, an ASS and an SRT subtitle track. What the window ends up saving
must be what `vsg --steps ... setup` saves for the same settings.

The rules themselves are checked against the Python app's own windows in
tests/test_layouts.py."""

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
ASS = """[Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 480

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,28,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,Hello.
"""


@pytest.fixture(scope="module")
def files(tmp_path_factory) -> tuple[Path, Path]:
    """Source 1: video (0), PCM jpn (1), AC-3 eng (2), ASS (3), SRT (4). Source 2: video, PCM."""
    root = tmp_path_factory.mktemp("gui_track_settings")
    media = root / "media"
    analyze_media.build(media, FFMPEG)
    (root / "a.ass").write_text(ASS, encoding="utf-8")
    (root / "a.srt").write_text("1\n00:00:01,000 --> 00:00:03,000\nHello.\n", encoding="utf-8")
    done = subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(media / "parts" / "two.wav"), "-c:a", "ac3", "-b:a", "96k", str(root / "two.ac3")],
                          capture_output=True, text=True)
    assert done.returncode == 0, done.stderr
    first = root / "Show - 01.mkv"
    done = subprocess.run(["mkvmerge", "-q", "-o", str(first), str(media / "ref.mkv"), "--language", "0:eng", str(root / "two.ac3"), "--language", "0:eng",
                           "--track-name", "0:Full", str(root / "a.ass"), "--language", "0:eng", str(root / "a.srt")], capture_output=True, text=True)
    assert done.returncode in (0, 1), done.stdout
    return first, media / "later.mkv"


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


def opened(files) -> list[dict]:
    """The job added, its set-up opened, every track of Source 1 taken: rows 0 video, 1 PCM, 2 AC-3, 3 ASS, 4 SRT."""
    return [{"do": "drop", "paths": [str(f) for f in files]}, {"do": "find"}, {"do": "double-click", "rows": [[0]]},
            *[{"do": "setup-add", "source": "Source 1", "id": track} for track in range(5)]]


def settings(row: int) -> dict:
    return {"do": "setup-settings", "row": row}


def put(name: str, value) -> dict:
    return {"do": "track-set", "name": name, "value": value}


OK, CANCEL = {"do": "track-ok"}, {"do": "track-cancel"}
BOX_OFF = {"shown": True, "enabled": True, "on": False}


def test_the_window_shows_what_each_kind_of_track_can_have(files, tmp_path):
    video, pcm, ac3, ass, srt, closed = window(tmp_path, [
        *opened(files), settings(0), dict(STATE), {"do": "snapshot", "of": "track", "file": str(tmp_path / "video.png")}, dict(CANCEL),
        settings(1), dict(STATE), dict(CANCEL), settings(2), dict(STATE), dict(CANCEL),
        settings(3), dict(STATE), {"do": "snapshot", "of": "track", "file": str(tmp_path / "ass.png")}, dict(CANCEL),
        settings(4), dict(STATE), dict(CANCEL), dict(STATE)])
    for state in (video, pcm, ac3, ass, srt):
        shown = state["track_settings"]
        assert shown["title"] == "Track Settings" and shown["language"] == "" and shown["language_shown"] == "Keep Original"
        assert shown["languages"] == 27 + 2 and shown["name"] == ""  # (27 languages and the two thin lines between them)
    # video: a language and a name, nothing else
    assert (video["track_settings"]["audio"], video["track_settings"]["subtitles"], video["track_settings"]["saved_names"]) == (False, False, False)
    # audio: to FLAC, for a lossless codec only
    assert pcm["track_settings"]["audio"] is True and pcm["track_settings"]["subtitles"] is False and pcm["track_settings"]["flac"] == BOX_OFF
    assert ac3["track_settings"]["flac"] == {"shown": True, "enabled": False, "on": False}
    # subtitles: the saved names, rescale and size for all; to ASS for SRT; OCR for an image track; the sync exclusions for ASS (not built yet)
    for state in (ass, srt):
        shown = state["track_settings"]
        assert shown["subtitles"] is True and shown["audio"] is False and shown["saved_names"] is True
        assert shown["rescale"] == BOX_OFF and shown["size"] == 1.0 and shown["ocr"] == {"shown": True, "enabled": False, "on": False}
    assert ass["track_settings"]["to_ass"]["enabled"] is False and srt["track_settings"]["to_ass"]["enabled"] is True
    assert ass["track_settings"]["sync_exclusions"] == {"shown": True, "enabled": False}
    assert srt["track_settings"]["sync_exclusions"]["shown"] is False
    assert closed["track_settings"] is None and all(r["settings"] is True for r in closed["setup"]["rows"])
    assert (tmp_path / "video.png").stat().st_size > 2000 and (tmp_path / "ass.png").stat().st_size > 2000


def test_ok_puts_the_windows_values_onto_the_row_and_cancel_none(files, tmp_path):
    gui, cli = tmp_path / "gui", tmp_path / "cli"
    states = window(gui, [
        *opened(files),
        settings(1), put("flac", True), put("language", "eng"), put("name", "  Main  "), dict(OK), dict(STATE),          # 0
        settings(1), dict(STATE), put("flac", False), put("name", "changed"), dict(CANCEL), dict(STATE),                   # 1, 2
        settings(2), put("flac", True), put("ocr", True), put("name", "Stereo"), dict(OK), dict(STATE),                    # 3: greyed boxes take no tick
        settings(3), put("rescale", True), put("size", 1.25), put("to_ass", True), put("language", "jpn"), dict(OK),
        settings(4), put("to_ass", True), put("size", 0.125), dict(OK), dict(STATE),                                       # 4
        settings(0), put("language", "kor"), dict(OK), settings(3), put("language", ""), put("rescale", False), dict(OK), dict(STATE),  # 5
        {"do": "setup-ok"}, dict(STATE),
    ])
    row = lambda state, n: state["setup"]["rows"][n]  # noqa: E731
    assert row(states[0], 1)["options"] == "└ ⚙ →FLAC" and row(states[0], 1)["badges"] == "Lang: eng | Name: Main"
    assert row(states[0], 1)["summary"].endswith(" → eng")
    again = states[1]["track_settings"]
    assert (again["flac"]["on"], again["language"], again["name"]) == (True, "eng", "Main")  # the name without the space around it
    assert states[2]["setup"]["rows"] == states[0]["setup"]["rows"]
    assert row(states[3], 2)["options"] == "" and row(states[3], 2)["badges"] == "Name: Stereo"
    assert row(states[4], 3)["options"] == "└ ⚙ Rescale, 1.25x Size" and row(states[4], 3)["badges"] == "Lang: jpn"
    assert row(states[4], 4)["options"] == "└ ⚙ →ASS, 0.13x Size"
    assert row(states[5], 0)["badges"] == "Lang: kor" and row(states[5], 3)["options"] == "└ ⚙ 1.25x Size" and row(states[5], 3)["badges"] == ""
    assert states[6]["setup"] is None and states[6]["tree"][0]["cells"][1] == "Configured"

    # the same settings from the command line: the same layout
    cli.mkdir()
    steps = [{"add": ["Source 1", track]} for track in range(5)] + [
        {"options": [1, {"convert_to_flac": True, "custom_lang": "eng", "custom_name": "  Main  "}]}, {"options": [2, {"custom_name": "Stereo"}]},
        {"options": [3, {"rescale": True, "size_multiplier": 1.25, "custom_lang": "jpn"}]}, {"options": [4, {"convert_to_ass": True, "size_multiplier": 0.125}]},
        {"options": [0, {"custom_lang": "kor"}]}, {"options": [3, {"custom_lang": "", "rescale": False}]}]
    (cli / "steps.json").write_text(json.dumps({"steps": steps}), encoding="utf-8")
    done = vsg(cli / "vsg.toml", "--set", f"paths.temp_root={cli / 'temp'}", "--steps", str(cli / "steps.json"), "setup", *[str(f) for f in files])
    assert done.status == "ok", done.events
    file = Path(done.one("layout")["file"])
    held = lambda path: {k: v for k, v in json.loads(path.read_text(encoding="utf-8")).items() if k != "saved_timestamp"}  # noqa: E731
    assert held(gui / "temp" / "job_layouts" / file.name) == held(file)
    rows = held(file)["enhanced_layout"]
    assert [(r["custom_lang"], r["custom_name"], r["convert_to_flac"], r["convert_to_ass"], r["rescale"], r["size_multiplier"]) for r in rows] == [
        ("kor", "", False, False, False, 1.0), ("eng", "Main", True, False, False, 1.0), ("", "Stereo", False, False, False, 1.0),
        ("", "", False, False, False, 1.25), ("", "", False, True, False, 0.13)]
    # a setting the kind of track cannot have ends the command, by its own message
    (cli / "steps.json").write_text(json.dumps({"steps": [{"add": ["Source 1", 2]}, {"options": [0, {"convert_to_flac": True}]}]}), encoding="utf-8")
    refused = vsg(cli / "vsg.toml", "--set", f"paths.temp_root={cli / 'temp'}", "--steps", str(cli / "steps.json"), "setup", *[str(f) for f in files])
    assert refused.status == "failed" and len(refused.log(586)) == 1 and refused.log(586)[0]["text"].startswith("step 2: ")


def test_a_saved_name_is_picked_for_a_subtitle_tracks_custom_name(files, tmp_path):
    names = lambda state: state["track_names"]["names"]  # noqa: E731
    states = window(tmp_path, [
        *opened(files), settings(3), put("name", "typed so far"), {"do": "track-saved"}, dict(STATE),                    # 0: the list, empty
        {"do": "names-add", "text": "Signs & Songs"}, {"do": "names-add", "text": "  dialogue "}, {"do": "names-add", "text": "signs & songs"},
        {"do": "names-add", "text": "Banana"}, dict(STATE),                                                               # 1
        {"do": "names-search", "text": " SIGN "}, dict(STATE), {"do": "names-search", "text": "zzz"}, dict(STATE),         # 2, 3
        {"do": "names-search", "text": ""}, {"do": "names-select", "text": "dialogue"}, {"do": "names-rename", "text": "Dialogue (full)"}, dict(STATE),  # 4
        {"do": "names-select", "text": "Banana"}, {"do": "names-remove"}, dict(STATE),                                     # 5
        {"do": "snapshot", "of": "names", "file": str(tmp_path / "names.png")},
        {"do": "names-select", "text": "Signs & Songs"}, {"do": "names-use"}, dict(STATE), dict(OK), dict(STATE),         # 6, 7
        settings(4), {"do": "track-saved"}, {"do": "names-select", "text": "Dialogue (full)"}, {"do": "names-double-click"}, dict(OK), dict(STATE),  # 8
        # 9, 10: an audio track has a list of its own, empty so far; a name added there and used
        settings(1), {"do": "track-saved"}, dict(STATE), {"do": "names-add", "text": "English (Funimation)"}, {"do": "names-use"}, dict(OK), dict(STATE),
    ])
    first = states[0]["track_names"]
    assert first == {"title": "Select Custom Name", "search": "", "names": [], "current": "", "select_mode": True, "audio": False}
    assert names(states[1]) == ["Banana", "dialogue", "Signs & Songs"] and states[1]["track_names"]["current"] == "Banana"  # (the one added last)
    assert names(states[2]) == ["Signs & Songs"] and names(states[3]) == []
    assert names(states[4]) == ["Banana", "Dialogue (full)", "Signs & Songs"] and states[4]["track_names"]["current"] == "Dialogue (full)"
    assert names(states[5]) == ["Dialogue (full)", "Signs & Songs"]
    assert states[6]["track_names"] is None and states[6]["track_settings"]["name"] == "Signs & Songs"
    assert states[7]["setup"]["rows"][3]["badges"] == "Name: Signs & Songs"
    assert states[8]["setup"]["rows"][4]["badges"] == "Name: Dialogue (full)"
    assert states[9]["track_names"] == {"title": "Select Custom Audio Name", "search": "", "names": [], "current": "", "select_mode": True,
                                        "audio": True}
    assert states[10]["setup"]["rows"][1]["badges"].endswith("Name: English (Funimation)")
    # kept beside the settings file, as the Python app writes it; and what the command line lists
    file = tmp_path / "track_names.json"
    assert file.read_text(encoding="utf-8") == json.dumps({"version": 1, "names": ["Signs & Songs", "Dialogue (full)"]}, indent=2, ensure_ascii=False)
    assert vsg(tmp_path / "vsg.toml", "track-names").one("track_names")["names"] == ["Dialogue (full)", "Signs & Songs"]
    # the audio tracks' list is a file of its own, and a command of its own
    assert json.loads((tmp_path / "audio_track_names.json").read_text(encoding="utf-8")) == {"version": 1, "names": ["English (Funimation)"]}
    assert vsg(tmp_path / "vsg.toml", "audio-names").one("track_names") | {"file": ""} == {
        "event": "track_names", "file": "", "names": ["English (Funimation)"], "changed": False, "audio": True}
    assert (tmp_path / "names.png").stat().st_size > 2000


def test_the_saved_names_are_looked_after_from_the_settings_window(tmp_path):
    for name in ("one", "Two", "three"):
        assert vsg(tmp_path / "vsg.toml", "track-names", "add", name).status == "ok"
    assert vsg(tmp_path / "vsg.toml", "audio-names", "add", "Japanese (Bandai Visual)").status == "ok"
    listed, removed, audio, back, closed = window(tmp_path, [
        {"do": "press", "button": "settings"}, {"do": "settings-tab", "title": "Merge Behavior"},
        {"do": "press", "button": "manage-track-names"}, dict(STATE), {"do": "names-select", "text": "Two"}, {"do": "names-remove"}, dict(STATE),
        # the audio tracks' list is looked after in the same window
        {"do": "names-kind", "text": "audio"}, dict(STATE), {"do": "names-kind", "text": "subtitles"}, dict(STATE),
        {"do": "names-close"}, dict(STATE)])
    assert listed["track_names"] == {"title": "Manage Custom Track Names", "search": "", "names": ["one", "three", "Two"], "current": "one",
                                     "select_mode": False, "audio": False}
    assert removed["track_names"]["names"] == ["one", "three"]
    assert audio["track_names"]["names"] == ["Japanese (Bandai Visual)"] and audio["track_names"]["audio"] is True
    assert back["track_names"]["names"] == ["one", "three"] and back["track_names"]["audio"] is False
    assert closed["track_names"] is None and closed["settings"] is not None
    assert json.loads((tmp_path / "track_names.json").read_text(encoding="utf-8"))["names"] == ["one", "three"]
