"""Reference for `vsg video-verify` (the whole of video-verified sync's
measurement: frames read, described on the GPU, matched): the Python app's
own code, run for real, gives the answers.

    cd tests/reference && HIP_VISIBLE_DEVICES=0 <python with the app's packages> gen_video_verify.py

Writes tests/data/video_verify.json. Each case is a pair of small videos made
here by the native app's own ffmpeg, and the Python app's
preprocessing._calculate_offset_for_method run on them in this process:
VapourSynth reads the frames, the real PHashBackend and SscdMixupBackend
describe them on the GPU, the real matcher and cross-check do the rest.
Recorded: the delay, the whole "details" of the match, the log, the report.

tests/test_gpu_video_verify.py makes the same videos and requires the
command to give the same, to the last bit of every score (the times a run
took are left out of the comparison).

Like tests/data/frame_descriptors.json, the numbers depend on torch, on the
card's own libraries and on the SSCD model file: the file records them.
"""

import hashlib
import json
import math
import os
import subprocess
import sys
import types
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")

import torch  # noqa: E402

from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.video_verified import preprocessing  # noqa: E402
from vsg_core.subtitles.sync_mode_plugins.video_verified.backends import sscd_mixup  # noqa: E402

torch.cuda.set_per_process_memory_fraction(0.75, 0)  # this machine: 12 GiB of 16
FFMPEG = ROOT / "dist" / "debug" / "ffmpeg"
WORK = ROOT / "build" / "reference-tmp" / "video_verify"
SSCD_DIR = Path.home() / "Applications" / "Media Tools" / "My Programs" / "Video-Sync-GUI" / "models" / "sscd"
SSCD_FILE = SSCD_DIR / "sscd_disc_mixup.torchscript.pt"


def video(name, source="mandelbrot", size="320x180", rate="24000/1001", frames=300, filters="", codec=("-c:v", "ffv1"), pix="yuv420p", extra=()):
    """One video: its name and the ffmpeg arguments after the program's name, less the output path."""
    vf = ",".join(x for x in (filters, f"format={pix}") if x)
    return {"name": name, "args": ["-v", "error", "-y", "-nostdin", "-f", "lavfi", "-i", f"{source}=s={size}:r={rate}", "-frames:v", str(frames),
                                   "-vf", vf, "-sws_flags", "bitexact+accurate_rnd+full_chroma_int", *codec, "-threads", "1", "-bitexact",
                                   "-map_metadata", "-1", *extra]}


def cut(first):
    """The video from frame `first` on, its first frame at time 0."""
    return f"trim=start_frame={first},setpts=PTS-STARTPTS"


VIDEOS = [
    video("fractal.mkv"),
    video("fractal_from_3.mkv", frames=297, filters=cut(3)),
    video("fractal_from_7.mkv", frames=293, filters=cut(7)),
    video("fractal_lossy_from_2.mkv", frames=298, filters=cut(2), codec=("-c:v", "mpeg4", "-q:v", "6")),
    video("fractal_larger_from_1.mkv", frames=299, filters=cut(1) + ",scale=480:270:flags=bicubic"),
    video("fractal_10bit.mkv", pix="yuv420p10le"),
    video("fractal_late.mkv", filters="setpts=PTS+0.5/TB"),
    video("fractal_hole.mkv", frames=299, filters="select='not(eq(n\\,150))'", extra=("-fps_mode", "passthrough")),
    video("fractal_pal.mkv", rate="25"),
    video("fractal_short.mkv", frames=30),
    video("card.mkv", source="testsrc2"),
    video("card_from_4.mkv", source="testsrc2", frames=296, filters=cut(4)),
]

A = "sscd_mixup"
P = "phash"


def case(name, source, target, backend=A, cross=P, **more):
    return {"name": name, "source": source, "target": target, "backend": backend, "cross": cross, **more}


CASES = [
    case("same", "fractal.mkv", "fractal.mkv"),
    case("target_starts_3_later", "fractal.mkv", "fractal_from_3.mkv", total_delay_ms=-125.0),
    case("source_starts_7_later", "fractal_from_7.mkv", "fractal.mkv", total_delay_ms=292.0, global_shift_ms=100.0),
    case("lossy_target", "fractal.mkv", "fractal_lossy_from_2.mkv"),
    case("larger_target", "fractal.mkv", "fractal_larger_from_1.mkv"),
    case("ten_bit_source", "fractal_10bit.mkv", "fractal_from_3.mkv"),
    case("source_starts_late", "fractal_late.mkv", "fractal.mkv"),
    case("hole_in_source", "fractal_hole.mkv", "fractal.mkv"),
    case("hole_in_target", "fractal.mkv", "fractal_hole.mkv"),
    case("other_rate", "fractal.mkv", "fractal_pal.mkv"),
    case("too_short", "fractal_short.mkv", "fractal_short.mkv"),
    case("unrelated", "fractal.mkv", "card.mkv"),
    case("card", "card.mkv", "card_from_4.mkv"),
    case("phash_alone", "fractal.mkv", "fractal_from_3.mkv", backend=P, cross="none"),
    case("phash_first", "fractal.mkv", "fractal_lossy_from_2.mkv", backend=P, cross=A, tolerance=1),
    case("sscd_alone", "fractal_from_7.mkv", "fractal.mkv", cross="none"),
    case("small_batches", "fractal.mkv", "fractal_from_3.mkv", batch=7),
    case("small_hash", "fractal.mkv", "fractal_from_3.mkv", backend=P, cross="none", hash_size=8),
    case("more_places", "fractal.mkv", "fractal_from_3.mkv", backend=P, cross="none", positions=9, window=1),
    case("with_report", "fractal.mkv", "fractal_from_3.mkv", report=True, source_key="Source 2"),
]


class Runner:
    def __init__(self):
        self.lines = []

    def _log_message(self, msg):
        self.lines.append(msg)


def plain(x):
    """A value as JSON holds it: a number that is not finite as nothing."""
    if isinstance(x, float):
        return x if math.isfinite(x) else None
    if isinstance(x, dict):
        return {k: plain(v) for k, v in x.items()}
    if isinstance(x, (list, tuple)):
        return [plain(v) for v in x]
    return x


def run(case_, paths):
    folder = WORK / "runs" / case_["name"]
    (folder / "index").mkdir(parents=True, exist_ok=True)
    report_dir = folder / "report"
    for old in report_dir.glob("*"):
        old.unlink()
    settings = AppSettings(
        video_verified_backend=case_["backend"], video_verified_cross_check_backend=case_["cross"],
        video_verified_cross_check_tolerance_frames=case_.get("tolerance", 0),
        video_verified_window_seconds=case_.get("window", 2), video_verified_slide_range_seconds=1,
        video_verified_num_positions=case_.get("positions", 5), video_verified_batch_size=case_.get("batch", 32),
        video_verified_hash_size=case_.get("hash_size", 32), video_verified_run_in_subprocess=False,
        video_verified_debug_report=bool(case_.get("report")))
    ctx = types.SimpleNamespace(settings=settings, temp_dir=folder / "index",
                                debug_paths=types.SimpleNamespace(sliding_verify_dir=report_dir) if case_.get("report") else None)
    runner = Runner()
    with mock.patch.object(sscd_mixup, "get_backend_model_dir", lambda sub: SSCD_DIR):
        offset, details = preprocessing._calculate_offset_for_method(
            source_video=str(paths[case_["source"]]), target_video=str(paths[case_["target"]]),
            total_delay_ms=case_.get("total_delay_ms", 0.0), global_shift_ms=case_.get("global_shift_ms", 0.0),
            ctx=ctx, runner=runner, source_key=case_.get("source_key", ""))
    reports = {p.name: p.read_text(encoding="utf-8") for p in sorted(report_dir.glob("*"))} if case_.get("report") else {}
    return {"final_offset_ms": offset, "details": plain(details), "log": runner.lines, "reports": reports}


def main() -> None:
    (WORK / "videos").mkdir(parents=True, exist_ok=True)
    paths = {}
    videos = []
    for v in VIDEOS:
        path = WORK / "videos" / v["name"]
        subprocess.run([str(FFMPEG), *v["args"], str(path)], check=True)
        paths[v["name"]] = path
        videos.append({**v, "file_sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
    cases = [{**c, "expected": run(c, paths)} for c in CASES]
    made_on = {"card": torch.cuda.get_device_name(0), "torch": torch.__version__, "sscd_model_sha256": hashlib.sha256(SSCD_FILE.read_bytes()).hexdigest(),
               "sscd_model_file": SSCD_FILE.name, "videos_folder": str(WORK / "videos")}
    target = ROOT / "tests" / "data" / "video_verify.json"
    target.write_text(json.dumps({"made_on": made_on, "videos": videos, "cases": cases}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(videos)} videos, {len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB)")
    for c in cases:
        d = c["expected"]["details"]
        check = d.get("cross_check")
        print(f"  {c['name']:24} {d['reason']:28} {d.get('confidence', ''):6} offset={d.get('frame_offset')} {d.get('consensus_count')}/{d.get('num_positions')}"
              + (f"  cross: agreed={check['agreed']} failed={check['failed']}" if check else ""))


if __name__ == "__main__":
    main()
