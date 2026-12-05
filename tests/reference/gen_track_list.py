"""Writes tests/data/track_list.json: what the Python app's
get_track_info_for_dialog returns (each track with its one-line description)
for crafted mkvmerge and ffprobe outputs.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_track_list.py

The Python app runs against the stand-in mkvmerge and ffprobe of
tests/fake_tools.py, which print the JSON a case gives them. Paths are
written with <WORK> and <TOOLS>, as in gen_tools.py.
"""

from __future__ import annotations

import json
import os
import random
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(ROOT / "tests"))

sys.path.insert(0, str(ROOT / "tests" / "reference"))

import fake_tools  # noqa: E402
import fixed_here  # noqa: E402

fixed_here.apply()  # (the rules fixed in the native app, before what is run is taken from the module)

from vsg_core.extraction.tracks import get_track_info_for_dialog  # noqa: E402
from vsg_core.io.runner import CommandRunner  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

STAMP = re.compile(r"^\[\d\d:\d\d:\d\d\] ")


def track(tid: int, kind: str, **props) -> dict:
    return {"id": tid, "type": kind, "codec": "name", "properties": props}


def stream(index: int, kind: str, **fields) -> dict:
    return {"index": index, "codec_type": kind, **fields}


def cases_by_hand() -> list[tuple]:
    """name, mkvmerge JSON (or text), ffprobe JSON (or text), env, whether the file exists"""
    film_tracks = [
        track(0, "video", codec_id="V_MPEG4/ISO/AVC", language="jpn"),
        track(1, "audio", codec_id="A_AC3", language="jpn", track_name="Stereo", audio_channels=2,
              audio_sampling_frequency=48000),
        track(2, "audio", codec_id="A_TRUEHD", language="eng", audio_channels=8, audio_sampling_frequency=48000,
              audio_bits_per_sample=24),
        track(3, "audio", codec_id="A_DTS", audio_channels=6, audio_sampling_frequency=48000),
        track(4, "subtitles", codec_id="S_TEXT/ASS", language="eng", track_name="Signs 'n' Songs"),
        track(5, "subtitles", codec_id="S_HDMV/PGS"),
    ]
    film_streams = [
        stream(0, "video", codec_name="h264", profile="High", level=41, width=1920, height=1080,
               r_frame_rate="24000/1001", bit_rate="8050000"),
        stream(1, "audio", codec_name="ac3", bit_rate="192000"),
        stream(2, "audio", codec_name="truehd", codec_long_name="TrueHD (Dolby Atmos)", profile="Dolby TrueHD + Dolby Atmos"),
        stream(3, "audio", codec_name="dts", profile="DTS-HD MA", bit_rate="1536000"),
        stream(4, "subtitle", codec_name="ass"),
        stream(5, "subtitle", codec_name="hdmv_pgs_subtitle"),
    ]
    film = ({"tracks": film_tracks}, {"streams": film_streams})

    every_codec = [track(i, kind, codec_id=codec) for i, (kind, codec) in enumerate([
        ("video", "V_MPEGH/ISO/HEVC"), ("video", "V_MPEG4/ISO/AVC"), ("video", "V_MPEG1"), ("video", "V_MPEG2"),
        ("video", "V_VP9"), ("video", "V_AV1"), ("video", "V_MPEG4/ISO/ASP"), ("video", "V_MS/VFW/FOURCC"),
        ("video", "v_mpeg2"), ("audio", "A_AC3"), ("audio", "A_EAC3"), ("audio", "A_DTS"), ("audio", "A_TRUEHD"),
        ("audio", "A_FLAC"), ("audio", "A_AAC"), ("audio", "A_OPUS"), ("audio", "A_VORBIS"),
        ("audio", "A_PCM/INT/LIT"), ("audio", "A_MS/ACM"), ("audio", "A_MPEG/L3"), ("audio", ""),
        ("subtitles", "S_HDMV/PGS"), ("subtitles", "S_TEXT/UTF8"), ("subtitles", "S_TEXT/ASS"),
        ("subtitles", "S_TEXT/SSA"), ("subtitles", "S_VOBSUB"), ("subtitles", "S_TEXT/WEBVTT"), ("buttons", "B_VOBBTN")])]
    every_codec.append({"id": 99, "type": "audio", "properties": {}})  # no codec id at all

    video_variants = [
        dict(width=1920, height=1080), dict(width=0, height=1080), dict(width=720), dict(),
        dict(r_frame_rate="24000/1001"), dict(r_frame_rate="25/1"), dict(r_frame_rate="0/1"), dict(r_frame_rate="0/0"),
        dict(r_frame_rate="30"), dict(r_frame_rate="a/b"), dict(r_frame_rate="60000/1001"), dict(r_frame_rate="0/2"),
        dict(r_frame_rate="1/3"), dict(r_frame_rate="2/3"), dict(r_frame_rate="24/1/1"), dict(r_frame_rate=" 30 / 1 "),
        dict(bit_rate="8050000"), dict(bit_rate="8049999"), dict(bit_rate="950000"), dict(bit_rate="N/A"),
        dict(bit_rate=""), dict(bit_rate="0"), dict(bit_rate="25000000"), dict(bit_rate="1_000_000"),
        dict(profile="High"), dict(profile="High", level=41), dict(profile="Main", level=4),
        dict(profile="Main 10", level=150), dict(profile="High", level=-99), dict(profile="", level=30),
        dict(level=41), dict(profile="Main", level=0),
        # a level as each codec counts it
        dict(codec_name="hevc", profile="Main 10", level=153), dict(codec_name="hevc", profile="Main", level=150),
        dict(codec_name="hevc", profile="Main", level=93), dict(codec_name="hevc", profile="Main", level=186),
        dict(codec_name="hevc", profile="Main", level=-99), dict(codec_name="av1", profile="Main", level=13),
        dict(codec_name="av1", profile="Main", level=0), dict(codec_name="vp9", profile="Profile 0", level=41),
        dict(codec_name="h264", profile="Baseline", level=9), dict(codec_name="h264", profile="High", level=52),
        dict(codec_name="mpeg2video", profile="Main", level=8), dict(codec_name="vc1", profile="Advanced", level=3),
        dict(codec_name="h264", profile="High", level=-99), dict(codec_name="h264", profile="High 4:1", level=41),
        dict(color_transfer="smpte2084"), dict(color_transfer="arib-std-b67"), dict(color_transfer="bt709"),
        dict(side_data_list=[{"side_data_type": "DOVI configuration record"}]),
        dict(side_data_list=[{"side_data_type": "Mastering display metadata"}, {"other": 1}]),
        dict(width=3840, height=2160, r_frame_rate="24000/1001", bit_rate="60000000", profile="Main 10", level=153,
             color_transfer="smpte2084", side_data_list=[{"side_data_type": "DOVI configuration record"}]),
    ]
    videos = ({"tracks": [track(i, "video", codec_id="V_MPEGH/ISO/HEVC", language="und") for i in range(len(video_variants))]},
              {"streams": [stream(i, "video", **v) for i, v in enumerate(video_variants)]})

    audio_props = [
        dict(audio_channels=1), dict(audio_channels=2), dict(audio_channels=6), dict(audio_channels=8),
        dict(audio_channels=3), dict(audio_channels=0), dict(), dict(audio_sampling_frequency=44100),
        dict(audio_sampling_frequency=0), dict(audio_bits_per_sample=24), dict(audio_bits_per_sample=0),
        dict(audio_channels=6, channel_layout="5.1(side)"), dict(audio_channels=2, channel_layout=""),
        dict(audio_sampling_frequency=96000, audio_bits_per_sample=24, audio_channels=8, track_name="Main"),
        dict(track_name=""), dict(track_name="  "), dict(language="jpn"), dict(language=""),
    ]
    audio_streams = [dict(bit_rate="192000"), dict(bit_rate="1536000"), dict(bit_rate="999"), dict(bit_rate="1000"),
                     dict(bit_rate="12345678"), dict(bit_rate="N/A"), dict(), dict(bit_rate="-1500"),
                     dict(profile="DTS-HD MA"), dict(profile="DTS-HD HRA"), dict(profile="DTS-HD MA + DTS:X"),
                     dict(codec_long_name="TrueHD (Atmos)"), dict(profile="DTS-HD HRA", codec_long_name="x Atmos"),
                     dict(profile="DTS"), dict(profile=""), dict(codec_long_name=""), dict(bit_rate="640000"),
                     dict(bit_rate="5")]
    audios = ({"tracks": [track(i, "audio", codec_id="A_DTS", **p) for i, p in enumerate(audio_props)]},
              {"streams": [stream(i, "audio", **s) for i, s in enumerate(audio_streams)]})

    pcm_names = ["pcm_s16le", "pcm_s24le", "pcm_s32be", "pcm_f32le", "pcm_f64be", "pcm_u8", "pcm_s8", "pcm_bluray",
                 "pcm_dvd", "pcm_s16le_planar", "pcm_alaw", "pcm_s24daud", "PCM_S16LE", "pcm_s", "pcm_s16", "", "flac"]
    pcm = ({"tracks": [track(i, "audio", codec_id="A_PCM/INT/LIT", audio_channels=2) for i in range(len(pcm_names))]
            + [track(50, "audio", codec_id="A_FLAC")]},
           {"streams": [stream(i, "audio", codec_name=n) for i, n in enumerate(pcm_names)]
            + [stream(50, "audio", codec_name="pcm_s16le")]})

    # ffprobe lists a cover picture as a video stream and puts streams in another order than their numbers
    mismatched = ({"tracks": [track(0, "video", codec_id="V_MPEG2"), track(1, "audio", codec_id="A_AC3"),
                              track(2, "audio", codec_id="A_AC3"), track(3, "subtitles", codec_id="S_TEXT/UTF8"),
                              track(4, "audio", codec_id="A_AC3")]},
                  {"streams": [stream(5, "video", codec_name="mjpeg", width=600, height=600),
                               stream(2, "audio", bit_rate="224000"), stream(1, "audio", bit_rate="448000"),
                               stream(0, "video", width=720, height=480), stream(3, "data", codec_name="bin_data")]})

    return [
        ("a typical film", *film, {}, True),
        ("every codec id", {"tracks": every_codec}, {"streams": []}, {}, True),
        ("video details", *videos, {}, True),
        ("audio details", *audios, {}, True),
        ("PCM formats", *pcm, {}, True),
        ("fewer ffprobe streams than tracks, and out of order", *mismatched, {}, True),
        ("ffprobe fails", *film, {"VSG_FAKE_FFPROBE_EXIT": "1"}, True),
        ("ffprobe prints nothing", film[0], "", {}, True),
        ("ffprobe prints something that is not JSON", film[0], "ffprobe: unreadable\n", {}, True),
        # a complaint in the same text as the answer: the answer is read all the same
        ("ffprobe complains before its answer", film[0], "[mjpeg @ 0x55d0c0] No JPEG data found in image\n" + json.dumps(film[1], indent=4), {}, True),
        ("ffprobe complains after its answer", film[0], json.dumps(film[1], indent=4) + "\n[matroska @ 0x1] Read error\n", {}, True),
        ("ffprobe complains before and after", film[0], "a complaint\nanother {one}\n" + json.dumps(film[1], indent=4) + "\nand a last one\n", {}, True),
        ("a complaint with a brace and no answer", film[0], "ffprobe: bad {\nvalue }\n", {}, True),
        ("a complaint and an answer that is cut off", film[0], "a complaint\n" + json.dumps(film[1], indent=4)[:-40], {}, True),
        ("ffprobe has no streams key", film[0], {"format": {}}, {}, True),
        ("mkvmerge fails", *film, {"VSG_FAKE_MKVMERGE_EXIT": "2"}, True),
        ("mkvmerge prints something that is not JSON", "mkvmerge: no\n", film[1], {}, True),
        ("mkvmerge's answer has no tracks", {"container": {"recognized": False}}, film[1], {}, True),
        ("mkvmerge's track list is empty", {"tracks": []}, film[1], {}, True),
        ("the file is not there", *film, {}, False),
    ]


def random_cases(count: int) -> list[tuple]:
    rng = random.Random(1113)
    codecs = {"video": ["V_MPEGH/ISO/HEVC", "V_MPEG4/ISO/AVC", "V_MPEG2", "V_MPEG4/ISO/ASP", "V_VP9"],
              "audio": ["A_AC3", "A_EAC3", "A_DTS", "A_TRUEHD", "A_FLAC", "A_PCM/INT/LIT", "A_MS/ACM", "A_WHAT"],
              "subtitles": ["S_TEXT/ASS", "S_HDMV/PGS", "S_VOBSUB", "S_TEXT/UTF8"]}
    out = []
    for n in range(count):
        tracks, streams = [], []
        for i in range(rng.randint(1, 8)):
            kind = rng.choice(["video", "audio", "audio", "audio", "subtitles", "subtitles"])
            props = {"codec_id": rng.choice(codecs[kind])}
            if rng.random() < 0.7: props["language"] = rng.choice(["jpn", "eng", "und", "fre"])
            if rng.random() < 0.4: props["track_name"] = rng.choice(["Commentary", "5.1 Surround", "日本語", "it's", ""])
            if kind == "audio":
                if rng.random() < 0.8: props["audio_channels"] = rng.choice([1, 2, 6, 8, 3])
                if rng.random() < 0.8: props["audio_sampling_frequency"] = rng.choice([44100, 48000, 96000])
                if rng.random() < 0.4: props["audio_bits_per_sample"] = rng.choice([16, 24, 32])
            tracks.append(track(i, kind, **props))
            if rng.random() < 0.85:
                f = {}
                if kind == "video":
                    if rng.random() < 0.9: f.update(width=rng.choice([720, 1280, 1920, 3840]), height=rng.choice([480, 720, 1080, 2160]))
                    if rng.random() < 0.9: f["r_frame_rate"] = rng.choice(["24000/1001", "30000/1001", "25/1", "60/1", "0/0"])
                    if rng.random() < 0.6: f["bit_rate"] = str(rng.randint(500_000, 80_000_000))
                    if rng.random() < 0.7: f["profile"] = rng.choice(["High", "Main", "Main 10", "Simple Profile"])
                    if rng.random() < 0.7: f["level"] = rng.choice([3, 30, 31, 40, 41, 51, 120, 153, -99])
                    if rng.random() < 0.3: f["color_transfer"] = rng.choice(["smpte2084", "arib-std-b67", "bt709"])
                elif kind == "audio":
                    if rng.random() < 0.7: f["bit_rate"] = str(rng.randint(32_000, 9_000_000))
                    if rng.random() < 0.3: f["profile"] = rng.choice(["DTS-HD MA", "DTS-HD HRA", "DTS", "LC"])
                    if rng.random() < 0.2: f["codec_long_name"] = rng.choice(["TrueHD + Atmos", "AC-3"])
                    if rng.random() < 0.5: f["codec_name"] = rng.choice(["pcm_s16le", "pcm_s24be", "pcm_f32le", "ac3", "dts"])
                streams.append(stream(i, {"subtitles": "subtitle"}.get(kind, kind), **f))
        out.append((f"random {n}", {"tracks": tracks}, {"streams": streams}, {}, True))
    return out


def main() -> None:
    base = ROOT / "build" / "reference-work" / "track_list"
    shutil.rmtree(base, ignore_errors=True)
    base.mkdir(parents=True)
    tools_dir = base / "tools"
    tools = fake_tools.write(tools_dir)
    cases = []
    for name, mkvmerge, ffprobe, env, exists in cases_by_hand() + random_cases(120):
        mkvmerge_text = mkvmerge if isinstance(mkvmerge, str) else json.dumps(mkvmerge, ensure_ascii=False)
        ffprobe_text = ffprobe if isinstance(ffprobe, str) else json.dumps(ffprobe, ensure_ascii=False)
        (base / "mkvmerge.json").write_text(mkvmerge_text, encoding="utf-8")
        (base / "ffprobe.json").write_text(ffprobe_text, encoding="utf-8")
        film = base / "A Film.mkv"
        film.unlink(missing_ok=True)
        if exists:
            film.write_bytes(b"")
        for key in ("VSG_FAKE_MKVMERGE_EXIT", "VSG_FAKE_FFPROBE_EXIT"):
            os.environ.pop(key, None)
        os.environ["VSG_FAKE_MKVMERGE_JSON"] = str(base / "mkvmerge.json")
        os.environ["VSG_FAKE_FFPROBE_JSON"] = str(base / "ffprobe.json")
        os.environ.update(env)

        lines: list[str] = []
        runner = CommandRunner(AppSettings(), lambda line: lines.append(STAMP.sub("", line, count=1)))
        result = get_track_info_for_dialog({"Source 2": str(film)}, runner, tools)

        def blank(value):
            if isinstance(value, str):
                return value.replace(str(tools_dir), "<TOOLS>").replace(str(base), "<WORK>")
            if isinstance(value, list):
                return [blank(v) for v in value]
            if isinstance(value, dict):
                return {k: blank(v) for k, v in value.items()}
            return value

        cases.append({"name": name, "mkvmerge_output": mkvmerge_text, "ffprobe_output": ffprobe_text, "env": env,
                      "file_exists": exists, "expected": {"tracks": blank(result["Source 2"]), "log": blank(lines)}})

    out = ROOT / "tests" / "data" / "track_list.json"
    lines_out = ",\n".join(json.dumps(c, ensure_ascii=False) for c in cases)
    out.write_text('{"generated_by": "tests/reference/gen_track_list.py", "cases": [\n' + lines_out + "\n]}\n",
                   encoding="utf-8")
    shutil.rmtree(ROOT / "build" / "reference-work", ignore_errors=True)
    described = sum(len(c["expected"]["tracks"]) for c in cases)
    print(f"{len(cases)} cases, {described} track descriptions -> tests/data/track_list.json")


if __name__ == "__main__":
    main()
