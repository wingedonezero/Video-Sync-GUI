"""Writes tests/data/audio_route.json: what the Python app's audio step answers where it decides a track's way before
the merge (vsg_core/orchestrator/steps/audio_processing_step.py), for src/audio/route.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audio_route.py

The questions, each asked of the Python code itself:

  flac_skip       may a track become FLAC, and if not, why (eligibility_skip_reason): every codec id against every
                  kind of stream ffprobe may describe
  s1_offset       where Source 1's audio starts after its pictures (source1_audio_offset_ms)
  video_end       where the pictures end in the output (output_video_end_ms)
  exact_delay     the delay put into the samples or cut at (AudioProcessingStep._baked_delay_ms)
  mkvmerge_delay  what --sync would have been (AudioProcessingStep._mkvmerge_delay_ms)
  cut_read        whether mkvmerge reads a cut file as the file it was cut from (_check_mkvmerge_reads)
  label           a track's name in the log (item_label)

A float is written as the 16 hex digits of its 8 bytes, so the exact value travels. The frame times ("grids") and the
jobs' delays ("jobs") are written once and named by their place.
"""

from __future__ import annotations

import json
import random
import struct
import sys
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.audio_processing.passthrough import PassthroughError  # noqa: E402
from vsg_core.orchestrator.steps.audio_processing_step import (  # noqa: E402
    AudioProcessingStep,
    eligibility_skip_reason,
    item_label,
    output_video_end_ms,
    source1_audio_offset_ms,
)


def bits(x: float) -> str:
    return struct.pack(">d", float(x)).hex()


CODEC_IDS = ["A_PCM/INT/LIT", "A_PCM/INT/BIG", "A_PCM/FLOAT/IEEE", "A_MS/ACM", "A_TRUEHD", "A_MLP", "A_DTS", "A_DTS/LOSSLESS", "A_FLAC", "a_flac", "A_AC3",
             "A_EAC3", "A_AAC", "A_OPUS", "A_VORBIS", "A_MPEG/L3", "A_ALAC", "A_TTA1", "A_WAVPACK4", "", "N/A", "V_MPEG2", "xA_PCMx"]
STREAMS = [
    None,
    {},
    {"codec_name": "pcm_s16le", "channels": 2, "sample_rate": "48000", "bits_per_sample": 16, "bits_per_raw_sample": "N/A"},
    {"codec_name": "pcm_s24le", "channels": 6, "sample_rate": "48000", "bits_per_sample": 24},
    {"codec_name": "pcm_s24le", "channels": 6, "sample_rate": "48000", "bits_per_sample": 32, "bits_per_raw_sample": "20"},
    {"codec_name": "pcm_s32le", "channels": 2, "sample_rate": "96000", "bits_per_sample": 32},
    {"codec_name": "pcm_s32le", "channels": 2, "sample_rate": "96000", "bits_per_sample": 32, "bits_per_raw_sample": "24"},
    {"codec_name": "pcm_u8", "channels": 1, "sample_rate": "8000", "bits_per_sample": 8},
    {"codec_name": "pcm_f32le", "channels": 2, "sample_rate": "48000", "bits_per_sample": 32},
    {"codec_name": "pcm_lxf", "channels": 2, "sample_rate": "48000", "bits_per_sample": 24},
    {"codec_name": "pcm_bluray", "channels": 8, "sample_rate": "48000", "bits_per_sample": 24},
    {"codec_name": "pcm_s16le", "channels": 9, "sample_rate": "48000", "bits_per_sample": 16},
    {"codec_name": "pcm_s16le", "channels": "8", "sample_rate": "48000", "bits_per_sample": 16},
    {"codec_name": "pcm_s16le", "channels": "many", "sample_rate": "48000", "bits_per_sample": "16"},
    {"codec_name": "adpcm_ms", "channels": 2, "sample_rate": "22050", "bits_per_sample": 4},
    {"codec_name": "", "channels": 2, "bits_per_sample": 16},
    {"codec_name": "truehd", "profile": "Dolby TrueHD", "channels": 6, "sample_rate": "48000", "bits_per_sample": 0, "bits_per_raw_sample": "24"},
    {"codec_name": "truehd", "profile": "Dolby TrueHD + Dolby Atmos", "channels": 8, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "truehd", "profile": "dolby truehd + dolby ATMOS", "channels": 8, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "truehd", "channels": 2, "sample_rate": "48000", "bits_per_raw_sample": "16"},
    {"codec_name": "truehd", "channels": 2, "sample_rate": "48000", "bits_per_raw_sample": "N/A", "bits_per_sample": 0},
    {"codec_name": "mlp", "channels": 6, "sample_rate": "96000", "bits_per_raw_sample": "20"},
    {"codec_name": "dts", "profile": "DTS-HD MA", "channels": 6, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "dts", "profile": "DTS-HD MA + DTS:X", "channels": 8, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "dts", "profile": "DTS-HD MA + DTS:X IMAX", "channels": 8, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "dts", "profile": "dts-hd ma", "channels": 6, "sample_rate": "48000", "bits_per_raw_sample": "16"},
    {"codec_name": "dts", "profile": "DTS", "channels": 6, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "dts", "profile": "DTS-HD HRA", "channels": 8, "sample_rate": "48000"},
    {"codec_name": "dts", "profile": "DTS-ES", "channels": 7, "sample_rate": "48000"},
    {"codec_name": "dts", "profile": "DTS 96/24", "channels": 6, "sample_rate": "96000", "bits_per_raw_sample": "24"},
    {"codec_name": "dts", "profile": "DTS Express", "channels": 2, "sample_rate": "48000"},
    {"codec_name": "dts", "channels": 6, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "dts", "profile": "DTS-HD MA", "channels": 10, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "flac", "channels": 2, "sample_rate": "44100", "bits_per_raw_sample": "16"},
    {"codec_name": "flac", "channels": 6, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "flac", "channels": 2, "sample_rate": "192000", "bits_per_raw_sample": "32"},
    {"codec_name": "flac", "channels": 2, "sample_rate": "48000", "bits_per_raw_sample": "12"},
    {"codec_name": "flac", "channels": 2, "sample_rate": "48000", "bits_per_raw_sample": 20.9},
    {"codec_name": "flac", "channels": 2, "sample_rate": "48000", "bits_per_raw_sample": " 24 "},
    {"codec_name": "flac", "channels": 2, "sample_rate": "48000", "bits_per_raw_sample": "-24", "bits_per_sample": 16},
    {"codec_name": "flac", "channels": None, "profile": None, "sample_rate": "48000", "bits_per_raw_sample": "24"},
    {"codec_name": "ac3", "channels": 6, "sample_rate": "48000", "bits_per_sample": 0},
    {"codec_name": "eac3", "profile": "Dolby Digital Plus + Dolby Atmos", "channels": 6, "sample_rate": "48000"},
    {"codec_name": "aac", "profile": "LC", "channels": 2, "sample_rate": "48000"},
    {"codec_name": 7, "profile": 5, "channels": 2.9, "sample_rate": 48000, "bits_per_sample": True},
]


def info_of(tracks: list[tuple]) -> dict:
    """mkvmerge -J as far as it is read: (type, id, minimum_timestamp or None)."""
    out = []
    for kind, tid, start in tracks:
        props = {} if start is None else {"minimum_timestamp": start}
        out.append({"type": kind, "id": tid, "codec": "x", "properties": props})
    return {"tracks": out}


def main() -> None:
    rng = random.Random(20261203)
    cases: list[dict] = []

    for codec_id in CODEC_IDS:
        for stream in STREAMS:
            cases.append({"op": "flac_skip", "codec_id": codec_id, "stream": stream, "out": eligibility_skip_reason(codec_id, stream)})

    infos = [
        info_of([("video", 0, 0), ("audio", 1, 0)]),
        info_of([("video", 0, 40_000_000), ("audio", 1, 120_000_000), ("audio", 2, 0)]),
        info_of([("video", 0, 41_708_333), ("audio", 1, 1), ("audio", 2, 1_001_825_000), ("subtitles", 3, 5_000_000_000)]),
        info_of([("audio", 0, 7_000_000), ("audio", 1, 21_333_333)]),  # no pictures
        info_of([("audio", 1, 500_000), ("video", 0, None), ("video", 5, 99_000_000)]),  # the first video track, without a time
        info_of([("video", 0, 83_416_667), ("subtitles", 1, 0), ("audio", 1, 9)]),
        info_of([("video", 0, 123_456_789_012_345), ("audio", 1, 123_456_789_012_346), ("audio", 2, 987_654_321_098_765)]),
        {"tracks": []},
        {},
    ]
    for info in infos:
        for tid in (0, 1, 2, 3, 42):
            cases.append({"op": "s1_offset", "info": info, "id": tid, "out": bits(source1_audio_offset_ms(info, tid))})

    grids = [[0.0, 41.708333], [0.0, 41.0, 83.0, 125.0], [1000.0, 1041.708, 1083.417], [0.0], [], [5.5, 5.5], [83.0, 125.0, 166.0, 208.0, 250.0],
             [n * 1001 / 24 for n in range(1000)], [round(n * 1001 / 24) + 0.0 for n in range(721)], [n * 40.0 + 0.1 for n in range(50)]]
    grids += [sorted(rng.uniform(0, 5_400_000) for _ in range(rng.randint(2, 40))) for _ in range(30)]
    for at, grid in enumerate(grids):
        for delay in (0, 1, 250, -80, 1001, 0.5):
            try:
                out = bits(output_video_end_ms(tuple(grid), delay))
            except ValueError as error:
                out = {"error": str(error)}
            cases.append({"op": "video_end", "grid": at, "delay": bits(delay), "out": out})

    # the delays: the step's own methods, on a job's delays as the analysis leaves them
    def delays_of(source: dict, raw: dict | None, shift: int, raw_shift: float) -> dict:
        return {"source": source, "raw": raw, "shift": shift, "raw_shift": raw_shift}

    jobs = [
        delays_of({"Source 1": 0, "Source 2": -250}, {"Source 1": 0.0, "Source 2": -250.0}, 0, 0.0),
        delays_of({"Source 1": 250, "Source 2": 0, "Source 3": 330}, {"Source 1": 250.0, "Source 2": 0.0, "Source 3": 330.0}, 250, 250.0),
        delays_of({"Source 1": 11, "Source 2": 0, "Source 3": 95}, {"Source 1": 10.834789, "Source 2": 0.0, "Source 3": 94.51234}, 11, 10.834789),
        delays_of({"Source 1": 0, "Source 2": 1002}, {"Source 1": 0.0, "Source 2": 1001.5}, 0, 0.0),
        delays_of({"Source 1": 0, "Source 2": -1002, "Source 3": 17}, {"Source 1": 0.0, "Source 2": -1001.825}, 0, 0.0),  # Source 3 has no unrounded delay
        delays_of({"Source 1": 0}, {}, 0, 0.0),
        delays_of({}, {}, 0, 0.0),
    ]
    for _ in range(14):
        raw_shift = rng.choice([0.0, rng.uniform(0, 3000)])
        raws = {f"Source {n}": rng.uniform(-3000, 3000) + raw_shift for n in range(2, rng.randint(2, 5))}
        raws["Source 1"] = raw_shift
        jobs.append(delays_of({k: round(v) for k, v in raws.items()}, raws, round(raw_shift), raw_shift))
    tracks = [("Source 1", None), ("Source 2", None), ("Source 3", None), ("Source 4", None), ("External", "Source 2"), ("External", "Source 1"),
              ("External", None), ("External", "Source 9")]
    offsets = [0.0, 80.0, 79.999999, -0.000001, 41.708333, 1001.5]
    containers = [0, 80, 120.0, 0.5, 1.5, 2.5, -0.5, -1001.825, 40.49999]
    step = AudioProcessingStep()
    for at, job in enumerate(jobs):
        ctx = SimpleNamespace(delays=SimpleNamespace(source_delays_ms=job["source"], raw_source_delays_ms=job["raw"] or {}, global_shift_ms=job["shift"],
                                                     raw_global_shift_ms=job["raw_shift"]),
                              sources={"Source 1": "s1.mkv"})
        for source, sync_to in tracks:
            for n, offset in enumerate(offsets):
                if source != "Source 1" and n:
                    break  # (read for Source 1 only)
                # the offset comes from mkvmerge's times: handed over as the file's record
                step._source1_info = info_of([("video", 0, 0), ("audio", 1, round(offset * 1_000_000))])
                item = SimpleNamespace(track=SimpleNamespace(source=source, id=1), sync_to=sync_to, container_delay_ms=0)
                exact = source1_audio_offset_ms(step._source1_info, 1)
                cases.append({"op": "exact_delay", "job": at, "source": source, "sync_to": sync_to, "offset": bits(exact), "out": bits(step._baked_delay_ms(ctx, item, None))})
            for n, container in enumerate(containers):
                if source != "Source 1" and n:
                    break
                item = SimpleNamespace(track=SimpleNamespace(source=source, id=1), sync_to=sync_to, container_delay_ms=container)
                cases.append({"op": "mkvmerge_delay", "job": at, "source": source, "sync_to": sync_to, "container": bits(container), "out": step._mkvmerge_delay_ms(ctx, item)})

    # mkvmerge's reading of a cut file against the file it was cut from
    def listed(*tracks: tuple) -> dict:
        return {"tracks": [{"type": kind, "id": n, "codec": codec, "properties": {k: v for k, v in (("audio_channels", ch), ("audio_sampling_frequency", rate)) if v is not None}}
                           for n, (kind, codec, ch, rate) in enumerate(tracks)]}

    ac3, ac3_mono, eac3 = ("audio", "AC-3", 2, 48000), ("audio", "AC-3", 1, 48000), ("audio", "E-AC-3", 2, 48000)
    readings = [listed(ac3), listed(ac3_mono), listed(eac3), listed(("audio", "AC-3", 2, 44100)), listed(ac3, ac3), listed(), None, listed(("audio", "DTS-HD Master Audio", 6, None)),
                listed(("audio", "It's \"odd\"", None, 48000)), listed(("audio", "Tom's", 2, 48000)), listed(("video", "MPEG-1/2", None, None)),
                listed(("audio", "PCM", 2, 48000), ("subtitles", "SubRip/SRT", None, None))]
    for before in readings:
        for after in readings:
            answers = {"src": before, "cut": after}
            runner = SimpleNamespace(run=lambda cmd, tools, answers=answers: None if answers[cmd[-1]] is None else json.dumps(answers[cmd[-1]]))
            try:
                AudioProcessingStep._check_mkvmerge_reads("src", "cut", runner, {})
                out = None
            except PassthroughError as error:
                out = str(error)
            cases.append({"op": "cut_read", "extraction": before, "cut": after, "out": out})

    for source in ("Source 1", "Source 12", "External"):
        for tid in (0, 3, 42):
            for preserved in (False, True):
                item = SimpleNamespace(track=SimpleNamespace(source=source, id=tid), is_preserved=preserved)
                cases.append({"op": "label", "source": source, "id": tid, "preserved": preserved, "out": item_label(item)})

    target = ROOT / "tests" / "data" / "audio_route.json"
    held = {"grids": [[bits(t) for t in grid] for grid in grids],
            "jobs": [{**job, "raw": {k: bits(v) for k, v in (job["raw"] or {}).items()}, "raw_shift": bits(job["raw_shift"])} for job in jobs], "cases": cases}
    target.write_text(json.dumps(held, ensure_ascii=False, separators=(",", ":")) + "\n", encoding="utf-8")
    counts: dict[str, int] = {}
    for case in cases:
        counts[case["op"]] = counts.get(case["op"], 0) + 1
    print(f"{len(cases)} cases -> {target} ({target.stat().st_size // 1024} KiB): {counts}")


if __name__ == "__main__":
    main()
