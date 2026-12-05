"""A frame of a video with subtitles drawn on it (src/media/subtitle_draw.h,
`vsg sub-frame`): what the style editor's preview shows.

The Python app's preview has FFmpeg draw the subtitles with libass. Here
libass is called directly and its pieces are put on the picture as FFmpeg
puts them. The check is against FFmpeg itself: on a video whose pictures are
RGB already (so that nothing but the drawing is compared), `vsg sub-frame`
must give the bytes that our `ffmpeg` gives with its `ass` filter for the
same frame, for plain lines, lines that overlap, a sign that fades, a
drawing that is half see-through, a line turned and one half outside the
picture, a border and a shadow with colours of their own. The text is in the
machine's own sans font, found by fontconfig, in ours and in ffmpeg alike;
one line is in "Test Sans", a made font of tests/data/fonts that only the
fonts folder gives, so a folder that is not used shows.

Our ffmpeg's `subtitles` filter is not what is compared with: it gives the
`ass` filter's bytes, except for a file that has a line of no length (one
that ends when it starts, or before), where it leaves another line out
(found 2026-12-03).

A script's colours are drawn as they are, whatever its "YCbCr Matrix" says
(the plan, the later list)."""

import json
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT, VSG_UNIT, vsg

FOLDER_FONT = ROOT / "tests" / "data" / "fonts" / "basic.ttf"  # "Test Sans": no machine has it
WIDTH, HEIGHT, FRAMES = 320, 240, 48
FRAME_FAILED = 306

SCRIPT = """[Script Info]
ScriptType: v4.00+
PlayResX: 320
PlayResY: 240
WrapStyle: 0
ScaledBorderAndShadow: yes
YCbCr Matrix: None

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Sans,20,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2,1,2,10,10,10,1
Style: Sign,Sans,24,&H0000FFFF,&H000000FF,&H00FF0000,&H6000FF00,-1,-1,0,0,100,100,1,0,1,3,2,8,10,10,10,1
Style: Box,Sans,18,&H40FFFFFF,&H000000FF,&H00202020,&H80000000,0,0,-1,-1,100,100,0,0,3,2,0,5,10,10,10,1
Style: Folder,Test Sans,16,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,1,0,9,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,The first line
Dialogue: 0,0:00:00.00,0:00:02.00,Folder,,0,0,0,,ABC abc
Dialogue: 0,0:00:00.50,0:00:01.50,Default,,0,0,0,,{\\i1}A second{\\i0} line\\Nin two rows
Comment: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,a comment is not drawn
Dialogue: 5,0:00:00.25,0:00:01.25,Sign,,0,0,0,,{\\pos(160,30)\\fad(300,300)}A SIGN
Dialogue: 1,0:00:01.00,0:00:02.00,Default,,0,0,0,,{\\p1\\pos(40,60)\\1c&H0000FF&\\1a&H80&\\bord0\\shad0}m 0 0 l 100 0 100 50 0 50
Dialogue: 0,0:00:01.25,0:00:02.00,Sign,,0,0,0,,{\\pos(300,200)\\frz30}Turned, and half outside
Dialogue: 0,0:00:01.50,0:00:02.00,Box,,0,0,0,,In a box, {\\c&H00FF00&}green{\\r} again
Dialogue: 0,0:00:01.75,0:00:02.00,Default,,0,0,0,karaoke,{\\an7\\k20}ka{\\k30}ra{\\k25}o{\\k25}ke
Dialogue: 0,0:00:01.00,0:00:01.25,Default,,0,0,0,,{\\pos(-20,120)}Left of the picture
"""


@pytest.fixture(scope="module")
def media(tmp_path_factory) -> Path:
    folder = tmp_path_factory.mktemp("sub_frame")
    # pictures that are RGB as they are stored, and the same as YUV
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=d=2:s={WIDTH}x{HEIGHT}:r=24", "-c:v", "ffv1", "-pix_fmt", "gbrp",
                    str(folder / "rgb.mkv")], check=True)
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=d=2:s={WIDTH}x{HEIGHT}:r=24", "-c:v", "mpeg4", "-q:v", "4",
                    str(folder / "yuv.mkv")], check=True)
    (folder / "fonts").mkdir()
    shutil.copy(FOLDER_FONT, folder / "fonts" / "basic.ttf")
    (folder / "script.ass").write_bytes(SCRIPT.encode("utf-8"))
    (folder / "empty.ass").write_bytes(SCRIPT.split("Dialogue:")[0].encode("utf-8"))
    return folder


def pixels(picture: Path) -> bytes:
    """A picture file's pixels: red, green, blue, row after row."""
    done = subprocess.run([str(FFMPEG), "-v", "error", "-i", str(picture), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True)
    assert len(done.stdout) == WIDTH * HEIGHT * 3
    return done.stdout


def time_of(frame: int) -> int:
    """A frame's time in the made videos: Matroska keeps whole milliseconds, the nearest."""
    return (frame * 1000 + 12) // 24


def by_ffmpeg(media: Path, frame: int, script: str | None, video: str = "rgb.mkv", played: bool = False) -> bytes:
    """The frame as our ffmpeg gives it: plain, or with its `ass` filter drawing the script. played: the filter has drawn every frame before it (ffmpeg run from
    the start); else it is given that frame first (ffmpeg seeking to it, the times kept)."""
    if script is None:
        args = ["-i", video, "-vf", f"select=eq(n\\,{frame})"]
    elif played:
        args = ["-i", video, "-vf", f"ass={script}:fontsdir=fonts,select=eq(n\\,{frame})"]
    else:
        args = ["-copyts", "-ss", f"{time_of(frame) / 1000:.3f}", "-i", video, "-vf", f"ass={script}:fontsdir=fonts"]
    done = subprocess.run([str(FFMPEG), "-v", "error", *args, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, cwd=media, check=True)
    assert len(done.stdout) == WIDTH * HEIGHT * 3
    return done.stdout


def ours(media: Path, config: Path, tmp_path: Path, *options: str, script: str = "script.ass", video: str = "rgb.mkv", fonts: bool = True):
    """vsg sub-frame: the run, and the picture's pixels (nothing when none was written)."""
    out = tmp_path / "frame.png"
    out.unlink(missing_ok=True)
    run = vsg(config, "--set", f"paths.temp_root={media / 'temp'}", *(["--fonts", str(media / "fonts")] if fonts else []), *options, "sub-frame",
              str(media / video), str(media / script), str(out))
    return run, (pixels(out) if out.exists() else None)


def differing(a: bytes, b: bytes) -> list[tuple[int, int]]:
    """The pixels (x, y) in which two pictures differ."""
    return [(i // 3 % WIDTH, i // 3 // WIDTH) for i in range(0, len(a), 3) if a[i:i + 3] != b[i:i + 3]]


# frame: what is on screen then
SHOWN = {0: "the first line", 6: "the sign fading in", 12: "two lines stacked, the sign", 18: "the same", 24: "the drawing, a line left of the picture",
         29: "the sign fading out", 30: "the turned line", 36: "the box", 42: "the karaoke line", 47: "the last frame"}


@pytest.mark.parametrize("frame", sorted(SHOWN), ids=lambda f: f"frame{f}")
def test_the_drawing_is_what_ffmpeg_draws(media, config, tmp_path, frame):
    run, got = ours(media, config, tmp_path, "--frame", str(frame))
    assert run.status == "ok", run.events[-3:]
    event = run.one("subtitle_frame")
    assert (event["frame"], event["frames"], event["width"], event["height"], event["time_ms"]) == (frame, FRAMES, WIDTH, HEIGHT, time_of(frame))
    assert event["pieces"] > 0
    want = by_ffmpeg(media, frame, "script.ass")
    assert got == want, f"{len(differing(got, want))} pixels differ"
    assert len(differing(got, by_ffmpeg(media, frame, None))) > 200  # and something is drawn


@pytest.mark.parametrize("frame", [12, 24, 30, 36, 47], ids=lambda f: f"frame{f}")
def test_a_frame_played_to_is_what_ffmpeg_draws_playing(media, config, tmp_path, frame):
    run, got = ours(media, config, tmp_path, "--frame", str(frame), "--play-from", "0")
    assert run.status == "ok", run.events[-3:]
    want = by_ffmpeg(media, frame, "script.ass", played=True)
    assert got == want, f"{len(differing(got, want))} pixels differ"


def test_a_line_keeps_its_place_while_it_is_played(media, config, tmp_path):
    """At 1000 ms the first line has ended and the second, which was stacked above it, is alone: played to, it is still up there; gone to directly, it is at
    the bottom. Both as ffmpeg has them."""
    _, direct = ours(media, config, tmp_path, "--frame", "24")
    _, played = ours(media, config, tmp_path, "--frame", "24", "--play-from", "0")
    assert direct == by_ffmpeg(media, 24, "script.ass") and played == by_ffmpeg(media, 24, "script.ass", played=True)
    moved = differing(direct, played)
    assert len(moved) > 1000 and min(y for _, y in moved) > HEIGHT // 2
    # played from the frame itself is gone to directly; played from where the second line is already alone, too
    assert ours(media, config, tmp_path, "--frame", "24", "--play-from", "24")[1] == direct
    assert ours(media, config, tmp_path, "--frame", "30", "--play-from", "24")[1] == by_ffmpeg(media, 30, "script.ass")


def test_a_picture_without_a_line_is_the_videos(media, config, tmp_path):
    run, got = ours(media, config, tmp_path, "--frame", "20", script="empty.ass")
    assert run.one("subtitle_frame")["pieces"] == 0
    assert got == by_ffmpeg(media, 20, None)


def test_a_comment_is_not_drawn_and_a_line_ends_at_its_end_time(media, config, tmp_path):
    # frame 24 is at 1000 ms: "The first line" (to 1000) is gone; on the frame before, at 958 ms, it is there
    run, at_end = ours(media, config, tmp_path, "--frame", "24")
    assert run.one("subtitle_frame")["time_ms"] == 1000
    run, before = ours(media, config, tmp_path, "--frame", "23")
    assert run.one("subtitle_frame")["time_ms"] == 958
    assert before == by_ffmpeg(media, 23, "script.ass") and at_end == by_ffmpeg(media, 24, "script.ass") and before != at_end


def test_a_frame_is_named_by_number_time_or_start(media, config, tmp_path):
    def frame(*options: str) -> tuple[int, int]:
        run, _ = ours(media, config, tmp_path, *options)
        assert run.status == "ok", run.events[-3:]
        return run.one("subtitle_frame")["frame"], run.one("subtitle_frame")["time_ms"]

    assert frame() == (0, 0)  # none named: the first
    # the frames are at 0, 42, 83, 125, ... ms
    assert frame("--time", "0") == (0, 0) and frame("--time", "41") == (0, 0) and frame("--time", "42") == (1, 42) and frame("--time", "82") == (1, 42)
    assert frame("--time", "1000") == (24, 1000) and frame("--time", "999") == (23, 958) and frame("--time", "99999") == (47, 1958)
    # a line that starts at a time is first seen on the first frame from then on
    assert frame("--start", "0") == (0, 0) and frame("--start", "1") == (1, 42) and frame("--start", "42") == (1, 42) and frame("--start", "43") == (2, 83)
    assert frame("--start", "250") == (6, 250) and frame("--start", "1250") == (30, 1250) and frame("--start", "99999") == (47, 1958)
    # the second line starts at 500 ms: on the frame --start gives it is there, on the frame --time gives for a moment earlier it is not
    _, first = ours(media, config, tmp_path, "--start", "500")
    _, earlier = ours(media, config, tmp_path, "--time", "499")
    rows = lambda picture, plain: {y for _, y in differing(picture, plain) if y > HEIGHT // 2}  # noqa: E731
    assert len(rows(first, by_ffmpeg(media, 12, None))) > len(rows(earlier, by_ffmpeg(media, 11, None))) + 20


def test_the_fonts_folder_decides_the_font(media, config, tmp_path):
    _, with_folder = ours(media, config, tmp_path, "--frame", "12")
    _, without = ours(media, config, tmp_path, "--frame", "12", fonts=False)
    assert with_folder != without  # (without it the machine's stand-in font is drawn)
    assert with_folder == by_ffmpeg(media, 12, "script.ass")


def test_a_single_font_file_is_drawn_with_as_a_fonts_folder_is(media, config, tmp_path):
    """--font-file: a font handed to libass from memory (the style editor's replacement fonts), with no folder at all."""
    _, with_folder = ours(media, config, tmp_path, "--frame", "12")
    _, without = ours(media, config, tmp_path, "--frame", "12", fonts=False)
    run, with_file = ours(media, config, tmp_path, "--frame", "12", "--font-file", str(FOLDER_FONT), fonts=False)
    assert run.status == "ok" and with_file == with_folder == by_ffmpeg(media, 12, "script.ass") and with_file != without
    # more than one, and beside a folder; a file that is no font, or is not there, is passed over
    other = ROOT / "tests" / "data" / "fonts" / "find" / "alpha.ttf"
    for files in ([other, FOLDER_FONT], [FOLDER_FONT, other], [ROOT / "tests" / "data" / "fonts" / "empty.ttf", ROOT / "tests" / "data" / "fonts" / "find" / "broken.ttf", tmp_path / "none.ttf", FOLDER_FONT]):
        run, both = ours(media, config, tmp_path, "--frame", "12", *[o for f in files for o in ("--font-file", str(f))], fonts=False)
        assert run.status == "ok" and both == with_folder, files
    run, alone = ours(media, config, tmp_path, "--frame", "12", "--font-file", str(tmp_path / "none.ttf"), fonts=False)
    assert run.status == "ok" and alone == without
    run, beside = ours(media, config, tmp_path, "--frame", "12", "--font-file", str(other))
    assert run.status == "ok" and beside == with_folder


def test_a_piece_is_cut_to_the_picture():
    """libass hands over pieces that are inside the picture already; the cutting is FFmpeg's, kept, and checked here on its own: a piece that hangs over each
    edge is drawn where it is, cut, by the blend's own arithmetic."""
    width, height, w, h = 12, 9, 5, 4
    cases = []
    for x, y in ((-2, -1), (9, 7), (-5, 3), (3, -4), (12, 9), (4, 2), (-1, 6), (10, -2)):
        cases.append({"width": width, "height": height, "fill": 40, "value": 200, "opacity": 130, "stride": w + 2, "w": w, "h": h, "x": x, "y": y,
                      "mask": [(17 * i + 5 * (i // 7)) % 256 for i in range((w + 2) * h)]})
    done = subprocess.run([str(VSG_UNIT), "blend"], input=json.dumps(cases), capture_output=True, text=True, timeout=60)
    assert done.returncode == 0, done.stderr[-2000:]
    for case, got in zip(cases, json.loads(done.stdout)):
        alpha = (0x10307 * case["opacity"] + 3) >> 8
        want = [case["fill"]] * (width * height)
        for row in range(h):
            for col in range(w):
                px, py = case["x"] + col, case["y"] + row
                if 0 <= px < width and 0 <= py < height:
                    a = case["mask"][row * case["stride"] + col] * alpha
                    want[py * width + px] = ((0x1010101 - a) * case["fill"] + a * case["value"]) >> 24
        assert got == want, (case["x"], case["y"])
    assert sum(1 for case in cases if not (0 <= case["x"] and case["x"] + w <= width and 0 <= case["y"] and case["y"] + h <= height)) == 7


def test_the_scripts_colours_are_drawn_as_they_are(media, config, tmp_path):
    """Whatever "YCbCr Matrix" says, and when it says nothing: the same picture."""
    _, want = ours(media, config, tmp_path, "--frame", "12")
    for name, header in (("tv709.ass", "YCbCr Matrix: TV.709\n"), ("tv601.ass", "YCbCr Matrix: TV.601\n"), ("unsaid.ass", "")):
        (media / name).write_bytes(SCRIPT.replace("YCbCr Matrix: None\n", header).encode("utf-8"))
        _, other = ours(media, config, tmp_path, "--frame", "12", script=name)
        assert other == want, name


def test_subrip_and_a_video_that_is_not_rgb(media, config, tmp_path):
    (media / "plain.srt").write_bytes(b"1\n00:00:00,500 --> 00:00:01,500\n<i>In italics</i>\nand a second row\n")
    run, out = ours(media, config, tmp_path, "--time", "1000", script="plain.srt", video="yuv.mkv", fonts=False)
    assert run.status == "ok", run.events[-3:]
    assert run.one("subtitle_frame")["pieces"] > 0 and run.one("subtitle_frame")["frame"] == 24
    _, bare = ours(media, config, tmp_path, "--time", "1000", script="empty.ass", video="yuv.mkv")
    drawn = differing(out, bare)
    # two rows of text in the lower half; the upper half is not touched
    assert len(drawn) > 300 and min(y for _, y in drawn) > HEIGHT // 2
    run, _ = ours(media, config, tmp_path, "--time", "100", script="plain.srt", video="yuv.mkv")
    assert run.one("subtitle_frame")["pieces"] == 0  # before the line


def test_the_frame_index_is_kept_in_the_work_folder(media, config, tmp_path):
    run, _ = ours(media, config, tmp_path)
    index = Path(run.one("subtitle_frame")["index_file"])
    assert index.parent == media / "temp" / "vs_indexes" and index.is_file() and index.suffix == ".ffindex"
    made = index.stat().st_mtime_ns
    run, _ = ours(media, config, tmp_path, "--frame", "3")
    assert Path(run.one("subtitle_frame")["index_file"]) == index and index.stat().st_mtime_ns == made


def test_what_cannot_be_drawn(media, config, tmp_path):
    run, out = ours(media, config, tmp_path, "--frame", str(FRAMES))
    assert run.status == "failed" and run.log(FRAME_FAILED) and out is None
    run, _ = ours(media, config, tmp_path, script="no such file.ass")
    assert run.status == "failed" and not run.of("subtitle_frame")
    run, _ = ours(media, config, tmp_path, video="no such video.mkv")
    assert run.status == "failed" and not run.of("subtitle_frame")
    (media / "words.txt").write_text("no subtitle file", encoding="utf-8")
    run, _ = ours(media, config, tmp_path, script="words.txt")
    assert run.status == "failed"
    assert vsg(config, "--frame", "-1", "sub-frame", "a", "b", "c").code == 2
