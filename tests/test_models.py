"""The models the app uses (src/net/models.h, `vsg models`): which files each
is made of, what of it is on the machine, every file checked, and what is
missing fetched.

Every fetch here is of made files from a server the test starts on this
machine (web_server.py), by a model list of the test's own; nothing is
fetched from outside. The app's own list is read and held to its form (the
real files it names were checked by hand against the maintainer's installed
copies: the plan says so).

What is held to: a file is the right one by its size and SHA-256 and by
nothing else; one that is not is not kept; a large file's fetch that stops
keeps what arrived and the next goes on from there; a server that cannot
send the rest alone is asked for the whole file; a model that is there is
not fetched again.
"""

import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import VSG, vsg

sys.path.insert(0, str(Path(__file__).parent / "reference"))
from romaji_samples import cache_bytes  # noqa: E402
from web_server import Site, closed_port  # noqa: E402

WEIGHTS = os.urandom(64) * 20000        # 1,280,000 bytes
TOKENS = bytes(range(256)) * 300        # 76,800 bytes
PICTURES = os.urandom(50000)
VOICES = os.urandom(90000)
LIST_LINE = "models: ['abcdef01']\n"
ROMAJI = json.loads((Path(__file__).parent / "data" / "romaji.json").read_text(encoding="utf-8"))["builds"]


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


@pytest.fixture
def site():
    site = Site()
    site.routes.update({"/ocr/model.safetensors": ("body", WEIGHTS), "/ocr/tokenizer.json": ("body", TOKENS), "/sscd/pictures.pt": ("body", PICTURES),
                        "/demucs/abcdef01-voices.th": ("body", VOICES), "/JMdict_e.gz": ("body", cache_bytes(ROMAJI[1]["cache"]))})
    yield site
    site.close()


def model_list(site, **changes) -> dict:
    """The test's own list: three models as the app's are laid out, of made files."""
    models = [
        {"id": "ocr", "title": "Made OCR model", "use": "reads", "source": "the test", "folder": "ocr_model", "files": [
            {"name": "model.safetensors", "url": site.url("/ocr/model.safetensors"), "bytes": len(WEIGHTS), "sha256": sha(WEIGHTS)},
            {"name": "tokenizer.json", "url": site.url("/ocr/tokenizer.json"), "bytes": len(TOKENS), "sha256": sha(TOKENS)}]},
        {"id": "frame-match", "title": "Made picture model", "use": "matches", "source": "the test", "folder": "frame_models", "files": [
            {"name": "pictures.pt", "url": site.url("/sscd/pictures.pt"), "bytes": len(PICTURES), "sha256": sha(PICTURES)}]},
        {"id": "separation", "title": "Made voice model", "use": "separates", "source": "the test", "folder": "separation_models", "files": [
            {"name": "abcdef01-voices.th", "url": site.url("/demucs/abcdef01-voices.th"), "bytes": len(VOICES), "sha256": sha(VOICES)},
            {"name": "made.yaml", "content": LIST_LINE, "bytes": len(LIST_LINE), "sha256": sha(LIST_LINE.encode())}]},
    ]
    return {"models": models, "jmdict": [site.url("/JMdict_e.gz")], **changes}


class Setup:
    """A set-up of the test's own: its model folders, its OCR folder, its model list."""

    def __init__(self, tmp_path: Path, config: Path, listed: dict) -> None:
        self.config, self.root = config, tmp_path / "kept"
        self.ocr_model, self.frames, self.separation, self.ocr = (self.root / n for n in ("ocr_model", "frames", "separation", "ocr"))
        self.list_file = tmp_path / "models.json"
        self.write(listed)

    def write(self, listed: dict) -> None:
        self.list_file.write_text(json.dumps(listed), encoding="utf-8")

    def run(self, *args: str):
        return vsg(self.config, "--set", f"ocr.model_dir={self.ocr_model}", "--set", f"video_verified.model_dir={self.frames}",
                   "--set", f"analysis.source_separation_model_dir={self.separation}", "--set", f"ocr.config_dir={self.ocr}",
                   "--model-list", str(self.list_file), "models", *args)

    def files(self) -> list:
        return sorted(p.relative_to(self.root).as_posix() for p in self.root.rglob("*") if p.is_file()) if self.root.exists() else []


@pytest.fixture
def setup(tmp_path, config, site) -> Setup:
    return Setup(tmp_path, config, model_list(site))


def rows(run) -> dict:
    return {m["id"]: m for m in run.one("models")["models"]}


def states(run) -> dict:
    return {i: (m["state"], m["said"]) for i, m in rows(run).items()}


def test_a_new_setup_has_no_model(setup):
    run = setup.run()
    assert run.status == "ok" and run.one("models")["action"] == "list"
    assert states(run) == {"ocr": ("missing", "Not downloaded"), "frame-match": ("missing", "Not downloaded"),
                           "separation": ("missing", "Not downloaded"), "romaji": ("missing", "Not built")}
    ocr = rows(run)["ocr"]
    assert ocr["title"] == "Made OCR model" and ocr["folder"] == str(setup.ocr_model) and ocr["bytes"] == ocr["to_fetch"] == len(WEIGHTS) + len(TOKENS)
    assert ocr["size"] == "1.3 MB" and [(f["name"], f["state"], f["have"]) for f in ocr["files"]] == [("model.safetensors", "missing", 0), ("tokenizer.json", "missing", 0)]
    assert rows(run)["romaji"]["size"] == "about 10 MB to fetch" and rows(run)["romaji"]["folder"] == str(setup.ocr)
    assert setup.files() == []  # looking makes nothing


def test_everything_is_fetched_checked_and_not_fetched_again(setup, site):
    run = setup.run("fetch")
    assert run.status == "ok"
    assert states(run) == {"ocr": ("installed", "Installed"), "frame-match": ("installed", "Installed"), "separation": ("installed", "Installed"),
                           "romaji": ("installed", "Installed (135 words)")}
    assert all(f["state"] == "verified" for m in rows(run).values() for f in m["files"])
    assert setup.files() == ["frames/pictures.pt", "ocr/JMdict_e.gz", "ocr/romaji_dictionary.txt", "ocr_model/model.safetensors",
                             "ocr_model/tokenizer.json", "separation/abcdef01-voices.th", "separation/made.yaml"]
    assert (setup.ocr_model / "model.safetensors").read_bytes() == WEIGHTS and (setup.separation / "made.yaml").read_text() == LIST_LINE
    said = [e["text"] for e in run.of("log") if e["level"] == "info"]
    assert f"Made OCR model: 1.3 MB to fetch, into {setup.ocr_model}" in said and "Made OCR model: installed" in said
    assert "Built romaji dictionary with 135 words" in said
    tasks = {e["task"] for e in run.of("progress")}
    assert {"Downloading Made OCR model: model.safetensors", "Downloading Made picture model: pictures.pt", "Downloading JMdict..."} <= tasks
    # all is there: a second fetch asks the server for nothing
    asked = len(site.requests)
    again = setup.run("fetch")
    assert again.status == "ok" and len(site.requests) == asked and states(again) == states(run) | {"ocr": ("installed", "Installed")}
    assert all(f["state"] == "present" for f in rows(again)["ocr"]["files"])  # (by their size: verify hashes)
    checked = setup.run("verify")
    assert checked.status == "ok" and all(f["state"] == "verified" for m in rows(checked).values() for f in m["files"])


def test_only_the_models_named_are_fetched(setup, site):
    run = setup.run("fetch", "separation", "frame-match")
    assert run.status == "ok"
    assert states(run) == {"ocr": ("missing", "Not downloaded"), "frame-match": ("installed", "Installed"), "separation": ("installed", "Installed"),
                           "romaji": ("missing", "Not built")}
    assert setup.files() == ["frames/pictures.pt", "separation/abcdef01-voices.th", "separation/made.yaml"]
    assert sorted(path for path, _ in site.requests) == ["/demucs/abcdef01-voices.th", "/sscd/pictures.pt"]
    built = setup.run("fetch", "romaji")
    assert built.status == "ok" and states(built)["romaji"] == ("installed", "Installed (135 words)") and states(built)["ocr"][0] == "missing"


def test_a_list_of_ones_own_without_a_dictionary_address_builds_no_romaji_list(setup, site):
    # (the JMdict project's servers are the app's own list's: a list of one's own never falls back to them)
    setup.write(model_list(site, jmdict=[]))
    run = setup.run("fetch")
    assert run.status == "ok" and states(run)["romaji"] == ("missing", "Not built") and states(run)["ocr"] == ("installed", "Installed")
    warned = run.log(864)
    assert len(warned) == 1 and warned[0]["level"] == "warning" and "names no address for the JMdict dictionary" in warned[0]["text"]
    assert not [path for path, _ in site.requests if "JMdict" in path] and "ocr/JMdict_e.gz" not in setup.files()
    named = setup.run("fetch", "romaji")
    assert named.status == "failed" and named.log(864)[0]["level"] == "error"
    no_key = {k: v for k, v in model_list(site).items() if k != "jmdict"}
    setup.write(no_key)
    assert setup.run("fetch", "romaji").status == "failed" and "ocr/JMdict_e.gz" not in setup.files()


def test_a_model_the_list_does_not_have(setup):
    run = setup.run("fetch", "ocr", "voices")
    assert run.status == "failed" and [e["text"] for e in run.log(873)] == ["there is no model voices (there are: ocr, frame-match, separation, romaji)"]
    assert not run.of("models") and setup.files() == []


def test_a_file_that_is_not_the_one_named_is_not_kept(setup, site):
    other = bytes(len(PICTURES))  # the right size, other bytes
    site.routes["/sscd/pictures.pt"] = ("body", other)
    site.routes["/ocr/tokenizer.json"] = ("body", TOKENS[:-10])  # another size
    run = setup.run("fetch")
    assert run.status == "failed"
    wrong = [e["text"] for e in run.log(874)]
    assert wrong == [f"{setup.ocr_model / 'tokenizer.json'} is not the file the list names ({len(TOKENS) - 10} bytes, not {len(TOKENS)}): it is not kept",
                     f"{setup.frames / 'pictures.pt'} is not the file the list names (its SHA-256 is another): it is not kept"]
    # the rest is fetched all the same
    assert states(run) == {"ocr": ("incomplete", "1 of 2 files"), "frame-match": ("missing", "Not downloaded"), "separation": ("installed", "Installed"),
                           "romaji": ("installed", "Installed (135 words)")}
    assert "frames/pictures.pt" not in setup.files() and "ocr_model/tokenizer.json" not in setup.files() and "ocr_model/model.safetensors" in setup.files()
    assert not [f for f in setup.files() if f.endswith(".part")]
    # the server put right: the next fetch brings what is missing, and only that
    site.routes["/sscd/pictures.pt"], site.routes["/ocr/tokenizer.json"] = ("body", PICTURES), ("body", TOKENS)
    site.requests.clear()
    again = setup.run("fetch")
    assert again.status == "ok" and states(again)["ocr"] == ("installed", "Installed") and states(again)["frame-match"] == ("installed", "Installed")
    assert sorted(path for path, _ in site.requests) == ["/ocr/tokenizer.json", "/sscd/pictures.pt"]


def test_a_fetch_that_stops_goes_on_from_where_it_was(setup, site):
    site.routes["/ocr/model.safetensors"] = ("cut", WEIGHTS, 400000)
    cut = setup.run("fetch", "ocr")
    assert cut.status == "failed" and len(cut.log(870)) == 1
    assert states(cut)["ocr"] == ("incomplete", "1 of 2 files")
    part = setup.ocr_model / "model.safetensors.part"
    assert part.read_bytes() == WEIGHTS[:400000] and not (setup.ocr_model / "model.safetensors").exists()
    weights = rows(cut)["ocr"]["files"][0]
    assert (weights["state"], weights["have"]) == ("partial", 400000) and rows(cut)["ocr"]["to_fetch"] == len(WEIGHTS) - 400000
    # the server whole again: only the rest is asked for
    site.routes["/ocr/model.safetensors"] = ("body", WEIGHTS)
    site.requests.clear()
    rest = setup.run("fetch", "ocr")
    assert rest.status == "ok" and states(rest)["ocr"] == ("installed", "Installed")
    assert [(path, headers.get("Range")) for path, headers in site.requests] == [("/ocr/model.safetensors", "bytes=400000-")]
    assert (setup.ocr_model / "model.safetensors").read_bytes() == WEIGHTS and not part.exists()
    assert f"Downloaded {setup.ocr_model / 'model.safetensors'}: {len(WEIGHTS)} bytes (400000 of them were there from an earlier fetch)" in [
        e["text"] for e in rest.of("log")]
    progress = [e["done"] for e in rest.of("progress") if e["task"] == "Downloading Made OCR model: model.safetensors"]
    assert progress[-1] == 1 and all(p == 0 or p >= 0.3 for p in progress)  # it starts where the part ended, not at nothing


def test_a_server_that_cannot_send_the_rest_is_asked_for_the_whole_file(setup, site):
    setup.ocr_model.mkdir(parents=True)
    (setup.ocr_model / "model.safetensors.part").write_bytes(WEIGHTS[:300000])
    site.routes["/ocr/model.safetensors"] = ("no_ranges", WEIGHTS)
    run = setup.run("fetch", "ocr")
    assert run.status == "ok" and states(run)["ocr"] == ("installed", "Installed")
    assert [headers.get("Range") for path, headers in site.requests if path == "/ocr/model.safetensors"] == ["bytes=300000-", None]
    assert (setup.ocr_model / "model.safetensors").read_bytes() == WEIGHTS


def test_a_part_that_is_already_the_whole_file_is_taken(setup, site):
    setup.ocr_model.mkdir(parents=True)
    (setup.ocr_model / "model.safetensors.part").write_bytes(WEIGHTS)
    run = setup.run("fetch", "ocr")
    assert run.status == "ok" and states(run)["ocr"] == ("installed", "Installed")
    assert (setup.ocr_model / "model.safetensors").read_bytes() == WEIGHTS and not (setup.ocr_model / "model.safetensors.part").exists()


def test_a_part_of_some_other_file_does_not_survive(setup, site):
    setup.ocr_model.mkdir(parents=True)
    (setup.ocr_model / "model.safetensors.part").write_bytes(bytes(300000))  # not the start of this file
    run = setup.run("fetch", "ocr")
    assert run.status == "failed" and "its SHA-256 is another" in run.log(874)[0]["text"]
    assert sorted(p.name for p in setup.ocr_model.iterdir()) == ["tokenizer.json"]  # neither the wrong file nor its part
    again = setup.run("fetch", "ocr")
    assert again.status == "ok" and (setup.ocr_model / "model.safetensors").read_bytes() == WEIGHTS


def test_verify_finds_a_damaged_file_and_fetch_puts_it_right(setup, site):
    assert setup.run("fetch", "ocr", "separation").status == "ok"
    damaged = bytearray(WEIGHTS)
    damaged[1000] ^= 1
    (setup.ocr_model / "model.safetensors").write_bytes(bytes(damaged))  # the same size
    (setup.separation / "made.yaml").write_text("models: ['other']\n")    # another size
    listed = setup.run()
    assert states(listed)["ocr"] == ("installed", "Installed") and states(listed)["separation"] == ("damaged", "Damaged: made.yaml")
    checked = setup.run("verify")
    assert checked.status == "failed" and len(checked.log(874)) == 2
    assert states(checked)["ocr"] == ("damaged", "Damaged: model.safetensors")
    assert [f["state"] for f in rows(checked)["ocr"]["files"]] == ["damaged", "verified"]
    assert [f["state"] for f in rows(checked)["separation"]["files"]] == ["verified", "wrong_size"]
    # a file of another size is replaced by a fetch; one of the right size is taken for good until it is verified
    fetched = setup.run("fetch")
    assert states(fetched)["separation"] == ("installed", "Installed") and (setup.separation / "made.yaml").read_text() == LIST_LINE
    assert (setup.ocr_model / "model.safetensors").read_bytes() == bytes(damaged)
    only = setup.run("verify", "separation")
    assert only.status == "ok" and [f["state"] for f in rows(only)["ocr"]["files"]] == ["present", "present"]


def test_no_server(setup, site):
    setup.write(model_list(site, jmdict=[f"http://127.0.0.1:{closed_port()}/JMdict_e.gz"]) | {"models": [
        {**m, "files": [{**f, "url": f"http://127.0.0.1:{closed_port()}/{f['name']}"} if "url" in f else f for f in m["files"]]}
        for m in model_list(site)["models"]]})
    run = setup.run("fetch")
    assert run.status == "failed" and len(run.log(870)) == 5 and len(run.log(864)) == 1  # every file, and the dictionary
    assert states(run)["ocr"] == ("missing", "Not downloaded") and states(run)["separation"] == ("incomplete", "1 of 2 files")
    assert setup.files() == ["separation/made.yaml"]


@pytest.mark.parametrize("change, why", [
    (lambda m: "not json", "JSON object"), (lambda m: {"models": {}}, "list \"models\""),
    (lambda m: m | {"models": [{**m["models"][0], "folder": "elsewhere"}]}, "ocr_model, frame_models, separation_models or speech_model"),
    (lambda m: m | {"models": [{**m["models"][0], "files": []}]}, "has no files"),
    (lambda m: m | {"models": [{**m["models"][1], "files": [{**m["models"][1]["files"][0], "name": "../outside.pt"}]}]}, "a path for one"),
    (lambda m: m | {"models": [{**m["models"][1], "files": [{**m["models"][1]["files"][0], "sha256": "ABC"}]}]}, "no SHA-256"),
    (lambda m: m | {"models": [{**m["models"][1], "files": [{k: v for k, v in m["models"][1]["files"][0].items() if k != "bytes"}]}]}, "no size"),
    (lambda m: m | {"models": [m["models"][0], m["models"][0]]}, "two models are named ocr"),
    (lambda m: m | {"models": [{**m["models"][2], "files": [{**m["models"][2]["files"][1], "bytes": 5}]}]}, "one of the two"),
    (lambda m: m | {"jmdict": "http://x"}, "list of addresses"),
])
def test_a_model_list_that_is_none_is_refused(setup, site, change, why):
    changed = change(model_list(site))
    setup.list_file.write_text(changed if isinstance(changed, str) else json.dumps(changed), encoding="utf-8")
    run = setup.run("fetch")
    assert run.status == "failed" and why in run.log(875)[0]["text"] and not run.of("models") and setup.files() == []


def test_a_model_list_file_that_is_not_there(setup):
    setup.list_file.unlink()
    assert "cannot be read" in setup.run().log(875)[0]["text"]


def test_the_apps_own_list(config, tmp_path):
    run = vsg(config, "--set", f"ocr.config_dir={tmp_path / 'ocr'}", "models")
    assert run.status == "ok"
    listed = rows(run)
    assert list(listed) == ["ocr", "frame-match", "separation", "speech", "romaji"]
    folders = {f["name"]: f["path"] for f in vsg(config, "folders").one("folders")["folders"]}
    assert listed["ocr"]["folder"] == folders["ocr_model"] and listed["frame-match"]["folder"] == folders["frame_models"]
    assert listed["separation"]["folder"] == folders["separation_models"] and listed["speech"]["folder"] == folders["speech_model"]
    files = {f["name"]: f for m in listed.values() for f in m["files"]}
    assert set(files) == {"model.safetensors", "tokenizer.json", "sscd_disc_mixup.torchscript.pt", "955717e8-8726e21a.th", "htdemucs.yaml",
                          "silero_vad.jit"}
    assert files["silero_vad.jit"]["bytes"] == 2272526 and "/v6.2.1/" in files["silero_vad.jit"]["url"]
    assert files["model.safetensors"]["bytes"] == 1917255968 and files["sscd_disc_mixup.torchscript.pt"]["bytes"] == 98791638
    # every file fetched comes over https; the OCR model from one fixed revision of its page
    assert all(f["url"].startswith("https://") for f in files.values() if f["url"])
    assert "/resolve/1e5216083435c7851caad5d691ef55aab81b5949/" in files["model.safetensors"]["url"]
    # a Demucs file's name ends in the first digits of its SHA-256, and the list file names the model by the name's start
    assert files["htdemucs.yaml"]["url"] == "" and files["htdemucs.yaml"]["bytes"] == 21
    assert [m["size"] for m in listed.values()] == ["1.80 GB", "94.2 MB", "80.2 MB", "2.2 MB", "about 10 MB to fetch"]
    assert all(m["state"] == "missing" for m in listed.values())


def test_the_command_in_words(setup):
    assert setup.run("fetch", "separation").status == "ok"
    out = subprocess.run([str(VSG), "--config", str(setup.config), "--set", f"analysis.source_separation_model_dir={setup.separation}",
                          "--set", f"ocr.config_dir={setup.ocr}", "--model-list", str(setup.list_file), "models", "verify"], capture_output=True, text=True, timeout=120)
    lines = out.stdout.split("\n")
    assert "the models, every file checked:" in lines and "  separation   Made voice model: Installed  (87.9 KB)" in lines
    assert f"               from the test, in {setup.separation}" in lines
    assert f"               verified   abcdef01-voices.th  ({len(VOICES)} bytes)" in lines and "  ocr          Made OCR model: Not downloaded  (1.3 MB)" in lines
    refused = subprocess.run([str(VSG), "--config", str(setup.config), "models", "download"], capture_output=True, text=True, timeout=60)
    assert refused.returncode != 0 and "models takes nothing, or verify or fetch" in refused.stderr
