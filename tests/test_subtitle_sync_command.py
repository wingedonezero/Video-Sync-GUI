"""`vsg sub-convert` with a delay and with a video's frame times: a track
moved and written so that rounding puts no line on another frame.

The rules are compared with the Python app in test_subtitle_sync.py and
test_frame_timing.py; here the command is run on a file and a video made
here, and the answers follow from how they were made."""

import subprocess

import pytest

from helpers import FFMPEG, vsg

ASS = """[Script Info]
ScriptType: v4.00+

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,one
Comment: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,a note
Dialogue: 0,0:00:00.50,0:00:01.50,Default,,0,0,0,,two
"""


@pytest.fixture(scope="module")
def video(tmp_path_factory):
    """Three seconds at 24000/1001: frame 24 is at 1001 ms, frame 25 at 1043, frame 12 at 501, 13 at 542."""
    path = tmp_path_factory.mktemp("Source 1") / "film.mkv"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=d=3:s=160x120:r=24000/1001", "-c:v", "mpeg4", str(path)], check=True)
    return path


def lines_of(path) -> list[str]:
    return [line.split(",", 3)[1] + " " + line.split(",", 3)[2] for line in path.read_bytes().decode("utf-8-sig").split("\r\n") if line.startswith(("Dialogue", "Comment"))]


def test_a_delay_moves_every_line_but_the_comments(config, tmp_path):
    source, out = tmp_path / "in.ass", tmp_path / "out.ass"
    source.write_text(ASS)
    run = vsg(config, "--delay", "5", "sub-convert", str(source), str(out))
    assert run.status == "ok"
    found = run.one("subtitles")
    assert (found["delay_ms"], found["lines_moved"], found["frame_grid"], found["surgical"]) == (5.0, 2, None, None)
    # 1005 and 2005 ms cut to centiseconds; the comment where it was
    assert lines_of(out) == ["0:00:01.00 0:00:02.00", "0:00:01.00 0:00:02.00", "0:00:00.50 0:00:01.50"]
    assert (found["first_ms"], found["last_ms"]) == (505.0, 2005.0)
    texts = [e["text"] for e in run.of("log")]
    assert "[TimeBased] Delay: +5.000ms" in texts and "[TimeBased] Applied delay to 2 events" in texts
    # a delay below zero, written as SRT in milliseconds
    out = tmp_path / "out.srt"
    run = vsg(config, "--delay", "-250.5", "sub-convert", str(source), str(out))
    assert run.one("subtitles")["delay_ms"] == -250.5
    assert [line for line in out.read_text(encoding="utf-8-sig").split("\n") if "-->" in line] == ["00:00:00,749 --> 00:00:01,749", "00:00:00,249 --> 00:00:01,249"]


def test_a_video_s_frame_times_keep_a_line_on_its_frame(config, video, tmp_path):
    """Moved by 5 ms, the first line starts at 1005 ms: after frame 24 (1001 ms), so it shows from frame 25
    (1043 ms). Cut to a centisecond it would be 1000 ms, which is before frame 24: one frame early. With the
    video's frame times it is written as 1010 ms. The second line (505 ms, after frame 12 at 501) likewise."""
    source, plain, kept = tmp_path / "in.ass", tmp_path / "plain.ass", tmp_path / "kept.ass"
    source.write_text(ASS)
    assert vsg(config, "--delay", "5", "sub-convert", str(source), str(plain)).status == "ok"
    run = vsg(config, "--delay", "5", "--frames-of", str(video), "--index-folder", str(tmp_path), "sub-convert", str(source), str(kept))
    assert run.status == "ok", run.events[-3:]
    found = run.one("subtitles")
    assert found["frame_grid"] == "real timestamps (72 frames, ~23.978 fps, ffms2 index)"
    assert lines_of(plain) == ["0:00:01.00 0:00:02.00", "0:00:01.00 0:00:02.00", "0:00:00.50 0:00:01.50"]
    assert lines_of(kept) == ["0:00:01.01 0:00:02.01", "0:00:01.00 0:00:02.00", "0:00:00.51 0:00:01.51"]
    assert found["surgical"] == {"events": 2, "starts_adjusted": 2, "ends_adjusted": 2, "ends_coordinated": 0, "durations_preserved": 2, "durations_changed": 0}
    assert list(tmp_path.glob("*.ffindex"))  # the video's index is kept in the folder
    # without a delay nothing needs it: every time is a whole centisecond already
    run = vsg(config, "--frames-of", str(video), "--index-folder", str(tmp_path), "sub-convert", str(source), str(kept))
    assert run.one("subtitles")["surgical"]["starts_adjusted"] == 0 and lines_of(kept) == lines_of(plain)


def test_what_cannot_be_done(config, video, tmp_path):
    source = tmp_path / "in.ass"
    source.write_text(ASS)
    for args in (("--delay", "soon", "sub-convert", str(source), "x.ass"), ("--delay",), ("--frames-of", str(video), "sub-convert", str(source), "x.ass"),
                 ("--index-folder", str(tmp_path), "sub-convert", str(source), "x.ass")):
        assert vsg(config, *args).code == 2, args
    run = vsg(config, "--frames-of", str(tmp_path / "none.mkv"), "--index-folder", str(tmp_path), "sub-convert", str(source), str(tmp_path / "x.ass"))
    assert run.code == 1 and run.status == "failed" and not (tmp_path / "x.ass").exists()
    sound = tmp_path / "sound.mkv"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=1", "-c:a", "ac3", str(sound)], check=True)
    run = vsg(config, "--frames-of", str(sound), "--index-folder", str(tmp_path), "sub-convert", str(source), str(tmp_path / "x.ass"))
    assert run.status == "failed" and run.log(304) and not (tmp_path / "x.ass").exists()


def styled(play_res: str) -> str:
    return ASS.replace("ScriptType: v4.00+\n", "ScriptType: v4.00+\n" + play_res).replace(",,one", ",,{\\pos(640,360)\\fs30}one")


def test_a_script_moved_onto_another_picture(config, tmp_path):
    """1280x720 to 1920x1080 is 1.5 times: the position, the font sizes and the margins with it. The script
    does not say ScaledBorderAndShadow, so its outline and shadow are in the video's pixels: they stay 2, and
    the script gets LayoutRes 1280x720, which keeps them (and blur) the same size against the text."""
    source, out = tmp_path / "in.ass", tmp_path / "out.ass"
    source.write_text(styled("PlayResX: 1280\nPlayResY: 720\n"))
    run = vsg(config, "--rescale", "1920x1080", "sub-convert", str(source), str(out))
    assert run.status == "ok", run.events[-3:]
    found = run.one("subtitles")
    assert found["operations"] == [{"operation": "rescale", "summary": "Rescaled from 1280x720 to 1920x1080", "events": 1, "styles": 1}]
    written = out.read_bytes().decode("utf-8-sig")
    assert "PlayResX: 1920\r\nPlayResY: 1080\r\nLayoutResX: 1280\r\nLayoutResY: 720\r\n" in written and "{\\pos(960,540)\\fs45}one" in written
    assert "Style: Default,Arial,72,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,15,15,15,1" in written
    assert ("[Rescale] 1280x720 (no source video, PlayRes taken as square pixels) -> 1920x1080 (square pixels): x 1.5000, y 1.5000, same picture shape, "
            "no bars, LayoutRes 1280x720") in [e["text"] for e in run.of("log")]
    # then every font size times 1.5 again, and onto a 16:9 DVD's pixels: bars need none, the text gets narrower
    run = vsg(config, "--rescale", "720x480", "--target-sar", "32:27", "--source-dar", "16:9", "--font-scale", "1.5", "sub-convert", str(source), str(out))
    found = run.one("subtitles")
    assert [done["operation"] for done in found["operations"]] == ["rescale", "size_multiplier"]
    written = out.read_bytes().decode("utf-8-sig")
    assert "PlayResX: 720\r\nPlayResY: 480\r\nLayoutResX: 1080\r\nLayoutResY: 720\r\n" in written
    # 48 * 480/720 = 32, times 1.5 = 48; ScaleX 100 * 27/32 = 84.375; margins 10 * 720/1280 and 10 * 480/720, rounded
    assert "Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,84.375,100,0,0,1,2,2,2,6,6,7,1" in written
    # a script with no resolution only gets one
    source.write_text(styled(""))
    run = vsg(config, "--rescale", "1920x1080", "sub-convert", str(source), str(out))
    assert run.one("subtitles")["operations"][0]["summary"] == "Set resolution to 1920x1080"
    assert "{\\pos(640,360)\\fs30}one" in out.read_bytes().decode("utf-8-sig")


def test_a_rescale_that_cannot_be_done(config, tmp_path):
    source, out = tmp_path / "in.ass", tmp_path / "out.ass"
    source.write_text(styled("PlayResX: wide\nPlayResY: 720\n"))
    run = vsg(config, "--rescale", "1920x1080", "sub-convert", str(source), str(out))
    assert run.code == 1 and run.status == "failed" and run.log(802) and not out.exists()
    source.write_text(styled("PlayResX: 1280\nPlayResY: 720\n"))
    run = vsg(config, "--font-scale", "50", "sub-convert", str(source), str(out))
    assert run.status == "failed" and "out of range" in run.log(802)[0]["text"] and not out.exists()
    for args in (("--rescale", "1920"), ("--rescale", "0x1080"), ("--rescale", "1920x-1"), ("--target-sar", "32x27"), ("--source-dar", "16:0"), ("--font-scale", "big"),
                 ("--source-size", "720:480")):
        assert vsg(config, *args, "sub-convert", str(source), str(out)).code == 2, args
