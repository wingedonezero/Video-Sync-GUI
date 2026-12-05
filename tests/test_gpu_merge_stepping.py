"""A whole merge with a stepped source (stepping correction in the job, to the output file) against the Python
app's own job, on the cases of tests/data/merge_stepping.json (made by tests/reference/gen_merge_stepping.py).

The files are stepping_job_media's, made again here. Every case is set up, merged and held against the reference as
tests/test_merge.py does it: the lines, mkvmerge's options (a corrected track gets no delay and its place, the
original kept beside it comes after the job's other tracks), the job's result, the final audit's findings, and the
output file taken apart again (every track's data byte for byte, the time of every block).

The final audit is whole: its stepping check ("Stepping Correction Quality") looks every place over and reads the
corrected tracks of the output around every seam, and its lines, its findings and the audit's closing count are
compared like everything else.

As in tests/test_gpu_job_stepping.py the jobs whose correction asks the speech model are run with a copy of the
programs that has the model, and skipped where this machine has not the model the reference was made with. Needs the
GPU worker and a usable GPU.
"""

import json
import shutil
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, FFPROBE, ROOT, VSG, VSG_GPU
from test_gpu_correlate import needs_gpu
from test_merge import the_merge_goes_as_the_python_merge_goes
from test_stepping_speech import MODEL, beside

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import stepping_job_media  # noqa: E402

CASES = json.loads((ROOT / "tests" / "data" / "merge_stepping.json").read_text(encoding="utf-8"))["cases"]


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("merge_stepping") / "media"
    stepping_job_media.build(folder, FFMPEG)
    return folder


@pytest.fixture(scope="module")
def app(tmp_path_factory) -> Path | None:
    if MODEL is None:
        return None
    folder = tmp_path_factory.mktemp("merge_stepping_app")
    for program in (VSG, VSG_GPU, FFMPEG, FFPROBE):
        beside(folder, program)
    place = folder / ".config" / "models" / "silero_vad"
    place.mkdir(parents=True)
    shutil.copy2(MODEL, place / "silero_vad.jit")
    return folder / "vsg"


def test_the_reference_is_whole():
    assert len(CASES) == 10 and all(c["result"]["status"] == "Merged" for c in CASES)
    by_name = {c["name"]: c for c in CASES}
    left = {name: (c["stepping"]["corrected"], c["stepping"]["edls"]) for name, c in by_name.items()}
    assert sum(corrected == ["Source 2"] for corrected, _ in left.values()) == 7
    assert left["a stepped source's subtitles alone"] == ([], {"Source 2": 2})
    assert left["the source's end is another recording: not corrected, and said"] == ([], {})
    assert left["stepping correction switched off"] == ([], {})
    # the output: a corrected FLAC in the track's place, the original kept after the job's other audio tracks, never
    # the default track; the labels after their names
    named = by_name["negative delays allowed, the corrected tracks and the kept originals named, one of them the default track"]["output"]["tracks"]
    assert [(t["type"], t["codec"], t["properties"].get("track_name"), t["properties"]["default_track"]) for t in named if t["type"] == "audio"] == [
        ("audio", "PCM", None, False), ("audio", "FLAC", "Corrected", False), ("audio", "FLAC", "Commentary (Corrected)", True),
        ("audio", "PCM", "As on the disc", False), ("audio", "AC-3", "Commentary (As on the disc)", False)]
    # the final audit: the drift check's word on a corrected source, and on one that was not corrected
    said = [line for c in CASES for line in c["log"]]
    for part in ("  ✓ Stepping correction verified for 'Commentary (Corrected)' (Source 2)", "  ✓ Stepping correction verified for 'Track 1' (Source 2)",
                 "  Note: stepping flagged for Source 2 but no verified EDL; its audio was muxed with the analysis delay",
                 "--- Auditing Stepping Correction Quality ---"):
        assert any(part in line for line in said), part
    # the stepping check's findings: sound on another track at a cut, a cut longer than its silence, a jump at a seam
    found = [issue[2] for c in CASES for issue in c["result"]["audit"] if issue[0] == "SteppingCorrection"]
    assert len(found) == 13
    for part in ("multi-track residual — eng_AC-3 at -17.3dB", "silence overflow (0.110s beyond available silence)", "seam discontinuity on jpn track"):
        assert any(part in message for message in found), part


@needs_gpu
@pytest.mark.parametrize("case", [pytest.param(c, id=c["name"].replace(" ", "_")) for c in CASES])
def test_a_merge_with_a_stepped_source_goes_as_the_python_merge_goes(case, media, app, tmp_path):
    if any("VAD=" in line for line in case["log"]) and app is None:
        pytest.skip("the Silero model of the reference is not on this machine")
    events = the_merge_goes_as_the_python_merge_goes(case, media, tmp_path, program=app)
    done = next(e for e in events if e["event"] == "job_finished")
    # the job's result says what the correction did
    want = case["stepping"]
    notes = [note for note in done["notes"] if ": stepping corrected in " in note or ": its subtitles are moved in " in note]
    assert notes == [f"{source}: stepping corrected in {parts} parts; each corrected track has its original kept beside it" if source in want["corrected"]
                     else f"{source}: its subtitles are moved in {parts} parts (none of its audio is in the output)" for source, parts in want["edls"].items()]
    # ... and what of it wants a look: the correction's own notes, and what the audit's stepping check found
    assert [note for note in done["notes"] if note.startswith("stepping correction, ")] == [
        f"stepping correction, {issue['source']} ({issue['severity']}): {issue['message']}" for issue in want["issues"]]
    assert done["audit"]["not_built"] == []
