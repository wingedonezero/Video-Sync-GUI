"""`vsg ocr` with the real model: the GPU worker kept running for a track
(`vsg-gpu ocr-session`), every picture put to it in turn.

Needs a GPU and the model's files (as tests/test_gpu_ocr_model.py); skipped
without them. The track is a small made one whose pictures are not text, so
what is read means nothing; what is checked is the path: the worker is
started once and answers every question, what it said is saved, and a run
from the saved answers gives the same track and report as the run that
asked the model."""

import json
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import VSG
from test_gpu_correlate import needs_gpu
from test_gpu_ocr_model import model_folder

DATA = Path(__file__).parent / "data"
MODEL = model_folder()
pytestmark = [needs_gpu, pytest.mark.skipif(MODEL is None, reason="the OCR model's files are not on this machine")]


def run(work: Path, track: str, *options) -> tuple[list, subprocess.CompletedProcess]:
    done = subprocess.run([str(VSG), "--json", "--set", f"ocr.model_dir={MODEL}", "--set", f"ocr.config_dir={work / 'ocr'}", "--set", "ocr.spell_checker=false",
                           "--set", "ocr.generate_report=false", *options, "ocr", str(work / track), str(work / "out.ass")],
                          capture_output=True, text=True, timeout=900)
    return [json.loads(line) for line in done.stdout.split("\n") if line.startswith("{")], done


@pytest.mark.parametrize("track", ["pgs_plain.sup", "pgs_kept.sup"])
def test_a_track_is_read_by_the_model_and_again_from_what_it_said(track, tmp_path):
    for file in (DATA / "image_subs").glob(Path(track).stem + ".*"):
        shutil.copy(file, tmp_path / file.name)
    (tmp_path / "ocr").mkdir()
    events, done = run(tmp_path, track, "--save-answers", str(tmp_path / "answers.json"), "--track-json", str(tmp_path / "first.json"))
    assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-2000:]
    summary = next(e for e in events if e.get("event") == "ocr")
    assert not summary["replayed"] and summary["model_load_seconds"] > 0 and summary["subtitles"] > 0
    answers = json.loads((tmp_path / "answers.json").read_text(encoding="utf-8"))["answers"]
    assert len(answers) == summary["subtitles"] and all(isinstance(a["spotting"], str) for a in answers)
    first_ass = (tmp_path / "out.ass").read_bytes()

    events, done = run(tmp_path, track, "--answers", str(tmp_path / "answers.json"), "--track-json", str(tmp_path / "second.json"))
    assert done.returncode == 0, done.stdout[-3000:]
    assert next(e for e in events if e.get("event") == "ocr")["replayed"]
    assert (tmp_path / "out.ass").read_bytes() == first_ass
    assert (tmp_path / "second.json").read_bytes() == (tmp_path / "first.json").read_bytes()


def test_the_model_missing_is_said_so(tmp_path):
    shutil.copy(DATA / "image_subs" / "pgs_plain.sup", tmp_path / "pgs_plain.sup")
    done = subprocess.run([str(VSG), "--json", "--set", f"ocr.model_dir={tmp_path}", "--set", f"ocr.config_dir={tmp_path / 'ocr'}", "ocr", str(tmp_path / "pgs_plain.sup")],
                          capture_output=True, text=True, timeout=300)
    errors = [json.loads(line) for line in done.stdout.split("\n") if line.startswith("{")]
    assert done.returncode == 1 and any(e.get("event") == "log" and e.get("code") == 862 for e in errors)  # OcrModelMissing
