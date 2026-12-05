"""The made-up files a job with a stepped source is tried on, built the same way by the reference script
(gen_job_stepping.py) and by the test (test_gpu_job_stepping.py), so the files themselves need not be committed.

A stepped source is one whose delay against Source 1 changes at a few places: here, where the programme is silent.
The programme is forty seconds of gpu_signals' noise (whole-number arithmetic and a fixed hash) with two seconds of
it silent: from 13.5 s and from 25.5 s. Stored as PCM, so what is decoded is the samples written here; a second
audio track is other noise with the same silences, as AC-3.

  step1.mkv        Source 1: MPEG-4 pictures (24 frames a second, said to be progressive), the programme, the second
                   track, chapters at the silences
  step1_late.mkv   the same with its sound starting 120 ms into the file
  step1_short.mkv  the same with pictures that end at 30 s (the sound goes on to 40 s)
  step2.mkv        the programme 250 ms later up to the first silence and 500 ms later after it (that silence is a
                   quarter of a second longer): its pictures six frames later, and six frames more from there on.
                   Both audio tracks (the second with a container delay), an ASS and a SubRip track with lines
                   before, across and after the place
  step2_three.mkv  three parts: 500 ms later, then 250 ms later (the first silence a quarter of a second shorter),
                   then 400 ms later (the second one longer). Its pictures twelve frames later all through: only the
                   sound was edited. It has chapter marks of its own
  step2_plain.mkv  no steps: the programme 250 ms later all through
  step1_h264.mkv, step2_h264.mkv  step1.mkv and step2.mkv's first track with H.264 pictures, the kind scene detection
                   reads: the picture changes altogether at 14 s (the stepped file's at 14.25 s, inside its silence).
                   The pictures are committed files (tests/data/stepping_video/job_film*.mkv, made once with the
                   system's ffmpeg and libx264: the app's own ffmpeg has no H.264 encoder)
  step2_other_end.mkv  step2.mkv's first track, but from 30 s on another recording altogether: a correction of it
                   cannot match Source 1 there
  step2_filled.mkv the two parts again, but where Source 1 is silent this source has a second of quiet sound of its
                   own (from 13.9 s): the silence a cut can be made in is shorter than the cut

What a correction should make of each is known to the sample: the programme again, as Source 1 has it.
"""

import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import analyze_media  # noqa: E402
import gpu_signals  # noqa: E402

H264 = Path(__file__).resolve().parent.parent / "data" / "stepping_video"
RATE = analyze_media.RATE
SECONDS = analyze_media.SECONDS
N = SECONDS * RATE
ms = analyze_media.ms
SILENCES = ((13.5, 14.5), (25.5, 26.5))  # in the programme, seconds
FPS = 24

CHAPTERS = """CHAPTER01=00:00:00.000
CHAPTER01NAME=Part A
CHAPTER02=00:00:14.000
CHAPTER02NAME=Part B
CHAPTER03=00:00:26.000
CHAPTER03NAME=Part C
"""

ASS = """[Script Info]
ScriptType: v4.00+
PlayResX: 320
PlayResY: 240

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:01.50,Default,,0,0,0,,At the very start
Dialogue: 0,0:00:05.00,0:00:07.00,Default,,0,0,0,,In the first part
Dialogue: 0,0:00:13.20,0:00:13.90,Default,,0,0,0,,Just before the first place
Dialogue: 0,0:00:13.95,0:00:15.40,Default,,0,0,0,,Across the first place
Dialogue: 0,0:00:14.25,0:00:14.90,Default,,0,0,0,,Just after the first place
Comment: 0,0:00:15.00,0:00:16.00,Default,,0,0,0,,A comment in the second part
Dialogue: 0,0:00:20.00,0:00:22.00,Default,,0,0,0,,In the second part
Dialogue: 0,0:00:25.00,0:00:27.50,Default,,0,0,0,,Across the second place
Dialogue: 0,0:00:30.00,0:00:32.00,Default,,0,0,0,,In the third part
Dialogue: 0,0:00:38.50,0:00:39.90,Default,,0,0,0,,At the very end
"""

SRT = """1
00:00:05,000 --> 00:00:07,000
In the first part

2
00:00:13,950 --> 00:00:15,400
Across the first place

3
00:00:20,000 --> 00:00:22,000
In the second part

4
00:00:30,000 --> 00:00:32,000
In the third part
"""


def programme(seed: str) -> list[int]:
    out = gpu_signals.noise(seed, N)
    for start, end in SILENCES:
        out[round(start * RATE):round(end * RATE)] = [0] * (round(end * RATE) - round(start * RATE))
    return out


def stepped(base: list[int], parts: list[tuple[float, float]]) -> list[int]:
    """base moved later, part by part: (from this second of the result on, this many ms later)."""
    out: list[int] = []
    for i, (start, later) in enumerate(parts):
        end = round(parts[i + 1][0] * RATE) if i + 1 < len(parts) else N
        out += gpu_signals.shifted(base, ms(later))[round(start * RATE):end]
    assert len(out) == N
    return out


# every stepped sound: its parts. (A place lies where both neighbours are silent: 250 ms later the first silence
# runs from 13.75 s to 14.75 s, 500 ms later from 14.0 s to 15.0 s.)
TWO_PARTS = [(0.0, 250.0), (14.2, 500.0)]
THREE_PARTS = [(0.0, 500.0), (14.5, 250.0), (26.3, 400.0)]


def build(folder: Path, ffmpeg: Path, mkvmerge: str = "mkvmerge") -> None:
    folder.mkdir(parents=True, exist_ok=True)
    parts = folder / "parts"
    parts.mkdir(exist_ok=True)

    def run(*args) -> None:
        done = subprocess.run([str(a) for a in args], capture_output=True, text=True)
        assert done.returncode in (0, 1), f"{args[0]} failed: {done.stdout[-600:]}{done.stderr[-600:]}"  # (mkvmerge: 1 is a warning)

    one, two = programme("stepping-job-one"), programme("stepping-job-two")
    other_end = stepped(one, TWO_PARTS)
    other_end[30 * RATE:] = gpu_signals.noise("stepping-job-elsewhere", N - 30 * RATE)
    filled = gpu_signals.shifted(one, ms(250))[:round(13.9 * RATE)] + [v >> 3 for v in gpu_signals.noise("stepping-job-filler", RATE)] + \
        [0] * round(0.1 * RATE) + gpu_signals.shifted(one, ms(500))[15 * RATE:]
    assert len(filled) == N
    sounds = {"one": one, "two": two, "one_two_parts": stepped(one, TWO_PARTS), "two_two_parts": stepped(two, TWO_PARTS),
              "one_three_parts": stepped(one, THREE_PARTS), "one_later": gpu_signals.shifted(one, ms(250)), "one_other_end": other_end,
              "one_filled": filled}
    for name, samples in sounds.items():
        analyze_media.write_wav(parts / f"{name}.wav", samples)
    for name in ("two", "two_two_parts"):
        run(ffmpeg, "-v", "error", "-y", "-i", parts / f"{name}.wav", "-c:a", "ac3", "-b:a", "192k", parts / f"{name}.ac3")
    (parts / "chapters.txt").write_text(CHAPTERS, encoding="utf-8")
    (parts / "lines.ass").write_text(ASS, encoding="utf-8")
    (parts / "lines.srt").write_text(SRT, encoding="utf-8")

    # the pictures: as they are; six frames later and six more from the first place on (14.25 s of that file: frame
    # 342, which is frame 336 of the film); twelve frames later all through
    film = f"testsrc2=d={SECONDS}:s=320x240:r={FPS}"
    codec = ["-c:v", "mpeg4", "-q:v", "4", "-an"]
    run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", film, *codec, parts / "film.avi")
    run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", film, "-filter_complex",
        f"[0:v]split[a][b];[a]trim=end_frame=336,tpad=start=6[first];"
        f"[b]trim=start_frame=336,setpts=PTS-STARTPTS,tpad=start=6:start_mode=clone[rest];[first][rest]concat=n=2:v=1,trim=end_frame={SECONDS * FPS}",
        *codec, parts / "film_stepped.avi")
    run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", film, "-vf", f"tpad=start=12,trim=end_frame={SECONDS * FPS}", *codec, parts / "film_12_later.avi")
    run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", film, "-vf", f"tpad=start=6,trim=end_frame={SECONDS * FPS}", *codec, parts / "film_6_later.avi")

    run(mkvmerge, "-q", "-o", folder / "step1.mkv", "--chapters", parts / "chapters.txt", parts / "film.avi", "--language", "0:jpn", parts / "one.wav",
        "--language", "0:eng", parts / "two.ac3")
    run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", film, "-vf", f"trim=end_frame={30 * FPS}", *codec, parts / "film_short.avi")
    run(mkvmerge, "-q", "-o", folder / "step1_short.mkv", parts / "film_short.avi", "--language", "0:jpn", parts / "one.wav")
    run(mkvmerge, "-q", "-o", folder / "step1_late.mkv", "--chapters", parts / "chapters.txt", parts / "film.avi", "--language", "0:jpn", "--sync", "0:120",
        parts / "one.wav", "--language", "0:eng", "--sync", "0:120", parts / "two.ac3")
    run(mkvmerge, "-q", "-o", folder / "step2.mkv", parts / "film_stepped.avi", "--language", "0:jpn", parts / "one_two_parts.wav",
        "--language", "0:eng", "--track-name", "0:Commentary", "--sync", "0:80", parts / "two_two_parts.ac3",
        "--language", "0:eng", parts / "lines.ass", "--language", "0:fre", parts / "lines.srt")
    run(mkvmerge, "-q", "-o", folder / "step2_three.mkv", "--chapters", parts / "chapters.txt", parts / "film_12_later.avi", "--language", "0:jpn", parts / "one_three_parts.wav",
        "--language", "0:eng", parts / "lines.ass")
    run(mkvmerge, "-q", "-o", folder / "step2_plain.mkv", parts / "film_6_later.avi", "--language", "0:jpn", parts / "one_later.wav",
        "--language", "0:eng", parts / "lines.ass")
    run(mkvmerge, "-q", "-o", folder / "step1_h264.mkv", "--chapters", parts / "chapters.txt", H264 / "job_film.mkv", "--language", "0:jpn", parts / "one.wav")
    run(mkvmerge, "-q", "-o", folder / "step2_h264.mkv", H264 / "job_film_stepped.mkv", "--language", "0:jpn", parts / "one_two_parts.wav",
        "--language", "0:eng", parts / "lines.ass")
    for name, sound in (("step2_other_end.mkv", "one_other_end"), ("step2_filled.mkv", "one_filled")):
        run(mkvmerge, "-q", "-o", folder / name, parts / "film_stepped.avi", "--language", "0:jpn", parts / f"{sound}.wav", "--language", "0:eng",
            parts / "lines.ass")
    # these pictures are said to be progressive (an AVI's track says nothing of it)
    for name in ("step1.mkv", "step1_late.mkv", "step1_short.mkv", "step2.mkv", "step2_three.mkv", "step2_plain.mkv", "step2_other_end.mkv", "step2_filled.mkv"):
        run("mkvpropedit", "-q", folder / name, "--edit", "track:v1", "--set", "interlaced=2")
