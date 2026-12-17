"""A whole merge (`vsg merge` to its end: src/engine/analyze.cpp, merge.cpp, audio_step.cpp) against the Python app's
own job, on the cases of tests/data/merge.json (made by tests/reference/gen_merge.py).

The files are made again here (tests/reference/job_media.py). For every case the job is set up with the case's steps
and merged. The native run must

  * log the lines the Python job logged, in the same order;
  * hand mkvmerge the same options;
  * give the same result (merged or failed, the delays, what was made FLAC and what was not);
  * leave an output file that comes apart into the same pieces: what mkvmerge lists of it (every track's properties,
    the attachments), its chapters as mkvextract writes them (their random ids set aside), every track's data taken
    out again byte for byte, the time of every block;
  * leave nothing of its work folder, and in the output folder the output and the job's log.

The final audit is the Python job's own: its lines are compared like every other line, and what it found is compared
with the issues of the native job's result. A check of the audit that is not built would be set aside (NOT_BUILT of
tests/reference/gen_audit.py: its heading compared, what the Python check says under it not, its findings left out of
the count); since the second go of part J8 there is none, and the audit's closing count is compared too.

The jobs with more than one source need the GPU worker and a usable GPU and are skipped without them.
"""

import hashlib
import json
import re
import shutil
import subprocess
import sys
import time
import zipfile
from pathlib import Path

import pytest

from helpers import FFMPEG, FFPROBE, ROOT
from test_gpu_correlate import needs_gpu
from test_job import answers_of, lines_of, neutral, vsg, without_ocr_notes

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import job_media  # noqa: E402

CASES = json.loads((ROOT / "tests" / "data" / "merge.json").read_text(encoding="utf-8"))["cases"]
STEP_NOT_BUILT, OUTPUT_IS_SOURCE = 567, 569
AUDIT = json.loads((ROOT / "tests" / "data" / "audit.json").read_text(encoding="utf-8"))
# the final audit's checks that are not built yet: their headings, and the names their findings go by
NOT_BUILT, NOT_BUILT_NAMES = AUDIT["not_built"], AUDIT["not_built_names"]
NOT_BUILT_NOTES = [f"final audit: {len(NOT_BUILT)} of its {len(AUDIT['checks'])} checks are not built yet"] if NOT_BUILT else []


def audit_as_compared(lines: list[str], not_built: list[str] | None = None) -> list[str]:
    """The lines without what the unbuilt checks of the final audit say (their headings stay), and without the
    audit's closing count (it counts their findings too; the findings themselves are compared). not_built: the
    headings of those checks (the audit's own list unless given: a stepped job's, tests/test_gpu_merge_stepping.py)."""
    not_built = NOT_BUILT if not_built is None else not_built
    out, unbuilt = [], False
    for line in lines:
        if line.startswith("--- Auditing "):
            unbuilt = line[len("--- Auditing "):-len(" ---")] in not_built
        elif line == "========================================":
            unbuilt = False
        elif unbuilt or (not_built and ("FINAL AUDIT PASSED" in line or "FINAL AUDIT FOUND" in line or line == "    Please review the warnings above.")):
            continue
        out.append(line)
    return out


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


def said(events: list[dict], media: Path, folder: str | None, not_built: list[str] | None = None) -> tuple[list[str], str | None]:
    """The log as compared lines, and the job's work folder (read from the lines)."""
    texts = [e["text"] for e in events if e["event"] == "log"]
    temps = {found for text in texts for found in re.findall(r"(/\S*?/orch_[^/\s']+_\d+)", text)}
    temp = temps.pop() if len(temps) == 1 else None
    lines = audit_as_compared(without_ocr_notes(lines_of([neutral(text.replace(folder, "{OUT}") if folder else text, media, temp) for text in texts])), not_built)
    # (what the app's own attachment rules say of a file left out or given another name: not the Python job's lines)
    lines = [line for line in lines if not line.startswith(("[Attachments] '", "[Attachments] Another file is called", "[Attachments] WARNING: '"))]
    first = lines.index("--- Analysis Phase ---") if "--- Analysis Phase ---" in lines else 0
    last = lines.index("=== Job Finished ===") if "=== Job Finished ===" in lines else len(lines)
    return lines[first:last], temp


def differing(mine: dict, theirs: dict) -> list[str]:
    """Where two outputs taken apart differ, each as "<what>: <mine> | <theirs>" (cut short)."""
    out = [f"{key}: {str(mine.get(key))[:200]} | {str(theirs.get(key))[:200]}" for key in {*mine, *theirs} - {"tracks"} if mine.get(key) != theirs.get(key)]
    if len(mine["tracks"]) != len(theirs["tracks"]):
        return [*out, f"tracks: {len(mine['tracks'])} | {len(theirs['tracks'])}"]
    for a, b in zip(mine["tracks"], theirs["tracks"]):
        for field in {*a, *b}:
            if a.get(field) == b.get(field):
                continue
            if isinstance(a.get(field), dict) and isinstance(b.get(field), dict):
                out += [f"track {a['id']} {field}.{name}: {str(a[field].get(name))[:200]} | {str(b[field].get(name))[:200]}"
                        for name in {*a[field], *b[field]} if a[field].get(name) != b[field].get(name)]
            else:
                out.append(f"track {a['id']} {field}: {str(a.get(field))[:200]} | {str(b.get(field))[:200]}")
    return out


# A font is attached under the name it had in its source, from a folder of the job's own (src/mux/attachments.h);
# the Python job attaches the file as it was taken out, under its work name ("Source 1_att_1_Arial.ttf"). What the
# reference holds of that is read as the native job has it: the names in the audit's lines and in the output, the
# paths in mkvmerge's options. (How the files are taken out, and so mkvextract's own line, is the same.)
WORK_NAME = re.compile(r"Source \d+_att_\d+_")
WORK_PATH = re.compile(r"\{TEMP\}/(?:Source \d+_att_\d+_|replacement_fonts/)")


def with_own_font_names(case: dict) -> dict:
    case = json.loads(json.dumps(case))
    log = [WORK_NAME.sub("", line) if "Attachment '" in line else line if "mkvextract" in line else WORK_PATH.sub("{TEMP}/attachments/", line)
           for line in case["log"]]
    # And a file that is byte for byte one already attached is attached once (the Python job attaches a font of
    # Source 1 again when the style editor named the same file as a replacement): the second one is taken out of
    # what the reference holds, in the options, in the output, and in the audit's lines and count.
    twice = 0
    for key in ("tokens", "attachments"):
        if not case.get(key):
            continue
        kept, seen = [], set()
        for value in (WORK_PATH.sub("{TEMP}/attachments/", v) for v in case[key]):
            if value.startswith("{TEMP}/attachments/") and value in seen:
                if key == "tokens":
                    kept.pop()  # its "--attach-file"
                else:
                    twice += 1
                continue
            seen.add(value)
            kept.append(value)
        case[key] = kept
    if case.get("output"):
        kept = []
        for attachment in case["output"]["attachments"]:
            attachment["file_name"] = WORK_NAME.sub("", attachment["file_name"])
            if not any((k["file_name"], k["data"]) == (attachment["file_name"], attachment["data"]) for k in kept):
                kept.append(attachment | {"id": len(kept) + 1})
        case["output"]["attachments"] = kept
    if twice:
        said, seen = [], set()
        for line in log:
            if "✓ Attachment '" in line and line.split("] ", 1)[-1] in seen:
                continue
            seen.add(line.split("] ", 1)[-1])
            found = re.search(r"All (\d+) attachment\(s\) verified correctly", line)
            said.append(line.replace(f"All {found[1]} attachment", f"All {int(found[1]) - twice} attachment") if found else line)
        log = said
    case["log"] = log
    return case


def gpu_if_needed(case: dict):
    return pytest.param(case, id=case["name"].replace(" ", "_"), marks=[needs_gpu] if len(case["files"]) > 1 else [])


def test_the_reference_is_whole():
    assert len(CASES) == 26
    assert [c["result"]["status"] for c in CASES].count("Merged") == 25
    # the debug folder: only the two jobs with debug settings on have one; a report of each kind is in it
    kept = sorted(name.split("/")[0] + "/" + name.split("_")[-1] for c in CASES for name in c["debug"] if not name.startswith("ocr_debug/"))
    assert [bool(c["debug"]) for c in CASES].count(True) == 2
    # (four moved image tracks: three rows of their own, and the original kept beside a track read by OCR, which is
    # moved like a row of its own)
    assert kept == ["bitmap_timing/timing.txt"] * 4 + ["frame_audit/audit.txt"] * 2 + ["sliding_verify/sliding.txt"]
    assert sum(name.startswith("ocr_debug/") for c in CASES for name in c["debug"]) == 42
    assert any("# ev   role   source_ms" in text for c in CASES for text in c["debug"].values())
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
    assert not any(c["work_folder_left"] for c in CASES)
    # chapters: none where the set-up says "None"; Source 1's (moved with everything else, snapped, renamed), another
    # source's (moved by the sound's delay, by what its pictures say), Source 1's where the other source has none
    with_chapters = [c for c in CASES if "output" in c and c["output"]["chapters"]]
    assert len(with_chapters) == 4 and all(c["output"]["chapters"] == [{"num_entries": 3}] for c in with_chapters)
    assert all(c["output"]["chapters"] == [] and c["chapter_source"] == "None" for c in CASES if "output" in c and c not in with_chapters)
    starts = [re.findall(r"<ChapterTimeStart>([^<]+)<", c["output"]["chapters_xml"]) for c in with_chapters]
    assert starts == [["00:00:00.250000000", "00:00:10.250000000", "00:00:25.250000000"], ["00:00:00.000000000", "00:00:12.250000000", "00:00:30.000000000"],
                      ["00:00:00.000000000", "00:00:12.208333333", "00:00:29.958333333"], ["00:00:00.000000000", "00:00:10.010000000", "00:00:25.000000000"]]
    assert "<ChapterString>Chapter 02</ChapterString>" in with_chapters[0]["output"]["chapters_xml"]
    assert any("--- mkvmerge options (pretty) ---" in line for c in CASES for line in c["log"])


@pytest.mark.parametrize("case", [gpu_if_needed(c) for c in CASES])
def test_the_merge_goes_as_the_python_merge_goes(case, media, tmp_path):
    the_merge_goes_as_the_python_merge_goes(case, media, tmp_path)


def the_merge_goes_as_the_python_merge_goes(case: dict, media: Path, tmp_path: Path, not_built: tuple | None = None, program: Path | None = None) -> list[dict]:
    """The comparison itself (also for the merges of another reference file: tests/test_gpu_merge_stepping.py).
    not_built: the headings and the names of the final audit's checks that are not built for these jobs (the audit's
    own lists unless given); program: see test_job.vsg(). Gives the run's events back."""
    labels, names = (NOT_BUILT, NOT_BUILT_NAMES) if not_built is None else not_built
    notes = [f"final audit: {len(labels)} of its {len(AUDIT['checks'])} checks are not built yet"] if labels else []
    sources = [str(media / file) for file in case["files"]]
    set_up(case["steps"], sources, media, tmp_path, case.get("row_edits"))
    code, events = vsg(tmp_path, *answers_of(case, tmp_path), "merge", *sources, settings=case["settings"], program=program)
    done = next(e for e in events if e["event"] == "job_finished")
    case = with_own_font_names(case)
    want_result = case["result"]

    # the lines
    got, temp = said(events, media, done["folder"], labels)
    want = audit_as_compared(lines_of([neutral(line, media, None) for line in case["log"]]), labels)
    first, last = want.index("--- Analysis Phase ---"), want.index("=== Job Finished ===")
    assert got == want[first:last]

    # the result
    assert done["status"] == want_result["status"] and done["name"] == want_result["name"]
    assert not list((tmp_path / "temp").glob("orch_*")) and case["work_folder_left"] is False
    assert sorted(p.name for p in Path(done["folder"]).iterdir() if p.name != "debug") == case["files_in_output_folder"]
    # what the job left in its debug folder: the reports its debug settings ask for, and nothing without them
    assert job_media.debug_facts(Path(done["folder"]) / "debug") == case["debug"]
    if want_result["status"] == "Failed":
        # (the Python job's result of a failed job holds no delays; here the ones that were measured stay in it)
        assert code == 1 and done["error"] == want_result["error"] and done["output"] is None and want_result["delays"] is None
        return events
    assert {d["source"]: d["delay_ms"] for d in done["delays"]} == want_result["delays"]
    assert code == 0 and done["output"] == f"{done['folder']}/{want_result['name']}" and want_result["output"] == "{OUT}/" + want_result["name"]
    for name in ("flac_conversions", "flac_conversion_skips", "flac_conversion_failures"):
        assert done[name] == want_result[name], name
    # the final audit: what the checks that are built found (and each finding is a note on the job); the checks that
    # are not built are named, and said once
    found = [[i["check"], i["severity"], neutral(i["message"].replace(done["folder"], "{OUT}"), media, temp)] for i in done["audit"]["issues"]]
    assert found == [issue for issue in want_result["audit"] if issue[0] not in names]
    assert done["audit"]["ran"] is True and done["audit"]["not_built"] == [label for label in labels if f"--- Auditing {label} ---" in got]
    assert [note for note in done["notes"] if note.startswith("final audit")] == [f"final audit, {i['check']}: {i['message']}" for i in done["audit"]["issues"]] + notes
    assert len(found) + sum(issue[0] in names for issue in want_result["audit"]) == want_result["issues"]
    assert [e["code"] for e in events if e["event"] == "log" and e["level"] == "warning" and e["code"] == STEP_NOT_BUILT] == [STEP_NOT_BUILT] * bool(labels)

    # mkvmerge's options
    plan, = [e for e in events if e["event"] == "job_plan"]
    assert plan["step"] == "merge"
    assert [neutral(token, media, temp) for token in plan["tokens"]] == case["tokens"]
    assert [neutral(a, media, temp) for a in plan["attachments"]] == case["attachments"]

    # the output, taken apart again
    assert not differing(job_media.output_facts(Path(done["output"]), tmp_path / "apart"), case["output"])
    return events


@needs_gpu
def test_the_methods_comparison_is_for_an_analysis_and_never_runs_in_a_merge(media, tmp_path):
    """analysis.multi_correlation_enabled: an analysis measures with every method ticked and compares them; a merge
    measures with the one method that is set, whatever the tick says (found on a real batch, 2026-12-05)."""
    sources = [str(media / "s1.mkv"), str(media / "s2.mkv")]
    on = ["--set", "analysis.multi_correlation_enabled=true"]
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}], sources, media, tmp_path)
    code, events = vsg(tmp_path, *on, "merge", *sources)
    assert code == 0 and next(e for e in events if e["event"] == "job_finished")["status"] == "Merged"
    assert not [e["text"] for e in events if e["event"] == "log" and "MULTI-CORRELATION" in e["text"]]
    code, events = vsg(tmp_path / "analysis", *on, "analyze", *sources)
    assert code == 0 and [e["text"] for e in events if e["event"] == "log" and "MULTI-CORRELATION" in e["text"]]


def test_a_job_takes_source_1s_chapters_unless_its_set_up_says_otherwise(media, tmp_path):
    sources = [str(media / "s1.mkv")]
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}], sources, media, tmp_path)
    code, events = vsg(tmp_path, "merge", *sources)
    done = next(e for e in events if e["event"] == "job_finished")
    plan, = [e for e in events if e["event"] == "job_plan"]
    assert code == 0 and done["status"] == "Merged" and done["notes"] == ["final audit, VideoMetadata: Display aspect ratio mismatch! Source: '16:9', Output: '427:240'"]
    assert plan["chapter_source"] == {"requested": "Source 1", "used": "Source 1", "reason": ""} and plan["chapters_xml"].endswith("/s1_chapters_modified.xml")
    facts = job_media.output_facts(Path(done["output"]), tmp_path / "apart")
    assert facts["chapters"] == [{"num_entries": 3}] and [t["type"] for t in facts["tracks"]] == ["video", "audio"]
    assert re.findall(r"<ChapterString>([^<]+)<", facts["chapters_xml"]) == ["Opening", "Part A", "Part B"]


@needs_gpu
def test_chapters_of_another_source_than_the_one_asked_for_are_a_note_on_the_job(media, tmp_path):
    """The Python job keeps this for its batch report; here it is one of the job's notes and is in the plan."""
    case = next(c for c in CASES if c["name"] == "another source's chapters, and it has none: Source 1's")
    sources = [str(media / file) for file in case["files"]]
    set_up(case["steps"], sources, media, tmp_path)
    code, events = vsg(tmp_path, "merge", *sources, settings=case["settings"])
    done = next(e for e in events if e["event"] == "job_finished")
    plan, = [e for e in events if e["event"] == "job_plan"]
    assert code == 0 and done["status"] == "Merged"
    assert done["notes"][0] == "chapters: those of Source 2 were asked for, those of Source 1 are used (donor 'Source 2' has no chapters)"
    assert plan["chapter_source"] == {"requested": "Source 2", "used": "Source 1", "reason": "donor 'Source 2' has no chapters"}


def batch_of_two(media: Path, tmp_path: Path) -> Path:
    """A folder with two files, each a job of one batch, both set up (pictures and sound, no chapters)."""
    folder = tmp_path / "A Show"
    folder.mkdir()
    for name in ("e1.mkv", "e2.mkv"):
        shutil.copyfile(media / "s1.mkv", folder / name)
    steps = tmp_path / "steps.json"
    steps.write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"chapters": "None"}]}), encoding="utf-8")
    for job in ("1", "2"):
        assert vsg(tmp_path, "--job", job, "--steps", str(steps), "setup", str(folder))[0] == 0
    return folder


def test_a_batchs_logs_are_put_into_one_zip_when_it_has_been_merged(media, tmp_path):
    """The Python window's "Archive logs to a zip file on batch completion" (on by default): <the batch's folder>/<its
    name>.zip holds every job's log, deflated, and the single log files are gone."""
    folder = batch_of_two(media, tmp_path)
    code, events = vsg(tmp_path, "merge", str(folder))
    done = [e for e in events if e["event"] == "job_finished"]
    archived, = [e for e in events if e["event"] == "logs_archived"]
    out = tmp_path / "out" / "A Show"
    assert code == 0 and [d["status"] for d in done] == ["Merged", "Merged"] and {d["folder"] for d in done} == {str(out)}
    assert archived == {"event": "logs_archived", "entry": 0, "folder": str(out), "zip": str(out / "A Show.zip"), "files": ["e1.log", "e2.log"]}
    assert sorted(p.name for p in out.iterdir()) == ["A Show.zip", "e1.mkv", "e2.mkv"]
    said = [e["text"] for e in events if e["event"] == "log"]
    assert said.index(f"--- Archiving logs in {out} ---") < said.index(f"Successfully created log archive: {out / 'A Show.zip'}")
    with zipfile.ZipFile(out / "A Show.zip") as held:
        assert held.testzip() is None and held.namelist() == ["e1.log", "e2.log"]
        assert all(info.compress_type == zipfile.ZIP_DEFLATED and 0 < info.compress_size < info.file_size for info in held.infolist())
        for name in held.namelist():
            text = held.read(name).decode("utf-8")
            assert f"=== Starting Job: {name[:-4]}.mkv ===" in text and "=== Job Finished ===" in text
        # (each file's time of last change is kept, to the zip's two seconds)
        assert all(abs(time.mktime((*info.date_time, 0, 0, -1)) - time.time()) < 600 for info in held.infolist())


def test_a_batchs_debug_folders_are_zipped_when_it_has_been_merged(media, tmp_path):
    """DebugOutputManager.finalize_batch: each debug folder of a merged batch becomes <kind>.zip beside it and is
    removed; a folder no job wrote into is not made at all (the Python manager makes it and removes it here, with a
    line: this app's own). (A file is laid into one folder beforehand, as a
    job's report would lie there: this batch's jobs have nothing to report.)"""
    folder = batch_of_two(media, tmp_path)
    debug = tmp_path / "out" / "A Show" / "debug"
    (debug / "ocr_debug" / "e1").mkdir(parents=True)
    (debug / "ocr_debug" / "e1" / "report.txt").write_text("what a job would have written\n" * 40, encoding="utf-8")
    on = ["--set", "ocr.debug_output=true", "--set", "subtitle.bitmap_timing_debug_report=true"]
    code, events = vsg(tmp_path, *on, "merge", str(folder))
    assert code == 0 and [e["status"] for e in events if e["event"] == "job_finished"] == ["Merged", "Merged"]
    assert sorted(p.name for p in debug.iterdir()) == ["ocr_debug.zip"]
    with zipfile.ZipFile(debug / "ocr_debug.zip") as held:
        assert held.testzip() is None and held.namelist() == ["e1/report.txt"]
        assert held.read("e1/report.txt").decode("utf-8").startswith("what a job would have written")
    said = [e["text"] for e in events if e["event"] == "log" and e["text"].startswith("[DebugManager]")]
    assert said == [f"[DebugManager] Archiving debug outputs in {debug}", "[DebugManager] Created archive: ocr_debug.zip",
                    "[DebugManager] Debug output archiving complete"]


def test_logs_are_left_as_they_are_when_the_archive_is_off_and_for_a_job_added_alone(media, tmp_path):
    folder = batch_of_two(media, tmp_path)
    code, events = vsg(tmp_path, "--set", "log.archive_logs=false", "merge", str(folder))
    assert code == 0 and not [e for e in events if e["event"] == "logs_archived"]
    assert sorted(p.name for p in (tmp_path / "out" / "A Show").iterdir()) == ["e1.log", "e1.mkv", "e2.log", "e2.mkv"]
    # a job added alone has a folder and a log of its own: nothing to gather
    alone = tmp_path / "alone"
    set_up([{"add": ["Source 1", 0]}, {"chapters": "None"}], [str(media / "s1.mkv")], media, alone)
    code, events = vsg(alone, "merge", str(media / "s1.mkv"))
    assert code == 0 and not [e for e in events if e["event"] == "logs_archived"]
    assert sorted(p.name for p in (alone / "out" / "s1").iterdir()) == ["s1.log", "s1.mkv"]
    # an analysis of a batch leaves its logs too (the Python window archives only after a merge)
    code, events = vsg(tmp_path, "analyze", str(folder))
    assert code == 0 and not [e for e in events if e["event"] == "logs_archived"]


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


def test_fonts_are_attached_once_under_their_own_names_and_the_audit_says_of_a_font_in_two_files(media, tmp_path):
    """The app's own attachment rules in a whole job (tests/test_attachments.py has them on plain data): a source
    whose attachments hold a font, the same file again under another name, another font under the first one's
    name, and the first font in a file that differs by a byte."""
    regular, medium = (media / "parts" / "Test Sans.ttf").read_bytes(), (media / "parts" / "Test Sans Medium.ttf").read_bytes()
    made = tmp_path / "made"
    made.mkdir()
    for name, data in (("regular.ttf", regular), ("again.ttf", regular), ("medium.ttf", medium), ("saved_again.ttf", regular + b"\0")):
        (made / name).write_bytes(data)
    source = made / "fonts.mkv"
    attach = [part for name, file in (("Test Sans.ttf", "regular.ttf"), ("Same Again.ttf", "again.ttf"), ("Test Sans.ttf", "medium.ttf"),
                                      ("Saved Again.ttf", "saved_again.ttf"))
              for part in ("--attachment-mime-type", "font/ttf", "--attachment-name", name, "--attach-file", str(made / file))]
    built = subprocess.run(["mkvmerge", "-q", "-o", str(source), "--no-attachments", str(media / "s1.mkv"), *attach], capture_output=True, text=True)
    assert built.returncode == 0, built.stdout
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"attachments": ["Source 1"]}, {"chapters": "None"}], [str(source)], media, tmp_path)
    code, events = vsg(tmp_path, "merge", str(source))
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 0 and done["status"] == "Merged"
    plan, = [e for e in events if e["event"] == "job_plan"]
    assert [Path(a).name for a in plan["attachments"]] == ["Test Sans.ttf", "Test Sans (Source 1).ttf", "Saved Again.ttf"]
    assert all(Path(a).parent.name == "attachments" for a in plan["attachments"])
    # the output: three fonts under those names, each the file it was
    listed = json.loads(subprocess.run(["mkvmerge", "-J", done["output"]], capture_output=True, text=True).stdout)["attachments"]
    assert [(a["file_name"], a["size"]) for a in listed] == [("Test Sans.ttf", len(regular)), ("Test Sans (Source 1).ttf", len(medium)),
                                                             ("Saved Again.ttf", len(regular) + 1)]
    texts = [e["text"] for e in events if e["event"] == "log"]
    assert "[Attachments] 'Same Again.ttf' of Source 1 is the same file as 'Test Sans.ttf' of Source 1: attached once." in texts
    assert "[Attachments] Another file is called 'Test Sans.ttf' too: the one of Source 1 is attached as 'Test Sans (Source 1).ttf'." in texts
    warned = [e for e in events if e["event"] == "log" and e["code"] == 516]
    assert len(warned) == 1 and warned[0]["level"] == "warning" and "are both the font 'Test Sans Regular'" in warned[0]["text"]
    # the final audit says so, as a finding of the job
    finding = (f"The font 'Test Sans Regular' is attached twice, in files that differ: 'Test Sans.ttf' from Source 1 ({len(regular):,} bytes) and "
               f"'Saved Again.ttf' from Source 1 ({len(regular) + 1:,} bytes). Both are kept; a player uses one of them for every track")
    assert [i for i in done["audit"]["issues"] if i["check"] == "Attachments"] == [{"check": "Attachments", "severity": "warning", "message": finding}]
    assert f"final audit, Attachments: {finding}" in done["notes"]
    assert "  ✓ Attachment 'Test Sans (Source 1).ttf' verified" in " ".join(texts) and "All 3 attachment(s) verified correctly" not in " ".join(texts)


def test_a_job_keeps_the_fonts_it_finds_in_the_fonts_folder(media, tmp_path):
    """fonts.add_from_jobs (the app's own; src/subtitles/font_library.h): what a job takes out of its sources goes
    into the fonts folder when the folder has not got it. What the job attaches is as without it."""
    regular, medium = (media / "parts" / "Test Sans.ttf").read_bytes(), (media / "parts" / "Test Sans Medium.ttf").read_bytes()
    made, library = tmp_path / "made", tmp_path / "library"
    made.mkdir()
    for name, data in (("regular.ttf", regular), ("again.ttf", regular), ("medium.ttf", medium), ("saved_again.ttf", regular + b"\0")):
        (made / name).write_bytes(data)
    source = made / "fonts.mkv"
    attach = [part for name, file in (("Test Sans.ttf", "regular.ttf"), ("Same Again.ttf", "again.ttf"), ("Test Sans.ttf", "medium.ttf"),
                                      ("Saved Again.ttf", "saved_again.ttf"))
              for part in ("--attachment-mime-type", "font/ttf", "--attachment-name", name, "--attach-file", str(made / file))]
    built = subprocess.run(["mkvmerge", "-q", "-o", str(source), "--no-attachments", str(media / "s1.mkv"), *attach], capture_output=True, text=True)
    assert built.returncode == 0, built.stdout
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"attachments": ["Source 1"]}, {"chapters": "None"}], [str(source)], media, tmp_path)
    keeping = ["--set", f"fonts.directory={library}", "--set", "fonts.add_from_jobs=true"]
    library.mkdir()

    def kept() -> dict:
        return {p.relative_to(library).as_posix(): p.read_bytes() for p in sorted(library.rglob("*")) if p.is_file()}

    code, events = vsg(tmp_path, *keeping, "merge", str(source))
    assert code == 0 and next(e for e in events if e["event"] == "job_finished")["status"] == "Merged"
    # the font, and the other font; not the same file again, and not the first font in a file a byte longer (the same
    # version in other bytes)
    assert kept() == {"Test Sans/TestSans-Regular.ttf": regular, "Test Sans/TestSans-Medium.ttf": medium}
    said = [e["text"] for e in events if e["event"] == "log" and e["text"].startswith("[Fonts]")]
    assert said == ["[Fonts] 2 font(s) new to the fonts folder kept there:", "[Fonts]   Test Sans/TestSans-Regular.ttf", "[Fonts]   Test Sans/TestSans-Medium.ttf"]
    assert not [e for e in events if e["event"] == "log" and e["level"] != "info" and "[Fonts]" in e["text"]]
    # the output's attachments are what they are without the setting
    plan, = [e for e in events if e["event"] == "job_plan"]
    assert [Path(a).name for a in plan["attachments"]] == ["Test Sans.ttf", "Test Sans (Source 1).ttf", "Saved Again.ttf"]

    # the same job again: the folder has them all, nothing is said and nothing changes
    before = kept()
    code, events = vsg(tmp_path, *keeping, "merge", str(source))
    assert code == 0 and kept() == before and not [e for e in events if e["event"] == "log" and "[Fonts]" in e["text"]]

    # and with the setting off the folder is left alone
    other = tmp_path / "other"
    other.mkdir()
    code, events = vsg(tmp_path, "--set", f"fonts.directory={other}", "--set", "fonts.add_from_jobs=false", "merge", str(source))
    assert code == 0 and not list(other.iterdir()) and not [e for e in events if e["event"] == "log" and "[Fonts]" in e["text"]]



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


def test_a_single_jobs_empty_debug_folders_are_gone_at_its_end(media, tmp_path):
    """A debug folder is made by what writes into it: a job that writes nothing has none, and a folder that is
    there is left alone."""
    one = tmp_path / "one.mkv"
    shutil.copyfile(media / "s1.mkv", one)
    steps = tmp_path / "steps.json"
    steps.write_text(json.dumps({"steps": [{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"chapters": "None"}]}), encoding="utf-8")
    assert vsg(tmp_path, "--steps", str(steps), "setup", str(one))[0] == 0
    on = ["--set", "ocr.debug_output=true", "--set", "subtitle.bitmap_timing_debug_report=true"]
    code, events = vsg(tmp_path, *on, "merge", str(one))
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 0 and done["status"] == "Merged" and done["debug_folder"] is None
    assert not (Path(done["folder"]) / "debug").exists()
    # a folder with something in it is left alone
    kept = Path(done["folder"]) / "debug" / "bitmap_timing"
    kept.mkdir(parents=True)
    (kept / "report.txt").write_text("a report\n", encoding="utf-8")
    code, events = vsg(tmp_path, *on, "merge", str(one))
    assert code == 0 and sorted(p.name for p in (Path(done["folder"]) / "debug").iterdir()) == ["bitmap_timing"]


@needs_gpu
def test_an_ocr_that_fails_is_a_note_on_the_job(media, tmp_path):
    """The image track is kept and the job goes on, but it says so: it is not a clean merge."""
    sources = [str(media / "s1.mkv"), str(media / "s2.mkv")]
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 2", 6]}, {"options": [1, {"perform_ocr": True}]}, {"chapters": "None"}],
           sources, media, tmp_path)
    (tmp_path / "no_answers").mkdir()  # the model's answers are read from here, and there are none: the reading fails
    code, events = vsg(tmp_path, "--answers", str(tmp_path / "no_answers"), "merge", *sources)
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 0 and done["status"] == "Merged"
    assert [n for n in done["notes"] if n.startswith("OCR failed")] == ["OCR failed, the image track is kept: Source 2, track 6 (jpn)"], done["notes"]


@needs_gpu
def test_a_signs_track_and_its_full_track_each_have_their_end_checked(media, tmp_path):
    sources = [str(media / "s1.mkv"), str(media / "s2.mkv")]
    # (both worked on in the app: a row passed on to mkvmerge as it is has no end check)
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 2", 4]}, {"signs": ["Source 2", 4]}, {"options": [1, {"size_multiplier": 1.5}]},
            {"options": [2, {"size_multiplier": 1.5}]}, {"chapters": "None"}], sources, media, tmp_path)
    code, events = vsg(tmp_path, "merge", *sources)
    assert code == 0
    lines = [line for e in events if e["event"] == "log" for line in e["text"].split("\n")]
    ends = [line for line in lines if "last subtitle ends at" in line]
    assert len(ends) == 2, ends  # one for each of the two text tracks, neither in the other's place


@needs_gpu
def test_a_picked_source_1_track_gives_the_delay_its_own_start(media, tmp_path):
    """Source 1's Commentary track starts 120 ms after its pictures, its first Japanese one at 0. Measured against
    the Commentary (picked in Source 1's set-up), the other source's delay carries the Commentary's start, not the
    first Japanese track's that the language setting names."""
    sources = [str(media / "s1.mkv"), str(media / "s2.mkv")]
    rows = [{"add": ["Source 1", 0]}, {"add": ["Source 2", 1]}, {"chapters": "None"}]
    delay = {}
    for name, picked in (("auto", []), ("commentary", [{"source-settings": {"source": "Source 1", "correlation_ref_track": 1}}])):
        work = tmp_path / name
        set_up(rows + picked, sources, media, work)
        code, events = vsg(work, "--set", "analysis.lang_source1=jpn", "analyze", *sources)
        done = next(e for e in events if e["event"] == "job_finished")
        assert code == 0 and done["status"] == "Analyzed", done
        delay[name] = next(d["raw_ms"] for d in done["delays"] if d["source"] == "Source 2")
    # its start, 120 ms, and the 256 samples AC-3's decoder puts in front of the sound (the Commentary is AC-3, the
    # Japanese track PCM)
    assert delay["commentary"] - delay["auto"] == pytest.approx(120.0 + 256 / 48), delay


def test_the_checks_ffprobe_cannot_answer_for_are_a_finding_not_a_pass(media, tmp_path):
    """ffprobe that answers for every file but the output (a stand-in in front of the real one): the audit cannot make
    the checks that need its answer, and says so; it does not pass."""
    stand_in = tmp_path / "ffprobe"
    stand_in.write_text(f'#!/bin/sh\nfor a in "$@"; do case "$a" in {tmp_path / "out"}/*) exit 1;; esac; done\nexec "{FFPROBE}" "$@"\n',
                        encoding="utf-8")
    stand_in.chmod(0o755)
    source = str(media / "s1.mkv")
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"chapters": "None"}], [source], media, tmp_path)
    code, events = vsg(tmp_path, "--set", f"tools.ffprobe={stand_in}", "merge", source)
    done = next(e for e in events if e["event"] == "job_finished")
    assert code == 0 and done["status"] == "Merged"
    found = [n for n in done["notes"] if "ffprobe could not read the output" in n]
    assert len(found) == 1 and "8 check(s) were not made" in found[0], done["notes"]
