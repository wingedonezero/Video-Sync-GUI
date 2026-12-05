"""A job with a stepped source (a source whose delay against Source 1 changes at a few places) against the Python
app's own job, on the cases of tests/data/job_stepping.json (made by tests/reference/gen_job_stepping.py).

The files are made again here (tests/reference/stepping_job_media.py): a Source 1, and sources that have its
programme later by one amount up to a silence and by another after it. Every case is set up and run as
tests/test_job.py does it, and held against the reference in the same way (its lines, its plan, the files in its
work folder byte for byte: the file the analysis is kept in for the correction among them); and besides, what the
analysis noted of the stepped source.

Set aside: the line with which this app says that the correction itself is not in the job yet (message 567).

Needs the GPU worker and a usable GPU (the analysis measures the sources' sound); skipped without them.
"""

import json
import sys
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT
from test_gpu_correlate import needs_gpu
from test_job import STEPS, the_job_goes_as_the_python_job_goes

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import stepping_job_media  # noqa: E402

REFERENCE = json.loads((ROOT / "tests" / "data" / "job_stepping.json").read_text(encoding="utf-8"))
CASES = REFERENCE["cases"]
NOT_BUILT = 567


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("job_stepping") / "media"
    stepping_job_media.build(folder, FFMPEG)
    return folder


def test_the_reference_is_whole():
    assert len(CASES) == 8 and REFERENCE["stop_before"] in STEPS and all(c["stop_before"] == REFERENCE["stop_before"] and not c["error"] for c in CASES)
    by_name = {c["name"]: c for c in CASES}
    noted = {name: [(key, flag["subs_only"], flag["valid_clusters"]) for key, flag in c["stepping"]["flags"].items()] for name, c in by_name.items()}
    # a source's sound in the output (two parts, three parts), its subtitles alone, nothing of it, the switch off,
    # parts the usual limits turn down, a source without steps
    assert noted == {"a stepped source's sound and subtitles": [("Source 2_1", False, [0, 1])],
                     "a stepped source's sound and subtitles, negative delays allowed": [("Source 2_1", False, [0, 1])],
                     "three parts, only the sound edited": [("Source 2_1", False, [0, 1, 2])],
                     "a stepped source's subtitles alone": [("Source 2_1", True, [0, 1])],
                     "a stepped source nothing is taken from": [],
                     "stepping correction switched off": [("Source 2_1", False, [0, 1])],
                     "parts too short for the usual limits": [],
                     "a source without steps": []}
    # with its sound in the output the source's delay is its first part's (250 ms later; 500 ms for the three parts);
    # without, and with the switch off, the delay most windows have (the second part's, 500 ms)
    delays = {name: (c["delays"]["source_delays_ms"]["Source 2"], c["delays"]["global_shift_ms"]) for name, c in by_name.items()}
    assert delays == {"a stepped source's sound and subtitles": (0, 250), "a stepped source's sound and subtitles, negative delays allowed": (-250, 0),
                      "three parts, only the sound edited": (-500, 0), "a stepped source's subtitles alone": (-500, 0),
                      "a stepped source nothing is taken from": (-500, 0), "stepping correction switched off": (0, 500),
                      "parts too short for the usual limits": (0, 500), "a source without steps": (0, 250)}
    said = [line for c in CASES for line in c["log"]]
    for part in ("[Stepping Override] Using first segment's delay: -250ms (raw: -250.000ms)", "Source 2 delay determined: -500 ms (first segment, stepping corrected).",
                 "[Stepping] Stepping correction will be applied to audio tracks from Source 2.", "[Stepping] Full stepping analysis will run for verified subtitle EDL.",
                 "from this source are being used. Skipping stepping correction.", "[Stepping] Dense analysis data saved to Source_2_1.json",
                 "[Stepping Disabled] Stepping correction is disabled - timing may be inconsistent", "[Stepping Rejected] 1/2 clusters failed validation in 'full' mode."):
        assert any(part in line for line in said), part
    assert sum(1 for c in CASES if "stepping_data/Source_2_1.json" in c["files_left"]) == 5


@needs_gpu
@pytest.mark.parametrize("case", [pytest.param(c, id=c["name"].replace(" ", "_")) for c in CASES])
def test_a_job_with_a_stepped_source_goes_as_the_python_job_goes(case, media, tmp_path):
    events = the_job_goes_as_the_python_job_goes(case, media, tmp_path, set_aside=(NOT_BUILT,))
    done = next(e for e in events if e["event"] == "job_finished")
    want = case["stepping"]
    assert (done["stepping_sources"], done["stepping_detected_disabled"], done["stepping_detected_separated"]) == (
        want["sources"], want["detected_disabled"], want["detected_separated"])
    # what the analysis noted for the correction: the track it measured, the groups that passed, the file it kept
    noted = {f"{n['source']}_{n['track_id']}": (n["subs_only"], n["valid_clusters"], n["data_file"]) for n in done["stepping_noted"]}
    assert noted == {key: (flag["subs_only"], flag["valid_clusters"], Path(flag["stepping_data_path"]).name) for key, flag in want["flags"].items()}
    # the correction is not in the job yet, and a job that asks for it says so
    said = [e["text"] for e in events if e["event"] == "log" and e["code"] == NOT_BUILT]
    asks = bool(want["flags"]) and case["settings"].get("stepping_enabled", False)
    assert len(said) == (1 if asks else 0)
