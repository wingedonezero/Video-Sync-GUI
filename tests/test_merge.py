"""A whole merge (`vsg merge` to its end: src/engine/analyze.cpp, merge.cpp, audio_step.cpp) against the Python app's
own job, on the cases of tests/data/merge.json (made by tests/reference/gen_merge.py).

The files are made again here (tests/reference/job_media.py). For every case the job is set up with the case's steps
and merged. The native run must

  * log the lines the Python job logged, in the same order;
  * hand mkvmerge the same options;
  * give the same result (merged or failed, the delays, what was made FLAC and what was not);
  * leave an output file that comes apart into the same pieces: what mkvmerge lists of it (every track's properties,
    the attachments, no chapters), every track's data taken out again byte for byte, the time of every block;
  * leave nothing of its work folder, and in the output folder the output and the job's log.

What is set aside in the comparison, beyond what tests/test_job.py sets aside: the native job's own word that the
final audit is not built.

The jobs with more than one source need the GPU worker and a usable GPU and are skipped without them.
"""

import hashlib
import json
import re
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT
from test_gpu_correlate import needs_gpu
from test_job import lines_of, neutral, vsg

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import job_media  # noqa: E402

CASES = json.loads((ROOT / "tests" / "data" / "merge.json").read_text(encoding="utf-8"))["cases"]
STEP_NOT_BUILT, OUTPUT_IS_SOURCE = 567, 569


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("merge") / "media"
    job_media.build(folder, FFMPEG)
    return folder


def set_up(steps: list, sources: list[str], media: Path, work: Path, row_edits: dict | None = None) -> None:
    work.mkdir(parents=True, exist_ok=True)
    file = work / "steps.json"
    file.write_text(json.dumps({"steps": steps}).replace("{MEDIA}", str(media)), encoding="utf-8")
    code, events = vsg(work, "--steps", str(file), "setup", *sources)
    assert code == 0, events[-3:]
    if row_edits:
        # the style editor's records of a row, written into the layout's file
        saved, = (work / "temp" / "job_layouts").glob("*.json")
        held = json.loads(saved.read_text(encoding="utf-8"))
        for at, fields in row_edits.items():
            row = next(r for r in held["enhanced_layout"] if r["user_order_index"] == int(at))
            row.update(json.loads(json.dumps(fields).replace("{MEDIA}", str(media))))
        saved.write_text(json.dumps(held, ensure_ascii=False, indent=2), encoding="utf-8")


def said(events: list[dict], media: Path, folder: str | None) -> tuple[list[str], str | None]:
    """The log as compared lines, and the job's work folder (read from the lines)."""
    texts = [e["text"] for e in events if e["event"] == "log"]
    temps = {found for text in texts for found in re.findall(r"(/\S*?/orch_[^/\s']+_\d+)", text)}
    temp = temps.pop() if len(temps) == 1 else None
    lines = lines_of([neutral(text.replace(folder, "{OUT}") if folder else text, media, temp) for text in texts])
    first = lines.index("--- Analysis Phase ---") if "--- Analysis Phase ---" in lines else 0
    last = lines.index("=== Job Finished ===") if "=== Job Finished ===" in lines else len(lines)
    return lines[first:last], temp


def gpu_if_needed(case: dict):
    return pytest.param(case, id=case["name"].replace(" ", "_"), marks=[needs_gpu] if len(case["files"]) > 1 else [])


def test_the_reference_is_whole():
    assert len(CASES) == 15
    assert [c["result"]["status"] for c in CASES].count("Merged") == 14
    failed, = [c for c in CASES if c["result"]["status"] == "Failed"]
    # (mkvmerge ends with a warning for the broken AC-3 frame, and the Python job takes that for a failure)
    assert failed["result"]["error"] == "mkvmerge execution failed." and "output" not in failed
    assert any("contains 768 bytes of invalid data" in line for line in failed["log"])
    tracks = [t for c in CASES for t in c.get("output", {}).get("tracks", [])]
    assert {t["properties"]["codec_id"] for t in tracks} >= {
        "V_MPEG2", "A_PCM/INT/LIT", "A_AC3", "A_EAC3", "A_AAC", "A_MPEG/L2", "A_OPUS", "A_VORBIS", "A_TRUEHD", "A_DTS", "A_ALAC", "A_FLAC",
        "S_TEXT/ASS", "S_TEXT/SSA", "S_TEXT/UTF8", "S_HDMV/PGS", "S_VOBSUB"}
    assert any(t["properties"]["minimum_timestamp"] for t in tracks) and any(t["properties"].get("track_name") for t in tracks)
    assert any(t["properties"]["forced_track"] for t in tracks) and any(c["output"]["attachments"] for c in CASES if "output" in c)
    assert all(c["output"]["chapters"] == [] for c in CASES if "output" in c) and not any(c["work_folder_left"] for c in CASES)
    assert any("--- mkvmerge options (pretty) ---" in line for c in CASES for line in c["log"])


@pytest.mark.parametrize("case", [gpu_if_needed(c) for c in CASES])
def test_the_merge_goes_as_the_python_merge_goes(case, media, tmp_path):
    sources = [str(media / file) for file in case["files"]]
    set_up(case["steps"], sources, media, tmp_path, case.get("row_edits"))
    code, events = vsg(tmp_path, "merge", *sources, settings=case["settings"])
    done = next(e for e in events if e["event"] == "job_finished")
    want_result = case["result"]

    # the lines
    got, temp = said(events, media, done["folder"])
    want = lines_of(case["log"])
    first, last = want.index("--- Analysis Phase ---"), want.index("=== Job Finished ===")
    assert got == want[first:last]

    # the result
    assert done["status"] == want_result["status"] and done["name"] == want_result["name"]
    assert not list((tmp_path / "temp").glob("orch_*")) and case["work_folder_left"] is False
    assert sorted(p.name for p in Path(done["folder"]).iterdir()) == case["files_in_output_folder"]
    if want_result["status"] == "Failed":
        # (the Python job's result of a failed job holds no delays; here the ones that were measured stay in it)
        assert code == 1 and done["error"] == want_result["error"] and done["output"] is None and want_result["delays"] is None
        return
    assert {d["source"]: d["delay_ms"] for d in done["delays"]} == want_result["delays"]
    assert code == 0 and done["output"] == f"{done['folder']}/{want_result['name']}" and want_result["output"] == "{OUT}/" + want_result["name"]
    for name in ("flac_conversions", "flac_conversion_skips", "flac_conversion_failures"):
        assert done[name] == want_result[name], name
    # (said by every merged job until they are built: the final audit; chapters only where some were asked for)
    assert [e["code"] for e in events if e["event"] == "log" and e["level"] == "warning" and e["code"] == STEP_NOT_BUILT] == [STEP_NOT_BUILT]

    # mkvmerge's options
    plan, = [e for e in events if e["event"] == "job_plan"]
    assert plan["step"] == "merge"
    assert [neutral(token, media, temp) for token in plan["tokens"]] == case["tokens"]
    assert [neutral(a, media, temp) for a in plan["attachments"]] == case["attachments"]

    # the output, taken apart again
    assert job_media.output_facts(Path(done["output"]), tmp_path / "apart") == case["output"]


def test_a_job_that_asks_for_chapters_is_merged_without_them_and_says_so(media, tmp_path):
    """Chapters are not built yet: the Python job would put Source 1's into the output."""
    sources = [str(media / "s1.mkv")]
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}], sources, media, tmp_path)
    code, events = vsg(tmp_path, "merge", *sources)
    done = next(e for e in events if e["event"] == "job_finished")
    warned = [e["text"] for e in events if e["event"] == "log" and e["code"] == STEP_NOT_BUILT]
    assert code == 0 and done["status"] == "Merged" and len(warned) == 2 and warned[0].startswith("[Chapters] Chapters are not built in this app yet")
    assert done["notes"] == ["no chapters in the output: chapters are not built yet", "the output was not checked: the final audit is not built yet"]
    facts = job_media.output_facts(Path(done["output"]), tmp_path / "apart")
    assert facts["chapters"] == [] and [t["type"] for t in facts["tracks"]] == ["video", "audio"]


@pytest.mark.parametrize("option, settings, asked", [({"perform_ocr": True}, {}, "OCR"),
                                                     ({}, {"time_based_use_raw_values": True}, "an image track's delay put into the track"),
                                                     ({}, {"subtitle_sync_mode": "video-verified"}, "an image track's delay put into the track")])
def test_a_job_that_asks_for_subtitle_work_that_is_not_built_is_not_started(media, tmp_path, option, settings, asked):
    """A track read by OCR and an image track moved in the app are not built yet: rather than an output whose subtitles
    are not what was asked for, none."""
    sources = [str(media / "s2.mkv")]
    track = 6  # (the Blu-ray image track)
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"add": ["Source 1", track]}, *([{"options": [2, option]}] if option else [])],
           sources, media, tmp_path)
    code, events = vsg(tmp_path, "merge", *sources, settings=settings)
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 1 and done["status"] == "Failed" and done["output"] is None
    assert done["error"] == f"The job asks for subtitle work that is not built yet: Source 1 subtitle track {track} ({asked})"
    assert [e["level"] for e in events if e["event"] == "log" and e["code"] == STEP_NOT_BUILT] == ["error"]
    assert not any(e["event"] == "log" and "--- Analysis Phase ---" in e["text"] for e in events)  # (before anything is measured)
    assert [p.suffix for p in Path(done["folder"]).iterdir()] == [".log"] and not list((tmp_path / "temp").glob("orch_*"))
    # ... and such a job still goes as far as a step it was asked to end after
    code, events = vsg(tmp_path, "--stop-after", "extract", "merge", *sources, settings=settings)
    assert code == 0 and next(e for e in events if e["event"] == "job_finished")["status"] == "Partial"


def test_the_output_never_replaces_one_of_the_jobs_own_sources(media, tmp_path):
    """A job added alone writes into <output folder>/<Source 1's name>/: a source that lies there is where the output
    would go."""
    home = tmp_path / "out" / "s1"
    home.mkdir(parents=True)
    source = home / "s1.mkv"
    source.write_bytes((media / "s1.mkv").read_bytes())
    before = hashlib.sha256(source.read_bytes()).hexdigest()
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"chapters": "None"}], [str(source)], media, tmp_path)
    code, events = vsg(tmp_path, "merge", str(source))
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 1 and done["status"] == "Failed" and done["error"] == "The output file would replace Source 1 of this job."
    assert [e["code"] for e in events if e["event"] == "log" and e["level"] == "error"][:1] == [OUTPUT_IS_SOURCE]
    assert hashlib.sha256(source.read_bytes()).hexdigest() == before
    # an older output of that name, which is no source of the job, is replaced
    other = tmp_path / "other"
    set_up([{"add": ["Source 1", 0]}, {"chapters": "None"}], [str(media / "s1.mkv")], media, other)
    (other / "out" / "s1").mkdir(parents=True)
    (other / "out" / "s1" / "s1.mkv").write_text("an older output", encoding="utf-8")
    code, events = vsg(other, "merge", str(media / "s1.mkv"))
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 0 and done["status"] == "Merged" and Path(done["output"]).stat().st_size > 100_000


def test_a_merge_can_end_after_its_plan(media, tmp_path):
    """--stop-after plan: mkvmerge's options are made and checked, mkvmerge is not run, the work folder stays."""
    sources = [str(media / "s1.mkv")]
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 2]}, {"attachments": ["Source 1"]}, {"chapters": "None"}], sources, media, tmp_path)
    code, events = vsg(tmp_path, "--stop-after", "plan", "merge", *sources)
    done = next(e for e in events if e["event"] == "job_finished")
    plan, = [e for e in events if e["event"] == "job_plan"]
    assert code == 0 and done["status"] == "Partial" and done["reached"] == "plan" and done["output"] is None
    assert plan["tokens"][:2] == ["--language", "0:und"] and "--attach-file" in plan["tokens"] and len(plan["attachments"]) == 1
    temp = Path(plan["work_folder"])
    assert temp.is_dir() and Path(plan["attachments"][0]).is_file() and not (temp / "opts.json").exists()
    assert not any(p.suffix == ".mkv" for p in Path(done["folder"]).iterdir())


def test_the_style_editors_script_edits_reach_the_output(media, tmp_path):
    """Resample, Strip Tags and a line's "Change style..." are kept in the layout (not the Python app's: there they
    never reach a job). The track the job writes is the track the editor showed, byte for byte: both are made by one
    function from the file and the layout's records."""
    sources = [str(media / "s1.mkv")]
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"add": ["Source 1", 3]}, {"chapters": "None"}], sources, media, tmp_path)
    steps = tmp_path / "editor.json"
    steps.write_text(json.dumps({"steps": [{"style": ["Default", {"fontsize": 60}]}, {"resample": [1920, 1080]}, {"strip-tags": [1, 2, 3]},
                                           {"line-style": [1, "Signs"]}, {"style": ["Signs", {"bold": True}]}]}), encoding="utf-8")
    code, events = vsg(tmp_path, "--row", "2", "--steps", str(steps), "edit-row", *sources)
    shown = next(e for e in events if e["event"] == "edit_track")
    assert code == 0 and shown["saved"] is True
    assert shown["script_edits"] == {"resample": [1920, 1080], "stripped_lines": [2, 3], "line_styles": {"1": "Signs"}}

    # the subtitle step's file
    code, events = vsg(tmp_path, "--stop-after", "subtitles", "merge", *sources)
    plan, = [e for e in events if e["event"] == "job_plan"]
    row = plan["items"][2]
    written = Path(row["file"]).read_bytes().decode("utf-8-sig")
    assert code == 0 and written == shown["script"].removeprefix("﻿")
    assert "PlayResX: 1920" in written and "An overlapping line\\Nin two rows" in written and "{\\i1}An overlapping" not in written
    said = [e["text"] for e in events if e["event"] == "log" and "script edits" in e["text"]]
    assert said == ["[SubtitleData] Applying script edits (1 line style(s), 2 line(s) without their tags, resample to 1920x1080)..."]

    # ... and the merged file's track
    code, events = vsg(tmp_path, "merge", *sources)
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 0 and done["status"] == "Merged"
    apart = tmp_path / "apart"
    track = next(t for t in job_media.output_facts(Path(done["output"]), apart)["tracks"] if t["type"] == "subtitles")
    merged = (apart / f"track_{track['id']}.bin").read_bytes().decode("utf-8-sig")
    dialogue = lambda text: [line for line in text.replace("\r\n", "\n").split("\n") if line.startswith(("Dialogue:", "Style:", "PlayRes"))]  # noqa: E731
    assert sorted(dialogue(merged)) == sorted(dialogue(written))
