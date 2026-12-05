"""Reference for a whole merge (src/engine: `vsg merge` to its end): the Python app's own job, run on made files to its
output file, gives the answers.

    cd python && HIP_VISIBLE_DEVICES=0 QT_QPA_PLATFORM=offscreen <python with the app's packages> ../tests/reference/gen_merge.py

Writes tests/data/merge.json. With words after it, only the cases whose names hold one of them are run, what each logged
is printed, and nothing is written. The files are job_media's, the set-up is done as gen_job.py does it (the Python
app's own set-up window, the layout read back as its queue reads it). For every case the job is run as the Python
worker runs it (JobPipeline.run_job with and_merge), and written down are

  * every line the job logged (a file's folder written as {MEDIA}, the work folder as {TEMP}, the output folder as
    {OUT});
  * mkvmerge's options as the job handed them over;
  * the result the job gave (its status, its output, its delays, what was made FLAC, what was not, its error);
  * the output file taken apart again (job_media.output_facts): what mkvmerge lists of it, and every track's data
    and block times;
  * that nothing of the work folder is left.

The cases stay inside what the native job does so far. The final audit is the Python job's own, run to its end (the
reference only takes a look at the job on the way in: the options, the attachments); its lines are in the log and what
it found is in the result. Most cases say "None" for the chapters (they were written before the chapters step); the
last ones take Source 1's or another source's.

The correlation needs the GPU. It is run inside this process, held to 12 GiB, as gen_job.py does (imported here).

`vsg --json merge` on the same files and the same set-up must log the same lines, hand mkvmerge the same options and
leave an output that comes apart into the same pieces.
"""

import copy
import json
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fixed_here  # noqa: E402
import gen_job  # noqa: E402  (the environment, the set-up's driver, the made files)
import job_media  # noqa: E402
import torch  # noqa: E402
import vsg_core.pipeline as pipeline  # noqa: E402
from vsg_core.reporting import DebugOutputManager, DebugPathResolver  # noqa: E402

ROOT, WORK, MEDIA = gen_job.ROOT, gen_job.WORK, gen_job.MEDIA
S1, S2, S3, CODECS, VIDEO = gen_job.S1, gen_job.S2, gen_job.S3, gen_job.CODECS, gen_job.VIDEO
NO_CHAPTERS = {"chapters": "None"}
# the style editor's records put on a row (gen_job.ROW_EDITS says how): by case, the row and its fields
ROW_EDITS = {"subtitle rows worked on: restyled with a font of the user's, SubRip as ASS, a signs track": {
    2: gen_job.ROW_EDITS["style changes, a font of the user's, Rescale and a bigger size"][2],
    4: {"filter_config": {"filter_mode": "include", "filter_styles": ["Signs", "OP Romaji"], "forced_include": [0], "forced_exclude": []}}}}
# name, the files of Source 1, 2, ..., settings that differ from the defaults (by the Python names), the set-up's steps
CASES = [
    ("one file: pictures, sound, its font", [S1], {},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 2]}, {"attachments": ["Source 1"]}, NO_CHAPTERS]),
    ("pictures alone", [S1], {}, [VIDEO, NO_CHAPTERS]),
    ("two sources: what is ticked on a row, names and languages, fonts of both", [S1, S2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, {"add": ["Source 1", 2]},
      {"options": [1, {"convert_to_flac": True, "custom_name": "Japanisch"}]}, {"options": [2, {"custom_lang": "jpn", "custom_name": "Später"}]},
      {"default": 3}, {"name": 5}, {"attachments": ["Source 1", "Source 2"]}, NO_CHAPTERS]),
    ("three sources, everything moved later, the end trimmed", [S1, S2, S3], {"trim_audio_to_video_duration": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 2]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 3", 0]},
      {"add": ["Source 3", 1]}, {"add": ["Source 3", 2]}, {"add": ["Source 3", 3]}, {"options": [3, {"convert_to_flac": True}]}, NO_CHAPTERS]),
    ("every codec, cut at the start", [S1, CODECS], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}] + [{"add": ["Source 2", n]} for n in range(1, 12)] + [{"options": [n, {"convert_to_flac": True}]} for n in (8, 11)]
     + [NO_CHAPTERS]),
    ("every codec, moved later", [S1, CODECS, S3], {}, [VIDEO] + [{"add": ["Source 2", n]} for n in range(1, 12)] + [{"add": ["Source 3", 0]}, NO_CHAPTERS]),
    ("dialogue normalisation: taken out by the app where it cuts", [S1, CODECS], {"sync_mode": "allow_negative", "apply_dialog_norm_gain": True},
     [VIDEO, {"add": ["Source 1", 2]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, NO_CHAPTERS]),
    ("subtitle rows that are passed on as they are", [S1, S2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 1", 3]}, {"add": ["Source 1", 4]}, {"add": ["Source 2", 4]}, {"add": ["Source 2", 5]},
      {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}, {"external": "{MEDIA}/outside.srt"}, {"add": ["External", 0]}, {"sync-to": [8, "Source 2"]},
      {"default": 4}, {"forced": 3}, {"name": 4}, NO_CHAPTERS]),
    ("subtitle rows moved later with the rest", [S1, S2], {},
     [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 1", 3]}, {"add": ["Source 2", 4]}, {"add": ["Source 2", 6]}, NO_CHAPTERS]),
    ("mkvmerge's options shown in the log", [S1], {"log_show_options_json": True, "log_show_options_pretty": True},
     [VIDEO, {"add": ["Source 1", 2]}, {"attachments": ["Source 1"]}, NO_CHAPTERS]),
    ("subtitle rows worked on: restyled with a font of the user's, SubRip as ASS, a signs track", [S1, S2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 4]}, {"add": ["Source 1", 4]}, {"signs": ["Source 2", 4]},
      {"options": [2, {"rescale": True, "size_multiplier": 1.5}]}, {"options": [3, {"convert_to_ass": True}]}, {"attachments": ["Source 1"]}, NO_CHAPTERS]),
    ("the delay put into the lines of the text tracks", [S1, S2], {"time_based_use_raw_values": True},
     [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 1", 3]}, {"add": ["Source 2", 4]}, {"add": ["Source 1", 4]}, {"default": 3}, NO_CHAPTERS]),
    ("video-verified: subtitles moved by what the pictures say, a frame more than the sound", [gen_job.P1, "p2_frame.mkv"],
     {**gen_job.VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 1", 2]}, {"add": ["Source 1", 3]}, NO_CHAPTERS]),
    ("video-verified: everything moved later", [gen_job.P1, gen_job.P2], gen_job.VERIFIED,
     [VIDEO, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 1", 2]}, NO_CHAPTERS]),
    ("image tracks read by OCR: the text, the original kept beside it, the user's font attached", [S1, S2],
     {"sync_mode": "allow_negative", "ocr_font_name": "Find Alpha"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}, {"options": [2, {"perform_ocr": True}]},
      {"options": [3, {"perform_ocr": True}]}, {"name": 2}, {"attachments": ["Source 1"]}, NO_CHAPTERS]),
    ("video-verified: image tracks moved by whole frames, a frame more than the sound", [gen_job.P1, "p2_frame.mkv"],
     {**gen_job.VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}, NO_CHAPTERS]),
    ("the delay put into image tracks, everything moved later", [S1, S2, S3], {"time_based_use_raw_values": True},
     [VIDEO, {"add": ["Source 3", 0]}, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}, NO_CHAPTERS]),
    ("an AC-3 track with a broken frame: mkvmerge warns, and the job fails", [S1, "s2_damaged.mkv"], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 2", 3]}, NO_CHAPTERS]),
    # ---- chapters ----
    ("Source 1's chapters, snapped to keyframes and renamed, everything moved later", [S1, S2], {"snap_chapters": True, "rename_chapters": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}]),
    ("another source's chapters, moved by the sound's delay", [gen_job.P1, gen_job.P2], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"chapters": "Source 2"}]),
    ("another source's chapters, moved by what its pictures say", [gen_job.P1, "p2_frame.mkv"], {**gen_job.VERIFIED, "sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 2]}, {"chapters": "Source 2"}]),
    ("another source's chapters, and it has none: Source 1's", [gen_job.P1, "p2_bare.mkv"], {"sync_mode": "allow_negative"},
     [VIDEO, {"add": ["Source 1", 1]}, {"chapters": "Source 2"}]),
    # ---- the debug folder ----
    ("debug reports: the frame audit's, the frame matcher's, the moved image tracks'", [gen_job.P1, "p2_frame.mkv"],
     {**gen_job.VERIFIED, "sync_mode": "allow_negative", "video_verified_frame_audit": True, "video_verified_debug_report": True, "bitmap_timing_debug_report": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 1", 3]}, {"add": ["Source 2", 3]}, {"add": ["Source 2", 4]}, NO_CHAPTERS]),
    ("debug folder: tracks read by OCR, an image track moved by the sound's delay", [S1, S2],
     {"sync_mode": "allow_negative", "ocr_debug_output": True, "bitmap_timing_debug_report": True, "time_based_use_raw_values": True, "video_verified_frame_audit": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 6]}, {"add": ["Source 2", 7]}, {"options": [2, {"perform_ocr": True}]}, NO_CHAPTERS]),
    # ---- the final audit's frame-by-frame check of the tracks cut in their codec ----
    ("every codec, cut at the start, every cut track taken out of the output again", [S1, CODECS],
     {"sync_mode": "allow_negative", "verify_passthrough_frames": True},
     [VIDEO, {"add": ["Source 1", 1]}] + [{"add": ["Source 2", n]} for n in range(1, 12)] + [NO_CHAPTERS]),
    ("the end trimmed, every cut track taken out of the output again", [S1, S2, S3], {"trim_audio_to_video_duration": True, "verify_passthrough_frames": True},
     [VIDEO, {"add": ["Source 1", 1]}, {"add": ["Source 2", 1]}, {"add": ["Source 2", 2]}, {"add": ["Source 3", 1]}, {"add": ["Source 3", 2]}, NO_CHAPTERS]),
]


def neutral(text: str, temp: str | None, out: Path) -> str:
    return gen_job.neutral(text.replace(str(out), "{OUT}"), temp)


def watch_the_job(held: dict) -> None:
    """Has the Python job note, before its final audit, how it stands once its output is written."""
    audit = pipeline.ResultAuditor.audit_output

    def look(output_file, context, runner, log_callback):
        held.update(tokens=list(context.tokens), temp=str(context.temp_dir), output_there=Path(output_file).is_file(),
                    attachments=[str(a) for a in (context.attachments or [])], context=context)
        return audit(output_file, context, runner, log_callback)

    pipeline.ResultAuditor.audit_output = staticmethod(look)


def run_case(driver, ocr, held: dict, number: int, case: tuple, row_edits: dict | None) -> dict:
    """One case: the job set up and merged. What is written down of it (held: what watch_the_job() noted, for what a
    caller writes down besides)."""
    name, files, changed, steps = case
    sources, steps, saved, manual_layout, attachment_sources, source_settings, chapter_source = driver.set_up(name, files, steps, [], True, row_edits)
    settings = gen_job.settings_with(changed)
    out = gen_job.WORK / "merged" / f"{number:02d}"
    shutil.rmtree(out, ignore_errors=True)
    shutil.rmtree(gen_job.WORK / "temp", ignore_errors=True)
    shutil.rmtree(gen_job.WORK / "logs", ignore_errors=True)
    (gen_job.WORK / "logs").mkdir(parents=True)
    if ocr is not None:
        ocr.answers.clear()
    held.clear()
    lines: list[str] = []
    # (the job's debug folder, as the Python worker hands it to every job: made only where a debug setting is on)
    debug_paths = DebugOutputManager(output_dir=out, is_batch=False, settings=settings).register_job(
        DebugPathResolver.sanitize_job_name(sources["Source 1"]))
    result = pipeline.JobPipeline(settings, lines.append, lambda value: None).run_job(
        sources=sources, and_merge=True, output_dir_str=str(out), manual_layout=copy.deepcopy(manual_layout),
        attachment_sources=attachment_sources, source_settings=source_settings, chapter_source=chapter_source, debug_paths=debug_paths)
    temp = held.get("temp")
    if temp is None:
        temps = [line.split("Trail created: ")[1] for line in lines if "[Audit] Trail created: " in line]
        temp = str(Path(temps[0]).parent) if temps else None
    say = lambda text: neutral(text, temp, out)  # noqa: E731
    case = {"name": name, "files": files, "settings": changed, "steps": json.loads(gen_job.neutral(json.dumps(steps))),
            "saved_layout": json.loads(gen_job.neutral(json.dumps(saved))), "chapter_source": chapter_source, "attachment_sources": attachment_sources,
            "row_edits": {str(row): fields for row, fields in (row_edits or {}).items()}, "ocr_answers": dict(ocr.answers) if ocr is not None else {},
            "log": [say(line) for line in lines],
            "result": {"status": result.status, "name": result.name, "output": say(result.output) if result.output else None, "error": say(result.error) if result.error else None,
                       "delays": result.delays, "issues": result.issues,
                       "audit": [[issue.auditor, issue.severity, say(issue.message)] for issue in result.audit_details],
                       "flac_conversions": result.flac_conversions, "flac_conversion_skips": result.flac_conversion_skips,
                       "flac_conversion_failures": [say(entry) for entry in result.flac_conversion_failures]},
            "tokens": [say(token) for token in held.get("tokens", [])] or None,
            "attachments": [say(a) for a in held.get("attachments", [])],
            "work_folder_left": bool(temp and Path(temp).exists()), "debug": job_media.debug_facts(out / "debug"),
            "files_in_output_folder": sorted(p.name for p in out.iterdir() if p.name != "debug") if out.exists() else []}
    if result.status == "Merged":
        assert held["output_there"] and Path(result.output).is_file(), name
        case["output"] = job_media.output_facts(Path(result.output), gen_job.WORK / "apart" / f"{number:02d}")
    print(f"  {name:70s} {result.status}{': ' + (result.error or '').splitlines()[0][:60] if result.error else ''}")
    return case


def main() -> None:
    fixed_here.apply()  # (the rules fixed in the native app: tests/reference/fixed_here.py)
    driver = gen_job.Driver()
    ocr = gen_job.OcrStandIn()
    held: dict = {}
    watch_the_job(held)
    cases = []
    only = sys.argv[1:]
    for number, entry in enumerate(CASES):
        name = entry[0]
        if only and not any(word in name for word in only):
            continue
        case = run_case(driver, ocr, held, number, entry, ROW_EDITS.get(name))
        cases.append(case)
        if only:
            print("\n".join(case["log"]), json.dumps(case["tokens"]), sep="\n")
    if only:
        return
    target = ROOT / "tests" / "data" / "merge.json"
    target.write_text(json.dumps({"made_with": {"torch": torch.__version__, "card": torch.cuda.get_device_name(0)}, "cases": cases}, indent=1, ensure_ascii=False) + "\n",
                      encoding="utf-8")
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
