"""Writes tests/data/analysis_tracks.json: what the Python app's logic around
a correlation run gives (vsg_core/analysis/track_selection.py,
container_delays.py, global_shift.py, and the language codes and stream
choice of correlation/decode.py), for src/analysis/tracks.h and
global_shift.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_analysis_tracks.py

The file holds mkvmerge -J answers ("files") once; a case names one. Cases:

  lang       a language code -> its three-letter form
  stream     a file, a language -> the audio stream a decode takes [index, track id]
  select     a file, a language, an index, a label -> the track chosen and the log
  container  a file, a label -> the video delay, each audio track's delay relative to it, the log
  chain      a correlation delay (rounded and raw), a container delay -> the final delay and the log
  actual     a file, an index, a language, a default -> the container delay of the track really used
  shift      delays per source, a layout, a file (or none) for Source 1's container delays
             -> the global shift, the delays after it, the log of both steps

Floats are written as the hex of their 8 bytes.
"""

from __future__ import annotations

import json
import random
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.analysis.container_delays import (  # noqa: E402
    calculate_delay_chain,
    find_actual_correlation_track_delay,
    get_container_delay_info,
)
from vsg_core.analysis.correlation.decode import get_audio_stream_info, normalize_lang  # noqa: E402
from vsg_core.analysis.global_shift import apply_global_shift_to_delays, calculate_global_shift  # noqa: E402
from vsg_core.analysis.track_selection import format_track_details, select_audio_track  # noqa: E402
from vsg_core.extraction.tracks import get_stream_info_with_delays  # noqa: E402


def bits(x: float) -> str:
    return struct.pack(">d", float(x)).hex()


class Answers:
    """A runner whose mkvmerge -J answer is fixed."""

    def __init__(self, text: str) -> None:
        self.text = text

    def run(self, cmd, tool_paths):
        return self.text

    def _log_message(self, message: str) -> None:
        pass


CODECS = ["A_FLAC", "A_AAC", "A_AAC/MPEG4/LC/SBR", "A_AC3", "A_EAC3", "A_DTS", "A_DTS/LOSSLESS", "A_TRUEHD", "A_OPUS",
          "A_VORBIS", "A_PCM/INT/LIT", "A_MP3", "A_MPEG/L3", "A_MPEG/L2", "A_MS/ACM", "A_TTA1", "A_A_x", "unknown", "", None]
LANGS = ["jpn", "eng", "und", "ger", " ENG ", "Jpn", "fre", "ja", "", "zxx"]
NAMES = ["", "Commentary", "It's 5.1", "日本語", "a, b", "Stereo 'downmix'", None]


def audio(tid: int, rng: random.Random, **fixed) -> dict:
    props = {"language": rng.choice(LANGS)}
    codec = rng.choice(CODECS)
    if codec is not None:
        props["codec_id"] = codec
    channels = rng.choice([1, 2, 6, 8, 3, 7, 0, None])
    if channels is not None:
        props["audio_channels"] = channels
    name = rng.choice(NAMES)
    if name is not None:
        props["track_name"] = name
    stamp = rng.choice([0, 0, 0, None, 250_000_000, 1_001_500_000, 500_000, 499_999, 1_500_000, 2_500_000, 20_833_333, 83_000_000])
    if stamp is not None:
        props["minimum_timestamp"] = stamp
    props.update(fixed)
    return {"id": tid, "type": "audio", "codec": "x", "properties": props}


def video(tid: int, stamp: int | None = 0) -> dict:
    props = {"language": "und", "codec_id": "V_MPEG4/ISO/AVC"}
    if stamp is not None:
        props["minimum_timestamp"] = stamp
    return {"id": tid, "type": "video", "codec": "AVC", "properties": props}


def subs(tid: int) -> dict:
    return {"id": tid, "type": "subtitles", "codec": "SRT", "properties": {"language": "eng", "codec_id": "S_TEXT/UTF8",
                                                                             "minimum_timestamp": 5_000_000_000}}


def files(rng: random.Random) -> list[dict]:
    out = [{"tracks": []}, {"tracks": [video(0)]}, {"tracks": [subs(0)]}, {"container": {"type": "Matroska"}},
           {"tracks": [video(0, 83_000_000), audio(1, rng, language="jpn", minimum_timestamp=83_000_000),
                       audio(2, rng, language="eng", minimum_timestamp=0)]},
           {"tracks": [audio(0, rng, minimum_timestamp=-20_000_000), audio(1, rng, minimum_timestamp=5_000_000)]},
           {"tracks": [video(0, 0), video(1, 40_000_000), audio(2, rng, minimum_timestamp=40_000_000)]}]
    for _ in range(70):
        tracks, tid = [], 0
        if rng.random() < 0.85:
            tracks.append(video(tid, rng.choice([0, 0, 0, None, 41_000_000, 83_000_000, 1_500_000, 500_000])))
            tid += 1
        for _ in range(rng.choice([0, 1, 1, 2, 3, 5])):
            tracks.append(audio(tid, rng))
            tid += 1
            if rng.random() < 0.2:
                tracks.append(subs(tid))
                tid += 1
        if rng.random() < 0.3:
            rng.shuffle(tracks)
        out.append({"container": {"type": "Matroska"}, "tracks": tracks})
    return out


def main() -> None:
    rng = random.Random(83)
    named = files(rng)
    cases: list[dict] = []

    for lang in [None, "", " ", "und", "UND", " und ", "en", "EN", " ja ", "jp", "zh", "cn", "xx", "eng", "ENG", "jpn", "e",
                 "engl", "pt", "te", "zxx", "E N", "fr ", "ko", "he", "id", "ms", "bn", "ta", "nob", "q"] + \
            ["es", "de", "fr", "it", "ru", "ar", "tr", "pl", "nl", "sv", "no", "fi", "da", "cs", "sk", "sl", "hu", "el", "vi",
             "th", "hi", "ur", "fa", "uk", "ro", "bg", "sr", "hr"]:
        cases.append({"op": "lang", "lang": lang, "out": normalize_lang(lang)})

    for index, info in enumerate(named):
        text = json.dumps(info)
        tracks = info.get("tracks", [])
        audio_tracks = [t for t in tracks if t.get("type") == "audio"]
        for lang in (None, "eng", "jpn", "ger", "zxx"):
            got = get_audio_stream_info("f.mkv", lang, Answers(text), {})
            cases.append({"op": "stream", "file": index, "lang": lang, "out": None if got[0] is None else list(got)})
        for language, explicit, label in ((None, None, "Source 1"), ("jpn", None, "Source 2"), (" ENG ", None, "Source 3"),
                                          ("ger", None, "Source 2"), (None, 0, "Source 1"), ("eng", 1, "Source 2"),
                                          (None, 2, "Source 2"), (None, 99, "Source 4"), ("jpn", -1, "Source 2"), ("", None, "")):
            lines: list[str] = []
            sel = select_audio_track(audio_tracks, language, explicit, lines.append, label)
            cases.append({"op": "select", "file": index, "language": language, "index": explicit, "label": label,
                          "out": [None if sel is None else [sel.track_id, sel.track_index, sel.selected_by, sel.language,
                                                            sel.codec, sel.channels, sel.formatted_name],
                                  lines, [format_track_details(t, i) for i, t in enumerate(audio_tracks)]]})
        for label in ("Source 1", ""):
            lines = []
            got = get_container_delay_info("f.mkv", Answers(text), {}, lines.append, label)
            cases.append({"op": "container", "file": index, "label": label,
                          "out": [None if got is None else [got.video_delay_ms, [[k, v] for k, v in got.audio_delays_ms.items()],
                                                            got.selected_audio_delay_ms], lines]})
        container = get_container_delay_info("f.mkv", Answers(text), {}, lambda _l: None, "Source 1")
        stream_info = get_stream_info_with_delays("f.mkv", Answers(text), {})
        if container is not None:
            for ref_track, ref_lang, default in ((None, None, 0), (0, None, 0), (1, None, 0), (1, "eng", 250), (7, "jpn", 0),
                                                 (None, "jpn", 0), (None, " ENG ", 83), (None, "ger", 0), (-1, "eng", 0),
                                                 (2, None, 1002), (None, "", 5)):
                lines = []
                got = find_actual_correlation_track_delay(container, stream_info, ref_track, ref_lang, default, lines.append)
                cases.append({"op": "actual", "file": index, "track": ref_track, "lang": ref_lang, "default": default,
                              "out": [got, lines]})
            lines = []
            got = find_actual_correlation_track_delay(container, None, 0, "eng", 17, lines.append)
            cases.append({"op": "actual", "file": None, "track": 0, "lang": "eng", "default": 17, "out": [got, lines]})

        # the global shift, with this file as Source 1 (or none)
        for _ in range(3):
            sources = rng.sample(["Source 1", "Source 2", "Source 3", "Source 4", "External"], rng.randint(1, 4))
            delays = {s: rng.choice([0, 5, -5, -1001, 250, -250, rng.randint(-3000, 3000)]) for s in sources}
            if rng.random() < 0.3 and len(sources) > 1:
                delays[sources[1]] = delays[sources[0]]          # two sources with the same delay
            raws = {s: d + rng.uniform(-0.5, 0.5) for s, d in delays.items()}
            layout = [{"source": rng.choice(sources + ["Source 9"]), "type": rng.choice(["audio", "audio", "video", "subtitles"])}
                      for _ in range(rng.randint(0, 6))]
            use_container = container if rng.random() < 0.6 else None
            required = rng.random() < 0.8
            lines = []
            shift = calculate_global_shift(delays, raws, layout, use_container, required, lines.append)
            lines2: list[str] = []
            new_delays, new_raws = apply_global_shift_to_delays(delays, raws, shift, lines2.append)
            cases.append({"op": "shift", "file": index if use_container is not None else None,
                          "delays": delays, "raws": {s: bits(v) for s, v in raws.items()}, "layout": layout,
                          "required": required,
                          "out": [[shift.shift_ms, bits(shift.raw_shift_ms), shift.most_negative_ms,
                                   bits(shift.most_negative_raw_ms), shift.applied], lines,
                                  {s: new_delays[s] for s in sorted(new_delays)}, {s: bits(new_raws[s]) for s in sorted(new_raws)},
                                  lines2]})

    for _ in range(200):
        rounded = rng.choice([0, 145, -1001, 5, -5, rng.randint(-5000, 5000)])
        raw = rounded + rng.uniform(-0.5, 0.5)
        container_delay = rng.choice([0, 0, 83, 250, 1002, 1, -20, rng.randint(0, 3000)])
        key = rng.choice(["Source 2", "Source 3", "source 2"])
        lines = []
        final, final_raw = calculate_delay_chain(rounded, raw, container_delay, lines.append, key)
        cases.append({"op": "chain", "rounded": rounded, "raw": bits(raw), "container": container_delay, "key": key,
                      "out": [final, bits(final_raw), lines]})

    out = ROOT / "tests" / "data" / "analysis_tracks.json"
    with out.open("w", encoding="utf-8") as f:
        f.write('{"generated_by": "tests/reference/gen_analysis_tracks.py", "files": [\n')
        f.write(",\n".join(json.dumps(json.dumps(info)) for info in named))
        f.write('\n],\n"cases": [\n')
        f.write(",\n".join(json.dumps(c, separators=(",", ":")) for c in cases))
        f.write("\n]}\n")
    kinds: dict[str, int] = {}
    for c in cases:
        kinds[c["op"]] = kinds.get(c["op"], 0) + 1
    print(f"{len(named)} files, {len(cases)} cases {kinds} -> tests/data/analysis_tracks.json ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
