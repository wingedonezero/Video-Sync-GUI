"""Made files for the style editor's first step, a track made ready
(gen_edit_track.py makes the reference with them, tests/test_edit_track.py
makes them again for the native side): Matroska files with text subtitle
tracks of every kind and with attachments, some of them fonts, and
subtitle files that are in no source.

    build(folder, ffmpeg, mkvmerge)

The fonts are no fonts: their bytes are made up. Nothing here reads them;
they are taken out of the file by what the attachment says they are.
"""

import random
import subprocess
from pathlib import Path

FULL_ASS = """[Script Info]
; made for the tests
Title: Editor sample
ScriptType: v4.00+
PlayResX: 1280
PlayResY: 720
WrapStyle: 0
ScaledBorderAndShadow: yes
YCbCr Matrix: TV.709

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Open Sans Semibold,52.5,&H00FFFFFF,&H000000FF,&H00101010,&H80000000,-1,0,0,0,100,100,0,0,1,2.4,1,2,60,60,45,1
Style: Signs,Arial,40,&H0000FFFF,&HFF0000FF,&H00000000,&H00000000,0,-1,-1,-1,95,105,1.5,-3.5,3,0,0,8,10,10,10,0
Style: OP Romaji,Times New Roman,36,&H0AF0E0D0,&H000000FF,&H00404040,&H7F000000,0,0,0,0,100,100,0,0,1,1.5,0.5,7,20,20,20,1
Style: Ünïcödé 字幕,Noto Sans CJK JP,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1
Style: Unused,Verdana,30,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.50,0:00:02.50,Default,,0,0,0,,Hello there.
Dialogue: 0,0:00:01.00,0:00:03.00,Default,Alice,0,0,0,,{\\i1}An overlapping{\\i0} line\\Nin two rows
Comment: 0,0:00:01.20,0:00:01.80,Default,,0,0,0,,a comment line that is not shown
Dialogue: 5,0:00:02.00,0:00:04.00,Signs,,0,0,0,,{\\pos(640,120)\\fad(200,200)}A SIGN
Dialogue: 1,0:00:03.00,0:00:03.00,Signs,,0,0,0,,No time at all
Dialogue: 0,0:00:05.00,0:00:04.00,Signs,,0,0,0,,Ends before it starts
Dialogue: 0,0:00:06.00,0:00:07.00,OP Romaji,singer,0,0,0,karaoke,{\\k20}ka{\\k30}ra{\\k25}o{\\k25}ke
Dialogue: 0,0:00:07.00,0:00:08.00,Ünïcödé 字幕,,0,0,0,,日本語の字幕です
Dialogue: 0,0:00:08.00,0:00:10.00,Default,,0,0,0,,abc
Dialogue: 0,0:00:10.00,0:00:12.00,Default,,0,0,0,,abcde
Dialogue: 0,0:00:12.00,0:00:13.00,Default,,0,0,0,,fifteen chars 1
Dialogue: 0,0:00:13.00,0:00:14.00,Default,,0,0,0,,twenty characters 12
Dialogue: 0,0:00:14.00,0:00:15.00,Default,,0,0,0,,twenty-five characters 12
Dialogue: 0,0:00:15.00,0:00:16.00,Default,,0,0,0,,  spaces at both ends\\h\\h
Dialogue: 0,0:00:16.00,0:00:17.00,Default,,0,0,0,,{\\an8}
Dialogue: 0,0:00:17.00,0:00:18.00,Missing Style,,0,0,0,,a line whose style is not in the file
Dialogue: 0,0:00:18.00,0:00:19.00,Default,,0,0,0,,a brace } without its pair
Dialogue: 0,1:02:03.45,1:02:04.00,Default,,0,0,0,,past the hour
"""

OLD_SSA = """[Script Info]
Title: An old script
ScriptType: v4.00
PlayResX: 640
PlayResY: 480

[V4 Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, TertiaryColour, BackColour, Bold, Italic, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, AlphaLevel, Encoding
Style: Default,Arial,20,16777215,65535,0,0,-1,0,1,2,1,2,10,10,10,0,1
Style: Top,Tahoma,18,65280,65535,0,0,0,-1,1,1,0,6,10,10,10,0,1

[Events]
Format: Marked, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: Marked=0,0:00:01.00,0:00:02.00,Default,,0000,0000,0000,,An SSA line
Dialogue: Marked=0,0:00:02.50,0:00:04.25,Top,Bob,0000,0000,0000,,{\\a6}At the top
Comment: Marked=0,0:00:03.00,0:00:03.50,Default,,0000,0000,0000,,an SSA comment
"""

PLAIN_SRT = """1
00:00:00,500 --> 00:00:02,499
A plain line.

2
00:00:02,505 --> 00:00:04,000
<i>In italics</i>
and a second row

3
00:00:04,001 --> 00:00:04,001
no time at all

7
00:00:05,000 --> 00:00:06,333
<b>Bold</b>, <u>underlined</u> and <font color="#ff0000">red</font>

8
01:00:00,007 --> 01:00:01,999
日本語 past the hour
"""

WEB_VTT = """WEBVTT

1
00:00:00.500 --> 00:00:02.000
A WebVTT line

00:00:02.500 --> 00:00:04.000 line:10%
<i>with a setting</i>
and two rows

00:00:04.005 --> 00:00:05.999
times that are no whole hundredths

00:00:06.009 --> 00:00:06.019
a hundredth long
"""

# (name, the type the attachment is given, how many bytes): four are fonts by the Python app's rules
ATTACHMENTS = [
    ("Alpha Sans.ttf", "font/ttf", 2000),
    ("BETA.OTF", "application/vnd.ms-opentype", 1500),
    ("booklet.pdf", "application/pdf", 900),  # (no picture: ffprobe would try to read made-up bytes as one)
    ("gamma.ttf", "application/octet-stream", 1200),
    ("notes.txt", "text/plain", 40),
    ("delta.bin", "application/x-truetype-font", 800),
]

# The subtitle files that are in no source: name, text, the bytes they are written as.
EXTERNAL = [
    ("outside.ass", FULL_ASS, "utf-8"),
    ("outside_bom.ass", FULL_ASS.replace("\n", "\r\n"), "utf-8-sig"),
    ("outside.ssa", OLD_SSA, "utf-8"),
    ("outside.srt", PLAIN_SRT, "utf-8"),
    ("outside.vtt", WEB_VTT, "utf-8"),
    ("LOUD.SRT", PLAIN_SRT, "utf-8"),
    ("empty.ass", "", "utf-8"),
    ("no_events.ass", FULL_ASS.split("[Events]")[0], "utf-8"),
]

# The tracks of subs.mkv after its video (track 0), in order: id, what the file was
SUBS_TRACKS = [(1, "full.ass"), (2, "old.ssa"), (3, "plain.srt"), (4, "web.vtt")]


def build(folder: Path, ffmpeg: Path, mkvmerge: str = "mkvmerge") -> None:
    folder.mkdir(parents=True, exist_ok=True)
    parts = folder / "parts"
    parts.mkdir(exist_ok=True)

    def run(*args) -> None:
        done = subprocess.run([str(a) for a in args], capture_output=True, text=True)
        assert done.returncode in (0, 1), f"{args[0]} failed: {done.stdout[-600:]}{done.stderr[-600:]}"  # (mkvmerge: 1 is a warning)

    run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=d=2:s=320x240:r=24", "-c:v", "mpeg4", "-q:v", "6", "-an", parts / "video.mkv")
    for name, text in (("full.ass", FULL_ASS), ("old.ssa", OLD_SSA), ("plain.srt", PLAIN_SRT), ("web.vtt", WEB_VTT)):
        (parts / name).write_bytes(text.encode("utf-8"))
    for name, text, encoding in EXTERNAL:
        (folder / name).write_bytes(text.encode(encoding))

    attach = []
    for number, (name, mime, size) in enumerate(ATTACHMENTS):
        path = parts / f"attachment_{number}"
        path.write_bytes(random.Random(1000 + number).randbytes(size))
        attach += ["--attachment-mime-type", mime, "--attachment-name", name, "--attach-file", path]

    # every kind of text track, and the attachments
    run(mkvmerge, "-q", "-o", folder / "subs.mkv", parts / "video.mkv", "--language", "0:eng", parts / "full.ass", "--language", "0:ger",
        parts / "old.ssa", "--language", "0:fre", parts / "plain.srt", "--language", "0:jpn", parts / "web.vtt", *attach)
    # one SubRip track and nothing attached
    run(mkvmerge, "-q", "-o", folder / "plain.mkv", parts / "video.mkv", parts / "plain.srt")
    # no pictures: subtitles alone
    run(mkvmerge, "-q", "-o", folder / "subs_only.mks", parts / "full.ass")
