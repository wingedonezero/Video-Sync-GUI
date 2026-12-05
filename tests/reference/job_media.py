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
  s3.mka   sound alone, 80 ms earlier (so it runs past the pictures' end): as
           PCM, as AC-3, as Opus and as FLAC
  s2_codecs.mkv  the pictures, and the sound 250 ms later in every codec a
           job's audio step tells apart: PCM (16 bit, the track the analysis
           measures), E-AC-3 (with a dialogue normalisation to take out),
           AAC, MPEG audio, Opus, Vorbis, TrueHD, DTS, ALAC, and PCM of 24
           and of 32 bits (no floating-point PCM: mkvextract has no way to
           write it, so a job with such a track ends at its extraction)
  p1.mkv   for video-verified sync, which matches pictures and leaves MPEG-2 alone: the same pictures as MPEG-4
           (taken from an AVI, the one kind of MPEG-4 part 2 track mkvextract can write again), the sound, an ASS
           and a SubRip track
  p2.mkv   those pictures six frames later (250 ms at 24 frames a second) with the sound 250 ms later: pictures
           and sound agree; an ASS track, a Blu-ray image track and a DVD one
  p2_frame.mkv  the pictures seven frames later with the same sound: the pictures say one frame more than the sound
  p2_bare.mkv   p2's pictures and sound, and nothing else: no chapters
p1 has Source 1's chapters, p2 and p2_frame chapters of their own.
  s2_damaged.mkv  s2.mkv with one byte of its FLAC track changed (the track
           does not decode any more) and one of its AC-3 track (a frame
           does not start as a frame starts)
  s1_late.mkv  pictures that start 40 ms into the file, sound that starts
           120 ms into it

The pictures are MPEG-2 because a job takes Source 1's pictures out of
their file again, and mkvextract has no way to write the MPEG-4 part 2 the
other made files have. The sound is analyze_media's noise (whole-number
arithmetic), so the delays the analysis has to find are known; the text
tracks are edit_media's; the image tracks are those of tests/data/image_subs.

build(folder, ffmpeg, mkvmerge) makes them all. file_sum(path) is a file's size and SHA-256 for holding two runs'
files against each other; output_facts(path, work) is a merged file taken apart again.
"""

import hashlib
import json
import re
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
# another source's chapters: its own names and places (its pictures come six or seven frames after Source 1's)
OTHER_CHAPTERS = """CHAPTER01=00:00:00.000
CHAPTER01NAME=Start
CHAPTER02=00:00:12.500
CHAPTER02NAME=Scene
CHAPTER03=00:00:30.250
CHAPTER03NAME=Credits
"""


def without_chapter_ids(xml: bytes) -> bytes:
    """A chapter file without its unique ids: mkvmerge draws them when the made sources are muxed, anew at every build."""
    return re.sub(rb"<(ChapterUID|EditionUID)>\d+</", rb"<\1>0</", xml)


def file_sum(path: Path) -> list:
    """A file's size and SHA-256. An Ogg file (Opus, Vorbis) without its stream's serial number: mkvextract draws a
    new one at every run, and every page's checksum goes with it; all else in the file is held."""
    data = path.read_bytes()
    if path.name.endswith("_chapters_modified.xml"):
        data = without_chapter_ids(data)
    if path.name.startswith("subtitle_data_track_") and path.suffix == ".json":
        # (everything a track holds, written by the subtitle step: with the work folder the track was read from, and
        # each operation with the time of day it was made)
        data = re.sub(rb'"timestamp": "[^"]*"', b'"timestamp": "T"', data)
        data = re.sub(rb'"source_path": "[^"]*/([^"/]*)"', rb'"source_path": "\1"', data)
        # (a signs track's copy is named by the Python job with an object's address, by the native job with a count)
        data = re.sub(rb"_generated_\w+\.", b"_generated_N.", data)
    if data[:4] == b"OggS":
        held, at = bytearray(data), 0
        while held[at:at + 4] == b"OggS" and at + 27 <= len(held):
            held[at + 14:at + 18] = held[at + 22:at + 26] = b"\0\0\0\0"  # the serial number, the checksum
            segments = held[at + 26]
            at += 27 + segments + sum(held[at + 27:at + 27 + segments])
        assert at == len(held), f"{path.name}: not Ogg pages to its end"
        data = bytes(held)
    return [len(data), hashlib.sha256(data).hexdigest()]


def debug_facts(folder: Path) -> dict:
    """What a job left in its debug folder (<the job's folder>/debug): every file by its name, with what it holds.
    Set aside is what differs from run to run: the date and time in the names and in the frame audit's report, and
    what the frame matcher's report and an OCR debug folder hold (their own tests hold those against Python: here
    it is that they are written, and where)."""
    facts = {}
    for path in sorted(folder.rglob("*")) if folder.exists() else []:
        if not path.is_file():
            continue
        name = re.sub(r"\d{8}_\d{6}", "STAMP", str(path.relative_to(folder)))
        if name.startswith("bitmap_timing/"):
            facts[name] = path.read_text(encoding="utf-8")
        elif name.startswith("frame_audit/"):
            facts[name] = re.sub(r"\d{4}-\d\d-\d\d[ T]\d\d:\d\d:\d\d(\.\d+)?", "WHEN", path.read_text(encoding="utf-8"))
        else:
            facts[name] = "there" if path.stat().st_size else "empty"
    return facts


def output_facts(path: Path, work: Path, mkvmerge: str = "mkvmerge", mkvextract: str = "mkvextract") -> dict:
    """A merged file taken apart again, for holding two merges against each other: what mkvmerge lists of it (the
    container, every track with its properties, the attachments, the chapters and tags), and of every track the data
    taken out again and the time of every block. Left out is only what mkvmerge draws or stamps at every run: the
    unique ids and the dates. `work` is emptied first: a file left there by an earlier run would be taken for a
    track's data."""
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)

    def said(*args) -> str:
        done = subprocess.run([str(a) for a in args], capture_output=True, text=True)
        assert done.returncode in (0, 1), f"{args[0]} failed: {done.stdout[-600:]}{done.stderr[-600:]}"
        return done.stdout

    def lasting(properties: dict) -> dict:
        return {k: v for k, v in properties.items() if "uid" not in k and "date" not in k}

    info = json.loads(said(mkvmerge, "-J", path))
    facts = {"container": lasting(info["container"]["properties"]), "tracks": [], "attachments": [],
             "chapters": info.get("chapters", []), "global_tags": info.get("global_tags", []), "track_tags": info.get("track_tags", []),
             # the chapters as mkvextract prints them (without the unique ids, drawn anew at every build of the sources)
             "chapters_xml": without_chapter_ids(said(mkvextract, path, "chapters", "-").encode("utf-8")).decode("utf-8")}
    for track in info["tracks"]:
        data, times = work / f"track_{track['id']}.bin", work / f"track_{track['id']}.times"
        said(mkvextract, path, "tracks", f"{track['id']}:{data}")
        said(mkvextract, path, "timestamps_v2", f"{track['id']}:{times}")
        # (a VobSub track comes out as two files, named by mkvextract)
        pieces = {other.suffix: file_sum(other) for other in sorted(work.glob(f"track_{track['id']}.*")) if other != times}
        assert pieces, f"track {track['id']} of {path.name} was not taken out"
        facts["tracks"].append({"id": track["id"], "type": track["type"], "codec": track["codec"], "properties": lasting(track["properties"]),
                                "data": pieces, "times": file_sum(times)})
    for attachment in info.get("attachments", []):
        data = work / f"attachment_{attachment['id']}.bin"
        said(mkvextract, path, "attachments", f"{attachment['id']}:{data}")
        facts["attachments"].append({k: v for k, v in attachment.items() if k != "properties"} | {"data": file_sum(data)})
    return facts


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
    # ... and in every codec the audio step tells apart
    later = sounds / "one_250_later.wav"
    for name, how in (("later.eac3", ["-c:a", "eac3", "-b:a", "192k", "-dialnorm", "-27"]), ("later.aac", ["-c:a", "aac", "-b:a", "128k", "-f", "adts"]),
                      ("later.mp2", ["-c:a", "mp2", "-b:a", "192k"]), ("later.opus", ["-c:a", "opus", "-strict", "-2", "-b:a", "96k"]),
                      ("later.ogg", ["-c:a", "vorbis", "-strict", "-2", "-ac", "2"]), ("later.thd", ["-c:a", "truehd", "-strict", "-2", "-ac", "2"]),
                      ("later.dts", ["-c:a", "dca", "-strict", "-2", "-ac", "2"]), ("later_alac.m4a", ["-c:a", "alac"]),
                      ("later24.wav", ["-c:a", "pcm_s24le", "-ac", "2"]), ("later32.wav", ["-c:a", "pcm_s32le"])):
        run(ffmpeg, "-v", "error", "-y", "-i", later, *how, parts / name)
    earlier = sounds / "one_80_earlier.wav"
    run(ffmpeg, "-v", "error", "-y", "-i", earlier, "-c:a", "ac3", "-b:a", "192k", parts / "earlier.ac3")
    run(ffmpeg, "-v", "error", "-y", "-i", earlier, "-c:a", "opus", "-strict", "-2", "-b:a", "96k", parts / "earlier.opus")
    run(ffmpeg, "-v", "error", "-y", "-i", earlier, "-c:a", "flac", parts / "earlier.flac")
    for file in (DATA / "image_subs").glob("pgs_plain.*"):
        shutil.copy(file, parts / file.name)
    for file in (DATA / "image_subs").glob("vob_text.*"):
        shutil.copy(file, parts / file.name)
    shutil.copy(DATA / "fonts" / "basic.ttf", parts / "Test Sans.ttf")
    shutil.copy(DATA / "fonts" / "medium.ttf", parts / "Test Sans Medium.ttf")
    (parts / "notes.txt").write_text("not a font\n", encoding="utf-8")
    (parts / "chapters.txt").write_text(CHAPTERS, encoding="utf-8")
    (parts / "other_chapters.txt").write_text(OTHER_CHAPTERS, encoding="utf-8")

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
    run(mkvmerge, "-q", "-o", folder / "s3.mka", "--language", "0:und", earlier, "--language", "0:eng", parts / "earlier.ac3",
        "--language", "0:eng", parts / "earlier.opus", "--language", "0:jpn", parts / "earlier.flac")
    run(mkvmerge, "-q", "-o", folder / "s2_codecs.mkv", parts / "video.mkv", "--language", "0:eng", later,
        *[part for name in ("later.eac3", "later.aac", "later.mp2", "later.opus", "later.ogg", "later.thd", "later.dts", "later_alac.m4a", "later24.wav",
                            "later32.wav") for part in ("--language", "0:eng", parts / name)])
    # pictures that are matched by video-verified sync: MPEG-4, as an AVI's track; and the same six and seven frames later
    for name, front in (("film", 0), ("film_6_later", 6), ("film_7_later", 7)):
        run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=d={SECONDS}:s=320x240:r=24", *(["-vf", f"tpad=start={front}"] if front else []),
            "-c:v", "mpeg4", "-q:v", "4", "-an", parts / f"{name}.avi")
    run(mkvmerge, "-q", "-o", folder / "p1.mkv", "--chapters", parts / "chapters.txt", parts / "film.avi", "--language", "0:jpn", sounds / "one.wav", "--language", "0:eng", texts / "full.ass",
        "--language", "0:fre", texts / "plain.srt")
    for name, film in (("p2.mkv", "film_6_later.avi"), ("p2_frame.mkv", "film_7_later.avi")):
        run(mkvmerge, "-q", "-o", folder / name, "--chapters", parts / "other_chapters.txt", parts / film, "--language", "0:eng", later,
            "--language", "0:eng", texts / "full.ass", "--language", "0:jpn", parts / "pgs_plain.sup", "--language", "0:eng", parts / "vob_text.idx")
    run(mkvmerge, "-q", "-o", folder / "p2_bare.mkv", parts / "film_6_later.avi", "--language", "0:eng", later)
    # these pictures are said to be progressive (an AVI's track says nothing of it, and a source whose pictures do
    # not say so cannot give its chapters to another)
    for name in ("p1.mkv", "p2.mkv", "p2_frame.mkv", "p2_bare.mkv"):
        run("mkvpropedit", "-q", folder / name, "--edit", "track:v1", "--set", "interlaced=2")
    # one byte inside the FLAC track changed (found by what stands around it in the FLAC file)
    flac, whole = (parts / "later.flac").read_bytes(), bytearray((folder / "s2.mkv").read_bytes())
    around = flac[len(flac) // 2:len(flac) // 2 + 24]
    assert whole.count(around) == 1, "the FLAC's bytes are not in s2.mkv as they are in the FLAC file"
    whole[whole.index(around) + 12] ^= 0x10
    # ... and the first byte of an AC-3 frame in the middle of that track (a frame of 192 kbit/s is 768 bytes)
    ac3 = (parts / "later.ac3").read_bytes()
    start = ac3[768 * 600:768 * 600 + 24]
    assert start[:2] == b"\x0b\x77" and whole.count(start) == 1, "the AC-3 frame is not in s2.mkv as it is in the AC-3 file"
    whole[whole.index(start)] ^= 0x10
    (folder / "s2_damaged.mkv").write_bytes(bytes(whole))
    # a Source 1 whose pictures start 40 ms into the file, and its sound 120 ms: the sound is 80 ms after the pictures
    run(mkvmerge, "-q", "-o", folder / "s1_late.mkv", "--sync", "0:40", parts / "video.mkv", "--language", "0:jpn", "--sync", "0:120", sounds / "one.wav")
    # a subtitle file that is in no source
    shutil.copy(folder / "subs" / "outside.srt", folder / "outside.srt")
