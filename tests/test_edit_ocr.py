"""An image subtitle track (VobSub, PGS) in the style editor: it is read by OCR first, as the job will read it, and
the editor then works on that text (`vsg edit-track --ocr`, `vsg edit-row` on a row with "Perform OCR" ticked, the
set-up window's "Style Editor..." button).

The OCR model is not asked here: its saved answers for the test tracks are read instead (`--answers`, as the OCR
command's own tests do; tests/data/ocr_command.json). One test at the end asks the real model, to see "Stop" end the
reading; it is skipped where the model or the graphics card is not there.
"""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG, VSG_GUI, vsg
from test_gpu_correlate import needs_gpu
from test_gpu_ocr_model import model_folder

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import edit_media  # noqa: E402

DATA = ROOT / "tests" / "data"
CASES = {case["name"]: case for case in json.loads((DATA / "ocr_command.json").read_text(encoding="utf-8"))["cases"]}
PGS, VOB = CASES["pgs"], CASES["vobsub"]
REFUSED, FAILED = 594, 592
WIDTH, HEIGHT = 320, 240


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    """plain.mkv (pictures), and img.mkv: the same pictures with a PGS track (Japanese, id 1) and a VobSub track (English, id 2); the tracks' own files; the
    model's saved answers for each."""
    folder = tmp_path_factory.mktemp("edit_ocr")
    edit_media.build(folder, FFMPEG)
    for case in (PGS, VOB):
        for file in (DATA / "image_subs").glob(Path(case["track"]).stem + ".*"):
            shutil.copy(file, folder / file.name)
        (folder / f"{case['name']}.json").write_text(json.dumps({"answers": case["answers"]}), encoding="utf-8")
    made = subprocess.run(["mkvmerge", "-q", "-o", str(folder / "img.mkv"), "-A", "-S", "-M", "-B", "-T", "--no-chapters", str(folder / "plain.mkv"),
                           "--language", "0:jpn", str(folder / PGS["track"]), "--language", "0:eng", str(folder / VOB["track"])], capture_output=True, text=True)
    assert made.returncode in (0, 1), made.stdout
    return folder


def sets(work: Path) -> list[str]:
    """The settings of a run: its own work folder, the OCR rules of the reference, no spell checker (it is the machine's)."""
    if not (work / "ocr").exists():
        work.mkdir(parents=True, exist_ok=True)
        shutil.copytree(DATA / "ocr_fixups" / "rules", work / "ocr")
    return ["--set", f"paths.temp_root={work / 'temp'}", "--set", f"paths.output_folder={work / 'out'}", "--set", f"ocr.config_dir={work / 'ocr'}",
            "--set", "ocr.spell_checker=false", "--set", f"fonts.directory={DATA / 'fonts' / 'find'}"]


def write(path: Path, steps: list) -> Path:
    path.write_text(json.dumps({"steps": steps}), encoding="utf-8")
    return path


def by_ocr(media: Path, work: Path, case: dict) -> str:
    """The track as the OCR command writes it (what the job will have of it)."""
    out = work / f"{case['name']}.ass"
    (work / "ocr_logs").mkdir(parents=True, exist_ok=True)
    done = subprocess.run([str(VSG), "--json", "--config", str(work / "vsg.toml"), *sets(work), "--lang", case["lang"], "--logs-folder", str(work / "ocr_logs"),
                           "--answers", str(media / f"{case['name']}.json"), "ocr", str(media / case["track"]), str(out)], capture_output=True, text=True, timeout=300)
    assert done.returncode == 0, done.stdout[-2000:]
    return out.read_bytes().decode("utf-8")


@pytest.mark.parametrize("case", [PGS, VOB], ids=["pgs", "vobsub"])
def test_the_editor_gets_the_track_the_ocr_command_makes(media, config, tmp_path, case):
    beside = sorted(path.name for path in media.iterdir())
    # (the report and the debug folder are for a job: the editor's reading writes neither, whatever the settings say)
    run = vsg(config, *sets(tmp_path), "--set", "ocr.generate_report=true", "--set", "ocr.debug_output=true", "--ocr", "--lang", case["lang"],
              "--answers", str(media / f"{case['name']}.json"), "edit-track", str(media / case["track"]))
    assert run.status == "ok", run.events[-3:]
    event = run.one("edit_track")
    assert event["ocr"] is True and event["converted"] is False and event["edit_file"].endswith(".ocr.ass") and str(tmp_path) in event["edit_file"]
    # (the editor's script starts with a byte order mark, as the Python editor's file does; the OCR command's file has none)
    assert event["script"].removeprefix("\ufeff") == by_ocr(media, tmp_path, case).removeprefix("\ufeff")
    assert event["script"].removeprefix("\ufeff") == case["expected"]["ass"].removeprefix("\ufeff")  # ... which is the Python app's for these answers
    assert len(event["lines"]) == case["expected"]["events"] and [s["name"] for s in event["styles"]][0] == "Default"
    assert sorted(path.name for path in media.iterdir()) == beside  # nothing is written beside the track
    written = [path.name for path in tmp_path.rglob("*") if path.is_file() and "ocr_logs" not in path.parts and (tmp_path / "ocr") not in path.parents
               and path.suffix not in (".toml", ".log", ".ass")]
    assert written == [] and not [path for path in tmp_path.rglob("*") if path.is_dir() and "debug" in path.name.lower()]
    # the editor's steps work on it as on any track
    steps = [{"style": ["Default", {"fontsize": 30}]}, {"strip-tags": list(range(len(event["lines"])))}]
    edited = vsg(config, *sets(tmp_path), "--ocr", "--answers", str(media / f"{case['name']}.json"), "--steps", str(write(tmp_path / "steps.json", steps)),
                 "edit-track", str(media / case["track"])).one("edit_track")
    assert edited["style_patch"] == {"Default": {"fontsize": 30.0}} and "\\pos(" not in "".join(line["text"] for line in edited["lines"])
    # without --ocr an image track is no subtitle file the editor reads
    assert vsg(config, *sets(tmp_path), "edit-track", str(media / case["track"])).log(FAILED)


def test_a_row_with_ocr_ticked_is_read_in_the_tracks_language_once_for_a_visit(media, config, tmp_path):
    sources = [str(media / "plain.mkv"), str(media / "img.mkv")]
    answers = ["--answers", str(media / "pgs.json")]
    made = vsg(config, *sets(tmp_path), "--steps", str(write(tmp_path / "setup.json", [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}])),
               "setup", *sources)
    assert made.status == "ok", made.events[-3:]
    # "Perform OCR" not ticked: the Python window's words
    refused = vsg(config, *sets(tmp_path), "--row", "1", *answers, "edit-row", *sources)
    assert refused.status == "failed" and not refused.of("edit_track")
    assert refused.log(REFUSED)[0]["text"].startswith("This is an image-based subtitle (VobSub/PGS) which cannot be edited directly.")
    ticked = vsg(config, *sets(tmp_path), "--steps", str(write(tmp_path / "tick.json", [{"options": [1, {"perform_ocr": True}]}, {"options": [2, {"perform_ocr": True}]}])),
                 "setup", *sources)
    assert ticked.status == "ok", ticked.events[-3:]
    folder = tmp_path / "visit"
    first = vsg(config, *sets(tmp_path), "--row", "1", "--folder", str(folder), *answers, "edit-row", *sources)
    assert first.status == "ok", first.events[-3:]
    event = first.one("edit_track")
    said = [e["text"] for e in first.of("log")]
    assert "[OCR] Language: jpn, Mode: Unified (SubtitleData)" in said  # the track's language, as the job reads it
    assert event["ocr"] is True and event["script"].removeprefix("\ufeff") == by_ocr(media, tmp_path, {**PGS, "lang": "jpn"}).removeprefix("\ufeff")
    assert [line["text"] for line in event["lines"]][0] == "Hello there." and first.of("progress")
    # the same visit again: the text is there, the model (which this machine is told it does not have) is not asked
    nowhere = ["--set", f"ocr.model_dir={tmp_path / 'no model'}"]
    again = vsg(config, *sets(tmp_path), *nowhere, "--row", "1", "--folder", str(folder), "edit-row", *sources)
    assert again.status == "ok" and again.one("edit_track")["script"] == event["script"]
    assert "[Style Editor] Using existing OCR preview" in [e["text"] for e in again.of("log")] and not again.of("progress")
    # another visit without the model: the reading fails, and says so
    lost = vsg(config, *sets(tmp_path), *nowhere, "--row", "1", "--folder", str(tmp_path / "other"), "edit-row", *sources)
    assert lost.status == "failed" and lost.log(FAILED)[0]["text"].startswith("Preview OCR failed to process the subtitle.") and not lost.of("edit_track")
    # the editor's result is the row's like any other track's, and it opens with it again
    steps = [{"style": ["Default", {"fontsize": 30}]}, {"line-style": [0, "Top"]}]
    saved = vsg(config, *sets(tmp_path), "--row", "1", "--folder", str(folder), "--steps", str(write(tmp_path / "steps.json", steps)), "edit-row", *sources)
    row = saved.one("layout")["layout"]["enhanced_layout"][1]
    assert saved.one("edit_track")["saved"] is True and row["style_patch"] == {"Default": {"fontsize": 30.0}} and row["script_edits"] == {"line_styles": {"0": "Top"}}
    assert vsg(config, *sets(tmp_path), "--row", "1", "--folder", str(folder), "edit-row", *sources).one("edit_track")["script"] == saved.one("edit_track")["script"]
    # the DVD track of the same file
    dvd = vsg(config, *sets(tmp_path), "--row", "2", "--folder", str(folder), "--answers", str(media / "vobsub.json"), "edit-row", *sources)
    assert dvd.status == "ok", dvd.events[-3:]
    assert "[OCR] Language: eng, Mode: Unified (SubtitleData)" in [e["text"] for e in dvd.of("log")]
    assert dvd.one("edit_track")["script"].removeprefix("\ufeff") == by_ocr(media, tmp_path, VOB).removeprefix("\ufeff")


# ---------------------------------------------------------------- the window

def window(work: Path, steps: list[dict], *more: str) -> list[dict]:
    states = 0
    for step in steps:
        if step["do"] == "state":
            step["file"] = str(work / f"state{states}.json")
            states += 1
    extra = sets(work)
    script = work / "steps_gui.json"
    script.write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), *extra, *more, "--test-script", str(script)], capture_output=True, text=True, timeout=900,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8")) for i in range(states)]


def opened(media: Path) -> list[dict]:
    return [{"do": "drop", "paths": [str(media / "plain.mkv"), str(media / "img.mkv")]}, {"do": "find"}, {"do": "double-click", "rows": [[0]]},
            {"do": "setup-add", "source": "Source 1", "id": 0}, {"do": "setup-add", "source": "Source 2", "id": 1}]


TICK = [{"do": "setup-settings", "row": 1}, {"do": "track-set", "name": "ocr", "value": True}, {"do": "track-ok"}]
STATE = {"do": "state"}


def pixels(picture: Path) -> bytes:
    done = subprocess.run([str(FFMPEG), "-v", "error", "-i", str(picture), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True)
    assert len(done.stdout) == WIDTH * HEIGHT * 3
    return done.stdout


def test_the_window_reads_an_image_track_before_the_editor_opens(media, tmp_path):
    work = tmp_path / "w"
    refused, editing, done = window(work, [
        *opened(media), {"do": "setup-style", "row": 1}, dict(STATE),
        *TICK, {"do": "ocr-answers", "file": str(media / "pgs.json")}, {"do": "setup-style", "row": 1}, {"do": "editor-seek", "frame": 30}, dict(STATE),
        {"do": "editor-picture", "file": str(tmp_path / "shown.png")}, {"do": "editor-set", "key": "fontsize", "value": 30}, {"do": "editor-ok"}, dict(STATE),
        {"do": "setup-ok"}])
    # not ticked: the set-up window says why the editor does not open
    assert refused["style_editor"] is None and refused["setup"]["info"].startswith("This is an image-based subtitle (VobSub/PGS) which cannot be edited directly.")
    assert "enable 'Perform OCR' in Track Settings first" in refused["setup"]["info"] and refused["setup"]["stop"] is False
    # ticked: the editor opens on the text OCR read, which is what the command gives
    config = tmp_path / "c" / "vsg.toml"
    event = vsg(config, *sets(tmp_path / "c"), "--ocr", "--lang", "jpn", "--answers", str(media / "pgs.json"), "edit-track", str(media / PGS["track"])).one("edit_track")
    editor = editing["style_editor"]
    assert editor is not None and editor["lines"] == len(event["lines"]) == 6 and editor["styles"] == [s["name"] for s in event["styles"]]
    assert [r["text"] for r in editor["rows"]] == [line["text"] for line in event["lines"]] and editor["rows"][0]["text"] == "Hello there."
    assert editing["setup"]["info"] == "" and editing["setup"]["stop"] is False and editing["setup"]["ok"] is True
    script = tmp_path / "c" / "script.ass"
    script.write_bytes(event["script"].encode("utf-8"))
    drawn = vsg(config, *sets(tmp_path / "c"), "--frame", "30", "sub-frame", str(media / "img.mkv"), str(script), str(tmp_path / "cli.png"))
    assert drawn.status == "ok" and pixels(tmp_path / "shown.png") == pixels(tmp_path / "cli.png")
    assert pixels(tmp_path / "shown.png") != pixels_of_frame(media, tmp_path)  # (the text is on the picture)
    # OK: the style change is the row's
    assert done["style_editor"] is None and "Styled" in done["setup"]["rows"][1]["badges"]
    saved = vsg(work / "vsg.toml", *sets(work), "layout", str(media / "plain.mkv"), str(media / "img.mkv")).one("layout")["layout"]["enhanced_layout"][1]
    assert saved["perform_ocr"] is True and saved["style_patch"] == {"Default": {"fontsize": 30.0}}


def pixels_of_frame(media: Path, work: Path) -> bytes:
    """Frame 30 of the video with no subtitle on it."""
    out = work / "bare.png"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(media / "img.mkv"), "-vf", "select=eq(n\\,30)", "-frames:v", "1", str(out)], check=True)
    return pixels(out)


MODEL = model_folder()


@needs_gpu
@pytest.mark.skipif(MODEL is None, reason="the OCR model's files are not on this machine")
def test_stop_ends_the_reading_and_the_set_up_stays_as_it_was(media, tmp_path):
    """The real model: it takes seconds to load, and "Stop" is pressed a fifth of a second after the button."""
    work = tmp_path / "w"
    stopped, = window(work, [*opened(media), *TICK, {"do": "setup-style", "row": 1, "stop_after_ms": 200}, dict(STATE), {"do": "setup-cancel"}],
                      "--set", f"ocr.model_dir={MODEL}")
    assert stopped["style_editor"] is None and stopped["setup"]["info"] == "Stopped."
    assert stopped["setup"]["stop"] is False and stopped["setup"]["ok"] is True
