"""A source's settings in a job's set-up (src/gui/SourceSettingsDialog): a
right click on a source opens its "Correlation Settings", which shows the
source's audio tracks as the engine's rule lists them (engine/setup.h:
source_settings_offer, source_settings_of) and OK keeps its values for the
source (set_source_settings); the rows of the source's audio tracks then
say so, and the layout holds them for the analysis.

The window is driven as in tests/test_gui_window.py, on made files with two
audio tracks each. What the window ends up saving must be what
`vsg --steps ... setup` saves for the same settings.

The rules are checked against the Python app's own window in
tests/test_layouts.py; that the analysis follows the settings, against the
Python app's own job in tests/test_gpu_analyze.py."""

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
CONFIGURE, MODIFIED, CLEAR = "Configure Correlation Settings...", "Configure Correlation Settings... (Modified)", "Clear Source Settings"
OK, CANCEL = {"do": "source-ok"}, {"do": "source-cancel"}


@pytest.fixture(scope="module")
def sources(tmp_path_factory) -> list[Path]:
    """Source 1 and Source 2 with two audio tracks each, Source 3 with one and no video."""
    media = tmp_path_factory.mktemp("gui_source_settings") / "media"
    analyze_media.build(media, FFMPEG)
    return [media / "ref_two_tracks.mkv", media / "two_tracks.mkv", media / "audio_only.mka"]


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


def opened(sources) -> list[dict]:
    """The job added, its set-up opened, and every audio track taken: rows 0 and 1 Source 1's, 2 and 3 Source 2's, 4 Source 3's."""
    return [{"do": "drop", "paths": [str(s) for s in sources]}, {"do": "find"}, {"do": "double-click", "rows": [[0]]},
            *[{"do": "setup-add", "source": source, "id": track} for source, track in (("Source 1", 1), ("Source 1", 2), ("Source 2", 1), ("Source 2", 2),
                                                                                       ("Source 3", 0))]]


def menu(source: str, text: str) -> dict:
    return {"do": "setup-source-menu", "source": source, "text": text}


def put(name: str, value) -> dict:
    return {"do": "source-set", "name": name, "value": value}


def menus(state: dict) -> list:
    return [s["menu"] for s in state["setup"]["sources"]]


def test_the_window_lists_the_sources_audio_tracks(sources, tmp_path):
    start, first, second, third = window(tmp_path, [
        *opened(sources), dict(STATE), menu("Source 1", CONFIGURE), dict(STATE), {"do": "snapshot", "of": "source", "file": str(tmp_path / "s1.png")},
        dict(CANCEL), menu("Source 2", CONFIGURE), dict(STATE), {"do": "snapshot", "of": "source", "file": str(tmp_path / "s2.png")}, dict(CANCEL),
        menu("Source 3", CONFIGURE), dict(STATE), dict(CANCEL)])
    assert start["source_settings"] is None and menus(start) == [[CONFIGURE]] * 3
    listed = vsg(tmp_path / "vsg.toml", "setup", *[str(s) for s in sources]).one("setup")["tracks"]
    audio = [[t["description"] for t in source["tracks"] if t["type"] == "audio"] for source in listed]
    assert [len(a) for a in audio] == [2, 2, 1]
    for state, n in ((first, 0), (second, 1), (third, 2)):
        shown = state["source_settings"]
        assert shown["title"] == f"Source {n + 1} Correlation Settings"
        assert shown["tracks"] == ["Auto (Language Fallback)", *[f"Track {i}: {description}" for i, description in enumerate(audio[n])]]
        assert shown["track"] is None and shown["track_shown"] == "Auto (Language Fallback)"
    # source separation is another source's than Source 1
    assert first["source_settings"]["separation"] is None and second["source_settings"]["separation"] is False
    assert (tmp_path / "s1.png").stat().st_size > 2000 and (tmp_path / "s2.png").stat().st_size > 2000


def test_ok_keeps_the_settings_for_the_source_and_its_rows_say_so(sources, tmp_path):
    gui, cli = tmp_path / "gui", tmp_path / "cli"
    states = window(gui, [
        *opened(sources),
        menu("Source 1", CONFIGURE), put("track", 1), dict(OK), dict(STATE),                                               # 0
        menu("Source 2", CONFIGURE), put("track", 1), put("separation", True), dict(OK), dict(STATE),                      # 1
        menu("Source 2", MODIFIED), dict(STATE), put("track", 0), put("separation", False), dict(CANCEL), dict(STATE),     # 2, 3: cancelled
        menu("Source 3", CONFIGURE), put("separation", True), dict(OK), dict(STATE),                                       # 4
        menu("Source 3", MODIFIED), {"do": "source-reset"}, dict(STATE), dict(OK), dict(STATE),                            # 5, 6: Reset, OK
        menu("Source 1", CLEAR), dict(STATE),                                                                              # 7
        menu("Source 1", CONFIGURE), put("track", 0), dict(OK), menu("Source 2", MODIFIED), put("track", None), dict(OK), dict(STATE),  # 8
        {"do": "setup-ok"}, dict(STATE),
    ])
    rows = lambda state: [(r["badges"], r["options"]) for r in state["setup"]["rows"]]  # noqa: E731
    plain = ("", "")
    assert states[0]["setup"]["info"] == "Correlation settings configured for Source 1." and menus(states[0]) == [[MODIFIED, CLEAR], [CONFIGURE], [CONFIGURE]]
    assert rows(states[0]) == [plain] * 5  # (Source 1's rows have no mark: its track is the reference for all)
    assert states[1]["setup"]["info"] == "Correlation settings configured for Source 2."
    marked = ("🎯 Correlation Settings", "└ ⚙ 🎯 Using Track 1, Source Separation")
    assert rows(states[1]) == [plain, plain, marked, marked, plain]
    again = states[2]["source_settings"]
    assert (again["track"], again["separation"], again["track_shown"].startswith("Track 1: ")) == (1, True, True)
    assert rows(states[3]) == rows(states[1]) and menus(states[3])[1] == [MODIFIED, CLEAR]
    assert rows(states[4])[4] == ("🎯 Correlation Settings", "└ ⚙ 🎯 Source Separation")
    assert (states[5]["source_settings"]["track"], states[5]["source_settings"]["separation"]) == (None, False)
    assert rows(states[6])[4] == plain and menus(states[6])[2] == [CONFIGURE]
    assert states[7]["setup"]["info"] == "Correlation settings cleared for Source 1." and menus(states[7])[0] == [CONFIGURE]
    separated = ("🎯 Correlation Settings", "└ ⚙ 🎯 Source Separation")
    assert rows(states[8]) == [plain, plain, separated, separated, plain] and menus(states[8])[0] == [MODIFIED, CLEAR]
    assert states[9]["setup"] is None and states[9]["tree"][0]["cells"][1] == "Configured"

    # the same from the command line: the same layout, with the settings in it
    cli.mkdir()
    steps = [{"add": [source, track]} for source, track in (("Source 1", 1), ("Source 1", 2), ("Source 2", 1), ("Source 2", 2), ("Source 3", 0))] + [
        {"source-settings": {"source": "Source 1", "correlation_ref_track": 1}},
        {"source-settings": {"source": "Source 2", "correlation_source_track": 1, "use_source_separation": True}},
        {"source-settings": {"source": "Source 3", "use_source_separation": True}}, {"source-settings": {"source": "Source 3", "reset": True}},
        {"clear-source-settings": "Source 1"}, {"source-settings": {"source": "Source 1", "correlation_ref_track": 0}},
        {"source-settings": {"source": "Source 2", "correlation_source_track": None}}]
    (cli / "steps.json").write_text(json.dumps({"steps": steps}), encoding="utf-8")
    done = vsg(cli / "vsg.toml", "--set", f"paths.temp_root={cli / 'temp'}", "--steps", str(cli / "steps.json"), "setup", *[str(s) for s in sources])
    assert done.status == "ok", done.events
    file = Path(done.one("layout")["file"])
    held = lambda path: {k: v for k, v in json.loads(path.read_text(encoding="utf-8")).items() if k != "saved_timestamp"}  # noqa: E731
    assert held(gui / "temp" / "job_layouts" / file.name) == held(file)
    assert held(file)["source_settings"] == {"Source 1": {"correlation_ref_track": 0},
                                             "Source 2": {"correlation_source_track": None, "use_source_separation": True}}
    # what a source cannot have ends the command, by its own message
    for step in ({"source-settings": {"source": "Source 3", "correlation_source_track": 1}}, {"source-settings": {"source": "Source 1", "use_source_separation": True}},
                 {"clear-source-settings": "Source 3"}):
        (cli / "steps.json").write_text(json.dumps({"steps": [{"add": ["Source 1", 1]}, step]}), encoding="utf-8")
        refused = vsg(cli / "vsg.toml", "--set", f"paths.temp_root={cli / 'temp'}", "--steps", str(cli / "steps.json"), "setup", *[str(s) for s in sources])
        assert refused.status == "failed" and len(refused.log(587)) == 1 and refused.log(587)[0]["text"].startswith("step 2: "), step
