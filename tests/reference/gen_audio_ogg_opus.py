"""Writes tests/data/audio_ogg_opus.json: what the Python app's Ogg Opus reader
and writer (vsg_core/audio_processing/ogg_opus.py) make of crafted files, for
src/audio/ogg_opus.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audio_ogg_opus.py

The file holds named Ogg files (hex), each different result once ("outs"),
and cases that name a file, bytes to overwrite in it and a length to cut to:

  ogg_crc         bytes -> the page checksum
  packet_samples  an Opus packet -> its samples at 48 kHz
  read            a file -> [head, tags, serial, packets, granules, pre-skip, final granule]
  write           a file read, packets from..to of it plus extra ones [first byte, length],
                  a pre-skip and an end granule -> the file written (hex; [length, checksum]
                  when it is large)

Where the Python app stops with an exception that is not its own error (a
file ending inside a page header, an empty packet, a packet too large for one
page, a head too short), the case records the exception's name; the native
code reports an error there.
"""

from __future__ import annotations

import json
import random
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.audio_processing import ogg_opus  # noqa: E402

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fixed_here  # noqa: E402

fixed_here.apply()  # (the reader as it is fixed in the native app; also for the scripts that import this one)

WORK = ROOT / "build" / "reference-work"


def head(pre_skip: int = 312, channels: int = 2) -> bytes:
    return b"OpusHead" + struct.pack("<BBHIhB", 1, channels, pre_skip, 48000, 0, 0)


def tags(vendor: bytes = b"vsg test") -> bytes:
    return b"OpusTags" + struct.pack("<I", len(vendor)) + vendor + struct.pack("<I", 0)


def packet(toc: int, size: int, seed: int = 0, count: int | None = None) -> bytes:
    body = bytearray([toc])
    if count is not None:
        body.append(count)
    while len(body) < size:
        body.append((seed * 29 + len(body) * 7 + 3) & 0xFF)
    return bytes(body[:size])


def pages(packets: list[bytes], serial: int = 0x1234, per_page: int = 255, granules: list[int] | None = None,
          bad_crc: bool = False, first_seq: int = 0) -> bytes:
    """An Ogg stream with up to per_page lacing values on a page; packets may
    share pages and run over several. granules: each packet's end position
    (default: the samples so far, the two headers at 0)."""
    if granules is None:
        granules, total = [], 0
        for i, p in enumerate(packets):
            total += 0 if i < 2 or not p else ogg_opus.opus_packet_samples(p) if (p[0] & 3) != 3 or len(p) > 1 else 0
            granules.append(total)
    lacing: list[tuple[int, int, bool]] = []  # (value, packet index, last piece)
    for i, p in enumerate(packets):
        n = len(p)
        while n >= 255:
            lacing.append((255, i, False))
            n -= 255
        lacing.append((n, i, True))
    out = bytearray()
    offsets = [0] * len(packets)
    for seq, start in enumerate(range(0, len(lacing), per_page)):
        chunk = lacing[start:start + per_page]
        body = bytearray()
        granule = -1
        for value, i, last in chunk:
            body += packets[i][offsets[i]:offsets[i] + value]
            offsets[i] += value
            if last:
                granule = granules[i]
        flags = (1 if start and not lacing[start - 1][2] else 0) | (2 if start == 0 else 0) | \
                (4 if start + per_page >= len(lacing) else 0)
        page = bytearray(b"OggS" + bytes([0, flags]) + struct.pack("<qII", granule, serial, first_seq + seq) +
                         b"\0\0\0\0" + bytes([len(chunk)]) + bytes(v for v, _, _ in chunk) + body)
        struct.pack_into("<I", page, 22, ogg_opus.ogg_crc(page) ^ (0x5A5A if bad_crc else 0))
        out += page
    return bytes(out)


def files() -> dict[str, bytes]:
    audio = [packet(0x78, 20, 1), packet(0x78, 31, 2), packet(0x08, 12, 3), packet(0xF9, 18, 4), packet(0x7B, 25, 5, count=3),
             packet(0x00, 9, 6)]
    f: dict[str, bytes] = {}
    f["one_per_page"] = pages([head(), tags(), *audio], per_page=1)
    f["shared_pages"] = pages([head(), tags(), *audio])
    f["three_per_page"] = pages([head(), tags(), *audio], per_page=3)
    f["long_packets"] = pages([head(), tags(), packet(0x78, 255, 1), packet(0x78, 600, 2), packet(0x78, 510, 3),
                               packet(0x78, 254, 4), packet(0x78, 256, 5)], per_page=2)
    f["long_shared"] = pages([head(), tags(), packet(0x78, 255, 1), packet(0x78, 600, 2), packet(0x78, 30, 3)])
    f["bad_checksums"] = pages([head(), tags(), *audio], per_page=2, bad_crc=True)
    f["odd_sequence"] = pages([head(), tags(), *audio], per_page=1, first_seq=7000)
    f["serial_max"] = pages([head(), tags(), *audio[:2]], serial=0xFFFFFFFF)
    f["chained"] = pages([head(), tags(), *audio[:3]], per_page=1) + pages([head(), tags(), *audio[3:]], serial=0x9999, per_page=1)
    f["same_serial_twice"] = pages([head(), tags(), *audio[:3]], per_page=1) + pages([head(), tags(), *audio[3:]], per_page=1)
    f["headers_only"] = pages([head(), tags()], per_page=1)
    f["head_only"] = pages([head()])
    f["no_head"] = pages([b"\x01vorbis" + bytes(20), tags(), *audio[:2]])
    f["no_tags"] = pages([head(), audio[0], audio[1]])
    f["tags_first"] = pages([tags(), head(), audio[0]])
    f["short_head"] = pages([b"OpusHead\x01\x02", tags(), *audio[:3]], per_page=1)
    f["head_11"] = pages([head()[:11], tags(), *audio[:2]], per_page=1)
    f["head_12"] = pages([head()[:12], tags(), *audio[:2]], per_page=1)
    f["pre_skip_max"] = pages([head(0xFFFF), tags(), *audio[:2]], per_page=1)
    f["ends_in_packet"] = pages([head(), tags(), audio[0], packet(0x78, 255, 9)], per_page=1)[:-256] + bytes([255]) + packet(0x78, 255, 9)
    # a file of whole, sound pages whose last one leaves a packet open (its last page is gone)
    for size in (255, 510, 600):
        f[f"ends_after_a_page_{size}"] = pages([head(), tags(), audio[0], packet(0x78, size, 9)], per_page=1)[:-(28 + size % 255)]
    # a page gone from the middle, and two pages the wrong way round
    whole = pages([head(), tags(), *audio], per_page=1)
    sizes, at = [], 0
    while at < len(whole):
        n = 27 + whole[at + 26] + sum(whole[at + 27:at + 27 + whole[at + 26]])
        sizes.append((at, n))
        at += n
    f["a_page_missing"] = whole[:sizes[3][0]] + whole[sizes[4][0]:]
    f["two_pages_swapped"] = whole[:sizes[3][0]] + whole[sizes[4][0]:sizes[5][0]] + whole[sizes[3][0]:sizes[4][0]] + whole[sizes[5][0]:]
    # a page that says it goes on with a packet when none is open, and one that does not say so when one is
    said = bytearray(whole)
    said[sizes[3][0] + 5] |= 1
    struct.pack_into("<I", said, sizes[3][0] + 22, 0)
    struct.pack_into("<I", said, sizes[3][0] + 22, ogg_opus.ogg_crc(bytes(said[sizes[3][0]:sizes[3][0] + sizes[3][1]])))
    f["goes_on_with_nothing"] = bytes(said)
    # a head and sound, and no tags
    f["no_tags_shared"] = pages([head(), audio[0], audio[1]])
    f["no_tags_one_each"] = pages([head(), audio[1], audio[2], audio[3]], per_page=1)
    f["garbage_between"] = pages([head(), tags(), audio[0]], per_page=1) + b"\x00\x01\x02" + pages([audio[1]], per_page=1)
    f["garbage_first"] = b"junk" + pages([head(), tags(), audio[0]])
    f["empty_packet"] = pages([head(), tags(), audio[0], b"", audio[1]], granules=[0, 0, 960, 960, 1920])
    f["only_empty_packet"] = pages([head(), tags(), b""], granules=[0, 0, 0])
    f["one_byte_code3"] = pages([head(), tags(), audio[0], b"\x7b", audio[1]], granules=[0, 0, 960, 960, 1920])
    f["granules_odd"] = pages([head(), tags(), *audio], per_page=1, granules=[0, 0, -1, 5, -7, 2**62, -(2**63), 2**63 - 1])
    f["granules_all_none"] = pages([head(), tags(), *audio[:3]], per_page=1, granules=[0, 0, -1, -1, -1])
    f["no_segments_page"] = pages([head(), tags(), audio[0]], per_page=1) + \
        b"OggS" + bytes([0, 0]) + struct.pack("<qII", 77, 0x1234, 9) + b"\0\0\0\0" + bytes([0]) + pages([audio[1]], per_page=1)
    f["empty"] = b""
    f["oggs_only"] = b"OggS"
    return f


def changed(data: bytes, patch: list[list[int]], cut: int | None) -> bytes:
    body = bytearray(data)
    for offset, value in patch:
        if offset < len(body):
            body[offset] = value
    return bytes(body if cut is None else body[:cut])


def read(data: bytes):
    WORK.mkdir(parents=True, exist_ok=True)
    path = WORK / "in.opus"
    path.write_bytes(data)
    try:
        s = ogg_opus.read_ogg_opus(path)
    except ogg_opus.OggOpusError as error:
        return None, {"error": str(error)}
    except (struct.error, IndexError) as error:
        return None, type(error).__name__ if isinstance(error, IndexError) else "struct.error"
    try:
        pre_skip = s.pre_skip
    except struct.error:
        pre_skip = None
    return s, [s.head.hex(), s.tags.hex(), s.serial, [p.hex() for p in s.packets], list(s.granules), pre_skip, s.final_granule]


def extra_packet(toc: int, size: int) -> bytes:
    return bytes([toc]) + bytes([0x55]) * (size - 1) if size else b""


def write(stream, start: int, stop: int, extra: list[list[int]], pre_skip: int, end: int):
    packets = stream.packets[start:stop] + tuple(extra_packet(t, n) for t, n in extra)
    path = WORK / "out.opus"
    try:
        ogg_opus.write_ogg_opus(path, stream, packets, pre_skip, end)
    except ogg_opus.OggOpusError as error:
        return {"error": str(error)}
    except struct.error:
        return "struct.error"
    except IndexError:
        return "IndexError"
    except ValueError:
        return "ValueError"
    data = path.read_bytes()
    return data.hex() if len(data) <= 3000 else [len(data), ogg_opus.ogg_crc(data)]


def main() -> None:
    rng = random.Random(31)
    named = files()
    cases: list[dict] = []

    for n in list(range(0, 12)) + [rng.randint(12, 400) for _ in range(40)]:
        data = bytes(rng.randrange(256) for _ in range(n))
        cases.append({"op": "ogg_crc", "data": data.hex(), "out": ogg_opus.ogg_crc(data)})
    for toc in range(256):
        for rest in (b"", b"\x00", b"\x01", b"\x3f", b"\x40", b"\xff\x10", b"\x05" + bytes(30)):
            p = bytes([toc]) + rest
            try:
                out = ogg_opus.opus_packet_samples(p)
            except IndexError:
                out = "IndexError"
            cases.append({"op": "packet_samples", "data": p.hex(), "out": out})
    cases.append({"op": "packet_samples", "data": "", "out": "IndexError"})

    def read_case(name: str, patch: list[list[int]] | None = None, cut: int | None = None):
        patch = patch or []
        stream, out = read(changed(named[name], patch, cut))
        cases.append({"op": "read", "stream": name, "patch": patch, "cut": cut, "out": out})
        return stream

    def write_case(name: str, stream, start: int, stop: int, extra: list[list[int]], pre_skip: int, end: int) -> None:
        cases.append({"op": "write", "stream": name, "patch": [], "cut": None, "from": start, "to": stop, "extra": extra,
                      "pre_skip": pre_skip, "end": end, "out": write(stream, start, stop, extra, pre_skip, end)})

    for name, data in named.items():
        stream = read_case(name)
        lengths = range(len(data)) if len(data) <= 420 else sorted(rng.sample(range(len(data)), 60))
        for cut in lengths:
            read_case(name, cut=cut)
        for _ in range(40):
            read_case(name, [[rng.randrange(len(data)), rng.randrange(256)] for _ in range(rng.randint(1, 3))] if data else [],
                      rng.choice([None, None, None, rng.randint(0, len(data))]))
        # every byte of the first page's header, and of a later one, through a few values
        if stream is None:
            continue
        n = len(stream.packets)
        write_case(name, stream, 0, n, [], stream.pre_skip if len(stream.head) >= 12 else 0, stream.final_granule)
        for _ in range(8):
            a = rng.randint(0, n)
            b = rng.randint(a, n)
            write_case(name, stream, a, b, [], rng.choice([0, 1, 312, 3840, 0xFFFF]), rng.choice([0, 960, 123456, -1, 2**40]))
        write_case(name, stream, 0, 0, [], 312, 0)                       # no packets at all
        write_case(name, stream, 0, n, [], -1, 0)                        # pre-skip out of range
        write_case(name, stream, 0, n, [], 0x10000, 0)
        write_case(name, stream, 0, 1, [[0x78, 254], [0x78, 255], [0x78, 509], [0x78, 510], [0x78, 511]], 0, 9)
    whole = read(named["one_per_page"])[0]
    for extra in ([[0x78, 65024]], [[0x78, 65025]], [[0x78, 70000]], [[0x78, 0]], [[0x7B, 1]], [[0x7B, 2]],
                  [[0x78, 30], [0x78, 0]], [[0x78, 65025], [0x78, 0]]):
        write_case("one_per_page", whole, 0, 2, extra, 312, 5000)
    for offset in list(range(0, 28)) + [58, 59, 60, 64, 72, 84]:
        for value in (0x00, 0x01, 0x4F, 0x53, 0x67, 0xFE, 0xFF):
            read_case("three_per_page", [[offset, value]])

    table: dict[str, int] = {}
    crashes = 0
    for c in cases:
        if c["op"] in ("read", "write"):
            crashes += isinstance(c["out"], str) and c["out"] in ("struct.error", "IndexError", "ValueError")
            c["out"] = table.setdefault(json.dumps(c["out"], separators=(",", ":")), len(table))
    out = ROOT / "tests" / "data" / "audio_ogg_opus.json"
    with out.open("w", encoding="utf-8") as f:
        f.write('{"generated_by": "tests/reference/gen_audio_ogg_opus.py", "streams": {\n')
        f.write(",\n".join(f'{json.dumps(name)}: "{data.hex()}"' for name, data in named.items()))
        f.write('\n},\n"outs": [\n')
        f.write(",\n".join(table))
        f.write('\n],\n"cases": [\n')
        f.write(",\n".join(json.dumps(c, separators=(",", ":")) for c in cases))
        f.write("\n]}\n")
    kinds = {op: sum(1 for c in cases if c["op"] == op) for op in ("ogg_crc", "packet_samples", "read", "write")}
    print(f"{len(named)} files, {len(cases)} cases {kinds}, {len(table)} different results, {crashes} where Python "
          f"stops with another exception -> tests/data/audio_ogg_opus.json ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
