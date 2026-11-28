"""A video's frame index (src/media/frame_index.h, ffms2) on real files.

The truth is the file's own packets as ffprobe lists them: every packet's
presentation time, put in order. The index must give exactly those times, in
the form the Python app has them (two decimals of a millisecond).

That the same index gives the same frame times as the Python app's
VapourSynth plugin on real videos (WEB, Blu-ray, DVD, 240,746 frames) is
recorded in docs/plans/native-rewrite.md; the scripts are outside the repo."""

import json
import os
import subprocess
from pathlib import Path

import pytest

from helpers import FFMPEG, FFPROBE, VSG_UNIT

FRAME_INDEX_FAILED = 304  # src/base/msg.h


def make(folder: Path, name: str, rate: str, *encode: str) -> Path:
    path = folder / name
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc=d=3:s=160x120:r={rate}", *encode, str(path)], check=True)
    return path


def truth(path: Path) -> list[float]:
    """Each video packet's presentation time in ms, in order, to two decimals."""
    out = subprocess.run([str(FFPROBE), "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=time_base:packet=pts,flags", "-of", "json",
                          str(path)], capture_output=True, text=True, check=True)
    data = json.loads(out.stdout)
    num, den = (int(x) for x in data["streams"][0]["time_base"].split("/"))
    shown = sorted(int(p["pts"]) for p in data["packets"] if "D" not in p["flags"])
    return [float(f"{pts * num * 1000 / den:.2f}") for pts in shown]


def index(video: Path, index_file: Path, timecodes: Path | None = None) -> dict:
    out = subprocess.run([str(VSG_UNIT), "frame-index", str(video), str(index_file), *([str(timecodes)] if timecodes else [])], capture_output=True, text=True,
                         timeout=120)
    assert out.returncode == 0, out.stderr[-2000:]
    return json.loads(out.stdout.strip().split("\n")[-1])


def times_of(timecodes: Path) -> list[float]:
    header, *lines = timecodes.read_text().split("\n")
    assert header == "# timecode format v2"
    return [float(line) for line in lines if line]


@pytest.mark.parametrize("name, rate, encode, whole_ms, first_at_0", [
    ("film_b_frames.mkv", "24000/1001", ("-c:v", "mpeg2video", "-bf", "2", "-g", "12"), True, True),
    ("ntsc.mkv", "30000/1001", ("-c:v", "mpeg4"), True, True),
    ("pal.mkv", "25", ("-c:v", "mpeg2video", "-bf", "1"), True, True),
    ("film_b_frames.mp4", "24000/1001", ("-c:v", "mpeg4", "-bf", "2"), False, True),
    ("ntsc.mp4", "30000/1001", ("-c:v", "mpeg4"), False, True),
    ("film.ts", "24000/1001", ("-c:v", "mpeg2video", "-bf", "2"), False, False),
])
def test_the_times_are_the_files_own(tmp_path, name, rate, encode, whole_ms, first_at_0):
    video = make(tmp_path, name, rate, *encode)
    expected = truth(video)
    assert len(expected) > 60
    found = index(video, tmp_path / "v.ffindex", tmp_path / "times.txt")
    assert (found["frames"], found["source_frames"], found["built"], found["rebuilt"]) == (len(expected), len(expected), True, False)
    times = times_of(tmp_path / "times.txt")
    assert times == expected
    # what kind of timeline the container gives: whole milliseconds or finer, from 0 or not
    assert all(t == int(t) for t in times) == whole_ms
    assert (times[0] == 0) == first_at_0
    assert found["first_times"] == [repr(t) for t in times[:5]]


def test_the_index_file_is_used_again_and_rebuilt_when_it_is_no_good(tmp_path):
    video = make(tmp_path, "a.mkv", "24000/1001", "-c:v", "mpeg4")
    other = make(tmp_path, "b.mkv", "25", "-c:v", "mpeg4")
    file = tmp_path / "a.ffindex"
    first = index(video, file, tmp_path / "1.txt")
    assert first["built"] and not first["rebuilt"] and file.stat().st_size > 0
    again = index(video, file, tmp_path / "2.txt")
    assert not again["built"] and not again["rebuilt"]
    assert (tmp_path / "1.txt").read_bytes() == (tmp_path / "2.txt").read_bytes()
    # a file that is no index
    file.write_bytes(b"not an index")
    mended = index(video, file, tmp_path / "3.txt")
    assert mended["built"] and mended["rebuilt"]
    assert (tmp_path / "1.txt").read_bytes() == (tmp_path / "3.txt").read_bytes()
    # another video's index under this one's name: ffms2 refuses it when the video is opened, and it is built again
    other_file = tmp_path / "b.ffindex"
    index(other, other_file, tmp_path / "b.txt")
    file.write_bytes(other_file.read_bytes())
    mended = index(video, file, tmp_path / "4.txt")
    assert mended["built"] and mended["rebuilt"]
    assert (tmp_path / "1.txt").read_bytes() == (tmp_path / "4.txt").read_bytes() != (tmp_path / "b.txt").read_bytes()


def test_what_cannot_be_indexed(tmp_path):
    audio = tmp_path / "audio.mkv"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=1", "-c:a", "ac3", str(audio)], check=True)
    for path, text in ((audio, "has no video track"), (tmp_path / "none.mkv", "cannot be indexed"), (tmp_path, "cannot be indexed")):
        found = index(path, tmp_path / "x.ffindex")
        assert found["fails"] == FRAME_INDEX_FAILED and text in found["text"], found
    text_file = tmp_path / "words.mkv"
    text_file.write_text("this is no video\n" * 50)
    assert index(text_file, tmp_path / "y.ffindex")["fails"] == FRAME_INDEX_FAILED
    # the index cannot be written: where its folder should be there is a file
    video = make(tmp_path, "a.mkv", "25", "-c:v", "mpeg4")
    found = index(video, text_file / "a.ffindex")
    assert found["fails"] == FRAME_INDEX_FAILED and "cannot be written" in found["text"]


def test_the_index_folder_is_made_when_it_is_not_there(tmp_path):
    """As the Python app makes its "ffindex" folder in the job's temporary folder."""
    video = make(tmp_path, "a.mkv", "25", "-c:v", "mpeg4")
    file = tmp_path / "no" / "folder" / "a.ffindex"
    found = index(video, file)
    assert found["built"] and file.stat().st_size > 0


def test_the_index_files_name(tmp_path):
    """<folder>_<name without ending>_<size>_<time>.ffindex, as the Python app names it."""
    folder = tmp_path / "Source 2"
    folder.mkdir()
    video = make(folder, "Episode 01.v2.mkv", "25", "-c:v", "mpeg4")
    stat = os.stat(video)
    found = index(video, tmp_path / "x.ffindex")
    assert found["index_name"] == f"Source 2_Episode 01.v2_{stat.st_size}_{int(stat.st_mtime)}.ffindex"
