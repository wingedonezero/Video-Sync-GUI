"""The Models window (src/gui/ModelsDialog): the models the app uses, what
of each is on the machine, and buttons that fetch and check. Opened from
the settings window's "Manage Models..." button and from the Tools menu.

The window holds no rule: its rows are the engine's answer (`vsg models`,
tests/test_models.py). Here: that it shows that answer, that its buttons
ask for the right thing, what it says while a fetch runs and when it ends,
and that Stop keeps what arrived for the next time. Every fetch is of made
files from a server the test starts on this machine.
"""

import json
import os
import subprocess

import pytest

from helpers import VSG_GUI, vsg
from test_models import LIST_LINE, PICTURES, TOKENS, VOICES, WEIGHTS, model_list, sha
from web_server import Site

STATE = {"do": "state"}
FROM_MENU = [{"do": "menu", "text": "Models…"}]
FROM_SETTINGS = [{"do": "press", "button": "settings"}, {"do": "settings-tab", "title": "Analysis"}, {"do": "press", "button": "manage-models"}]


@pytest.fixture
def site():
    site = Site()
    site.routes.update({"/ocr/model.safetensors": ("body", WEIGHTS), "/ocr/tokenizer.json": ("body", TOKENS), "/sscd/pictures.pt": ("body", PICTURES),
                        "/demucs/abcdef01-voices.th": ("body", VOICES)})
    yield site
    site.close()


class Setup:
    def __init__(self, tmp_path, site) -> None:
        self.work, self.root = tmp_path / "run", tmp_path / "kept"
        self.ocr_model, self.frames, self.separation, self.ocr = (self.root / n for n in ("ocr_model", "frames", "separation", "ocr"))
        self.list_file = tmp_path / "models.json"
        # (no address for the romaji list's dictionary: this window's tests leave that row alone)
        self.list_file.write_text(json.dumps(model_list(site, jmdict=[])), encoding="utf-8")
        self.runs = 0

    def settings(self) -> list:
        return ["--set", f"ocr.model_dir={self.ocr_model}", "--set", f"video_verified.model_dir={self.frames}",
                "--set", f"analysis.source_separation_model_dir={self.separation}", "--set", f"ocr.config_dir={self.ocr}"]

    def window(self, steps: list, opened: list = FROM_MENU) -> list:
        """Opens the Models window on the test's own list and runs the steps; the window's states asked for, in order."""
        work = self.work / str(self.runs)
        self.runs += 1
        work.mkdir(parents=True)
        steps = [{"do": "model-list", "file": str(self.list_file)}, *(dict(s) for s in [*opened, *steps])]
        states = 0
        for step in steps:
            if step["do"] == "state":
                step["file"] = str(work / f"state{states}.json")
                states += 1
        (work / "steps.json").write_text(json.dumps(steps), encoding="utf-8")
        done = subprocess.run([str(VSG_GUI), "--config", str(self.work / "vsg.toml"), *self.settings(), "--test-script", str(work / "steps.json")],
                              capture_output=True, text=True, timeout=600, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
        assert done.returncode == 0, done.stderr[-3000:]
        return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8")) for i in range(states)]

    def engine(self) -> dict:
        run = vsg(self.work / "vsg.toml", *self.settings(), "--model-list", str(self.list_file), "models")
        return {m["id"]: m for m in run.one("models")["models"]}

    def files(self) -> list:
        return sorted(p.relative_to(self.root).as_posix() for p in self.root.rglob("*") if p.is_file()) if self.root.exists() else []


@pytest.fixture
def setup(tmp_path, site) -> Setup:
    return Setup(tmp_path, site)


def said(state: dict) -> dict:
    return {r["id"]: r["cells"][1] for r in state["models"]["rows"]}


def test_the_window_shows_what_the_engine_lists(setup):
    (opened,) = setup.window([dict(STATE), {"do": "snapshot", "of": "models", "file": str(setup.work / "models.png")}])
    window = opened["models"]
    assert window["title"] == "Models" and not window["working"] and window["messages"] == [] and not window["progress_shown"]
    engine = setup.engine()
    assert [r["id"] for r in window["rows"]] == list(engine) == ["ocr", "frame-match", "separation", "romaji"]
    for row in window["rows"]:
        model = engine[row["id"]]
        assert row["cells"] == [model["title"], model["said"], model["size"], model["use"], model["folder"]]
        assert row["tip"].split("\n")[0] == f"From {model['source']}"
        assert row["tip"].split("\n")[1:] == [f"{f['name']}: {f['state']} ({f['bytes']} bytes)" for f in model["files"]]
    assert said(opened) == {"ocr": "Not downloaded", "frame-match": "Not downloaded", "separation": "Not downloaded", "romaji": "Not built"}
    assert window["buttons"] == {"download_selected": False, "download_all": True, "verify": True, "stop": False, "refresh": True}
    assert (setup.work / "models.png").stat().st_size > 5000


def test_the_settings_windows_button_opens_it_too(setup):
    opened, closed = setup.window([dict(STATE), {"do": "models-close"}, dict(STATE)], opened=FROM_SETTINGS)
    assert opened["models"]["title"] == "Models" and len(opened["models"]["rows"]) == 4 and opened["settings"] is not None
    assert closed["models"] is None and closed["settings"] is not None


def test_the_models_picked_are_fetched(setup, site):
    picked, fetched = setup.window([{"do": "models-select", "ids": ["separation", "frame-match"]}, dict(STATE), {"do": "models-download-selected"}, dict(STATE)])
    assert picked["models"]["buttons"]["download_selected"] and [r["id"] for r in picked["models"]["rows"] if r["selected"]] == ["frame-match", "separation"]
    window = fetched["models"]
    assert said(fetched) == {"ocr": "Not downloaded", "frame-match": "Installed", "separation": "Installed", "romaji": "Not built"}
    assert window["messages"] == [["information", "Download Complete", "Everything asked for is installed."]]
    assert window["doing"] == "Everything asked for is installed." and not window["working"] and not window["progress_shown"]
    assert [r["id"] for r in window["rows"] if r["selected"]] == ["frame-match", "separation"]  # the rows stay picked
    assert "abcdef01-voices.th: verified" in window["rows"][2]["tip"]
    assert setup.files() == ["frames/pictures.pt", "separation/abcdef01-voices.th", "separation/made.yaml"]
    assert sorted(path for path, _ in site.requests) == ["/demucs/abcdef01-voices.th", "/sscd/pictures.pt"]
    # the main window's log has the fetch's own lines
    assert f"Made voice model: 87.9 KB to fetch, into {setup.separation}" in fetched["log"] and "Made voice model: installed" in fetched["log"]


def test_a_file_that_is_not_the_one_named_is_said_in_a_message(setup, site):
    site.routes["/sscd/pictures.pt"] = ("body", bytes(len(PICTURES)))
    (failed,) = setup.window([{"do": "models-select", "ids": ["frame-match", "separation"]}, {"do": "models-download-selected"}, dict(STATE)])
    window = failed["models"]
    assert said(failed)["frame-match"] == "Not downloaded" and said(failed)["separation"] == "Installed"
    assert window["messages"] == [["warning", "Download Failed",
                                   f"{setup.frames / 'pictures.pt'} is not the file the list names (its SHA-256 is another): it is not kept"]]
    assert window["doing"] == "Not everything could be fetched." and window["buttons"]["download_all"]


def test_the_files_are_checked_from_the_window(setup, site):
    setup.separation.mkdir(parents=True)
    (setup.separation / "abcdef01-voices.th").write_bytes(VOICES)
    (setup.separation / "made.yaml").write_text(LIST_LINE)
    good, _refreshed = setup.window([{"do": "models-verify"}, dict(STATE), {"do": "models-refresh"}, dict(STATE)])
    assert good["models"]["messages"] == [["information", "Files Verified", "Every file is the one its list names."]]
    assert "abcdef01-voices.th: verified" in good["models"]["rows"][2]["tip"] and "model.safetensors: missing" in good["models"]["rows"][0]["tip"]
    assert "abcdef01-voices.th: present" in _refreshed["models"]["rows"][2]["tip"]  # (listed again: by its size)
    damaged = bytearray(VOICES)
    damaged[7] ^= 1
    (setup.separation / "abcdef01-voices.th").write_bytes(bytes(damaged))
    (bad,) = setup.window([dict(STATE), {"do": "models-verify"}, dict(STATE)])[1:]
    assert said(bad)["separation"] == "Damaged: abcdef01-voices.th"
    assert bad["models"]["messages"] == [["warning", "Files Damaged", f"Made voice model: Damaged: abcdef01-voices.th (in {setup.separation})"]]


def test_a_stopped_download_keeps_what_arrived_and_is_gone_on_with(setup, site):
    site.routes["/ocr/model.safetensors"] = ("slow", WEIGHTS, 40000, 0.05)
    (stopped,) = setup.window([{"do": "models-select", "ids": ["ocr"]}, {"do": "models-stop-at", "done": 0.25}, {"do": "models-download-selected"}, dict(STATE)])
    window = stopped["models"]
    assert window["doing"] == "Stopped. What arrived is kept; the download goes on from there next time."
    assert window["messages"] == [] and not window["working"] and window["buttons"]["download_all"] and not window["buttons"]["stop"]
    assert said(stopped)["ocr"] == "0 of 2 files"
    part = setup.ocr_model / "model.safetensors.part"
    have = part.stat().st_size
    assert 0 < have < len(WEIGHTS) and part.read_bytes() == WEIGHTS[:have] and setup.files() == ["ocr_model/model.safetensors.part"]
    assert "model.safetensors: partial" in window["rows"][0]["tip"]
    # the next time: the rest alone is asked for
    site.routes["/ocr/model.safetensors"] = ("body", WEIGHTS)
    site.requests.clear()
    (done,) = setup.window([{"do": "models-select", "ids": ["ocr"]}, {"do": "models-download-selected"}, dict(STATE)])
    assert said(done)["ocr"] == "Installed" and done["models"]["messages"][-1][1] == "Download Complete"
    assert [(p, h.get("Range")) for p, h in site.requests] == [("/ocr/model.safetensors", f"bytes={have}-"), ("/ocr/tokenizer.json", None)]
    assert (setup.ocr_model / "model.safetensors").read_bytes() == WEIGHTS and sha((setup.ocr_model / "tokenizer.json").read_bytes()) == sha(TOKENS)


def test_download_all_missing_fetches_every_model(setup, site):
    (done,) = setup.window([{"do": "models-download-all"}, dict(STATE)])
    assert said(done) == {"ocr": "Installed", "frame-match": "Installed", "separation": "Installed", "romaji": "Not built"}
    assert done["models"]["messages"] == [["information", "Download Complete", "Everything asked for is installed."]]
    # (this test's list names no address for the romaji list's dictionary: that row is left, and the log says why)
    assert "the romaji list is not built: the model list" in done["log"]
    assert sorted(path for path, _ in site.requests) == ["/demucs/abcdef01-voices.th", "/ocr/model.safetensors", "/ocr/tokenizer.json", "/sscd/pictures.pt"]
    assert not (setup.ocr / "JMdict_e.gz").exists()
