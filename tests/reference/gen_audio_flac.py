"""Writes tests/data/audio_flac.json: what the Python app's FLAC finisher
(vsg_core/audio_processing/encoder.py, verify.py, finisher.py) does, for
src/audio/flac_encode.h, flac_verify.h and finisher.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audio_flac.py

Cases:
  layout          a channel count -> FLAC's default layout; (layout, channels) -> one of FLAC's own?
  source_format   ffprobe's JSON for a stream -> the source format read from it
  command         a format, a plan, tags -> the filter graph and the whole ffmpeg command
  scan            a format, a plan and decoded source samples (made from a seed, see lcg())
                  -> the source's length, the output's length, the SHA-256 the output must have
  streaminfo      a FLAC file's first bytes -> what its first block says
  canonical       decoded samples and a bit depth -> the bytes FLAC's MD5 is taken over
  stream_failure  what a tool wrote to its error output and its exit code -> the log lines and the error
  finish          a whole finisher run against stand-in ffmpeg and ffprobe programs (the "tools"
                  of the file: shell scripts that hand out prepared answers) -> everything it returns

Where the Python app stops with an exception that is not its own error, the
case records the exception's name; the native code reports an error there.
Folders are written as <WORK>.
"""

from __future__ import annotations

import hashlib
import json
import random
import re
import shutil
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.audio_processing import encoder, finisher, verify  # noqa: E402
from vsg_core.audio_processing.types import EditPlan, Silence, SourceFormat, Take  # noqa: E402
from vsg_core.io.runner import CommandRunner  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "flac"
STAMP = re.compile(r"^\[\d\d:\d\d:\d\d\] ")

# Stand-ins for ffprobe and ffmpeg, written into the work folder by this
# script and by the native test alike. They answer from files next to them.
FFPROBE = """#!/bin/sh
dir=$(dirname "$0")
case "$*" in
  *stream=channel_layout*) f="$dir/layout.json" ;;
  *) f="$dir/format.json" ;;
esac
[ -f "$f" ] || { echo "probe failed" >&2; exit 1; }
cat "$f"
"""
FFMPEG = """#!/bin/sh
dir=$(dirname "$0")
for last; do :; done
if [ "$last" = "-" ]; then
  while [ "$1" != "-i" ]; do shift; done
  name=$(basename "$2")
  [ -f "$dir/$name.err" ] && cat "$dir/$name.err" >&2
  [ -f "$dir/$name.s32" ] && cat "$dir/$name.s32"
  [ -f "$dir/$name.rc" ] && exit "$(cat "$dir/$name.rc")"
  exit 0
fi
[ -f "$dir/encoded.flac" ] || { echo "encode failed" >&2; exit 1; }
cp "$dir/encoded.flac" "$last"
"""


def lcg(seed: int, count: int) -> bytes:
    """count bytes from a seed, the same in the native test (tests/unit/audio_cases.cpp)."""
    x, out = seed & 0x7FFFFFFF, bytearray()
    for _ in range(count):
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        out.append((x >> 16) & 0xFF)
    return bytes(out)


def ops_json(ops) -> list:
    return [["S", op.samples] if isinstance(op, Silence) else ["T", op.start, op.end] for op in ops]


def make_plan(ops: list, cap: int | None) -> EditPlan:
    return EditPlan(tuple(Silence(o[1]) if o[0] == "S" else Take(o[1], o[2]) for o in ops), cap)


def random_plan(rng: random.Random, source: int) -> tuple[list, int | None]:
    ops, position = [], rng.choice([0, 0, rng.randint(0, source), rng.randint(0, source + 20)])
    pieces = rng.randint(1, 5)
    for index in range(pieces):
        if rng.random() < 0.45:
            ops.append(["S", rng.choice([1, 3, rng.randint(1, 40), rng.randint(60000, 140000) if rng.random() < 0.08 else 5])])
        if rng.random() < 0.85 or not ops:
            start = position + rng.choice([0, 0, 1, rng.randint(0, max(source // 3, 1))])
            if index == pieces - 1 and rng.random() < 0.6:
                ops.append(["T", start, None])
            else:
                end = start + rng.randint(1, max(source // 2, 2))
                ops.append(["T", start, end])
                position = end
    if ops[-1][0] == "T" and ops[-1][2] is None and rng.random() < 0.3:
        ops.append(["S", rng.randint(1, 30)])
    return ops, rng.choice([None, None, rng.randint(1, source + 50), 1])


def fmt_json(fmt: SourceFormat) -> list:
    return [fmt.codec_name, fmt.sample_rate, fmt.channels, fmt.channel_layout, fmt.bits, fmt.sample_fmt]


def crash(error: Exception) -> str:
    return "struct.error" if isinstance(error, struct.error) else type(error).__name__


def placed(value):
    if isinstance(value, str):
        return value.replace(str(WORK), "<WORK>")
    if isinstance(value, list):
        return [placed(v) for v in value]
    if isinstance(value, dict):
        return {k: placed(v) for k, v in value.items()}
    return value


class Fixed:
    """A runner that answers with what it was given."""

    def __init__(self, text=None, chunks=()):
        self.text, self.chunks = text, chunks

    def run(self, cmd, tool_paths):
        return self.text

    def stream_binary(self, cmd, tool_paths):
        yield from self.chunks


def apply_plan(frames: list[bytes], ops: list, cap: int | None, frame_bytes: int, mask: int | None) -> bytes:
    """The expected output, worked out the plain way (for the stand-in's decode of the FLAC)."""
    out = []
    for op in ops:
        if op[0] == "S":
            out += [bytes(frame_bytes)] * op[1]
        else:
            if op[1] > len(frames):
                break
            out += frames[op[1]:op[2]]
    if cap is not None:
        out = out[:cap]
    data = b"".join(out)
    if mask is not None:
        data = b"".join(struct.pack("<i", struct.unpack_from("<i", data, i)[0] & mask) for i in range(0, len(data), 4))
    return data


def flac_head(rate: int, channels: int, bits: int, total: int, md5: bytes) -> bytes:
    info = bytearray(34)
    info[0:4] = struct.pack(">HH", 4096, 4096)
    packed = (rate << 44) | ((channels - 1) << 41) | ((bits - 1) << 36) | total
    info[10:18] = packed.to_bytes(8, "big")
    info[18:34] = md5
    return b"fLaC" + bytes([0x80, 0, 0, 34]) + bytes(info) + b"\xff\xf8" + bytes(20)


def main() -> None:
    rng = random.Random(53)
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    tempfile.tempdir = str(WORK)  # the Python runner keeps a tool's error output in a temp file: not on /tmp
    cases: list[dict] = []

    for channels in range(-1, 11):
        try:
            out = encoder.default_layout(channels)
        except ValueError as error:
            out = {"error": str(error)}
        cases.append({"op": "layout", "channels": channels, "out": out})
        for layout in ("mono", "stereo", "3.0", "quad", "5.0", "5.0(side)", "5.1", "5.1(side)", "6.1", "7.1", "7.1(wide)",
                       "2.1", "4.0", "5.1(back)", "", "hexagonal"):
            cases.append({"op": "native", "layout": layout, "channels": channels, "out": encoder.is_native_layout(layout, channels)})

    # ffprobe's answers: as it writes them, and odd ones
    def format_case(text) -> None:
        try:
            fmt = encoder.probe_source_format(WORK / "src.mka", 2, Fixed(text), {})
            out = fmt_json(fmt) + [fmt.is_float, fmt.requantized, fmt.out_bits, fmt.flac_sample_fmt]
        except RuntimeError as error:
            out = {"error": str(error)}
        except Exception as error:  # noqa: BLE001
            out = crash(error)
        cases.append({"op": "source_format", "text": text, "out": placed(out)})

    def probe(**fields) -> str:
        return json.dumps({"programs": [], "streams": [fields]})

    real = {"codec_name": "truehd", "sample_fmt": "s32", "sample_rate": "48000", "channels": 6, "channel_layout": "5.1(side)",
            "bits_per_sample": 0, "bits_per_raw_sample": "24"}
    format_case(probe(**real))
    format_case(None)
    for text in ("", "not json", "[]", "{}", '{"streams": []}', '{"streams": null}', '{"streams": [[]]}', '{"streams": "x"}',
                 '{"streams": [{}]}', '{"streams": [{"sample_rate": "48000"}]}', '{"streams": [{"channels": 2}]}',
                 probe(sample_rate="48000", channels=2), "5", "null"):
        format_case(text)
    variants = {
        "codec_name": ["dts", "", None, 5, "pcm_s24le", "flac"],
        "sample_fmt": ["s16", "s16p", "s32", "s32p", "flt", "fltp", "dbl", "s64", "", None],
        "sample_rate": ["44100", 96000, "192000", "0", "", None, "48000.0", "48k", " 48000 ", 48000.9, True, [48000]],
        "channels": [1, 2, 8, "6", 0, 9, None, "", "two", 2.0, False],
        # always text in ffprobe's JSON (a number is kept as a number by the Python app; the native format holds text)
        "channel_layout": ["stereo", "mono", "7.1", "5.1", "unknown", "", None, "7.1(wide)", "5", "3.0"],
        "bits_per_sample": [0, 16, 24, 32, "16", "", None, "x", 20, -3, 16.7, True],
        "bits_per_raw_sample": ["16", "20", "24", "32", "0", "", None, "N/A", 24, 0, [], "25"],
    }
    for key, values in variants.items():
        for value in values:
            fields = dict(real)
            if value is None and rng.random() < 0.5:
                del fields[key]
            else:
                fields[key] = value
            format_case(probe(**fields))
    for _ in range(150):
        fields = {key: rng.choice(values) for key, values in variants.items() if rng.random() < 0.9}
        format_case(probe(**fields))

    # filter graphs and commands
    formats = [SourceFormat("truehd", 48000, 6, "5.1(side)", 24, "s32"), SourceFormat("pcm_s16le", 44100, 2, "stereo", 16, "s16"),
               SourceFormat("dts", 48000, 6, "5.1(side)", 0, "fltp"), SourceFormat("flac", 96000, 2, None, 20, "s32"),
               SourceFormat("pcm_s24le", 48000, 1, None, 24, "s32"), SourceFormat("pcm_s32le", 48000, 2, "stereo", 32, "s32"),
               SourceFormat("pcm_f32le", 48000, 8, "7.1", 0, "flt"), SourceFormat("pcm_s24le", 48000, 3, None, 24, "s32"),
               SourceFormat("pcm_s16le", 48000, 9, None, 16, "s16"), SourceFormat("pcm_u8", 8000, 1, "mono", 8, "u8"),
               SourceFormat("x", 48000, 2, "", 16, "s16"), SourceFormat("x", 48000, 0, None, 16, "s16"),
               SourceFormat("ac3", 48000, 6, "5.1(side)", 0, "fltp"), SourceFormat("x", 48000, 2, "stereo", 0, "s16"),
               SourceFormat("pcm_s16le", 48000, 4, "4.0", 16, "s16"), SourceFormat("opus", 48000, 2, "stereo", 0, "fltp")]
    tag_sets = [{}, {"VSG_DELAY_MS": "-10.834789", "VSG_SILENCE_SAMPLES_ADDED": "0", "VSG_SAMPLES_TRIMMED_START": "520",
                     "VSG_SAMPLES_TRIMMED_END": "0", "VSG_SOURCE_CODEC": "A_TRUEHD", "VSG_EDIT_PLAN": "T520-"},
                {"Z": "last=first", "A": "", "title": "a b; c=d [x]"}]
    for fmt in formats:
        for _ in range(12):
            ops, cap = random_plan(rng, 100000)
            stream_index = rng.choice([0, 0, 1, 7])
            tags = rng.choice(tag_sets)
            plan = make_plan(ops, cap)
            try:
                out = [encoder.build_filter_graph(stream_index, fmt, plan),
                       encoder.build_encode_command(WORK / "in put.thd", stream_index, fmt, plan, tags, WORK / "out.flac")]
            except ValueError as error:
                out = {"error": str(error)}
            cases.append({"op": "command", "format": fmt_json(fmt), "ops": ops, "cap": cap, "stream": stream_index,
                          "tags": [[k, v] for k, v in tags.items()], "out": placed(out)})

    # the scan of a decoded source
    def scan_case(channels: int, sample_fmt: str, bits: int, frames: int, extra_bytes: int, ops: list, cap: int | None, seed: int) -> None:
        fmt = SourceFormat("x", 48000, channels, None, bits, sample_fmt)
        data = lcg(seed, frames * 4 * channels + extra_bytes)
        sizes, left = [], len(data)
        while left:
            n = min(left, rng.choice([1, 3, 4, 8, 17, 64, 100, 4096]))
            sizes.append(n)
            left -= n
        chunks, at = [], 0
        for n in sizes:
            chunks.append(data[at:at + n])
            at += n
        try:
            e = verify.scan_expected(WORK / "s", 0, fmt, make_plan(ops, cap), Fixed(chunks=chunks), {})
            out = [e.source_samples, e.output_samples, e.sha256]
        except RuntimeError as error:
            out = {"error": str(error)}
        cases.append({"op": "scan", "channels": channels, "sample_fmt": sample_fmt, "bits": bits, "seed": seed,
                      "bytes": len(data), "ops": ops, "cap": cap, "out": out})

    scan_case(2, "s32", 24, 0, 0, [["T", 0, None]], None, 1)
    scan_case(2, "s32", 24, 0, 0, [["S", 5], ["T", 0, None], ["S", 2]], None, 1)
    scan_case(2, "s32", 24, 10, 3, [["T", 0, None]], None, 1)
    scan_case(1, "fltp", 0, 10, 0, [["S", 70000], ["T", 0, None]], 70005, 2)
    scan_case(2, "s16", 16, 20, 0, [["T", 30, None], ["S", 5]], None, 3)          # the source never reaches the take
    scan_case(2, "s16", 16, 20, 0, [["T", 5, 40], ["S", 5], ["T", 40, None]], None, 3)  # the source ends inside a take
    scan_case(2, "s16", 16, 20, 0, [["T", 5, 20], ["S", 5], ["T", 20, None], ["S", 9]], None, 3)  # a take that starts at the end
    scan_case(2, "s16", 16, 20, 0, [["T", 5, 10], ["S", 5], ["T", 25, 30], ["S", 9]], None, 3)
    for _ in range(420):
        channels = rng.choice([1, 2, 2, 6, 8])
        sample_fmt, bits = rng.choice([("s16", 16), ("s32", 24), ("s32", 20), ("fltp", 0), ("flt", 0), ("s32", 32), ("dblp", 0)])
        frames = rng.choice([0, 1, 2, rng.randint(1, 60), rng.randint(1, 400)])
        ops, cap = random_plan(rng, frames)
        scan_case(channels, sample_fmt, bits, frames, rng.choice([0, 0, 0, 0, 0, 0, 1, 3, 4 * channels - 1]), ops, cap,
                  rng.randrange(1, 10**6))

    # FLAC's first block
    good = flac_head(48000, 6, 24, 123456789, bytes(range(16)))
    heads = [good, flac_head(44100, 2, 16, 0, bytes(16)), flac_head(192000, 8, 32, 2**36 - 1, bytes([255] * 16)),
             flac_head(655350, 1, 4, 5, bytes(16)), good[:42], good[:41], good[:8], b"", b"fLaC", b"OggS" + good[4:],
             good[:4] + b"\x84" + good[5:], good[:4] + b"\x04" + good[5:], good[:4] + b"\x00" + good[5:]]
    heads += [bytes(rng.randrange(256) if rng.random() < 0.2 else b for b in good[:42]) for _ in range(60)]
    for head in heads:
        path = WORK / "head.flac"
        path.write_bytes(head)
        try:
            i = verify.read_streaminfo(path)
            out = [i.sample_rate, i.channels, i.bits, i.total_samples, i.md5.hex()]
        except ValueError as error:
            out = {"error": str(error)}
        except Exception as error:  # noqa: BLE001
            out = crash(error)
        cases.append({"op": "streaminfo", "head": head.hex(), "out": placed(out)})

    for bits in (16, 20, 24, 8, 32, 12, 17, 25, 0):
        for count in (0, 1, 7, 30):
            data = b"".join(struct.pack("<i", rng.choice([0, -1, 2**31 - 1, -(2**31), rng.randint(-(2**31), 2**31 - 1)]))
                            for _ in range(count))
            try:
                out = verify.canonical_bytes(data, bits).hex()
            except ValueError as error:
                out = {"error": str(error)}
            cases.append({"op": "canonical", "data": data.hex(), "bits": bits, "out": out})

    # a failed tool whose output is streamed: the log lines and the error
    fail_script = WORK / "fail.sh"
    for text, rc in (("", 1), ("one line", 1), ("first\nsecond\nthird", 2), ("  \n  padded  \n\n", 3), ("ünïcödé \u2028 same line?", 1),
                     ("line one\r\nline two", 69), ("x" * 2500, 1), ("é" * 2100 + "\nend", 1), ("\n\n", 4), ("a\x0cb", 1),
                     ("bad \\xff byte", 1), ("trailing\n", 255)):
        fail_script.write_text("#!/bin/sh\nprintf '%s' \"$1\" >&2\nexit \"$2\"\n")
        fail_script.chmod(0o755)
        lines: list[str] = []
        runner = CommandRunner(AppSettings(), lambda line, lines=lines: lines.append(STAMP.sub("", line, count=1)))
        try:
            for _ in runner.stream_binary(["ffmpeg", text, str(rc)], {"ffmpeg": str(fail_script)}):
                pass
            message = None
        except RuntimeError as error:
            message = str(error)
        cases.append({"op": "stream_failure", "text": text.encode().hex(), "rc": rc, "out": [lines[1:], message]})

    # whole finisher runs against the stand-in programs
    def finish_case(label: str, fmt_fields: dict | None, layout_text: str | None, source: bytes, ops: list, cap: int | None,
                    flac: bytes | None, decoded: bytes, delay_ms: float = -10.834789, source_fail: tuple[int, str] | None = None,
                    out_fail: tuple[int, str] | None = None) -> None:
        for name in ("format.json", "layout.json", "encoded.flac", "src.bin.s32", "src.bin.err", "src.bin.rc", "out.flac.s32",
                     "out.flac.err", "out.flac.rc", "out.flac"):
            (WORK / name).unlink(missing_ok=True)
        (WORK / "ffprobe").write_text(FFPROBE)
        (WORK / "ffmpeg").write_text(FFMPEG)
        (WORK / "ffprobe").chmod(0o755)
        (WORK / "ffmpeg").chmod(0o755)
        format_text = None if fmt_fields is None else json.dumps({"streams": [fmt_fields]})
        if format_text is not None:
            (WORK / "format.json").write_text(format_text)
        if layout_text is not None:
            (WORK / "layout.json").write_text(layout_text)
        if flac is not None:
            (WORK / "encoded.flac").write_bytes(flac)
        (WORK / "src.bin").write_bytes(b"source")
        (WORK / "src.bin.s32").write_bytes(source)
        (WORK / "out.flac.s32").write_bytes(decoded)
        for which, failure in (("src.bin", source_fail), ("out.flac", out_fail)):
            if failure:
                (WORK / f"{which}.rc").write_text(str(failure[0]))
                (WORK / f"{which}.err").write_text(failure[1])
        runner = CommandRunner(AppSettings(), lambda line: None)
        plan = make_plan(ops, cap)
        try:
            r = finisher.finish(WORK / "src.bin", 0, plan, WORK / "out.flac", finisher.edit_tags(delay_ms, plan, "A_TEST"),
                                runner, {"ffmpeg": str(WORK / "ffmpeg"), "ffprobe": str(WORK / "ffprobe")})
            out = [fmt_json(r.fmt), [r.expected.source_samples, r.expected.output_samples, r.expected.sha256],
                   [[k, v] for k, v in r.tags.items()],
                   None if r.check is None else [r.check.output_samples, r.check.problems], r.ok,
                   (WORK / "out.flac").exists()]
            try:
                out.append(r.native_layout)
            except ValueError:
                out.append(False)
        except finisher.FinishError as error:
            out = {"error": str(error)}
        except Exception as error:  # noqa: BLE001
            out = crash(error)
        cases.append({"op": "finish", "label": label, "format": format_text, "layout": layout_text, "source": source.hex(),
                      "ops": ops, "cap": cap, "flac": None if flac is None else flac.hex(), "decoded": decoded.hex(),
                      "delay_ms": struct.pack(">d", delay_ms).hex(), "source_fail": source_fail, "out_fail": out_fail,
                      "out": placed(out)})

    def good_run(channels: int, sample_fmt: str, bits: int, layout: str | None, frames: int, ops: list, cap: int | None):
        fmt = SourceFormat("truehd", 48000, channels, layout, bits, sample_fmt)
        frame_bytes = 4 * channels
        shift = 32 - (bits if sample_fmt.startswith("s") and bits else 24)
        raw = lcg(rng.randrange(1, 10**6), frames * frame_bytes)
        if not fmt.requantized:  # whole-number audio decodes left-aligned: the low bits are 0
            raw = b"".join(struct.pack("<i", (struct.unpack_from("<i", raw, i)[0] >> shift) << shift) for i in range(0, len(raw), 4))
        source_frames = [raw[i:i + frame_bytes] for i in range(0, len(raw), frame_bytes)]
        mask = -(1 << (32 - fmt.out_bits)) if fmt.requantized else None
        decoded = apply_plan(source_frames, ops, cap, frame_bytes, mask)
        md5 = hashlib.md5(verify.canonical_bytes(decoded, fmt.out_bits)).digest()
        flac = flac_head(48000, channels, fmt.out_bits, len(decoded) // frame_bytes, md5)
        fields = {"codec_name": "truehd", "sample_fmt": sample_fmt, "sample_rate": "48000", "channels": channels,
                  "bits_per_raw_sample": str(bits)}
        if layout:
            fields["channel_layout"] = layout
        want = layout or encoder.default_layout(channels)
        return fields, json.dumps({"streams": [{"channel_layout": want}]}), raw, flac, decoded

    for index in range(36):
        channels, sample_fmt, bits, layout = rng.choice([(2, "s16", 16, "stereo"), (6, "s32", 24, "5.1(side)"), (2, "s32", 20, None),
                                                         (1, "fltp", 0, "mono"), (8, "s32", 24, "7.1"), (6, "fltp", 0, "5.1"),
                                                         (2, "s32", 24, "stereo"), (4, "s16", 16, "4.0")])
        frames = rng.randint(4, 40)
        ops, cap = random_plan(rng, frames)
        if any(o[0] == "S" and o[1] > 1000 for o in ops):
            ops = [o for o in ops if not (o[0] == "S" and o[1] > 1000)] or [["T", 0, None]]
        fields, layout_text, raw, flac, decoded = good_run(channels, sample_fmt, bits, layout, frames, ops, cap)
        finish_case(f"good {index}", fields, layout_text, raw, ops, cap, flac, decoded)

    ops, cap = [["S", 3], ["T", 2, 9], ["S", 2], ["T", 12, None]], 15
    fields, layout_text, raw, flac, decoded = good_run(2, "s32", 24, "stereo", 20, ops, cap)
    info = bytearray(flac)

    def spoiled(offset: int, value: int) -> bytes:
        body = bytearray(flac)
        body[offset] = value
        return bytes(body)

    finish_case("as it should be", fields, layout_text, raw, ops, cap, flac, decoded)
    finish_case("ffprobe fails", None, layout_text, raw, ops, cap, flac, decoded)
    finish_case("no stream", {}, layout_text, raw, ops, cap, flac, decoded)
    (WORK / "format.json").write_text("")
    finish_case("32-bit", dict(fields, bits_per_raw_sample="32"), layout_text, raw, ops, cap, flac, decoded)
    finish_case("8-bit", dict(fields, bits_per_raw_sample="8", sample_fmt="u8"), layout_text, raw, ops, cap, flac, decoded)
    finish_case("no depth", dict(fields, bits_per_raw_sample="0"), layout_text, raw, ops, cap, flac, decoded)
    finish_case("no depth, no format", {k: v for k, v in fields.items() if k not in ("bits_per_raw_sample", "sample_fmt")},
                layout_text, raw, ops, cap, flac, decoded)
    finish_case("source decode fails", fields, layout_text, raw[:40], ops, cap, flac, decoded,
                source_fail=(1, "[truehd @ 0x55] Invalid data found\nError while decoding stream #0:0\n"))
    finish_case("source decode fails quietly", fields, layout_text, raw, ops, cap, flac, decoded, source_fail=(183, ""))
    finish_case("source ends mid-frame", fields, layout_text, raw[:-3], ops, cap, flac, decoded)
    finish_case("plan leaves nothing", fields, layout_text, raw, [["T", 500, None]], None, flac, decoded)
    finish_case("cap leaves one", fields, layout_text, raw, [["T", 0, None]], 1, flac, decoded)
    finish_case("encode fails", fields, layout_text, raw, ops, cap, None, decoded)
    finish_case("encode writes nothing", fields, layout_text, raw, ops, cap, b"", decoded)
    finish_case("output decode fails", fields, layout_text, raw, ops, cap, flac, decoded,
                out_fail=(1, "[flac @ 0x1] invalid sync code\n[flac @ 0x1] decode_frame() failed\n"))
    finish_case("output ends mid-frame", fields, layout_text, raw, ops, cap, flac, decoded[:-2])
    finish_case("output one sample short", fields, layout_text, raw, ops, cap, flac, decoded[:-8])
    finish_case("output one sample long", fields, layout_text, raw, ops, cap, flac, decoded + bytes(8))
    finish_case("output differs", fields, layout_text, raw, ops, cap, flac, decoded[:9] + bytes([decoded[9] ^ 0x10]) + decoded[10:])
    finish_case("output empty", fields, layout_text, raw, ops, cap, flac, b"")
    finish_case("header total wrong", fields, layout_text, raw, ops, cap, spoiled(25, 9), decoded)
    finish_case("header md5 wrong", fields, layout_text, raw, ops, cap, spoiled(40, info[40] ^ 1), decoded)
    finish_case("header rate wrong", fields, layout_text, raw, ops, cap, spoiled(19, 0x70), decoded)
    finish_case("header channels and depth wrong", fields, layout_text, raw, ops, cap, spoiled(20, info[20] ^ 0x0F), decoded)
    finish_case("not a FLAC", fields, layout_text, raw, ops, cap, b"OggS" + flac[4:], decoded)
    finish_case("short FLAC", fields, layout_text, raw, ops, cap, flac[:30], decoded)
    finish_case("layout differs", fields, json.dumps({"streams": [{"channel_layout": "2 channels"}]}), raw, ops, cap, flac, decoded)
    finish_case("layout with a quote", fields, json.dumps({"streams": [{"channel_layout": "it's"}]}), raw, ops, cap, flac, decoded)
    finish_case("layout missing", fields, json.dumps({"streams": [{}]}), raw, ops, cap, flac, decoded)
    finish_case("layout: no streams", fields, json.dumps({"streams": []}), raw, ops, cap, flac, decoded)
    finish_case("layout probe fails", fields, None, raw, ops, cap, flac, decoded)
    finish_case("everything wrong", fields, json.dumps({"streams": [{"channel_layout": "mono"}]}), raw, ops, cap,
                spoiled(25, 9)[:40] + b"\x00\x00" + flac[42:], decoded[:16])
    # a layout FLAC has no order of its own for; a stream that names no layout, with more channels than FLAC has a default for
    f3 = good_run(4, "s16", 16, "4.0", 12, [["T", 0, None]], None)
    finish_case("4.0 is not FLAC's own order", *f3[:3], [["T", 0, None]], None, f3[3], f3[4])
    nine = {"codec_name": "pcm_s16le", "sample_fmt": "s16", "sample_rate": "48000", "channels": 9, "bits_per_raw_sample": "16"}
    finish_case("nine channels, no layout", nine, layout_text, lcg(5, 9 * 4 * 6), [["T", 0, None]], None, flac, decoded)
    finish_case("no channels", dict(fields, channels=0), layout_text, raw, ops, cap, flac, decoded)

    out = ROOT / "tests" / "data" / "audio_flac.json"
    with out.open("w", encoding="utf-8") as f:
        f.write('{"generated_by": "tests/reference/gen_audio_flac.py",\n"tools": ' + json.dumps({"ffprobe": FFPROBE, "ffmpeg": FFMPEG}))
        f.write(',\n"cases": [\n')
        f.write(",\n".join(json.dumps(c, separators=(",", ":")) for c in cases))
        f.write("\n]}\n")
    kinds: dict[str, int] = {}
    for c in cases:
        kinds[c["op"]] = kinds.get(c["op"], 0) + 1
    crashes = sum(1 for c in cases if isinstance(c["out"], str) and c["op"] in ("source_format", "streaminfo", "finish"))
    print(f"{len(cases)} cases {kinds}, {crashes} where Python stops with another exception "
          f"-> tests/data/audio_flac.json ({out.stat().st_size // 1024} KB)")
    for c in cases:
        if c["op"] == "finish" and not c["label"].startswith("good"):
            print(f'  {c["label"]:34s} {json.dumps(c["out"])[:150]}')
    shutil.rmtree(WORK, ignore_errors=True)


if __name__ == "__main__":
    main()
