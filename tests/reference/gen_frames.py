"""Reference for src/media/frames (a video's pictures as 8-bit RGB): the Python
app's own open_clip gives the answers.

    cd tests/reference && <python with the app's packages> gen_frames.py

Writes tests/data/frames.json. Each case is a small video made here by the
native app's own ffmpeg (dist/debug/ffmpeg) from the recipe in the case, then
opened as the Python app's frame matcher opens a video
(sync_mode_plugins/video_verified/sliding_core.py, open_clip: VapourSynth's
ffms2 plugin, then resize.Bicubic to RGB24 with matrix_in_s="170m"). Recorded
per case: the clip (frame count, size, rate, format), and for each frame asked
for the SHA-256 of its R, G and B planes, its _AbsoluteTime, and the frame
properties the conversion reads. tests/test_frames.py makes the same videos
from the same recipes and requires `vsg-unit frames` to give the same.

The recipes cover every rule of the conversion: which matrix (the video's own,
or BT.601 when it names none), the range, where the chroma samples sit, bit
depths and chroma layouts, pictures marked interlaced (converted as two
fields), transfer and primaries (carried, not converted), grey and RGB
pictures, formats ffms2 has to convert first, odd sizes, markings zimg
refuses; and frames asked for out of order.

That the same holds on real videos (WEB, Blu-ray, DVD, 8 and 10 bit: 852
frames) is recorded in docs/plans/native-rewrite.md; those scripts are
outside the repo.
"""

import hashlib
import json
import random
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

import numpy as np  # noqa: E402
import vapoursynth as vs  # noqa: E402

from vsg_core.subtitles.sync_mode_plugins.video_verified.sliding_core import open_clip  # noqa: E402

FFMPEG = ROOT / "dist" / "debug" / "ffmpeg"
WORK = ROOT / "build" / "reference-tmp" / "frames"
RNG = random.Random(20261114)

FFV1 = ["-c:v", "ffv1"]


# H.273's numbers, as the setparams filter takes them
MATRIX = {"rgb": 0, "bt709": 1, "fcc": 4, "bt470bg": 5, "smpte170m": 6, "smpte240m": 7, "ycgco": 8, "bt2020nc": 9, "bt2020c": 10, "smpte2085": 11,
          "chroma-derived-nc": 12, "chroma-derived-c": 13, "ictcp": 14}
RANGE = {"tv": 1, "pc": 2}
CHROMA = {"left": 1, "center": 2, "topleft": 3, "top": 4, "bottomleft": 5, "bottom": 6}
TRANSFER = {"bt709": 1, "linear": 8, "bt2020-10": 14, "smpte2084": 16, "arib-std-b67": 18}
PRIMARIES = {"bt709": 1, "smpte170m": 6, "bt2020": 9}


def recipe(name, pix="yuv420p", size="96x64", rate="24000/1001", frames=6, matrix=None, range_=None, chroma=None, transfer=None, primaries=None,
           codec=FFV1, filters="", extra=(), ext="mkv", crop=None):
    """One video: the ffmpeg arguments after the program's name, less the output path.

    The picture is made in the pixel format first; what the video then says of
    itself (matrix, range, ...) is only marked on it (setparams), never
    converted to."""
    marks = [f"{key}={table[value]}" for key, table, value in (
        ("colorspace", MATRIX, matrix), ("range", RANGE, range_), ("chroma_location", CHROMA, chroma), ("color_trc", TRANSFER, transfer),
        ("color_primaries", PRIMARIES, primaries)) if value is not None]
    if crop:
        # (the test picture comes in even sizes only: an odd one is cut from the next even one)
        width, height = (int(x) for x in crop.split("x"))
        size = f"{width + width % 2}x{height + height % 2}"
        filters = ",".join(x for x in (f"crop={width}:{height}:0:0:exact=1", filters) if x)
    if range_ == "pc":
        # (without this the encoder is handed limited range: ffmpeg converts on the way in)
        extra = [*extra, "-color_range", "pc"]
    vf = ",".join(x for x in (filters, f"format={pix}", "setparams=" + ":".join(marks) if marks else "") if x)
    return {
        "name": f"{name}.{ext}",
        "args": ["-v", "error", "-y", "-nostdin", "-f", "lavfi", "-i", f"testsrc2=s={size}:r={rate}", "-frames:v", str(frames), "-vf", vf,
                 "-sws_flags", "bitexact+accurate_rnd+full_chroma_int", *codec, "-threads", "1", "-bitexact", "-map_metadata", "-1", *extra],
    }


RECIPES = [
    # ---- the matrix: the video's own, or BT.601 when it names none ----
    recipe("plain"),
    recipe("matrix_bt709", matrix="bt709"),
    recipe("matrix_bt470bg", matrix="bt470bg"),
    recipe("matrix_smpte170m", matrix="smpte170m"),
    recipe("matrix_smpte240m", matrix="smpte240m"),
    recipe("matrix_fcc", matrix="fcc"),
    recipe("matrix_bt2020nc", matrix="bt2020nc"),
    recipe("matrix_ycgco", matrix="ycgco"),
    recipe("matrix_bt2020c", matrix="bt2020c"),
    recipe("matrix_ictcp", matrix="ictcp"),
    recipe("matrix_chroma_derived_nc", matrix="chroma-derived-nc"),
    recipe("matrix_rgb_on_yuv", matrix="rgb"),
    recipe("matrix_bt709_hd", size="1920x1080", frames=2, matrix="bt709"),
    recipe("plain_hd", size="1920x1080", frames=2),
    recipe("plain_sd", size="720x480", frames=2),
    # ---- the range ----
    recipe("range_tv", range_="tv"),
    recipe("range_pc", range_="pc"),
    recipe("range_pc_bt709", range_="pc", matrix="bt709"),
    recipe("mjpeg_full", pix="yuvj420p", codec=["-c:v", "mjpeg", "-q:v", "3"]),
    recipe("mjpeg_444", pix="yuvj444p", codec=["-c:v", "mjpeg", "-q:v", "3"]),
    recipe("range_pc_10bit", pix="yuv420p10le", range_="pc"),
    recipe("range_pc_interlaced", range_="pc", filters="setfield=tff", extra=["-field_order", "tt"]),
    # ---- where the chroma samples sit ----
    recipe("chroma_left", chroma="left"),
    recipe("chroma_center", chroma="center"),
    recipe("chroma_topleft", chroma="topleft"),
    recipe("chroma_top", chroma="top"),
    recipe("chroma_center_422", pix="yuv422p", chroma="center"),
    recipe("chroma_topleft_444", pix="yuv444p", chroma="topleft"),
    # ---- transfer and primaries: carried over, never converted ----
    recipe("transfer_pq", pix="yuv420p10le", matrix="bt2020nc", transfer="smpte2084", primaries="bt2020"),
    recipe("transfer_hlg", pix="yuv420p10le", matrix="bt2020nc", transfer="arib-std-b67", primaries="bt2020"),
    recipe("transfer_only", transfer="bt709"),
    recipe("primaries_only", primaries="smpte170m"),
    recipe("transfer_linear", transfer="linear", primaries="bt709", matrix="bt709"),
    # matrices zimg only converts when the video also names a transfer or its primaries
    recipe("bt2020c_with_transfer", pix="yuv420p10le", matrix="bt2020c", transfer="bt2020-10", primaries="bt2020"),
    recipe("bt2020c_transfer_alone", matrix="bt2020c", transfer="bt709"),
    recipe("ictcp_with_pq", pix="yuv420p10le", matrix="ictcp", transfer="smpte2084", primaries="bt2020"),
    recipe("ictcp_with_hlg", pix="yuv420p10le", matrix="ictcp", transfer="arib-std-b67", primaries="bt2020"),
    recipe("ictcp_primaries_alone", matrix="ictcp", primaries="bt2020"),
    recipe("chroma_derived_nc_with_primaries", matrix="chroma-derived-nc", primaries="bt709"),
    recipe("chroma_derived_c_with_both", matrix="chroma-derived-c", primaries="bt2020", transfer="bt709"),
    recipe("chroma_derived_c_primaries_alone", matrix="chroma-derived-c", primaries="bt2020"),
    # ---- bit depths and chroma layouts ----
    *[recipe(f"pix_{pix}", pix=pix) for pix in (
        "yuv420p9le", "yuv420p10le", "yuv420p12le", "yuv420p14le", "yuv420p16le", "yuv422p", "yuv422p10le", "yuv422p16le", "yuv444p", "yuv444p10le",
        "yuv444p16le", "yuv440p", "yuv440p10le", "yuv411p", "yuv410p", "yuva420p", "yuva444p10le",
        "gray", "gray10le", "gray16le", "ya8", "gbrp10le", "gbrp16le", "gbrap10le", "bgr0", "bgra", "rgb48le")],
    recipe("pix_10bit_bt709", pix="yuv420p10le", matrix="bt709"),
    recipe("pix_10bit_full", pix="yuv444p10le", range_="pc"),
    recipe("gray_full", pix="gray", range_="pc"),
    recipe("gbrp_tagged_bt709", pix="gbrp10le", matrix="bt709"),
    # RGB marked limited range: it stays limited on the way out (nothing is stretched)
    recipe("rgb_limited", pix="gbrp10le", range_="tv", extra=["-color_range", "tv"]),
    recipe("rgb_limited_8bit", pix="bgr0", range_="tv", extra=["-color_range", "tv"]),
    recipe("gray_limited", pix="gray", range_="tv", extra=["-color_range", "tv"]),
    # ---- odd sizes: a subsampled format drops the odd column or row ----
    recipe("odd_420", crop="97x65"),
    recipe("odd_422", pix="yuv422p", crop="97x65"),
    recipe("odd_444", pix="yuv444p", crop="97x65"),
    recipe("odd_410", pix="yuv410p", crop="99x67"),
    recipe("odd_411", pix="yuv411p", crop="99x65"),
    recipe("odd_gray", pix="gray", crop="97x65"),
    recipe("odd_rgb", pix="gbrp10le", crop="97x65"),
    recipe("width_130", size="130x66"),
    recipe("width_2", size="2x2"),
    recipe("width_34", size="34x18", pix="yuv444p"),
    # ---- pictures marked interlaced: converted as two fields ----
    recipe("interlaced_tff", size="96x64", codec=["-c:v", "mpeg2video", "-flags", "+ildct+ilme", "-q:v", "2"], filters="setfield=tff"),
    recipe("interlaced_bff", size="96x64", codec=["-c:v", "mpeg2video", "-flags", "+ildct+ilme", "-q:v", "2"], filters="setfield=bff"),
    recipe("interlaced_422", pix="yuv422p", size="96x64", codec=["-c:v", "mpeg2video", "-flags", "+ildct+ilme", "-q:v", "2"],
           filters="setfield=tff"),
    recipe("interlaced_bt709", size="96x64", codec=["-c:v", "mpeg2video", "-flags", "+ildct+ilme", "-q:v", "2"], filters="setfield=tff",
           matrix="bt709"),
    recipe("interlaced_ffv1", filters="setfield=tff", extra=["-field_order", "tt"]),
    recipe("interlaced_ffv1_444", pix="yuv444p", filters="setfield=tff"),
    recipe("interlaced_ffv1_10bit", pix="yuv420p10le", filters="setfield=bff", extra=["-field_order", "bb"]),
    recipe("interlaced_odd_width", crop="97x64", filters="setfield=tff", extra=["-field_order", "tt"]),
    recipe("progressive_mpeg2", codec=["-c:v", "mpeg2video", "-q:v", "2"]),
    # ---- other codecs, containers and rates: the times, and frames out of order ----
    recipe("b_frames", frames=40, codec=["-c:v", "mpeg2video", "-bf", "2", "-g", "12", "-q:v", "3"]),
    recipe("mpeg4", frames=30, rate="30000/1001", codec=["-c:v", "mpeg4", "-bf", "2", "-q:v", "3"]),
    recipe("mpeg4", frames=30, rate="24000/1001", codec=["-c:v", "mpeg4", "-bf", "2", "-q:v", "3"], ext="mp4"),
    recipe("film", frames=24, rate="24000/1001", codec=["-c:v", "mpeg2video", "-bf", "2", "-q:v", "3"], ext="ts"),
    recipe("pal", frames=12, rate="25"),
    recipe("rate_60", frames=12, rate="60000/1001"),
    recipe("rate_odd", frames=12, rate="2997/125"),
    recipe("one_frame", frames=1),
    recipe("holes", frames=20, filters="select='not(eq(n\\,5)+eq(n\\,6)+eq(n\\,13))'", extra=["-fps_mode", "passthrough"]),
    recipe("late_start", frames=12, filters="setpts=PTS+0.5/TB"),
]


def make(case: dict) -> Path:
    path = WORK / case["name"]
    subprocess.run([str(FFMPEG), *case["args"], str(path)], check=True)
    return path


def bits(x: float) -> str:
    return struct.pack(">d", float(x)).hex()


def order_for(total: int) -> list[int]:
    """Every frame in order, then backwards, then anywhere (with repeats), then two that are not there."""
    anywhere = [RNG.randrange(0, total) for _ in range(min(12, 2 * total))]
    return [*range(total), *range(total - 1, -1, -1), *anywhere, total, -1]


def run(case: dict) -> dict:
    path = make(case)
    out = dict(case)
    out["file_sha256"] = hashlib.sha256(path.read_bytes()).hexdigest()
    index_folder = WORK / "index"
    index_folder.mkdir(exist_ok=True)
    try:
        yuv, rgb, _start = open_clip(str(path), vs, index_folder)
    except Exception as e:  # the app catches everything here and falls back to the audio delay
        out["open_error"] = str(e)
        return out
    out["clip"] = {"frames": yuv.num_frames, "width": yuv.width, "height": yuv.height, "fps": [yuv.fps.numerator, yuv.fps.denominator],
                   "format": yuv.format.name}
    out["order"] = order_for(yuv.num_frames)
    answers = []
    for n in out["order"]:
        try:
            # (VapourSynth takes a negative number as "from the end"; the matcher never asks for one)
            if n < 0:
                raise IndexError("negative frame number")
            frame = rgb.get_frame(n)
        except Exception as e:
            answers.append({"n": n, "error": str(e)[:200]})
            continue
        h = hashlib.sha256()
        for p in range(3):
            h.update(np.asarray(frame[p]).tobytes())
        props = yuv.get_frame(n).props
        answers.append({
            "n": n,
            "sha256": h.hexdigest(),
            "time": bits(props["_AbsoluteTime"]),
            "marks": [props.get("_Matrix", 2), props.get("_Transfer", 2), props.get("_Primaries", 2), props.get("_ColorRange", -1),
                      props.get("_ChromaLocation", -1), props.get("_FieldBased", 0)],
        })
    out["answers"] = answers
    return out


def main() -> None:
    WORK.mkdir(parents=True, exist_ok=True)
    names = [r["name"] for r in RECIPES]
    assert len(set(names)) == len(names), "two recipes share a name"
    cases = [run(case) for case in RECIPES]
    target = ROOT / "tests" / "data" / "frames.json"
    target.write_text(json.dumps({"cases": cases}, indent=1) + "\n")
    opened = [c for c in cases if "clip" in c]
    frames = sum(1 for c in opened for a in c["answers"] if "sha256" in a)
    errors = sum(1 for c in opened for a in c["answers"] if "error" in a)
    print(f"{len(cases)} videos, {len(cases) - len(opened)} that do not open, {frames} frames, {errors} refused -> {target} ({target.stat().st_size // 1024} KiB)")
    for c in cases:
        if "clip" not in c:
            print("  does not open:", c["name"], "|", c["open_error"][:150])
            continue
        marks = sorted({tuple(a["marks"]) for a in c["answers"] if "marks" in a})
        refused = sorted({a["error"][:90] for a in c["answers"] if "error" in a and 0 <= a["n"] < c["clip"]["frames"]})
        print(f"  {c['name']:28} {c['clip']['format']:12} {c['clip']['width']}x{c['clip']['height']} {c['clip']['frames']}f fps {c['clip']['fps']} marks {marks}"
              + (f" REFUSED: {refused}" if refused else ""))


if __name__ == "__main__":
    main()
