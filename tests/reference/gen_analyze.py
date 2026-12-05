"""Reference for a job's analysis (src/engine/analyze.cpp, `vsg analyze`): the
Python app's own job, run to analyse only, gives the answers.

    cd tests/reference && HIP_VISIBLE_DEVICES=0 <python with the app's packages> gen_analyze.py

Writes tests/data/analyze.json. The files are made by analyze_media.py (with
the ffmpeg of dist/debug and the machine's mkvmerge) in
build/reference-work/analyze, and the Python app is given that same ffmpeg; for every case JobPipeline.run_job is called
with and_merge=False, as the main window's "Analyze Only" does, and kept are

  * every line the job logs, in order (a file's folder written as {MEDIA});
  * the result: its status, the delays, the error, the sources with steps,
    and the record of how steady each source's delays were.

The correlation needs the GPU. It is run inside this process
(correlation_run_in_subprocess off) so that the memory it may take can be
held to 12 GiB; the Python app's own default starts a process for it and
logs one more line saying so.

`vsg --json analyze` on the same files must log the same lines and give the
same delays.
"""

import json
import os
import sys
from pathlib import Path

os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")
ROOT = Path(__file__).resolve().parent.parent.parent
# The Python app runs the ffmpeg it finds on PATH (its "FFmpeg folder" setting puts one first): ours, as the native app
# runs its own. Another FFmpeg decodes the same pictures to slightly other values, and VideoDiff measures pictures.
os.environ["PATH"] = str(ROOT / "dist" / "debug") + os.pathsep + os.environ["PATH"]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

torch.cuda.set_per_process_memory_fraction(0.75, 0)  # this machine: 12 GiB of 16

import analyze_media  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.pipeline import JobPipeline  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "analyze"
MEDIA = WORK / "media"


def main() -> None:
    analyze_media.build(MEDIA, ROOT / "dist" / "debug" / "ffmpeg")
    cases = []
    for name, files, changed in analyze_media.CASES:
        settings = AppSettings()
        settings.temp_root = str(WORK / "temp")
        settings.output_folder = str(WORK / "out")
        settings.logs_folder = str(WORK / "logs")
        settings.correlation_run_in_subprocess = False
        for native, value in changed.items():
            setting = analyze_media.PYTHON_NAMES[native]
            # (a number is given as the kind of number the Python setting is)
            setattr(settings, setting, {"true": True, "false": False}.get(value, type(getattr(settings, setting))(value)))
        lines: list[str] = []
        job = JobPipeline(settings, lines.append, lambda value: None)
        sources = {f"Source {i + 1}": str(MEDIA / file) for i, file in enumerate(files)}
        source_settings = analyze_media.SOURCE_SETTINGS.get(name)
        result = job.run_job(sources=sources, and_merge=False, output_dir_str=str(WORK / "out" / name.replace(" ", "_")),
                             source_settings=source_settings)
        cases.append({"name": name, "files": files, "settings": changed, "source_settings": source_settings,
                      "log": [line.replace(str(MEDIA), "{MEDIA}").replace(str(WORK), "{WORK}") for line in lines],
                      "result": {"status": result.status, "name": result.name, "delays": result.delays, "error": result.error,
                                 "stepping_sources": result.stepping_sources, "stepping_detected_disabled": result.stepping_detected_disabled,
                                 "stepping_detected_separated": result.stepping_detected_separated,
                                 # how steady each measured source's delays were, as the batch report gets it
                                 "sync_stability": result.sync_stability_issues}})
        print(f"  {name:45s} {result.status:9s} {result.delays}  {(result.error or '').splitlines()[0] if result.error else ''}")
    target = ROOT / "tests" / "data" / "analyze.json"
    target.write_text(json.dumps({"made_with": {"torch": torch.__version__, "card": torch.cuda.get_device_name(0)}, "cases": cases}, indent=1,
                                 ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
