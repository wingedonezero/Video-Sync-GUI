"""The black-bar check's way of finding subtitles in the bars
(media::SubtitleDrawer::frames_showing_in: the renderer asked line by line,
no frame drawn) against the plain way: FFmpeg's `ass` filter drawing every
frame on a black picture, and the bars looked at pixel by pixel.

One made script of drawn shapes (no font is needed) with every kind of line
the short cut has to get right: still ones inside and across an edge, one
that moves into a bar, one that grows into it, one that fades in, shapes
that cannot be seen, lines that overlap in time. Bars at the sides, and
above and below.
"""

import json
import subprocess
from pathlib import Path

import pytest

from helpers import FFMPEG, VSG_UNIT

W, H, NUM, DEN, DURATION = 320, 180, 24000, 1001, 4.0
BOX = "m 0 0 l 40 0 40 20 0 20"
LINES = [
    # (start, end, tags): a white box of 40 by 20, its top left corner at \pos
    ("0:00:00.20", "0:00:00.60", r"\pos(140,80)"),                              # still, inside the picture
    ("0:00:00.50", "0:00:00.90", r"\pos(260,80)"),                              # still, across the right edge
    ("0:00:01.00", "0:00:01.80", r"\move(200,60,300,60)"),                      # moves into the right bar
    ("0:00:01.90", "0:00:02.40", r"\pos(20,100)\fad(300,0)"),                   # in the left bar, fading in
    ("0:00:02.50", "0:00:03.00", r"\pos(150,150)\t(\fscy400)"),                 # grows down past the bottom
    ("0:00:03.00", "0:00:03.30", r"\pos(5,5)\1c&H000000&"),                     # black in a bar: not seen
    ("0:00:03.30", "0:00:03.60", r"\pos(5,5)\1a&HFF&"),                         # see-through: not seen
    ("0:00:03.50", "0:00:03.90", r"\pos(150,2)"),                               # still, at the very top
    ("0:00:03.70", "0:00:03.80", r"\pos(282,90)"),                              # one frame or two, right bar, while another is on
]
BARS = {"at the sides": [[0, 0, 40, H], [280, 0, W, H]], "above and below": [[0, 0, W, 20], [0, 160, W, H]]}


def script(folder: Path) -> Path:
    events = "\n".join(f"Dialogue: 0,{a},{b},S,,0,0,0,,{{\\an7\\bord0\\shad0\\p1{tags}}}{BOX}" for a, b, tags in LINES)
    text = (f"[Script Info]\nScriptType: v4.00+\nPlayResX: {W}\nPlayResY: {H}\nScaledBorderAndShadow: yes\n\n[V4+ Styles]\n"
            "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, "
            "ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
            "Style: S,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1\n\n[Events]\n"
            f"Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n{events}\n")
    path = folder / "subs.ass"
    path.write_text(text, encoding="utf-8")
    return path


def drawn_by_ffmpeg(folder: Path, regions: list) -> list[int]:
    """Every frame drawn on black; the frames with a pixel that is not black inside a region."""
    done = subprocess.run([str(FFMPEG), "-nostdin", "-v", "error", "-f", "lavfi", "-i", f"color=black:s={W}x{H}:r={NUM}/{DEN}:d={DURATION:.3f}",
                           "-vf", "ass=subs.ass,format=gray", "-f", "rawvideo", "-pix_fmt", "gray", "-"], cwd=folder, capture_output=True, timeout=300)
    assert done.returncode == 0, done.stderr[-2000:]
    frames = [done.stdout[i:i + W * H] for i in range(0, len(done.stdout), W * H)]
    hits = []
    for n, frame in enumerate(frames):
        if any(any(frame[y * W + x0:y * W + x1]) for x0, y0, x1, y1 in regions for y in range(y0, y1)):
            hits.append(n)
    return hits


@pytest.mark.parametrize("bars", BARS)
def test_the_short_cut_finds_the_frames_ffmpeg_finds(tmp_path, bars):
    subs = script(tmp_path)
    request = tmp_path / "request.json"
    request.write_text(json.dumps({"script": str(subs), "width": W, "height": H, "regions": BARS[bars], "rate": [NUM, DEN], "duration": DURATION}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "bars-drawn", str(request)], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stdout + out.stderr[-2000:]
    mine, plain = json.loads(out.stdout)["frames"], drawn_by_ffmpeg(tmp_path, BARS[bars])
    assert plain, "the made script must put something into these bars"
    assert mine == plain
