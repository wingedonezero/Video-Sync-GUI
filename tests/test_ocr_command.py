"""`vsg ocr` (the engine's ocr call, src/ocr/track.h) against the Python app's
run_ocr_unified, on VobSub and PGS files of tests/data/image_subs/
(tests/data/ocr_command.json, made by tests/reference/gen_ocr_command.py).

No GPU and no model: both sides read the track's file with their own parser
and are given the same answer for every subtitle in place of the model's
(the native command through --answers). Compared for every case: the track's
JSON form, the .ass file, the report and every file of the debug folder
(pictures as kind, size and pixels), each with the time of day, the seconds
taken and the work folder's path taken out; or, for a track that cannot be
read, the error.

Unknown words are compared in any order wherever they are listed (in the
track's JSON, the report, the debug folder's unknown_words.txt): the Python
app takes each line's from a set, whose order changes from run to run; the
native order is alphabetical.

The case with the machine's spell checker is compared only where its
dictionaries are the ones the reference was made with."""

import json
import re
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import VSG
from test_ocr_debug import entries, read_png
from test_ocr_tools import same_dictionaries

DATA = Path(__file__).parent / "data"
REFERENCE = json.loads((DATA / "ocr_command.json").read_text(encoding="utf-8"))
CASES = [c for c in REFERENCE["cases"]]
SAME_DICTIONARIES = same_dictionaries(REFERENCE["machine"])
SETTINGS = {"ocr_debug_output": "ocr.debug_output", "ocr_generate_report": "ocr.generate_report", "ocr_cleanup_enabled": "ocr.cleanup_enabled",
            "ocr_low_confidence_threshold": "ocr.low_confidence_threshold", "ocr_font_name": "ocr.font_name", "ocr_font_size_ratio": "ocr.font_size_ratio",
            "ocr_pgs_keep_bot_colors": "ocr.pgs_keep_bot_colors", "ocr_pgs_keep_top_colors": "ocr.pgs_keep_top_colors",
            "ocr_pgs_keep_pos_colors": "ocr.pgs_keep_pos_colors", "ocr_pgs_save_object_crops": "ocr.pgs_save_object_crops"}


def neutral(text: str, work: Path, stamp) -> str:
    text = text.replace(str(work), "WORK")
    if stamp:
        text = text.replace(stamp, "STAMP")
    text = re.sub(r'("timestamp": ")[^"]*(")', r"\1T\2", text)
    return re.sub(r'("duration_seconds": )[0-9.e+-]+', r"\g<1>0", text)


def same_words(text: str) -> str:
    """A JSON text with every list called "unknown_words" in a fixed order."""
    def walk(node):
        if isinstance(node, dict):
            return {k: (sorted((walk(x) for x in v), key=lambda x: json.dumps(x, sort_keys=True)) if k == "unknown_words" and isinstance(v, list) else walk(v))
                    for k, v in node.items()}
        return [walk(x) for x in node] if isinstance(node, list) else node
    return json.dumps(walk(json.loads(text)), ensure_ascii=False, indent=1)


def same_word_lines(text: str) -> str:
    """unknown_words.txt with the words of each "Unknown words:" line in a fixed order."""
    return "\n".join("Unknown words: " + ", ".join(sorted(line[15:].split(", "))) if line.startswith("Unknown words: ") else line for line in text.split("\n"))


def value(v) -> str:
    return ("true" if v else "false") if isinstance(v, bool) else str(v)


def run(case, work: Path):
    (work / "logs").mkdir(parents=True)
    for file in (DATA / "image_subs").glob(Path(case["track"]).stem + ".*"):
        shutil.copy(file, work / file.name)
    shutil.copytree(DATA / "ocr_fixups" / "rules", work / "ocr")
    command = [str(VSG), "--json", "--set", f"ocr.config_dir={work / 'ocr'}", "--set", f"fonts.directory={DATA / 'fonts' / 'find'}",
               "--set", f"ocr.spell_checker={value(case['machine'])}", "--lang", case["lang"], "--logs-folder", str(work / "logs"),
               "--track-json", str(work / "track.json")]
    for key, v in {**case["settings"], **case["extra"]}.items():
        command += ["--set", f"{SETTINGS[key]}={value(v)}"]
    if case["answers"] is not None:
        (work / "answers.json").write_text(json.dumps({"answers": case["answers"]}), encoding="utf-8")
        command += ["--answers", str(work / "answers.json")]
    else:  # a track that cannot be read never gets as far as the model
        (work / "answers.json").write_text('{"answers": []}', encoding="utf-8")
        command += ["--answers", str(work / "answers.json")]
    done = subprocess.run([*command, "ocr", str(work / case["track"]), str(work / "track.ass")], capture_output=True, text=True, timeout=600)
    events = [json.loads(line) for line in done.stdout.split("\n") if line.startswith("{")]
    return done, events


@pytest.mark.parametrize("case", CASES, ids=[c["name"] for c in CASES])
def test_the_command_gives_what_the_python_app_gives(case, tmp_path):
    if case["machine"] and not SAME_DICTIONARIES:
        pytest.skip("this machine's spell-check dictionaries are not the ones the reference was made with")
    done, events = run(case, tmp_path)
    expected = case["expected"]
    if "error" in expected:
        assert done.returncode == 1, done.stdout[-2000:]
        errors = [e["text"] for e in events if e.get("event") == "log" and e.get("level") == "error"]
        assert errors and neutral(errors[-1], tmp_path, None) == expected["error"]
        return
    assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-2000:]
    summary = next(e for e in events if e.get("event") == "ocr")
    assert summary["replayed"] and summary["subtitles"] == len(case["answers"]) and summary["events"] == expected["events"]

    logs = tmp_path / "logs"
    named = sorted(p.name for p in logs.iterdir())
    stamps = {n.split(mark)[1].removesuffix(".json") for n in named for mark in ("_ocr_report_", "_ocr_debug_") if mark in n}
    assert len(stamps) <= 1
    stamp = next(iter(stamps), None)
    assert (tmp_path / "track.ass").read_bytes().decode("utf-8") == expected["ass"]
    assert same_words(neutral((tmp_path / "track.json").read_text(encoding="utf-8"), tmp_path, stamp)) == same_words(expected["track_json"])

    written = {neutral(str(p.relative_to(logs)), tmp_path, stamp): p for p in sorted(logs.rglob("*")) if p.is_file()}
    assert sorted(written) == sorted(expected["logs"])
    for name, want in expected["logs"].items():
        if isinstance(want, list):
            assert read_png(written[name].read_bytes()) == want, name
            continue
        have = neutral(written[name].read_bytes().decode("utf-8"), tmp_path, stamp)
        if name.endswith("low_confidence.txt"):
            have, want = entries(have), entries(want)
        elif name.endswith(".json") and "_ocr_report_" in name:
            have, want = same_words(have), same_words(want)
        elif name.endswith("unknown_words.txt"):
            have, want = same_word_lines(have), same_word_lines(want)
        assert have == want, name


def test_the_reference_is_whole():
    assert REFERENCE["made_with"]["opencv"] == "5.1.0"
    assert len(CASES) == 28 and sum("error" in c["expected"] for c in CASES) == 6 and sum(c["machine"] for c in CASES) == 1
    good = [c for c in CASES if "error" not in c["expected"]]
    assert {Path(c["track"]).suffix for c in good} == {".idx", ".sub", ".sup"}
    # the second question, a picture nothing is read from, lines without boxes: all among the answers
    answers = [a for c in good for a in c["answers"]]
    assert any(a["text_only"] not in (None, "</s>") for a in answers) and any(a["spotting"] == "</s>" and a["text_only"] == "</s>" for a in answers)
    # the Blu-ray settings the Python app's own builder never passes on do something when they are passed
    plain, kept = (next(c for c in CASES if c["name"] == n) for n in ("pgs_two_objects", "blu_ray_settings_two_objects"))
    assert plain["expected"]["ass"] != kept["expected"]["ass"] or plain["expected"]["track_json"] != kept["expected"]["track_json"]
    assert any("pgs_crops/" in name for name in kept["expected"]["logs"]) and not any("pgs_crops/" in name for name in plain["expected"]["logs"])
    # a named font sizes positioned lines; one that is not there leaves them
    sized = next(c for c in CASES if c["name"] == "font_named")["expected"]["ass"]
    assert "\\fscx" in sized and "\\fscx" not in next(c for c in CASES if c["name"] == "font_not_there")["expected"]["ass"]
