"""Track reading and extraction against the real tools and a real file.

The comparisons with the Python app (test_tools_reference.py) use stand-in
tools; these check the same commands against ground truth: a Matroska file
made here with a known delay, what mkvmerge itself reports about it, and what
mkvextract itself writes when run directly."""

import filecmp
import json
import shutil
import subprocess

import pytest

from helpers import FFMPEG, vsg

MKVMERGE, MKVEXTRACT = shutil.which("mkvmerge"), shutil.which("mkvextract")
pytestmark = pytest.mark.skipif(not (MKVMERGE and MKVEXTRACT), reason="mkvmerge / mkvextract are not installed")

FONT = bytes(range(256)) * 4
COVER = b"\xff\xd8\xff\xe0not really a picture"
SRT = "1\n00:00:00,500 --> 00:00:01,500\nHello\n\n2\n00:00:01,600 --> 00:00:01,900\nBye\n"


@pytest.fixture(scope="module")
def film(tmp_path_factory):
    """Video, an audio track, the same audio again 250 ms late and named, a
    subtitle track, a font and a picture attached."""
    folder = tmp_path_factory.mktemp("real")
    base = folder / "base.mkv"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=d=2:s=320x240:r=24000/1001",
                    "-f", "lavfi", "-i", "sine=d=2:r=48000", "-c:v", "mpeg2video", "-c:a", "ac3", str(base)], check=True)
    (folder / "My Font.ttf").write_bytes(FONT)
    (folder / "cover.jpg").write_bytes(COVER)
    (folder / "subs.srt").write_text(SRT)
    path = folder / "Real Film.2024.mkv"
    done = subprocess.run(
        [MKVMERGE, "-q", "-o", str(path), "--language", "0:jpn", "--language", "1:jpn", str(base),
         "-D", "--sync", "1:250", "--language", "1:eng", "--track-name", "1:Late dub", str(base),
         "--language", "0:eng", str(folder / "subs.srt"),
         "--attachment-mime-type", "font/ttf", "--attach-file", str(folder / "My Font.ttf"),
         "--attachment-mime-type", "image/jpeg", "--attach-file", str(folder / "cover.jpg")],
        capture_output=True, text=True)
    assert done.returncode in (0, 1), done.stdout  # 1: finished with warnings
    return path


def mkvmerge_says(path):
    return json.loads(subprocess.run([MKVMERGE, "-J", str(path)], capture_output=True, text=True, check=True).stdout)


def test_tracks_match_what_mkvmerge_reports(config, film):
    run = vsg(config, "tracks", str(film))
    assert run.code == 0 and run.status == "ok", run.events
    ours, truth = run.one("tracks"), mkvmerge_says(film)
    assert ours["container_type"] == truth["container"]["type"] == "Matroska"
    assert len(ours["tracks"]) == len(truth["tracks"]) == 4
    for mine, theirs in zip(ours["tracks"], truth["tracks"]):
        props = theirs["properties"]
        assert (mine["id"], mine["type"], mine["codec"]) == (theirs["id"], theirs["type"], theirs["codec"])
        assert mine["codec_id"] == props["codec_id"] and mine["language"] == props["language"]
        assert mine["track_name"] == props.get("track_name", "")
        assert mine["minimum_timestamp_ns"] == props.get("minimum_timestamp", 0)
    by_type = [(t["type"], t["language"], t["track_name"], t["container_delay_ms"]) for t in ours["tracks"]]
    # the delay given to mkvmerge when the file was made comes back as that track's container delay
    assert by_type == [("video", "jpn", "", 0), ("audio", "jpn", "", 0), ("audio", "eng", "Late dub", 250),
                       ("subtitles", "eng", "", 0)]
    # the subtitle track starts at 500 ms, and still has no container delay: only audio and video carry one
    assert ours["tracks"][3]["minimum_timestamp_ns"] == 500_000_000
    assert [(a["file_name"], a["content_type"], a["size"]) for a in ours["attachments"]] == [
        ("My Font.ttf", "font/ttf", len(FONT)), ("cover.jpg", "image/jpeg", len(COVER))]


def test_extracted_files_are_what_mkvextract_writes(config, film, tmp_path):
    ours_dir, truth_dir = tmp_path / "ours", tmp_path / "truth"
    ours_dir.mkdir(), truth_dir.mkdir()
    run = vsg(config, "--role", "Source 2", "extract", str(film), str(ours_dir))
    assert run.code == 0 and run.status == "ok", run.events
    tracks = run.one("extracted")["tracks"]
    assert [(t["id"], t["type"], t["source"]) for t in tracks] == [
        (0, "video", "Source 2"), (1, "audio", "Source 2"), (2, "audio", "Source 2"), (3, "subtitles", "Source 2")]
    assert [t["path"] for t in tracks] == [str(ours_dir / f"Source_2_track_Real Film.2024_{i}.{ext}")
                                           for i, ext in enumerate(["mpg", "ac3", "ac3", "srt"])]

    specs = [f"{t['id']}:{truth_dir / str(t['id'])}" for t in tracks]
    subprocess.run([MKVEXTRACT, str(film), "tracks", *specs], capture_output=True, check=True)
    for t in tracks:
        assert filecmp.cmp(t["path"], truth_dir / str(t["id"]), shallow=False), t["path"]
    # the two audio tracks are the same audio; the delay is the container's, not the stream's
    assert filecmp.cmp(tracks[1]["path"], tracks[2]["path"], shallow=False)


def test_chosen_tracks_only(config, film, tmp_path):
    out = tmp_path / "out"
    out.mkdir()
    run = vsg(config, "--tracks", "2,3", "extract", str(film), str(out))
    assert run.code == 0
    assert [t["id"] for t in run.one("extracted")["tracks"]] == [2, 3]
    assert sorted(p.name for p in out.iterdir()) == ["Source_1_track_Real Film.2024_2.ac3",
                                                     "Source_1_track_Real Film.2024_3.srt"]
    # mkvextract writes SRT with a byte order mark and CRLF line ends
    assert (out / "Source_1_track_Real Film.2024_3.srt").read_text(encoding="utf-8-sig").replace("\r\n", "\n").strip() == SRT.strip()


def test_font_attachments_come_out_whole(config, film, tmp_path):
    out = tmp_path / "out"
    out.mkdir()
    run = vsg(config, "--role", "Source 2", "attachments", str(film), str(out))
    assert run.code == 0 and run.status == "ok"
    files = run.one("attachments")["files"]
    assert files == [str(out / "Source 2_att_1_My Font.ttf")]  # the picture is no font
    assert (out / "Source 2_att_1_My Font.ttf").read_bytes() == FONT
    assert [p.name for p in out.iterdir()] == ["Source 2_att_1_My Font.ttf"]


def test_a_file_that_is_not_matroska(config, tmp_path):
    junk = tmp_path / "junk.mkv"
    junk.write_bytes(b"not a media file at all\n" * 50)
    run = vsg(config, "tracks", str(junk))
    # mkvmerge itself answers with JSON saying it does not know the container: no tracks
    truth = mkvmerge_says(junk) if subprocess.run([MKVMERGE, "-J", str(junk)], capture_output=True).returncode == 0 else None
    if truth is None:
        assert run.code == 1 and run.status == "failed"
    else:
        assert run.code == 0 and run.one("tracks")["tracks"] == [] and truth.get("tracks", []) == []

    run = vsg(config, "extract", str(tmp_path / "missing.mkv"), str(tmp_path))
    assert run.code == 1 and run.status == "failed"
    assert "Could not get stream info for extraction from" in run.of("log")[-1]["text"]


@pytest.fixture(scope="module")
def acm_film(tmp_path_factory):
    """A file whose audio tracks are AC-3, A_MS/ACM, AC-3, A_MS/ACM (ids 1 to
    4), each a different tone at a different rate, so any two differ. ffmpeg's
    own Matroska writer stores ADPCM as A_MS/ACM."""
    path = tmp_path_factory.mktemp("acm") / "film.mkv"
    tones = [("440", "48000"), ("880", "44100"), ("1320", "48000"), ("1760", "22050")]
    sources = [arg for tone, rate in tones for arg in ("-f", "lavfi", "-i", f"sine=f={tone}:d=2:r={rate}")]
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=d=2:s=320x240:r=25", *sources,
                    "-map", "0:v", "-map", "1:a", "-map", "2:a", "-map", "3:a", "-map", "4:a", "-c:v", "mpeg2video",
                    "-c:a:0", "ac3", "-c:a:1", "adpcm_ms", "-c:a:2", "ac3", "-c:a:3", "adpcm_ms", str(path)], check=True)
    codecs = [t["properties"]["codec_id"] for t in mkvmerge_says(path)["tracks"]]
    assert codecs == ["V_MPEG2", "A_AC3", "A_MS/ACM", "A_AC3", "A_MS/ACM"]
    return path


@pytest.mark.parametrize("chosen", [None, [4], [2], [2, 4], [3, 4], [1, 4]], ids=str)
def test_acm_audio_is_the_chosen_track_whatever_else_is_chosen(config, acm_film, tmp_path, chosen):
    """An A_MS/ACM track goes through ffmpeg, named by its place among the
    file's audio tracks. That place must not depend on which other tracks were
    chosen. (The Python app gets this wrong: choosing only id 4 gives id 1's audio.)"""
    out = tmp_path / "out"
    out.mkdir()
    args = ["--tracks", ",".join(map(str, chosen))] if chosen else []
    run = vsg(config, *args, "extract", str(acm_film), str(out))
    assert run.code == 0 and run.status == "ok", run.events
    extracted = {t["id"]: t["path"] for t in run.one("extracted")["tracks"]}
    assert sorted(extracted) == (chosen or [0, 1, 2, 3, 4])

    for track_id in (2, 4):
        if track_id not in extracted:
            continue
        assert extracted[track_id].endswith(f"_{track_id}.wav")
        # ground truth: that very stream, named by its number in the file (a
        # Matroska track id is ffmpeg's stream number), copied the same way
        truth = tmp_path / f"truth_{track_id}.wav"
        subprocess.run([str(FFMPEG), "-y", "-v", "error", "-nostdin", "-i", str(acm_film), "-map", f"0:{track_id}",
                        "-vn", "-sn", "-c:a", "copy", str(truth)], check=True)
        assert filecmp.cmp(extracted[track_id], truth, shallow=False), f"track {track_id} is not its own audio"
    # the two ACM tracks really are different audio, so the comparison above can tell them apart
    both = tmp_path / "other.wav"
    subprocess.run([str(FFMPEG), "-y", "-v", "error", "-nostdin", "-i", str(acm_film), "-map", "0:2", "-c:a", "copy",
                    str(both)], check=True)
    if 4 in extracted:
        assert not filecmp.cmp(extracted[4], both, shallow=False)


def test_track_list_describes_a_real_file(config, tmp_path):
    """The descriptions carry what the file was made with: its size and frame
    rate, each track's language and name, the audio's rate and channels."""
    base, film = tmp_path / "base.mkv", tmp_path / "clean.mkv"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=d=2:s=320x240:r=24000/1001",
                    "-f", "lavfi", "-i", "sine=d=2:r=48000", "-c:v", "mpeg2video", "-b:v", "400k", "-c:a", "ac3",
                    "-b:a", "192k", "-ac", "2", str(base)], check=True)
    (tmp_path / "subs.srt").write_text(SRT)
    subprocess.run([MKVMERGE, "-q", "-o", str(film), "--language", "0:jpn", "--language", "1:jpn", str(base),
                    "-D", "--language", "1:eng", "--track-name", "1:Late dub", str(base),
                    "--language", "0:eng", str(tmp_path / "subs.srt")], capture_output=True)

    run = vsg(config, "--role", "Source 2", "track-list", str(film))
    assert run.code == 0 and run.status == "ok", run.events
    tracks = run.one("track_list")["tracks"]
    assert [(t["id"], t["type"], t["codec_id"], t["lang"], t["name"], t["audio_channels"]) for t in tracks] == [
        (0, "video", "V_MPEG2", "jpn", "", ""), (1, "audio", "A_AC3", "jpn", "", 2),
        (2, "audio", "A_AC3", "eng", "Late dub", 2), (3, "subtitles", "S_TEXT/UTF8", "eng", "", "")]
    assert all(t["source"] == "Source 2" and t["original_path"] == str(film) for t in tracks)
    video, first, late, subs = (t["description"] for t in tracks)
    assert video.startswith("MPEG-2 (jpn) | 320x240, 23.976 fps, ")
    # the bit rate asked of the encoder is the one ffprobe reads back from the stream
    assert first == "AC-3 (jpn) | 192 kb/s, 48000 Hz, 32-bit, 2 ch, Stereo"
    assert late == "AC-3 (eng) 'Late dub' | 192 kb/s, 48000 Hz, 32-bit, 2 ch, Stereo"
    assert subs == "SRT (eng)"


def test_track_list_keeps_ffprobe_details_when_ffprobe_complains(config, film):
    """Fixed against the Python app (docs/plans/native-rewrite.md, "Fixed here"): a tool's error output is read
    together with its normal output. `film` has an attached picture that is no real JPEG; ffprobe says so on its
    error output, and the text is then no longer JSON. The track list reads the answer out of it all the same,
    and every track has its details. (The Python app lists them without: resolution, frame rate, profile.)"""
    run = vsg(config, "--role", "Source 2", "track-list", str(film))
    assert run.code == 0 and run.status == "ok"
    described = [t["description"] for t in run.one("track_list")["tracks"]]
    assert described[0] == "MPEG-2 (jpn) | 320x240, 23.976 fps, Main@L8"
    assert [d.split(" | ")[0] for d in described] == ["MPEG-2 (jpn)", "AC-3 (jpn)", "AC-3 (eng) 'Late dub'", "SRT (eng)"]
    assert not [e["text"] for e in run.of("log") if e["level"] == "warning"]
