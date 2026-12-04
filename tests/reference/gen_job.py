"""Reference for a whole job's steps after the analysis (src/engine: `vsg merge`): the Python app's own job, run on
made files, gives the answers.

    cd python && HIP_VISIBLE_DEVICES=0 QT_QPA_PLATFORM=offscreen <python with the app's packages> ../tests/reference/gen_job.py

Writes tests/data/job.json. The files are job_media's (three sources of one programme, in build/reference-work/job).
For every case:

  * the job is set up as a user sets it up: the steps of the case done in the Python app's own set-up window
    (gen_layouts.run_setup), the layout saved by its layout manager and read back as its queue reads it;
  * the Python job is run on it as its worker runs it (Orchestrator.run with and_merge), up to the step named in
    STOP_BEFORE: the steps before it run for real, and what they leave is written down:
      - every line the job logs (a file's folder written as {MEDIA}, the job's work folder as {TEMP});
      - the delays, the container delays, the layout as the extraction leaves it;
      - every plan item: its track, its file, what was ticked on it;
      - every file in the work folder with its size and its SHA-256;
      - or the error the job ends with.

The correlation needs the GPU. It is run inside this process, held to 12 GiB, as gen_analyze.py does.

`vsg --json merge --stop-after <step>` on the same files and the same set-up must log the same lines and leave the
same plan and the same files.
"""

import copy
import hashlib
import json
import os
import re
import shutil
import sys
from pathlib import Path

os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parent.parent.parent
os.environ["PATH"] = str(ROOT / "dist" / "debug") + os.pathsep + os.environ["PATH"]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

torch.cuda.set_per_process_memory_fraction(0.75, 0)  # this machine: 12 GiB of 16

import gen_layouts  # noqa: E402  (the driver of the Python set-up window)
import job_media  # noqa: E402
import vsg_core.orchestrator.pipeline as orchestrator  # noqa: E402
from vsg_core.extraction.tracks import get_track_info_for_dialog  # noqa: E402
from vsg_core.io.runner import CommandRunner  # noqa: E402
from vsg_core.job_layouts import JobLayoutManager  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.pipeline_components.tool_validator import ToolValidator  # noqa: E402
from vsg_qt.job_queue_dialog.logic import JobQueueLogic  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "job"
MEDIA = WORK / "media"
# The step the reference stops before: everything before it has run. It moves on as the native steps are built.
STOP_BEFORE = "AudioProcessingStep"

S1, S2, S3 = "s1.mkv", "s2.mkv", "s3.mka"
VIDEO, EVERY1 = {"add": ["Source 1", 0]}, [{"add": ["Source 1", n]} for n in range(5)]
# name, the files of Source 1, 2, ..., settings that differ from the defaults (by the Python names), the set-up's steps,
# rows put into the layout by hand after it was read (what no set-up window makes), whether the job has a layout at all
CASES = [
    ("one source, every track", [S1], {}, EVERY1 + [{"attachments": ["Source 1"]}], [], True),
    ("one source, what is ticked on a row", [S1], {},
     EVERY1 + [{"default": 2}, {"name": 2}, {"forced": 4}, {"options": [1, {"convert_to_flac": True}]},
               {"options": [3, {"rescale": True, "size_multiplier": 1.2, "custom_lang": "jpn", "custom_name": "Vollständig"}]},
               {"options": [4, {"convert_to_ass": True}]}, {"move": [4, -1]}], [], True),
    ("two sources", [S1, S2], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]},
      {"add": ["Source 2", 5]}, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}, {"options": [7, {"perform_ocr": True}]},
      {"attachments": ["Source 1", "Source 2"]}], [], True),
    ("two sources, negative delays allowed", [S1, S2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 2", 4]}], [], True),
    ("three sources, a source that comes first", [S1, S2, S3], {},
     [VIDEO, {"add": ["Source 1", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 3", 0]}], [], True),
    ("only subtitles of another source", [S1, S2], {}, [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 4]}, {"add": ["Source 2", 5]}], [], True),
    ("a signs track beside the track it is made of", [S1, S2], {},
     [VIDEO, {"add": ["Source 2", 4]}, {"signs": ["Source 2", 4]}], [], True),
    ("a signs track alone", [S1, S2], {}, [VIDEO, {"signs": ["Source 2", 4]}], [], True),
    ("a signs track of Source 1's own subtitles", [S1], {}, [VIDEO, {"add": ["Source 1", 1]}, {"signs": ["Source 1", 3]}], [], True),
    ("a subtitle file from outside", [S1, S2], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"external": "{MEDIA}/outside.srt"}, {"add": ["External", 0]}, {"sync-to": [2, "Source 2"]}], [], True),
    # what no set-up window makes
    ("pictures of another source are left out", [S1, S2], {}, [VIDEO, {"add": ["Source 2", 1]}],
     [{"source": "Source 2", "id": 0, "type": "video", "codec_id": "V_MPEG2", "lang": "und", "name": ""}], True),
    ("a track its file has not", [S1, S2], {}, [VIDEO, {"add": ["Source 2", 1]}],
     [{"source": "Source 2", "id": 42, "type": "audio", "codec_id": "A_AC3", "lang": "eng", "name": ""}], True),
    ("pictures alone", [S1], {}, [VIDEO], [], True),
    ("Source 1's pictures start late", ["s1_late.mkv"], {}, [VIDEO, {"add": ["Source 1", 1]}], [], True),
    ("a source without sound to measure", [S1, "analysis/no_audio.mkv"], {}, [VIDEO, {"add": ["Source 1", 1]}], [], True),
    ("no layout", [S1, S2], {}, [], [], False),
]


class StopHere(BaseException):
    """Raised where the reference stops: no `except Exception` of the job takes it."""

    def __init__(self, ctx) -> None:
        super().__init__("stopped")
        self.ctx = ctx


class Stopper:
    def run(self, ctx, runner):
        raise StopHere(ctx)


def neutral(text: str, temp: str | None = None) -> str:
    if temp:
        text = text.replace(temp, "{TEMP}")
    text = text.replace(str(MEDIA), "{MEDIA}").replace(str(WORK), "{WORK}")
    # (a signs track's copy is named with a Python object's address)
    return re.sub(r"_generated_\d+\.", "_generated_N.", text)


def item_of(item, temp: str) -> dict:
    return {"source": item.track.source, "id": item.track.id, "type": item.track.type, "codec_id": item.track.props.codec_id, "lang": item.track.props.lang,
            "name": item.track.props.name, "file": neutral(str(item.extracted_path), temp) if item.extracted_path else None,
            "container_delay_ms": item.container_delay_ms, "aspect_ratio": item.aspect_ratio,
            "is_default": item.is_default, "is_forced_display": item.is_forced_display, "apply_track_name": item.apply_track_name,
            "perform_ocr": item.perform_ocr, "convert_to_ass": item.convert_to_ass, "convert_to_flac": item.convert_to_flac, "rescale": item.rescale,
            "size_multiplier": item.size_multiplier, "style_patch": item.style_patch, "font_replacements": item.font_replacements, "sync_to": item.sync_to,
            "custom_lang": item.custom_lang, "custom_name": item.custom_name, "is_generated": item.is_generated, "source_track_id": item.source_track_id,
            "filter_config": item.filter_config, "original_style_list": item.original_style_list, "is_preserved": item.is_preserved}


def files_of(temp: Path) -> dict:
    out = {}
    for path in sorted(temp.rglob("*")):
        if path.is_file() and path.name != "pipeline_audit_trail.json":
            out[neutral(str(path.relative_to(temp)))] = [path.stat().st_size, hashlib.sha256(path.read_bytes()).hexdigest()]
    return out


def main() -> None:
    shutil.rmtree(WORK / "temp", ignore_errors=True)
    shutil.rmtree(WORK / "layouts", ignore_errors=True)
    job_media.build(MEDIA, ROOT / "dist" / "debug" / "ffmpeg")
    manager = JobLayoutManager(str(WORK / "layouts"), log_callback=lambda message: None)
    runner = CommandRunner(AppSettings(), lambda message: None)
    tools = {t: shutil.which(t) for t in ["mkvmerge", "mkvextract", "ffmpeg", "ffprobe"]}
    gen_layouts.dialog_ui.quick_probe = gen_layouts.compat.quick_probe  # the real one: the files are real
    setattr(orchestrator, STOP_BEFORE, Stopper)
    logic = JobQueueLogic.__new__(JobQueueLogic)
    cases = []
    for name, files, changed, steps, by_hand, has_layout in CASES:
        sources = {f"Source {i + 1}": str(MEDIA / file) for i, file in enumerate(files)}
        steps = json.loads(json.dumps(steps).replace("{MEDIA}", str(MEDIA)))
        saved = None
        manual_layout, attachment_sources, source_settings, chapter_source = None, [], {}, "Source 1"
        if has_layout:
            info = get_track_info_for_dialog(sources, runner, tools)
            done = gen_layouts.run_setup(manager, name, info, steps, sources=sources)
            assert done["refused"] == [], (name, done["refused"])
            saved = done["file"]
            layout = manager.load_job_layout(manager.generate_job_id(sources))
            assert layout is not None, name
            # (the queue: the saved rows in the user's order, as its window takes them)
            manual_layout = logic._convert_enhanced_to_dialog_format(layout["enhanced_layout"]) + copy.deepcopy(by_hand)
            attachment_sources = layout.get("attachment_sources", [])
            source_settings = layout.get("source_settings", {})
            chapter_source = layout.get("chapter_source", "Source 1")

        settings = AppSettings()
        settings.temp_root = str(WORK / "temp")
        settings.output_folder = str(WORK / "out")
        settings.logs_folder = str(WORK / "logs")
        settings.correlation_run_in_subprocess = False
        for key, value in changed.items():
            setattr(settings, key, value)
        lines: list[str] = []
        shutil.rmtree(WORK / "temp", ignore_errors=True)
        ctx, error, kind = None, None, None
        try:
            if manual_layout is None:
                # (JobPipeline.run_job: a merge without a layout never reaches the steps)
                lines.append("[ERROR] Manual layout required for merge.")
                error, kind = "Manual layout required for merge.", "refused"
            else:
                orchestrator.Orchestrator().run(settings=settings, tool_paths=ToolValidator.validate_tools(), log=lines.append, progress=lambda value: None,
                                                sources=sources, and_merge=True, output_dir=str(WORK / "out"), manual_layout=copy.deepcopy(manual_layout),
                                                attachment_sources=attachment_sources, source_settings=source_settings, chapter_source=chapter_source)
                raise AssertionError(f"{name}: the job ran past {STOP_BEFORE}")
        except StopHere as stop:
            ctx = stop.ctx
        except Exception as failure:  # noqa: BLE001
            error, kind = str(failure), type(failure).__name__
        temps = sorted((WORK / "temp").glob("orch_*")) if (WORK / "temp").exists() else []
        temp = str(temps[0]) if temps else None
        case = {"name": name, "files": files, "settings": changed, "steps": json.loads(neutral(json.dumps(steps))), "by_hand": by_hand, "has_layout": has_layout,
                "saved_layout": json.loads(neutral(json.dumps(saved))) if saved else None,
                "manual_layout": json.loads(neutral(json.dumps(manual_layout))) if manual_layout is not None else None,
                "attachment_sources": attachment_sources, "source_settings": source_settings, "chapter_source": chapter_source,
                "log": [neutral(line, temp) for line in lines], "error": neutral(error, temp) if error else None, "error_kind": kind,
                "files_left": files_of(Path(temp)) if temp else {}}
        if ctx is not None:
            case["delays"] = {"source_delays_ms": ctx.delays.source_delays_ms, "raw_source_delays_ms": ctx.delays.raw_source_delays_ms,
                              "global_shift_ms": ctx.delays.global_shift_ms, "raw_global_shift_ms": ctx.delays.raw_global_shift_ms}
            case["container_delays"] = {source: {str(tid): delay for tid, delay in delays.items()} for source, delays in ctx.container_delays.items()}
            case["layout_after"] = json.loads(neutral(json.dumps(ctx.manual_layout)))
            case["items"] = [item_of(item, temp) for item in ctx.extracted_items]
            case["global_shift_is_required"] = ctx.global_shift_is_required
        cases.append(case)
        print(f"  {name:48s} {'stopped before ' + STOP_BEFORE if ctx is not None else 'ended: ' + (error or '').splitlines()[0][:70]}")
    target = ROOT / "tests" / "data" / "job.json"
    target.write_text(json.dumps({"made_with": {"torch": torch.__version__, "card": torch.cuda.get_device_name(0)}, "stop_before": STOP_BEFORE, "cases": cases},
                                 indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
