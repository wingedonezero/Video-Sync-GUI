"""Reference for a whole merge with a stepped source (stepping correction in the job, to the output file): the Python
app's own job, run on made files to its output file, gives the answers.

    cd python && HIP_VISIBLE_DEVICES=0 QT_QPA_PLATFORM=offscreen <python with the app's packages> ../tests/reference/gen_merge_stepping.py

Writes tests/data/merge_stepping.json. With words after it, only the cases whose names hold one of them are run, what
each logged is printed, and nothing is written. The files are stepping_job_media's; everything is done as gen_merge.py
does it (the same things written down of every case: the lines, mkvmerge's options, the job's result, the output file
taken apart again), with the speech model handed over as gen_job_stepping.py hands it over (this machine's copy:
nothing is fetched). Of a stepped source besides: the notes the job's result carries of its correction.

The correlation needs the GPU. It is run inside this process, held to 12 GiB, as gen_job.py does.
"""

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_job_stepping as stepped  # noqa: E402  (the made files' folder, the driver, the speech model; before gen_merge, which reads the folders)
import gen_job  # noqa: E402
import gen_merge  # noqa: E402
import torch  # noqa: E402
import vsg_core.correction.stepping.silero_vad as silero  # noqa: E402

ROOT = gen_job.ROOT
S1, STEPPED, THREE = stepped.S1, stepped.STEPPED, stepped.THREE
ON, EARLIER, VIDEO, OWN_SOUND = stepped.ON, stepped.EARLIER, stepped.VIDEO, stepped.OWN_SOUND
# name, the files of Source 1 and 2, settings that differ from the defaults (by the Python names), the set-up's steps
CASES = [
    ("a stepped source's sound and subtitles, everything moved later", [S1, STEPPED], ON,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("negative delays allowed, the corrected tracks and the kept originals named, one of them the default track", [S1, STEPPED],
     {**EARLIER, "stepping_corrected_track_label": "Corrected", "stepping_preserved_track_label": "As on the disc"},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"default": 3}, {"name": 2}, {"name": 3}]),
    ("three parts, only the sound edited", [S1, THREE], EARLIER, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("a stepped source's subtitles alone", [S1, STEPPED], ON, [VIDEO, OWN_SOUND, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("the corrected track trimmed to the video's end", ["step1_short.mkv", STEPPED], {**ON, "trim_audio_to_video_duration": True},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]),
    ("the source's end is another recording: not corrected, and said", [S1, "step2_other_end.mkv"], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("sound where Source 1 is silent: corrected, with a note", [S1, "step2_filled.mkv"], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("stepping correction switched off", [S1, STEPPED], {**ON, "stepping_enabled": False}, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]),
    ("the pictures are H.264: a scene change inside the silence", ["step1_h264.mkv", "step2_h264.mkv"], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("a stepped track asked to be FLAC", [S1, STEPPED], EARLIER,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"options": [2, {"convert_to_flac": True}]}]),
]


def main() -> None:
    stepped.fixed_here.apply()
    model = stepped.speech_model()
    silero.ensure_silero_model = lambda log=None: model
    driver = stepped.Driver()
    held: dict = {}
    gen_merge.watch_the_job(held)
    cases = []
    only = sys.argv[1:]
    for number, entry in enumerate(CASES):
        if only and not any(word in entry[0] for word in only):
            continue
        case = gen_merge.run_case(driver, None, held, number, entry, None)
        ctx = held.get("context")
        # what the job's result carries of the correction (JobResult.stepping_quality_issues), and what it left
        case["stepping"] = None if ctx is None else {
            "corrected": sorted(ctx.stepping_corrections), "edls": {source: len(edl) for source, edl in ctx.stepping_edls.items()},
            "issues": [{"source": i["source"], "issue_type": i["issue_type"], "severity": i["severity"], "message": i["message"]}
                       for i in ctx.stepping_quality_issues]}
        cases.append(case)
        if only:
            print("\n".join(case["log"]), json.dumps(case["tokens"]), sep="\n")
    if only:
        return
    target = ROOT / "tests" / "data" / "merge_stepping.json"
    target.write_text(json.dumps({"made_with": {"torch": torch.__version__, "card": torch.cuda.get_device_name(0)}, "cases": cases}, indent=1, ensure_ascii=False) + "\n",
                      encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
