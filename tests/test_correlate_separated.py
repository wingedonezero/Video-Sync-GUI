"""`vsg correlate --separate`: both tracks through source separation before
they are correlated (src/engine/engine.cpp, src/analysis/separation.cpp).

The model is the small made-up one of tests/data/separation_tiny (the
separation itself is compared with the Python app in test_gpu_separate.py,
and whole runs on real files outside the suite). The audio is made here, as
in test_correlate.py: noise, and the same noise 100 ms later.

Tests that reach the GPU are skipped without one; finding the model in its
folder needs none."""

import shutil
import sys

import pytest

from helpers import ROOT, vsg
from test_correlate import FAST, RATE, write_wav
from test_gpu_correlate import needs_gpu

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

MODELS = ROOT / "tests" / "data" / "separation_tiny"
WEIGHTS = "5e9a7a10-d142e61c.th"
MODEL_MISSING, MODEL_INVALID, MODEL_UNSUPPORTED, FAILED, TIMED_OUT = 730, 731, 732, 733, 734  # src/base/msg.h


def tiny(folder=MODELS, mode="vocals") -> tuple[str, ...]:
    return ("--set", f"analysis.source_separation_model_dir={folder}", "--set", "analysis.source_separation_model=tiny.yaml",
            "--set", f"analysis.source_separation_mode={mode}")


@pytest.fixture(scope="module")
def pair(tmp_path_factory):
    folder = tmp_path_factory.mktemp("separated")
    base = gpu_signals.noise("correlate", 10 * RATE)
    write_wav(folder / "first.wav", base)
    write_wav(folder / "later.wav", gpu_signals.shifted(base, 4800))
    write_wav(folder / "silent.wav", [0] * (10 * RATE))
    write_wav(folder / "flat.wav", [1000] * (10 * RATE))
    return folder


def texts(run) -> list[str]:
    return [e["text"] for e in run.of("log")]


def in_order(lines: list[str], wanted: list[str]) -> bool:
    at = 0
    for line in wanted:
        if line not in lines[at:]:
            return False
        at = lines.index(line, at) + 1
    return True


@needs_gpu
@pytest.mark.parametrize("mode", ["vocals", "instrumental"])
def test_a_pair_is_separated_and_then_correlated(config, pair, mode):
    run = vsg(config, *FAST, *tiny(mode=mode), "--separate", "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    assert run.code == 0 and run.status == "ok", run.events[-3:]
    found = run.one("correlation")
    assert found["separation"] == {"mode": mode, "model": "tiny.yaml", "applied": True}
    # the method and the delay mode the settings give for separated pairs
    assert [m["name"] for m in found["methods"]] == ["Phase Correlation (GCC-PHAT)"] and found["delay_mode"] == "Mode (Clustered)"
    # the model treats a sound the same wherever it is, near enough: what is 100 ms later is still 100 ms later
    assert found["delay"]["rounded_ms"] == -100 and found["delay"]["method"] == "mode (clustered)"
    assert found["ref"]["samples"] == 480000 and found["tgt"]["samples"] == 480000
    assert in_order(texts(run), [
        f"[SOURCE SEPARATION] Mode: {mode}", "[SOURCE SEPARATION] Model: tiny.yaml",
        "[SOURCE SEPARATION] Applying to Source 1 vs Source 2 comparison",
        "[SOURCE SEPARATION] Processing reference audio (Source 1)...", f"[SOURCE SEPARATION] Model directory: {MODELS}",
        "[SOURCE SEPARATION] Separation complete. Output length: 480000 samples",
        "[SOURCE SEPARATION] Processing target audio (Source 2)...", f"[SOURCE SEPARATION] Model directory: {MODELS}",
        "[SOURCE SEPARATION] Separation complete. Output length: 480000 samples",
        "[SOURCE SEPARATION] Both sources processed successfully", "Applying Dialogue Band-Pass filter...",
        "[Dense Correlation] Phase Correlation (GCC-PHAT)"])
    assert any(e["event"] == "progress" and e["task"] == "separate" for e in run.events)
    assert not [e for e in run.of("log") if 730 <= e["code"] < 740]


SCC = ("--set", "analysis.correlation_method=Standard Correlation (SCC)",
       "--set", "analysis.correlation_method_source_separated=Standard Correlation (SCC)", "--set", "analysis.filtering_method=None")


@needs_gpu
def test_separated_audio_is_not_the_audio_as_it_was(config, pair):
    """The correlation runs on what the model gave: the shift is still found,
    but two answers of the model are less alike than the two tracks were."""
    files = ("correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    plain = vsg(config, *FAST, *SCC, *files).one("correlation")
    separated = vsg(config, *FAST, *SCC, *tiny(), "--separate", *files).one("correlation")
    assert plain["separation"] is None and separated["separation"]["applied"] is True
    assert all(w[1] == -100 for c in (plain, separated) for w in c["methods"][0]["windows"])
    assert max(w[3] for w in separated["methods"][0]["windows"]) < min(w[3] for w in plain["methods"][0]["windows"])
    # the same pair separated twice gives the same numbers
    again = vsg(config, *FAST, *SCC, *tiny(), "--separate", *files).one("correlation")
    assert again["methods"] == separated["methods"] and again["delay"] == separated["delay"]


@needs_gpu
def test_the_settings_for_separated_pairs(config, pair):
    run = vsg(config, *FAST, *tiny(), "--set", "analysis.correlation_method_source_separated=GCC-SCOT",
              "--set", "analysis.delay_selection_mode_source_separated=Average", "--set", "analysis.delay_selection_mode=First Stable",
              "--set", "analysis.correlation_method=Onset Detection", "--role", "Source 3", "--separate", "correlate",
              str(pair / "first.wav"), str(pair / "later.wav"))
    found = run.one("correlation")
    assert [m["name"] for m in found["methods"]] == ["GCC-SCOT"]
    assert found["delay_mode"] == "Average" and found["delay"]["method"] == "average" and found["delay"]["rounded_ms"] == -100
    assert "[SOURCE SEPARATION] Applying to Source 1 vs Source 3 comparison" in texts(run)
    assert "[SOURCE SEPARATION] Processing target audio (Source 3)..." in texts(run)
    assert any(t.startswith("Source 3 delay determined: -100ms") for t in texts(run))


@needs_gpu
def test_nothing_is_separated_unless_both_the_pair_and_the_settings_ask(config, pair):
    files = (str(pair / "first.wav"), str(pair / "later.wav"))
    for arguments in ((*tiny(mode="none"), "--separate"), tiny(), ()):
        run = vsg(config, *FAST, *arguments, "correlate", *files)
        found = run.one("correlation")
        assert found["separation"] is None and found["delay_mode"] == "Mode (Most Common)" and found["delay"]["rounded_ms"] == -100
        assert not any("SOURCE SEPARATION" in t for t in texts(run))
        assert not any(e["event"] == "progress" and e["task"] == "separate" for e in run.events)


@needs_gpu
def test_a_track_that_cannot_be_separated_leaves_both_as_they_were(config, pair):
    """As the Python app: the pair is then correlated unseparated, still with
    the method and the delay mode for separated pairs."""
    run = vsg(config, *FAST, *tiny(), "--separate", "correlate", str(pair / "first.wav"), str(pair / "silent.wav"))
    found = run.one("correlation")
    assert found["separation"] == {"mode": "vocals", "model": "tiny.yaml", "applied": False}
    assert found["delay_mode"] == "Mode (Clustered)" and found["silent_windows"] == 17 and found["delay"] is None
    (warning,) = run.log(FAILED)
    assert warning["level"] == "warning" and warning["text"] == "window 1 of 1 is silent: there is nothing to separate"
    assert in_order(texts(run), ["[SOURCE SEPARATION] Separation complete. Output length: 480000 samples",
                                 "[SOURCE SEPARATION] Processing target audio (Source 2)...", warning["text"],
                                 "[SOURCE SEPARATION] Target separation failed, using original audio for both"])
    assert "[SOURCE SEPARATION] Both sources processed successfully" not in texts(run)
    # the other way round it is the first track that fails, and the second is not tried
    run = vsg(config, *FAST, *tiny(), "--separate", "correlate", str(pair / "silent.wav"), str(pair / "later.wav"))
    assert run.one("correlation")["separation"]["applied"] is False and len(run.log(FAILED)) == 1
    assert "[SOURCE SEPARATION] Reference separation failed, using original audio for both" in texts(run)
    assert not any("Processing target audio" in t for t in texts(run))


@needs_gpu
def test_both_tracks_or_neither(config, pair):
    """When the second track cannot be separated, the first, which was, is
    not used either: the correlation is that of the two tracks as they are."""
    files = ("correlate", str(pair / "first.wav"), str(pair / "flat.wav"))
    plain = vsg(config, *FAST, *SCC, *files).one("correlation")
    run = vsg(config, *FAST, *SCC, *tiny(), "--separate", *files)
    found = run.one("correlation")
    assert found["separation"]["applied"] is False
    assert run.log(FAILED)[0]["text"] == "window 1 of 1 holds no sound, only one level"
    assert "[SOURCE SEPARATION] Target separation failed, using original audio for both" in texts(run)
    assert found["methods"] == plain["methods"] and found["silent_windows"] == plain["silent_windows"]
    # (and a first track that was separated would not give these numbers)
    separated = vsg(config, *FAST, *SCC, *tiny(), "--separate", "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    unseparated = vsg(config, *FAST, *SCC, "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    assert separated.one("correlation")["methods"] != unseparated.one("correlation")["methods"]


@needs_gpu
def test_a_long_track_is_done_in_windows(config, tmp_path):
    """Five minutes and twenty seconds: two windows of five minutes at most, each with its context."""
    seconds = 320
    base = gpu_signals.noise("long", seconds * RATE)
    write_wav(tmp_path / "first.wav", base)
    write_wav(tmp_path / "later.wav", gpu_signals.shifted(base, 4800))
    run = vsg(config, "-v", *tiny(), "--separate", "correlate", str(tmp_path / "first.wav"), str(tmp_path / "later.wav"))
    found = run.one("correlation")
    assert found["separation"]["applied"] is True and found["delay"]["rounded_ms"] == -100
    lines = texts(run)
    assert lines.count("[SOURCE SEPARATION] In 2 windows of 300 s, each with 15 s of the audio around it") == 2
    # the time limit counts five-minute pieces: two of them here, at the 900 s the setting starts with
    assert lines.count("[SOURCE SEPARATION] 2 windows; timeout scaled to 1800s") == 2
    assert lines.count(f"[SOURCE SEPARATION] Separation complete. Output length: {seconds * RATE} samples") == 2


@needs_gpu
def test_the_time_limit(config, pair):
    """One second is less than the worker needs to start: it is stopped, and the pair goes on unseparated."""
    run = vsg(config, *FAST, *tiny(), "--set", "analysis.source_separation_timeout=1", "--separate", "correlate",
              str(pair / "first.wav"), str(pair / "later.wav"))
    found = run.one("correlation")
    assert found["separation"]["applied"] is False and found["delay"]["rounded_ms"] == -100
    (warning,) = run.log(TIMED_OUT)
    assert warning["text"] == "the separation was stopped after 1 s (analysis.source_separation_timeout)"
    assert "[SOURCE SEPARATION] Reference separation failed, using original audio for both" in texts(run)
    # 0 is two hours
    run = vsg(config, *FAST, *tiny(), "--set", "analysis.source_separation_timeout=0", "--separate", "correlate",
              str(pair / "first.wav"), str(pair / "later.wav"))
    assert run.one("correlation")["separation"]["applied"] is True
    assert texts(run).count("[SOURCE SEPARATION] Using maximum timeout of 2 hours") == 2


def model_folder(tmp_path, yaml: str | None = "models: ['5e9a7a10']\n", weights: str | None = WEIGHTS):
    folder = tmp_path / "models"
    folder.mkdir()
    if yaml is not None:
        (folder / "tiny.yaml").write_text(yaml, encoding="utf-8")
    if weights is not None:
        shutil.copy(MODELS / WEIGHTS, folder / weights)
    return folder


@needs_gpu
@pytest.mark.parametrize("yaml", ["models: ['5e9a7a10']\n", 'models: ["5e9a7a10"]  # the one model\n', "models: [5e9a7a10]\r\n",
                                  "# a list\nmodels:\n  - 5e9a7a10\n", "models:\n- '5e9a7a10'\nsomething: else\n"])
def test_the_model_list_is_read(config, pair, tmp_path, yaml):
    folder = model_folder(tmp_path, yaml)
    run = vsg(config, *FAST, *tiny(folder), "--separate", "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    assert run.one("correlation")["separation"]["applied"] is True, texts(run)[-8:]


@pytest.mark.parametrize("yaml, weights, code, words", [
    (None, WEIGHTS, MODEL_MISSING, "the separation model tiny.yaml is not in "),
    ("models: ['5e9a7a10']\n", None, MODEL_MISSING, "the weights of the separation model tiny.yaml (5e9a7a10-<checksum>.th) are not in "),
    ("models: ['0000aaaa']\n", WEIGHTS, MODEL_MISSING, "the weights of the separation model tiny.yaml (0000aaaa-<checksum>.th) are not in "),
    ("models: ['5e9a7a10']\n", "5e9a7a10-d142e61d.th", MODEL_INVALID, "its name says its SHA-256 starts with d142e61d, and it starts with d142e61c"),
    ("models: []\n", WEIGHTS, MODEL_INVALID, "lists no model"),
    ("models: ['5e9a7a10', '5e9a7a10']\n", WEIGHTS, MODEL_UNSUPPORTED, "tiny.yaml lists 2 models to be used together"),
    ("audio:\n  chunk_size: 352800\nmodel:\n  dim: 384\n", WEIGHTS, MODEL_UNSUPPORTED, "it is not a Demucs model list"),
])
def test_a_model_that_is_not_there_or_not_right(config, pair, tmp_path, yaml, weights, code, words):
    """Found before the worker is started; the pair is then correlated as it is."""
    folder = model_folder(tmp_path, yaml, weights)
    run = vsg(config, *FAST, *tiny(folder), "--separate", "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    (warning,) = run.log(code)
    assert warning["level"] == "warning" and words in warning["text"]
    assert "[SOURCE SEPARATION] Reference separation failed, using original audio for both" in texts(run)
    assert not any(e["event"] == "progress" and e["task"] == "separate" for e in run.events)


def test_other_kinds_of_model_and_other_folders(config, pair, tmp_path):
    folder = model_folder(tmp_path)
    (folder / "model.ckpt").write_bytes(b"not a model")
    files = ("--separate", "correlate", str(pair / "first.wav"), str(pair / "later.wav"))
    run = vsg(config, *FAST, *tiny(folder), "--set", "analysis.source_separation_model=model.ckpt", *files)
    assert "is of a kind the app cannot run yet" in run.log(MODEL_UNSUPPORTED)[0]["text"]
    # two weights files for one model
    shutil.copy(MODELS / WEIGHTS, folder / "5e9a7a10-00000000.th")
    run = vsg(config, *FAST, *tiny(folder), *files)
    assert "holds more than one weights file for the model 5e9a7a10" in run.log(MODEL_INVALID)[0]["text"]
    # no folder in the settings: .config/models/separation next to the programs
    run = vsg(config, *FAST, "--set", "analysis.source_separation_mode=vocals", *files)
    (warning,) = run.log(MODEL_MISSING)
    assert warning["text"].startswith("the separation model htdemucs.yaml is not in ") and warning["text"].endswith("/.config/models/separation")
