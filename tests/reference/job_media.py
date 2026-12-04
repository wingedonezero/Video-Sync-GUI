"""The made-up sources a whole job is tried on, built the same way by the
reference script (gen_job.py) and by the tests, so the files themselves need
not be committed.

Three sources of one programme, as a job has them:

  s1.mkv   pictures (MPEG-2, stored 320x240 and shown 16:9), sound as PCM
           (Japanese) and the same as AC-3 that starts 120 ms into the file
           (English, named), an ASS and a SubRip track, a font and a text
           file attached, chapters
  s2.mkv   the same pictures shown as they are stored; the sound 250 ms
           later, as PCM, as FLAC and as AC-3 (the last 80 ms into the
           file); an ASS track with a name, an SSA track, a Blu-ray image
           track (PGS) and a DVD one (VobSub); a font attached
  s3.mka   sound alone, 80 ms earlier
  s1_late.mkv  pictures that start 40 ms into the file, sound that starts
           120 ms into it

The pictures are MPEG-2 because a job takes Source 1's pictures out of
their file again, and mkvextract has no way to write the MPEG-4 part 2 the
other made files have. The sound is analyze_media's noise (whole-number
arithmetic), so the delays the analysis has to find are known; the text
tracks are edit_media's; the image tracks are those of tests/data/image_subs.

build(folder, ffmpeg, mkvmerge) makes them all.
"""

import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import analyze_media  # noqa: E402
import edit_media  # noqa: E402

DATA = Path(__file__).resolve().parent.parent / "data"
SECONDS = analyze_media.SECONDS

CHAPTERS = """CHAPTER01=00:00:00.000
CHAPTER01NAME=Opening
CHAPTER02=00:00:10.010
CHAPTER02NAME=Part A
CHAPTER03=00:00:25.000
CHAPTER03NAME=Part B
"""


def build(folder: Path, ffmpeg: Path, mkvmerge: str = "mkvmerge") -> None:
    folder.mkdir(parents=True, exist_ok=True)
    parts = folder / "parts"
    parts.mkdir(exist_ok=True)

    def run(*args) -> None:
        done = subprocess.run([str(a) for a in args], capture_output=True, text=True)
        assert done.returncode in (0, 1), f"{args[0]} failed: {done.stdout[-600:]}{done.stderr[-600:]}"  # (mkvmerge: 1 is a warning)

    # the sounds and the text tracks, as the other made files have them
    analyze_media.build(folder / "analysis", ffmpeg, mkvmerge)
    edit_media.build(folder / "subs", ffmpeg, mkvmerge)
    sounds, texts = folder / "analysis" / "parts", folder / "subs" / "parts"

    # the pictures, once shown wide and once as stored
    for name, shape in (("video_wide", ["-aspect", "16:9"]), ("video", [])):
        run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=d={SECONDS}:s=320x240:r=24", "-c:v", "mpeg2video", "-q:v", "6", *shape, "-an",
            parts / f"{name}.mkv")
    # the same sound in other codecs
    run(ffmpeg, "-v", "error", "-y", "-i", sounds / "one.wav", "-c:a", "ac3", "-b:a", "192k", parts / "one.ac3")
    run(ffmpeg, "-v", "error", "-y", "-i", sounds / "one_250_later.wav", "-c:a", "ac3", "-b:a", "192k", parts / "later.ac3")
    run(ffmpeg, "-v", "error", "-y", "-i", sounds / "one_250_later.wav", "-c:a", "flac", parts / "later.flac")
    for file in (DATA / "image_subs").glob("pgs_plain.*"):
        shutil.copy(file, parts / file.name)
    for file in (DATA / "image_subs").glob("vob_text.*"):
        shutil.copy(file, parts / file.name)
    shutil.copy(DATA / "fonts" / "basic.ttf", parts / "Test Sans.ttf")
    shutil.copy(DATA / "fonts" / "medium.ttf", parts / "Test Sans Medium.ttf")
    (parts / "notes.txt").write_text("not a font\n", encoding="utf-8")
    (parts / "chapters.txt").write_text(CHAPTERS, encoding="utf-8")

    run(mkvmerge, "-q", "-o", folder / "s1.mkv", "--chapters", parts / "chapters.txt",
        parts / "video_wide.mkv",
        "--language", "0:jpn", sounds / "one.wav",
        "--language", "0:eng", "--track-name", "0:Commentary", "--sync", "0:120", parts / "one.ac3",
        "--language", "0:eng", texts / "full.ass",
        "--language", "0:fre", texts / "plain.srt",
        "--attachment-mime-type", "font/ttf", "--attach-file", parts / "Test Sans.ttf",
        "--attachment-mime-type", "text/plain", "--attach-file", parts / "notes.txt")
    run(mkvmerge, "-q", "-o", folder / "s2.mkv",
        parts / "video.mkv",
        "--language", "0:eng", sounds / "one_250_later.wav",
        "--language", "0:jpn", parts / "later.flac",
        "--language", "0:eng", "--sync", "0:80", parts / "later.ac3",
        "--language", "0:eng", "--track-name", "0:Signs & Songs", texts / "full.ass",
        "--language", "0:ger", texts / "old.ssa",
        "--language", "0:jpn", parts / "pgs_plain.sup",
        "--language", "0:eng", parts / "vob_text.idx",
        "--attachment-mime-type", "font/ttf", "--attach-file", parts / "Test Sans Medium.ttf")
    run(mkvmerge, "-q", "-o", folder / "s3.mka", "--language", "0:und", sounds / "one_80_earlier.wav")
    # a Source 1 whose pictures start 40 ms into the file, and its sound 120 ms: the sound is 80 ms after the pictures
    run(mkvmerge, "-q", "-o", folder / "s1_late.mkv", "--sync", "0:40", parts / "video.mkv", "--language", "0:jpn", "--sync", "0:120", sounds / "one.wav")
    # a subtitle file that is in no source
    shutil.copy(folder / "subs" / "outside.srt", folder / "outside.srt")
