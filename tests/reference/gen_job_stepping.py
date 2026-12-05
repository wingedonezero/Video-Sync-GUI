"""Reference for a job with a stepped source (stepping correction in the job: src/engine): the Python app's own job,
run on made files, gives the answers.

    cd python && HIP_VISIBLE_DEVICES=0 QT_QPA_PLATFORM=offscreen <python with the app's packages> ../tests/reference/gen_job_stepping.py

Writes tests/data/job_stepping.json. With words after it, only the cases whose names hold one of them are run, what
each logged is printed, and nothing is written. The files are stepping_job_media's (a Source 1 and sources whose
delay against it changes where the programme is silent, in build/reference-work/job_stepping).

Everything is done as gen_job.py does it (the job set up in the Python app's own set-up window, the Python job run
as its worker runs it, stopped before the step named in STOP_BEFORE; the same things written down of it), and of a
stepped source besides: what the analysis noted of it for the correction.

Nothing is fetched: the speech model the correction asks for is not looked for outside this machine (NO_FETCH).

The correlation needs the GPU. It is run inside this process, held to 12 GiB, as gen_job.py does.
"""

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_job  # noqa: E402  (sets the environment up, holds the GPU's memory)
import stepping_job_media  # noqa: E402
import torch  # noqa: E402
import vsg_core.correction.stepping.silero_vad as silero  # noqa: E402
import vsg_core.orchestrator.pipeline as orchestrator  # noqa: E402

ROOT = gen_job.ROOT
WORK = ROOT / "build" / "reference-work" / "job_stepping"
gen_job.WORK, gen_job.MEDIA = WORK, WORK / "media"
# The step the reference stops before: it moves on as the native steps are built.
STOP_BEFORE = "AudioProcessingStep"

S1, STEPPED, THREE, PLAIN = "step1.mkv", "step2.mkv", "step2_three.mkv", "step2_plain.mkv"
# Stepping correction on, and what lets files of forty seconds be told apart into parts: windows of two seconds, and a
# part's shortest length the user's own (the usual limit is twenty seconds)
FINE = {"dense_window_s": 2.0, "dense_hop_s": 0.5, "stepping_quality_mode": "custom", "stepping_min_cluster_duration_s": 5.0}
ON = {"stepping_enabled": True, **FINE}
VIDEO, OWN_SOUND = {"add": ["Source 1", 0]}, {"add": ["Source 1", 1]}
# name, the files of Source 1 and 2, settings that differ from the defaults (by the Python names), the set-up's steps
CASES = [
    ("a stepped source's sound and subtitles", [S1, STEPPED], ON,
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("a stepped source's sound and subtitles, negative delays allowed", [S1, STEPPED], {**ON, "sync_mode": "allow_negative"},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("three parts, only the sound edited", [S1, THREE], {**ON, "sync_mode": "allow_negative"}, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
    ("a stepped source's subtitles alone", [S1, STEPPED], ON, [VIDEO, OWN_SOUND, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}]),
    ("a stepped source nothing is taken from", [S1, STEPPED], ON, [VIDEO, OWN_SOUND]),
    ("stepping correction switched off", [S1, STEPPED], FINE, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]),
    ("parts too short for the usual limits", [S1, STEPPED], {"stepping_enabled": True, "dense_window_s": 2.0, "dense_hop_s": 0.5},
     [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}]),
    ("a source without steps", [S1, PLAIN], ON, [VIDEO, OWN_SOUND, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}]),
]


class Driver(gen_job.Driver):
    build_media = staticmethod(stepping_job_media.build)


def no_fetch(*args, **more):
    raise RuntimeError("the reference fetches nothing: the speech model is not looked for outside this machine")


def flags_of(ctx, temp: str) -> dict:
    """What the analysis noted of each stepped source for its correction (Context.segment_flags)."""
    return {key: {"subs_only": flag["subs_only"], "base_delay": flag["base_delay"], "valid_clusters": sorted(int(c) for c in flag["valid_clusters"]),
                  "invalid_clusters": sorted(int(c) for c in flag["invalid_clusters"]), "correction_mode": flag["correction_mode"],
                  "fallback_mode": flag["fallback_mode"],
                  "stepping_data_path": gen_job.neutral(flag["stepping_data_path"], temp) if flag.get("stepping_data_path") else None}
            for key, flag in ctx.segment_flags.items()}


def main() -> None:
    silero.ensure_silero_model = no_fetch
    driver = Driver()
    real = {STOP_BEFORE: getattr(orchestrator, STOP_BEFORE)}
    cases = []
    only = sys.argv[1:]
    for name, files, changed, steps in CASES:
        if only and not any(word in name for word in only):
            continue
        case, ctx, temp = gen_job.run_case(driver, None, (name, files, changed, steps, [], True), STOP_BEFORE, real)
        if ctx is not None:
            case["stepping"] = {"flags": flags_of(ctx, temp), "sources": ctx.stepping_sources, "detected_disabled": ctx.stepping_detected_disabled,
                                "detected_separated": ctx.stepping_detected_separated}
        cases.append(case)
        if only:
            print("\n".join(case["log"]), case["error"], sep="\n")
        print(f"  {name:64s} {'stopped before ' + STOP_BEFORE if ctx is not None else 'ended: ' + (case['error'] or '').splitlines()[0][:70]}")
    if only:
        return
    target = ROOT / "tests" / "data" / "job_stepping.json"
    target.write_text(json.dumps({"made_with": {"torch": torch.__version__, "card": torch.cuda.get_device_name(0)}, "stop_before": STOP_BEFORE, "cases": cases},
                                 indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
