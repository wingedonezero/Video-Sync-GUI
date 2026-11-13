"""Writes tests/data/audio_passthrough.json: what the Python app's passthrough
cuts (vsg_core/audio_processing/passthrough.py) do, for src/audio/passthrough.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audio_passthrough.py

The file holds crafted audio files (hex), each different result once ("outs")
and cases:

  kind          a Matroska codec id -> how it is cut
  plan_frames   a packet map (rate, samples, entry flags), a delay, a video end -> the units kept
  plan_samples  a sample count, a rate, a delay, a video end -> the samples kept
  wav_layout    the start of a WAV file and the file's size (what lies between is zeros)
                -> where its samples are
  wav_header    a fmt chunk and a byte count -> the header written
  cut           a file, a delay, a video end, the dialnorm switch -> everything the cut reports,
                and the written file as [length, checksum]
  verify        a cut made, then bytes of the written file overwritten or the file cut short
                -> what the check of the written file says

Files are cut and written under build/reference-work. Where the Python app
stops with an exception that is not its own refusal, the case records the
exception's name; the native code refuses there.
"""

from __future__ import annotations

import json
import random
import struct
import sys
from array import array
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(ROOT / "tests" / "reference"))

import gen_audio_dialnorm as gd  # noqa: E402
import gen_audio_frames as gf  # noqa: E402
import gen_audio_ogg_opus as go  # noqa: E402

from vsg_core.audio_processing import frames, ogg_opus, passthrough  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "passthrough"
NS = 1_000_000_000


def wav(channels: int = 2, bits: int = 16, rate: int = 48000, samples: int = 480, tag: int = 1, extensible: bool = False,
        junk: bytes = b"", data_size: int | None = None, block_align: int | None = None, rf64: bool = False,
        seed: int = 0) -> bytes:
    align = channels * ((bits + 7) // 8) if block_align is None else block_align
    body = struct.pack("<HHIIHH", 0xFFFE if extensible else tag, channels, rate, rate * align, align, bits)
    if extensible:
        body += struct.pack("<HHI", 22, bits, 3) + bytes.fromhex("0100000000001000800000aa00389b71")
    fmt = b"fmt " + struct.pack("<I", len(body)) + body
    data = bytes((seed * 31 + i * 7 + 1) & 0xFF for i in range(samples * max(align, 1)))
    size = len(data) if data_size is None else data_size
    if rf64:
        ds64 = b"ds64" + struct.pack("<IQQQI", 28, 0, len(data), 0, 0)
        return b"RF64" + struct.pack("<I", 0xFFFFFFFF) + b"WAVE" + ds64 + fmt + junk + b"data" + struct.pack("<I", 0xFFFFFFFF) + data
    riff = 4 + len(fmt) + len(junk) + 8 + len(data)
    return b"RIFF" + struct.pack("<I", riff) + b"WAVE" + fmt + junk + b"data" + struct.pack("<I", size) + data


def opus_file(packets: int = 60, pre_skip: int = 312, per_page: int = 1, toc: int = 0x78, trim: int = 0) -> bytes:
    audio = [go.packet(toc, 12 + i % 9, i) for i in range(packets)]
    total = sum(ogg_opus.opus_packet_samples(p) for p in audio)
    granules, run = [0, 0], 0
    for p in audio:
        run += ogg_opus.opus_packet_samples(p)
        granules.append(run)
    granules[-1] = total - trim
    return go.pages([go.head(pre_skip), go.tags(), *audio], per_page=per_page, granules=granules)


def files() -> dict[str, tuple[str, bytes]]:
    """name -> (kind, bytes)."""
    f: dict[str, tuple[str, bytes]] = {}
    f["ac3"] = ("ac3", b"".join(bytes(gd.ac3(acmod=i % 8, dn=20 + i % 12, size=128, seed=i)) for i in range(40)))
    f["ac3_removed"] = ("ac3", b"".join(bytes(gd.ac3(dn=31, size=128, seed=i)) for i in range(12)))
    eac3 = []
    for i in range(14):
        eac3.append(bytes(gd.eac3(acmod=i % 8, dn=10 + i, size=64, seed=i)))
        eac3 += [bytes(gd.eac3(acmod=2, dn=27, size=40, seed=100 + i * 3 + k, strmtyp=1)) for k in range(i % 3)]
    f["eac3"] = ("ac3", b"".join(eac3))
    f["eac3_starts_dependent"] = ("ac3", bytes(gd.eac3(size=40, seed=7, strmtyp=1)) + b"".join(eac3[:9]))
    thd = [gf.thd(i % 8 == 0, size=16 + 2 * (i % 5), seed=i) for i in range(64)]
    f["truehd"] = ("truehd", b"".join(thd))
    f["truehd_96"] = ("truehd", b"".join(gf.thd(i % 5 == 0, rate_bits=1, seed=i) for i in range(30)))
    f["mlp"] = ("truehd", b"".join(gf.thd(i % 6 == 0, mlp=True, seed=i) for i in range(30)))
    f["dts"] = ("dts", b"".join(gf.dts_core(96 + i % 4, seed=i) for i in range(30)))
    f["dts_hd"] = ("dts", b"".join(gf.dts_core(seed=i) + gf.dts_exss(40 + 2 * (i % 3), asset=gf.XLL, seed=i) for i in range(20)))
    f["dts_xll"] = ("dts", b"".join(gf.dts_exss(40 + i % 5, asset=gf.XLL, seed=i) for i in range(24)))
    f["dts_last_short"] = ("dts", b"".join(gf.dts_core(seed=i) for i in range(10)) + gf.dts_core(nblks=5, normal=0, deficit=9, seed=99))
    f["aac"] = ("aac", b"".join(gf.adts(16 + i % 7, seed=i) for i in range(40)))
    f["aac_48"] = ("aac", b"".join(gf.adts(16 + i % 7, 3, seed=i) for i in range(20)))
    f["mp3"] = ("mpa", b"".join(gf.mpa(3, 1, 1, 1, i % 2, seed=i) for i in range(30)))
    f["mp2"] = ("mpa", b"".join(gf.mpa(3, 2, 1, 1, seed=i) for i in range(12)))
    f["mp1_22k"] = ("mpa", b"".join(gf.mpa(2, 3, 1, 0, seed=i) for i in range(12)))
    f["wav16"] = ("pcm", wav(samples=2400))
    f["wav24_mono"] = ("pcm", wav(1, 24, 44100, 999, seed=1))
    f["wav24_51_extensible"] = ("pcm", wav(6, 24, 48000, 300, extensible=True, seed=2))
    f["wav_odd_bytes"] = ("pcm", wav(1, 8, 8000, 333, seed=3))
    f["wav_junk"] = ("pcm", wav(samples=600, junk=b"LIST" + struct.pack("<I", 5) + b"abcde\0" + b"JUNK" + struct.pack("<I", 2) + b"xy", seed=4))
    f["wav_rf64"] = ("pcm", wav(2, 16, 96000, 500, rf64=True, seed=5))
    f["wav_data_size_wrong"] = ("pcm", wav(samples=500, data_size=0xFFFFFFF0, seed=6))
    f["wav_ragged"] = ("pcm", wav(2, 16, 48000, 200, seed=7) + b"\x01\x02\x03")
    f["opus"] = ("opus", opus_file())
    f["opus_shared_pages"] = ("opus", opus_file(per_page=7))
    f["opus_short_frames"] = ("opus", opus_file(90, toc=0x80))            # 2.5 ms packets
    f["opus_long_frames"] = ("opus", opus_file(20, toc=0x1B - 3))          # 60 ms packets
    f["opus_end_trimmed"] = ("opus", opus_file(30, trim=500))
    f["opus_no_pre_skip"] = ("opus", opus_file(30, pre_skip=0))
    # files the cut must refuse
    f["ac3_garbage"] = ("ac3", f["ac3"][1][:1280] + b"\x00\x01" + f["ac3"][1][1280:2560])
    f["truehd_no_major"] = ("truehd", b"".join(thd[1:20]))
    f["aac_truncated"] = ("aac", f["aac"][1][:-5])
    f["empty"] = ("dts", b"")
    f["wav_float"] = ("pcm", wav(tag=3, bits=32, samples=100))
    f["wav_not_pcm_extensible"] = ("pcm", wav(extensible=True, samples=100).replace(bytes.fromhex("0100000000001000"), bytes.fromhex("0300000000001000")))
    f["wav_bad_align"] = ("pcm", wav(block_align=5, samples=100))
    f["wav_no_data"] = ("pcm", wav(samples=10)[:36])
    f["not_wav"] = ("pcm", b"RIFF\x10\x00\x00\x00AVI LIST" + bytes(20))
    f["opus_bad_granule"] = ("opus", go.pages([go.head(), go.tags(), *[go.packet(0x78, 12, i) for i in range(10)]],
                                              per_page=1, granules=[0, 0] + [960 * (i + 1) + (7 if i == 4 else 0) for i in range(10)]))
    f["opus_nothing_audible"] = ("opus", go.pages([go.head(5000), go.tags(), go.packet(0x78, 12, 1)], per_page=1))
    f["opus_empty_packet"] = ("opus", go.files()["empty_packet"])
    f["opus_short_head"] = ("opus", go.files()["short_head"])
    f["opus_not_opus"] = ("opus", go.files()["no_head"])
    return f


def crash_name(error: Exception) -> str:
    return "struct.error" if isinstance(error, struct.error) else type(error).__name__


def summary(data: bytes):
    return [len(data), ogg_opus.ogg_crc(data)]


def do_cut(kind: str, data: bytes, delay: int, end: int | None, dialnorm: bool):
    WORK.mkdir(parents=True, exist_ok=True)
    src, dst = WORK / "src.bin", WORK / "dst.bin"
    src.write_bytes(data)
    dst.unlink(missing_ok=True)
    try:
        cut = passthrough.cut_passthrough(kind, src, delay, end, dst, dialnorm)
    except passthrough.PassthroughError as error:
        return {"error": str(error)}
    except Exception as error:  # noqa: BLE001  the reference records where the Python app stops
        return crash_name(error)
    assert (cut.output is None) == (not dst.exists()) or cut.output is None
    return [cut.kind, cut.rate, cut.sync_ms, cut.units_total, cut.dropped_start, cut.dropped_end, cut.first_kept_ns,
            cut.end_overrun_ns, cut.longest_unit_ns, cut.dialnorm_frames, cut.unit_name,
            summary(dst.read_bytes()) if cut.output is not None else None]


def boundaries(kind: str, data: bytes) -> tuple[list[int], int]:
    """(times in ns of interesting places in the file, its length in ns)."""
    if kind == "pcm":
        try:
            layout = passthrough.read_wav_layout(_written(data))
        except Exception:  # noqa: BLE001
            return [0, 10_000_000], 20_000_000
        total, rate = layout.data_bytes // layout.block_align, layout.rate
        marks = [0, 1, total // 3, total // 2, total - 1, total]
    elif kind == "opus":
        try:
            stream = ogg_opus.read_ogg_opus(_written(data))
            total, rate = stream.final_granule - stream.pre_skip, 48000
        except Exception:  # noqa: BLE001
            return [0, 10_000_000], 20_000_000
        marks = [0, 1, 960, 3840, 3841, total // 2, total - 1, total]
    else:
        fmap = frames.parse_buffer(kind, data)
        if not len(fmap) or not fmap.rate:
            return [0, 10_000_000], 20_000_000
        rate, cum, marks = fmap.rate, 0, [0]
        for s in fmap.samples:
            cum += s
            marks.append(cum)
        total = cum
        marks = sorted({marks[i] for i in (0, 1, 2, 3, len(marks) // 2, len(marks) - 2, len(marks) - 1) if i < len(marks)})
    times = sorted({m * NS // rate for m in marks if m >= 0} | {-(-m * NS // rate) for m in marks if m >= 0})
    return times, max(total, 1) * NS // rate


def _written(data: bytes) -> Path:
    WORK.mkdir(parents=True, exist_ok=True)
    path = WORK / "probe.bin"
    path.write_bytes(data)
    return path


def main() -> None:
    rng = random.Random(41)
    named = files()
    cases: list[dict] = []

    for codec in ("A_AC3", "A_EAC3", "A_TRUEHD", "A_MLP", "A_DTS", "A_DTS/LOSSLESS", "A_AAC", "A_AAC/MPEG4/LC/SBR",
                  "A_MPEG/L3", "A_MPEG/L2", "A_MPEG/L1", "A_PCM/INT/LIT", "A_PCM/INT/BIG", "A_PCM/FLOAT/IEEE", "A_MS/ACM",
                  "A_OPUS", "A_FLAC", "A_VORBIS", "A_ALAC", "", "a_ac3", "a_eac3", "A_AC", "V_MPEG4/ISO/AVC", "S_TEXT/UTF8",
                  " A_AC3", "A_AC3 ", "A_OPUS/EXPERIMENTAL", "A_TTA1", "A_WAVPACK4", "A_REAL/COOK", "A_QUICKTIME"):
        cases.append({"op": "kind", "codec": codec, "out": passthrough.passthrough_kind(codec)})

    # plans over made-up packet maps: every rule of the first and last unit kept
    def frame_plan(rate: int, samples: list[int], entry: list[int], delay: int, end: int | None) -> None:
        if abs(delay) >= 2**63 or (end is not None and abs(end) >= 2**63):
            return
        fmap = frames.FrameMap("ac3", rate, array("q", range(len(samples))), array("q", [1] * len(samples)),
                               array("q", samples), bytearray(entry), (), 0)
        try:
            p = passthrough.plan_frames(fmap, delay, end)
            out = [p.first, p.last, p.sync_ms, p.first_kept_ns, p.end_overrun_ns]
        except passthrough.PassthroughError as error:
            out = {"error": str(error)}
        cases.append({"op": "plan_frames", "rate": rate, "samples": samples, "entry": "".join(map(str, entry)),
                      "delay": delay, "end": end, "out": out})

    frame_plan(48000, [], [], 0, None)
    frame_plan(0, [1536], [1], 0, None)
    for _ in range(1500):
        rate = rng.choice([48000, 44100, 32000, 96000, 192000, 22050, 8000])
        n = rng.randint(1, 24)
        length = rng.choice([1536, 1024, 1152, 512, 40, 80, 384, 4096])
        samples = [length if rng.random() < 0.9 else rng.choice([256, 768, 1, 481, 2048]) for _ in range(n)]
        mode = rng.random()
        entry = [1] * n if mode < 0.4 else [1 if i % rng.randint(2, 8) == 0 else 0 for i in range(n)] if mode < 0.8 else \
            [rng.randint(0, 1) for _ in range(n)]
        total_ns = sum(samples) * NS // rate
        edges = [0]
        for s in samples:
            edges.append(edges[-1] + s)
        def near(sample: int) -> int:
            return sample * NS // rate + rng.choice([-1, 0, 0, 1, 2])
        delay = rng.choice([0, 1, -1, rng.randint(-total_ns - 5_000_000, 50_000_000), -near(rng.choice(edges)),
                            -near(rng.choice(edges)), rng.randint(-2_000_000, 2_000_000) * 1000 + 500_000])
        end = rng.choice([None, None, near(rng.choice(edges)) + max(delay, 0), rng.randint(-5_000_000, total_ns + 60_000_000),
                          max(delay, 0), 0, 1])
        frame_plan(rate, samples, entry, delay, end)
    # long tracks: the products pass 64 bits
    frame_plan(192000, [5120] * 20, [1] * 20, -(9 * 10**18), None)
    frame_plan(192000, [2**40] * 6, [1] * 6, -(2**62), 2**62)
    frame_plan(48000, [2**45] * 4, [1, 0, 1, 1], -(2**61), 2**62)

    def sample_plan(total: int, rate: int, delay: int, end: int | None) -> None:
        # the native times are 64-bit nanoseconds (292 years): leave out what does not fit
        if abs(delay) >= 2**63 or (end is not None and abs(end) >= 2**63):
            return
        try:
            p = passthrough.plan_samples(total, rate, delay, end)
            out = [p.first, p.keep, p.sync_ms, p.first_kept_ns, p.end_overrun_ns]
        except passthrough.PassthroughError as error:
            out = {"error": str(error)}
        cases.append({"op": "plan_samples", "total": total, "rate": rate, "delay": delay, "end": end, "out": out})

    for _ in range(1500):
        rate = rng.choice([48000, 44100, 96000, 192000, 8000, 22050, 1, 7, 999_999_937])
        total = rng.choice([0, 1, 2, rng.randint(1, 5000), rng.randint(1, 10**7), rng.randint(1, 10**12)])
        total_ns = total * NS // rate
        def near(sample: int) -> int:
            return sample * NS // rate + rng.choice([-1, 0, 0, 1])
        delay = rng.choice([0, 1, -1, -near(rng.randint(0, total)), -near(total), -near(total - 1 if total else 0),
                            rng.randint(-total_ns - 10**7, 10**8), rng.randint(-500, 500) * 500_000,
                            rng.randint(-2000, 2000) * 1000 + 500_000])
        end = rng.choice([None, None, 0, 1, max(delay, 0), near(rng.randint(0, total)) + max(delay, 0),
                          rng.randint(-10**7, total_ns + 10**8), rng.randint(0, 2000) * 500_000])
        sample_plan(total, rate, delay, end)
    sample_plan(2**55, 192000, -(2**62), None)
    sample_plan(2**55, 192000, -(2**62), 2**62)
    sample_plan(2**60, 48000, 2**62, 2**63 - 1)

    # WAV headers: read (the file's real size matters) and written
    def layout_case(head: bytes, file_size: int) -> None:
        WORK.mkdir(parents=True, exist_ok=True)
        path = WORK / "layout.wav"
        with path.open("wb") as f:
            f.write(head)
            f.truncate(file_size)  # the rest of a large file is a hole, not written
        try:
            lay = passthrough.read_wav_layout(path)
            out = [lay.fmt_chunk.hex(), lay.data_offset, lay.data_bytes, lay.block_align, lay.rate]
        except passthrough.PassthroughError as error:
            out = {"error": str(error)}
        except Exception as error:  # noqa: BLE001
            out = crash_name(error)
        cases.append({"op": "wav_layout", "head": head.hex(), "file_size": file_size, "out": out})

    wavs = [wav(), wav(1, 8, 8000, 10), wav(6, 24, 48000, 20, extensible=True), wav(2, 16, 96000, 30, rf64=True),
            wav(2, 20, 48000, 9), wav(2, 32, 48000, 9), wav(tag=3, bits=32), wav(tag=0x55), wav(tag=0),
            wav(block_align=5), wav(block_align=0, channels=0), wav(bits=0, block_align=0), wav(rate=0),
            wav(extensible=True).replace(bytes.fromhex("0100000000001000"), bytes.fromhex("0300000000001000")),
            wav(samples=20, data_size=0xFFFFFFFF), wav(samples=20, data_size=0), wav(samples=20, data_size=7),
            wav(junk=b"JUNK" + struct.pack("<I", 3) + b"abc\0"),
            wav(junk=b"fmt " + struct.pack("<I", 4) + b"\x01\x00\x02\x00"),
            b"RIFF" + struct.pack("<I", 100) + b"WAVE" + b"data" + struct.pack("<I", 40) + bytes(40),
            b"RIFF" + struct.pack("<I", 100) + b"WAVE" + b"fmt " + struct.pack("<I", 10) + bytes(10) + b"data" + struct.pack("<I", 8) + bytes(8),
            b"RF64" + struct.pack("<I", 0xFFFFFFFF) + b"WAVE" + b"ds64" + struct.pack("<I", 28) + bytes(6),
            b"RIFX" + bytes(40), b"RIFF" + bytes(4) + b"AVI " + bytes(30), b"", b"RIFF", wav()[:20], wav()[:36], wav()[:43],
            wav()[:44], wav(samples=3) + b"\x01"]
    for head in wavs:
        layout_case(head, len(head))
        layout_case(head, len(head) + 1000)
        if len(head) > 12:
            for cut in rng.sample(range(len(head)), min(len(head), 12)):
                layout_case(head[:cut], cut)
            for _ in range(25):
                body = bytearray(head)
                for _ in range(rng.randint(1, 2)):
                    body[rng.randrange(min(len(body), 64))] = rng.randrange(256)
                layout_case(bytes(body), len(body))
    # a chunk that runs past the 65536 bytes looked at (the file's rest is zeros: a hole)
    far = b"RIFF" + bytes(4) + b"WAVE" + wav()[12:36] + b"JUNK" + struct.pack("<I", 70000)
    layout_case(far, 80000)
    layout_case(far[:-4] + struct.pack("<I", 65536 - len(far) - 8), 80000)   # the next chunk starts on the last 8 bytes
    layout_case(far[:-4] + struct.pack("<I", 65536 - len(far) - 7), 80000)
    big = wav(2, 24, 96000, 10, rf64=True)
    for size in (5 * 2**30, 2**32 + 100, 2**32 - 1):
        head = bytearray(big)
        struct.pack_into("<Q", head, 28, size)       # the ds64 chunk's data size
        layout_case(bytes(head[:-60]), size + 200)
        layout_case(bytes(head[:-60]), size // 2)
    for fmt_source in (wav(), wav(1, 24, 44100, 1), wav(6, 24, 48000, 1, extensible=True),
                       b"RIFF" + bytes(4) + b"WAVE" + b"fmt " + struct.pack("<I", 17) + struct.pack("<HHIIHH", 1, 1, 8000, 8000, 1, 8) + b"\x07"):
        fmt = fmt_source[12:12 + 8 + struct.unpack_from("<I", fmt_source, 16)[0]]
        for data_bytes in (0, 1, 2, 4800, 2**32 - 50, 2**32 - 38, 2**32 - 37, 2**32 - 36, 2**32 - 35, 2**32, 2**33 + 1, 2**40):
            layout = passthrough.WavLayout(fmt, 0, 0, 1, 1)
            cases.append({"op": "wav_header", "fmt": fmt.hex(), "data_bytes": data_bytes,
                          "out": passthrough._wav_header(layout, data_bytes).hex()})

    # whole cuts
    def cut_case(name: str, delay: int, end: int | None, dialnorm: bool = False) -> None:
        kind, data = named[name]
        cases.append({"op": "cut", "file": name, "kind": kind, "delay": delay, "end": end, "dialnorm": dialnorm,
                      "out": do_cut(kind, data, delay, end, dialnorm)})

    # The plans are covered above; here it is the whole path (read, plan,
    # write, read again, check) on each file, with delays and video ends on
    # and one nanosecond either side of unit boundaries.
    for name, (kind, data) in named.items():
        if not isinstance(do_cut(kind, data, 0, None, False), list):
            for delay, end in ((0, None), (-5_000_000, None), (0, 40_000_000)):  # a file the cut refuses
                cut_case(name, delay, end)
            continue
        times, length = boundaries(kind, data)
        delays = {0, 5_000_000, -1, -(length + 1), -length}
        for t in times[1:5]:
            delays |= {-t, -t - 1, -t + 1}
        delays |= {rng.randint(-length, length // 2) for _ in range(3)}
        for delay in sorted(delays):
            shift = max(delay, 0)
            cut_case(name, delay, None)
            if kind == "ac3":
                cut_case(name, delay, None, True)
            ends = {rng.choice(times) + shift + rng.choice([-1, 0, 1]), rng.randint(0, length + 20_000_000) + shift}
            if delay == 0:
                ends |= {0, 1, length, length + 1, length - 1, 10 * length} | {t + d for t in times for d in (-1, 0, 1)}
            for end in sorted(ends):
                cut_case(name, delay, end, kind == "ac3" and rng.random() < 0.5)
    # a kind that does not fit the file
    for name, kind in (("ac3", "dts"), ("truehd", "ac3"), ("aac", "mpa"), ("wav16", "opus"), ("opus", "pcm"), ("dts", "aac")):
        cases.append({"op": "cut", "file": name, "kind": kind, "delay": -5_000_000, "end": None, "dialnorm": False,
                      "out": do_cut(kind, named[name][1], -5_000_000, None, False)})

    # the check of a written file, on a file spoiled after it was written
    def verify_case(name: str, delay: int, end: int | None, dialnorm: bool, patch: list[list[int]], cut_to: int | None) -> None:
        kind, data = named[name]
        src, dst = WORK / "src.bin", WORK / "dst.bin"
        src.write_bytes(data)
        fmap = frames.parse_file(kind, src)
        plan = passthrough.plan_frames(fmap, delay, end)
        passthrough._write_frames(src, fmap, plan, dst, dialnorm)
        written = bytearray(dst.read_bytes())
        for offset, value in patch:
            if offset < len(written):
                written[offset] = value
        dst.write_bytes(bytes(written if cut_to is None else written[:cut_to]))
        try:
            passthrough._verify_frames(src, dst, fmap, plan, dialnorm)
            out = None
        except passthrough.PassthroughError as error:
            out = {"error": str(error)}
        except Exception as error:  # noqa: BLE001
            out = crash_name(error)
        cases.append({"op": "verify", "file": name, "kind": kind, "delay": delay, "end": end, "dialnorm": dialnorm,
                      "patch": patch, "cut_to": cut_to, "out": out})

    for name in ("ac3", "eac3", "truehd", "dts_hd", "aac", "mp3"):
        size = len(named[name][1])
        for dialnorm in ((False, True) if name in ("ac3", "eac3") else (False,)):
            verify_case(name, -3_000_000, None, dialnorm, [], None)
            for cut_to in (0, 1, 50, size // 3, size // 2):
                verify_case(name, -3_000_000, None, dialnorm, [], cut_to)
            for _ in range(60):
                offset = rng.randrange(size // 2) if rng.random() < 0.6 else rng.randrange(12)
                verify_case(name, rng.choice([-3_000_000, 0, -40_000_000]), rng.choice([None, 200_000_000]), dialnorm,
                            [[offset, rng.randrange(256)]], None)
    # TrueHD: a major sync lost and one gained, with every size and length as planned
    second_major = sum(16 + 2 * (i % 5) for i in range(8))
    verify_case("truehd", 0, None, False, [[second_major + 7, 0x00]], None)
    verify_case("truehd", 0, None, False, [[16 + 4, 0xF8], [16 + 5, 0x72], [16 + 6, 0x6F], [16 + 7, 0xBA], [16 + 8, 0x00]], None)
    verify_case("truehd", -3_000_000, 500_000_000, False, [[second_major - 16 + 7, 0x00]], None)
    for offset in range(0, 16):            # every byte of the first frame's header, with the edit on
        for value in (0x00, 0x1F, 0xFF, 0x80):
            verify_case("ac3", 0, None, True, [[offset, value]], None)
            verify_case("eac3", 0, None, True, [[offset, value]], None)
    for offset in (125, 126, 127, 61, 62, 63):  # the checksum bytes at a frame's end
        verify_case("ac3", 0, None, True, [[offset, 0x55]], None)
        verify_case("eac3", 0, None, True, [[offset, 0x55]], None)

    table: dict[str, int] = {}
    crashes = 0
    for c in cases:
        if c["op"] in ("cut", "verify", "wav_layout"):
            crashes += isinstance(c["out"], str)
            c["out"] = table.setdefault(json.dumps(c["out"], separators=(",", ":")), len(table))
    out = ROOT / "tests" / "data" / "audio_passthrough.json"
    with out.open("w", encoding="utf-8") as f:
        f.write('{"generated_by": "tests/reference/gen_audio_passthrough.py", "files": {\n')
        f.write(",\n".join(f'{json.dumps(name)}: "{data.hex()}"' for name, (_, data) in named.items()))
        f.write('\n},\n"outs": [\n')
        f.write(",\n".join(table))
        f.write('\n],\n"cases": [\n')
        f.write(",\n".join(json.dumps(c, separators=(",", ":")) for c in cases))
        f.write("\n]}\n")
    kinds = {}
    for c in cases:
        kinds[c["op"]] = kinds.get(c["op"], 0) + 1
    print(f"{len(named)} files, {len(cases)} cases {kinds}, {crashes} where Python stops with another exception "
          f"-> tests/data/audio_passthrough.json ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
