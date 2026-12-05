"""Our `ffmpeg` draws subtitles: it is built with libass (libs/libass, with
FreeType, FriBidi, HarfBuzz and fontconfig under it; mk/fontlibs.mk), which
gives it the `ass` and `subtitles` filters. The job's final audit draws a
rescaled track with them to see whether a line lands in the black bars.

Drawn here: a line of an ASS file onto a black picture, with a font handed
over in a folder (Rubik, a real font the repository holds: OpenCV's label
font), so the picture does not depend on which fonts the machine has. Then
one line with a font of the machine's own, found by fontconfig (skipped on
a machine without fonts)."""

import gzip
import shutil
import subprocess
from pathlib import Path

import pytest

from helpers import FFMPEG, ROOT

RUBIK = ROOT / "libs" / "opencv" / "modules" / "imgproc" / "fonts" / "Rubik.ttf.gz"
WIDTH, HEIGHT = 640, 160

SCRIPT = """[Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 160
Kerning: {kerning}

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,{font},60,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,{alignment},10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
{events}
"""


def drawn(folder: Path, text: str | None, font: str = "Rubik", alignment: int = 5, fonts_folder: bool = True, filter_name: str = "ass",
          kerning: bool = True) -> bytes:
    """The first picture of a black video with the line on it, as its grey values (WIDTH x HEIGHT bytes)."""
    events = f"Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,{text}" if text is not None else ""
    (folder / "line.ass").write_text(SCRIPT.format(font=font, alignment=alignment, events=events, kerning="yes" if kerning else "no"), encoding="utf-8")
    fonts = ":fontsdir=fonts" if fonts_folder else ""
    done = subprocess.run([str(FFMPEG), "-nostdin", "-v", "error", "-f", "lavfi", "-i", f"color=black:s={WIDTH}x{HEIGHT}:r=1:d=1",
                           "-vf", f"{filter_name}=line.ass{fonts},format=gray", "-frames:v", "1", "-f", "rawvideo", "-"],
                          cwd=folder, capture_output=True, timeout=120)
    assert done.returncode == 0, done.stderr.decode(errors="replace")[-2000:]
    assert len(done.stdout) == WIDTH * HEIGHT
    return done.stdout


def lit_columns(picture: bytes) -> list[int]:
    return [x for x in range(WIDTH) if any(picture[y * WIDTH + x] > 128 for y in range(HEIGHT))]


@pytest.fixture()
def folder(tmp_path):
    (tmp_path / "fonts").mkdir()
    with gzip.open(RUBIK, "rb") as packed, open(tmp_path / "fonts" / "Rubik.ttf", "wb") as out:
        shutil.copyfileobj(packed, out)
    return tmp_path


def test_ffmpeg_has_the_two_subtitle_filters_and_nothing_of_the_host_for_them():
    filters = subprocess.run([str(FFMPEG), "-hide_banner", "-filters"], capture_output=True, text=True, timeout=60).stdout
    names = {line.split()[1] for line in filters.splitlines() if len(line.split()) > 2}
    assert {"ass", "subtitles"} <= names
    linked = subprocess.run(["ldd", str(FFMPEG)], capture_output=True, text=True, timeout=60).stdout
    assert not any(name in linked for name in ("libass", "libfreetype", "libharfbuzz", "libfribidi", "libfontconfig", "libexpat"))


def test_a_line_is_drawn_and_no_line_leaves_the_picture_black(folder):
    assert max(drawn(folder, None)) == 0
    picture = drawn(folder, "Hello there")
    columns = lit_columns(picture)
    assert max(picture) == 255 and len(columns) > 150
    # centred: as much room to its left as to its right, to a few pixels
    assert abs(columns[0] - (WIDTH - 1 - columns[-1])) <= 6


def test_alignment_and_the_other_filter(folder):
    left, right = lit_columns(drawn(folder, "Hello", alignment=4)), lit_columns(drawn(folder, "Hello", alignment=6))
    assert left[0] < 30 and right[-1] > WIDTH - 30 and left[-1] - left[0] == right[-1] - right[0]
    assert drawn(folder, "Hello", filter_name="subtitles") == drawn(folder, "Hello", filter_name="ass")


def test_the_font_decides_what_is_drawn_and_kerning_is_applied(folder):
    # HarfBuzz places the glyphs: with the font's kerning "AVAVAV" is narrower than with the script's "Kerning: no"
    kerned = lit_columns(drawn(folder, "AVAVAV", alignment=4))
    apart = lit_columns(drawn(folder, "AVAVAV", alignment=4, kerning=False))
    assert kerned[0] == apart[0] and kerned[-1] < apart[-1]
    # a line the font has no letters for is drawn with another font or not at all, never as the Latin line
    assert drawn(folder, "Hello") != drawn(folder, "Привет")


def test_text_that_runs_right_to_left_is_laid_out_that_way(folder):
    # Rubik has Hebrew. "אב" and "בא" are each other's mirror in logical order; FriBidi puts the first letter rightmost.
    first, second = drawn(folder, "אבגד", alignment=4), drawn(folder, "דגבא", alignment=4)
    assert max(first) == 255 and first != second
    assert lit_columns(first)[-1] - lit_columns(first)[0] == lit_columns(second)[-1] - lit_columns(second)[0]


def test_a_font_of_the_machine_is_found_by_fontconfig(folder):
    listed = shutil.which("fc-list") and subprocess.run(["fc-list"], capture_output=True, text=True, timeout=60).stdout.strip()
    if not listed:
        pytest.skip("this machine has no fonts that fontconfig lists")
    picture = drawn(folder, "Hello there", font="Sans", fonts_folder=False)
    assert max(picture) == 255 and len(lit_columns(picture)) > 100
