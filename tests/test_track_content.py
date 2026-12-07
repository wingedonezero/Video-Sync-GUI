"""A track's content as one checksum (src/media/track_content.h, `vsg checksum`), and the final audit's check that
holds every track of a merged output against what went in (src/audit/content_check.cpp). The app's own: the Python
app has neither.

The files are the merge tests' (tests/reference/job_media.py)."""

import json
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT
from test_job import answers_of, vsg
from test_merge import gpu_if_needed, set_up

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import job_media  # noqa: E402

ON = ("--set", "mux.verify_track_content=true")


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("content") / "media"
    job_media.build(folder, FFMPEG)
    return folder


def contents(work: Path, file: Path) -> list[dict]:
    code, events = vsg(work, "checksum", str(file))
    assert code == 0
    return next(e for e in events if e["event"] == "track_content")["tracks"]


def audit_lines(events: list[dict]) -> list[str]:
    lines = [line for e in events if e["event"] == "log" for line in e["text"].split("\n")]
    start = next(i for i, line in enumerate(lines) if "--- Auditing Track Content ---" in line)
    end = next(i for i in range(start, len(lines)) if "====" in lines[i])
    return lines[start:end]


def test_a_merged_jobs_tracks_are_held_against_what_went_in(media, tmp_path):
    source = media / "s1.mkv"
    set_up([{"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}, {"chapters": "None"}], [str(source)], media, tmp_path)
    code, events = vsg(tmp_path, *ON, "merge", str(source))
    done = next(e for e in events if e["event"] == "job_finished")
    lines = audit_lines(events)
    assert code == 0 and done["status"] == "Merged"
    assert sum("✓ Track" in line for line in lines) == 2 and any("2 of 2 track(s) hold what went in" in line for line in lines), lines
    # the video is held against its source, and its value is the one `vsg checksum` gives for both files
    before, after = contents(tmp_path, source), contents(tmp_path, Path(done["output"]))
    assert before[0]["digest"] == after[0]["digest"] and before[0]["kind"] == "video" and len(before[0]["digest"]) == 32
    assert any(before[0]["digest"] in line and "the same as Source 1 track 0" in line for line in lines), lines


def test_one_changed_byte_of_a_track_changes_its_checksum_and_nothing_elses(media, tmp_path):
    source = media / "s1.mkv"
    before = contents(tmp_path, source)
    damaged = tmp_path / "damaged.mkv"
    data = bytearray(source.read_bytes())
    # a byte in the middle of the file lies in some track's data
    data[len(data) // 2] ^= 0x01
    damaged.write_bytes(data)
    after = contents(tmp_path, damaged)
    differing = [a["stream"] for a, b in zip(before, after) if a["digest"] != b["digest"]]
    assert len(before) == len(after) and len(differing) == 1, (before, after)


CASES = json.loads((ROOT / "tests" / "data" / "merge.json").read_text(encoding="utf-8"))["cases"]


@pytest.mark.parametrize("case", [gpu_if_needed(c) for c in CASES])
def test_every_kind_of_merge_holds_its_tracks(case, media, tmp_path):
    """The reference merges (tracks made FLAC, cut in their codec, moved, edited, read by OCR, made of another's
    lines): no track of a merged output differs from what went in. (A codec that has not been tried on real files is
    said with a warning that is no finding: the made files have several.)"""
    sources = [str(media / file) for file in case["files"]]
    set_up(case["steps"], sources, media, tmp_path, case.get("row_edits"))
    code, events = vsg(tmp_path, *ON, *answers_of(case, tmp_path), "merge", *sources, settings=case["settings"])
    done = next(e for e in events if e["event"] == "job_finished")
    if done["status"] != "Merged":
        return
    lines = audit_lines(events)
    assert any("hold what went in" in line for line in lines), lines
    assert not [i for i in done["audit"]["issues"] if i["check"] == "TrackContent"]
