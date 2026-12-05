"""Reference for src/subtitles/vobsub and pgs (image subtitle tracks read into
pictures and times): the Python app's own parsers give the answers.

    cd tests/reference && <python with the app's packages> gen_image_subs.py

Writes small tracks into tests/data/image_subs/ (.idx with .sub, and .sup)
and tests/data/image_subs.json with what the Python app's parsers make of
each: the track's description, its warnings and errors, and for every
subtitle its times, place, size and the SHA-256 of its picture's bytes.
`vsg-unit image-subs` must give the same for every file.

The tracks are written here, byte by byte, so that each rule of the two
formats is met on purpose: every run-length code, rows that end in the
middle of a byte, control sequences in a chain, a subtitle spread over
several packets, objects sent in pieces, palettes and objects kept across
display sets, crops, pictures off the frame's edge, files cut short and
files with rubbish in them. That real tracks read the same (VobSub and PGS
from discs) is recorded in docs/plans/native-rewrite.md; those scripts are
outside the repo.
"""

import hashlib
import json
import random
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.subtitles.ocr.parsers.base import SubtitleImageParser  # noqa: E402

OUT = ROOT / "tests" / "data" / "image_subs"
RNG = random.Random(20261128)


# ---------------------------------------------------------------- VobSub ----

class Nibbles:
    """Half bytes in a row; a row of a picture ends on a whole byte."""

    def __init__(self):
        self.n = []

    def put(self, value: int, count: int):
        for shift in range(4 * (count - 1), -1, -4):
            self.n.append((value >> shift) & 0xF)

    def run(self, length: int, colour: int):
        if length <= 3:
            self.put(length << 2 | colour, 1)
        elif length <= 15:
            self.put(length << 2 | colour, 2)
        elif length <= 63:
            self.put(length << 2 | colour, 3)
        else:
            self.put(length << 2 | colour, 4)

    def rest_of_line(self, colour: int):
        self.put(colour, 4)

    def align(self):
        if len(self.n) % 2:
            self.n.append(0)

    def bytes(self) -> bytes:
        self.align()
        return bytes(self.n[i] << 4 | self.n[i + 1] for i in range(0, len(self.n), 2))


def rows_of(width: int, height: int, kind: str) -> list[list[tuple[int, int]]]:
    """A picture as rows of (run length, colour number)."""
    rows = []
    for y in range(height):
        row, x = [], 0
        while x < width:
            longest = width - x
            if kind == "text":
                length = min(longest, RNG.choice([1, 1, 2, 3, 4, 5, 7, 15, 16, 17, 40, 63, 64, 65, 120, 255]))
            elif kind == "fine":
                length = min(longest, RNG.choice([1, 2, 3]))
            else:  # "blocks"
                length = min(longest, RNG.choice([8, 16, 32, 64, 200]))
            row.append((length, RNG.randrange(4)))
            x += length
        rows.append(row)
    return rows


def encode_field(rows: list[list[tuple[int, int]]], end_marks: bool = True, cut_rows_short: bool = False) -> bytes:
    out = Nibbles()
    for row in rows:
        runs = row[:-1] if cut_rows_short and len(row) > 2 else row
        for i, (length, colour) in enumerate(runs):
            last = i == len(runs) - 1
            if last and end_marks and not cut_rows_short and RNG.random() < 0.7:
                out.rest_of_line(colour)  # "this colour to the end of the row"
            else:
                while length > 255:
                    out.run(255, colour)
                    length -= 255
                out.run(length, colour)
        out.align()
    return out.bytes()


def control(delay: int, next_offset: int, commands: bytes) -> bytes:
    return struct.pack(">HH", delay, next_offset) + commands


def cmd_colours(four: list[int]) -> bytes:
    return bytes([0x03, four[3] << 4 | four[2], four[1] << 4 | four[0]])


def cmd_alphas(four: list[int]) -> bytes:
    return bytes([0x04, four[3] << 4 | four[2], four[1] << 4 | four[0]])


def cmd_area(x1: int, y1: int, x2: int, y2: int) -> bytes:
    return bytes([0x05, x1 >> 4, (x1 & 0xF) << 4 | x2 >> 8, x2 & 0xFF, y1 >> 4, (y1 & 0xF) << 4 | y2 >> 8, y2 & 0xFF])


def spu(x: int, y: int, width: int, height: int, kind: str = "text", colours=(0, 1, 2, 3), alphas=(0, 15, 15, 15), forced: bool = False,
        stop_delay: int | None = 300, extra_first: bytes = b"", extra_sequences: list = (), set_area: bool = True, set_offsets: bool = True,
        set_colours: bool = True, end_marks: bool = True, cut_rows_short: bool = False, chain_back: bool = False, drop_tail: int = 0) -> bytes:
    """One subtitle's data: size, where its control sequences are, both fields' run lengths, the control sequences."""
    rows = rows_of(width, height, kind)
    top = encode_field(rows[0::2], end_marks, cut_rows_short)
    bottom = encode_field(rows[1::2], end_marks, cut_rows_short)
    control_at = 4 + len(top) + len(bottom)
    first = b""
    if forced:
        first += b"\x00"
    if set_colours:
        first += cmd_colours(list(colours)) + cmd_alphas(list(alphas))
    if set_area:
        first += cmd_area(x, y, x + width - 1, y + height - 1)
    if set_offsets:
        first += b"\x06" + struct.pack(">HH", 4, 4 + len(top))
    first += extra_first + b"\x01\xff"
    sequences = [(0, first)]
    for delay, commands in extra_sequences:
        sequences.append((delay, commands))
    if stop_delay is not None:
        sequences.append((stop_delay, b"\x02\xff"))
    # each sequence names the next one; the last names itself (or, to test a loop, the first)
    offsets, at = [], control_at
    for _, commands in sequences:
        offsets.append(at)
        at += 4 + len(commands)
    body = b""
    for i, (delay, commands) in enumerate(sequences):
        following = offsets[i + 1] if i + 1 < len(sequences) else (offsets[0] if chain_back else offsets[i])
        body += control(delay, following, commands)
    data = top + bottom + body
    whole = struct.pack(">HH", 4 + len(data), control_at) + data
    return whole[:len(whole) - drop_tail] if drop_tail else whole


def pes(payload: bytes, substream: int = 0x20, stuffing: int = 0, with_pts: bool = True, stream_id: int = 0xBD, chunk: int = 60) -> bytes:
    """A subtitle's data as packs of a programme stream, a few bytes of it in each."""
    out = b""
    for at in range(0, max(len(payload), 1), chunk):
        piece = payload[at:at + chunk]
        out += b"\x00\x00\x01\xba" + bytes(9) + bytes([0xF8 | stuffing]) + b"\xff" * stuffing
        header = (b"\x81\x80\x05" + bytes(5)) if with_pts else b"\x81\x00\x00"
        body = header + bytes([substream]) + piece
        out += b"\x00\x00\x01" + bytes([stream_id]) + struct.pack(">H", len(body)) + body
    return out


def padding(length: int = 12) -> bytes:
    return b"\x00\x00\x01\xbe" + struct.pack(">H", length) + b"\xff" * length


PALETTE = "000000, ffffff, 808080, ffff00, ff0000, 00ff00, 0000ff, 101010, 202020, 303030, 404040, 505050, 606060, 707070, 909090, a0a0a0"


def stamp(ms: int) -> str:
    return f"{ms // 3600000:02d}:{ms // 60000 % 60:02d}:{ms // 1000 % 60:02d}:{ms % 1000:03d}"


def idx_text(entries: list[tuple[int, int]], size: str = "160x60", palette: str = PALETTE, extra: str = "", newline: str = "\n") -> str:
    lines = ["# VobSub index file, v7 (do not modify this line!)", f"size: {size}", "org: 0, 0", f"palette: {palette}", extra, "langidx: 0", "",
             "id: en, index: 0"]
    lines += [f"timestamp: {stamp(ms)}, filepos: {pos:09x}" for ms, pos in entries]
    return newline.join(line for line in lines if line is not None) + newline


def vobsub(name: str, subtitles: list[tuple[int, bytes]], **idx_options) -> None:
    """Writes name.idx and name.sub: each subtitle's packets at its own place in the .sub."""
    sub, entries = b"", []
    for ms, packets in subtitles:
        entries.append((ms, len(sub)))
        sub += packets
    (OUT / f"{name}.sub").write_bytes(sub)
    (OUT / f"{name}.idx").write_text(idx_text(entries, **idx_options), encoding="utf-8", newline="")


def vobsub_cases() -> list[str]:
    names = []

    def add(name, subtitles, **options):
        vobsub(name, subtitles, **options)
        names.append(f"{name}.idx")

    # pictures: every run-length code, rows ending in the middle of a byte
    add("vob_text", [(1000 + 2000 * i, pes(spu(20, 30, 120, 12, "text"))) for i in range(6)])
    add("vob_fine", [(500 + 1500 * i, pes(spu(10 + i, 5 + i, 31 + i, 9 + i, "fine"))) for i in range(6)])
    add("vob_blocks", [(1000 * i, pes(spu(0, 0, 160, 60, "blocks"))) for i in range(1, 4)])
    add("vob_no_end_marks", [(1000 * i, pes(spu(8, 8, 100, 10, "text", end_marks=False))) for i in range(1, 4)])
    add("vob_short_rows", [(1000 * i, pes(spu(8, 8, 100, 10, "text", cut_rows_short=True))) for i in range(1, 4)])
    add("vob_one_pixel", [(1000, pes(spu(80, 30, 1, 1, "fine"))), (3000, pes(spu(0, 0, 2, 1, "fine"))), (5000, pes(spu(159, 59, 1, 2, "fine")))])
    add("vob_odd_height", [(1000 * i, pes(spu(3, 3, 37, 7 + 2 * i, "text"))) for i in range(1, 4)])
    # where the picture goes: laid on the frame, spanning it, larger than it, hanging over its edge
    add("vob_spans_frame", [(1000, pes(spu(0, 0, 160, 60, "text"))), (4000, pes(spu(0, 0, 200, 80, "blocks"))), (7000, pes(spu(5, 5, 160, 60, "blocks")))])
    add("vob_over_the_edge", [(1000, pes(spu(100, 40, 120, 30, "text"))), (4000, pes(spu(150, 55, 40, 20, "blocks"))),
                              (7000, pes(spu(300, 200, 20, 10, "fine"))), (10000, pes(spu(0, 50, 160, 30, "text")))])
    add("vob_wide_only", [(1000, pes(spu(0, 20, 160, 10, "text"))), (4000, pes(spu(20, 0, 30, 60, "blocks")))])
    add("vob_no_area", [(1000, pes(spu(0, 0, 160, 60, "blocks", set_area=False))), (4000, pes(spu(0, 0, 160, 60, "text", set_area=False, set_offsets=False)))])
    add("vob_pal", [(1000 * i, pes(spu(40, 500, 200, 20, "text"))) for i in range(1, 3)], size="720x576")
    # colours and how see-through they are
    add("vob_colours", [(1000, pes(spu(10, 10, 60, 8, "text", colours=(4, 5, 6, 3), alphas=(15, 15, 15, 15)))),
                        (3000, pes(spu(10, 10, 60, 8, "text", colours=(15, 14, 13, 12), alphas=(0, 1, 7, 14)))),
                        (5000, pes(spu(10, 10, 60, 8, "text", alphas=(0, 0, 0, 0)))),
                        (7000, pes(spu(10, 10, 60, 8, "text", alphas=(15, 0, 15, 0)))),
                        (9000, pes(spu(10, 10, 60, 8, "text", set_colours=False)))])
    add("vob_short_palette", [(1000, pes(spu(10, 10, 60, 8, "text", colours=(0, 3, 9, 15))))], palette="000000, FFFFFF, 0x808080, zz, , ff_ff_00, -1")
    add("vob_no_palette", [(1000, pes(spu(10, 10, 60, 8, "text", colours=(0, 5, 10, 15))))], palette=None)
    # when a subtitle ends
    add("vob_ends", [(1000, pes(spu(10, 10, 40, 6, stop_delay=300))),      # the disc's own stop time
                     (6000, pes(spu(10, 10, 40, 6, stop_delay=None))),     # none: just before the next
                     (6500, pes(spu(10, 10, 40, 6, stop_delay=None))),     # none, and the next is close: a second at most
                     (6600, pes(spu(10, 10, 40, 6, stop_delay=3))),        # its own, and short: trusted
                     (20000, pes(spu(10, 10, 40, 6, stop_delay=2000))),    # its own, and long: eight seconds
                     (60000, pes(spu(10, 10, 40, 6, stop_delay=None))),    # none, the next far off: eight seconds
                     (90000, pes(spu(10, 10, 40, 6, stop_delay=0))),       # a stop at once counts as none
                     (95000, pes(spu(10, 10, 40, 6, stop_delay=None)))])   # the last, none: three seconds
    add("vob_last_has_stop", [(1000, pes(spu(10, 10, 40, 6, stop_delay=None))), (1500, pes(spu(10, 10, 40, 6, stop_delay=50)))])
    add("vob_one_no_stop", [(1000, pes(spu(10, 10, 40, 6, stop_delay=None)))])
    add("vob_forced", [(1000, pes(spu(10, 10, 40, 6, forced=True))), (4000, pes(spu(10, 10, 40, 6))),
                       (7000, pes(spu(10, 10, 40, 6, extra_sequences=[(10, b"\x00\xff")])))])
    # control sequences: a second area is not obeyed, a colour-change command ends its sequence, unknown bytes are passed over, a chain that loops
    add("vob_controls", [(1000, pes(spu(10, 10, 40, 6, extra_sequences=[(5, cmd_area(0, 0, 9, 9) + b"\xff")]))),
                         (4000, pes(spu(10, 10, 40, 6, extra_first=b"\x07\x00\x06\x01\x02\x03\x04"))),
                         (7000, pes(spu(10, 10, 40, 6, extra_first=b"\x09\x0a\x0b"))),
                         (10000, pes(spu(10, 10, 40, 6, chain_back=True))),
                         (13000, pes(spu(10, 10, 40, 6, extra_sequences=[(7, cmd_colours([1, 2, 3, 4]) + b"\xff"), (9, cmd_alphas([1, 2, 3, 4]) + b"\xff")]))),
                         (16000, pes(spu(10, 10, 40, 6, extra_sequences=[(100, b"\x02\xff"), (200, b"\x02\xff")])))])
    # the packets: stuffing, no time stamp, padding packets, other streams, large pieces, the stream's end code
    add("vob_packets", [(1000, pes(spu(10, 10, 100, 10), stuffing=3) + padding()),
                        (4000, pes(spu(10, 10, 100, 10), with_pts=False, chunk=7)),
                        (7000, padding(4) + pes(spu(10, 10, 100, 10), chunk=2000)),
                        (10000, pes(spu(10, 10, 100, 10), substream=0x3F)),
                        (13000, pes(b"not a subtitle at all", substream=0x80) + pes(spu(10, 10, 100, 10))),
                        (16000, pes(b"another kind of stream", stream_id=0xE0) + pes(spu(10, 10, 100, 10)) + b"\x00\x00\x01\xb9" + bytes(2))])
    # what cannot be read: data cut short, a place that is no packet, control sequences beyond the data
    good = pes(spu(10, 10, 40, 6))
    add("vob_damaged", [(1000, good), (4000, b"\x12\x34\x56\x78" * 6), (7000, pes(spu(10, 10, 40, 6, drop_tail=9))),
                        (10000, pes(struct.pack(">HH", 30, 9000) + bytes(40))), (13000, pes(b"\x00\x04\x00")), (16000, good),
                        (19000, pes(spu(10, 10, 40, 6))[:25])])
    add("vob_huge_area", [(1000, pes(struct.pack(">HH", 40, 4) + control(0, 4, cmd_area(0, 0, 2500, 10) + b"\x01\xff") + bytes(30))),
                          (4000, pes(struct.pack(">HH", 40, 4) + control(0, 4, cmd_area(50, 50, 10, 10) + b"\x01\xff") + bytes(30)))])
    # the index file: line ends, spacing, digits of other scripts, lines that are not what they should be
    vobsub("vob_idx_forms", [(1000 + 3000 * i, pes(spu(10, 10, 40, 6))) for i in range(6)])
    sub_size = (OUT / "vob_idx_forms.sub").stat().st_size
    entries = idx_text([], size="160x60").split("\n")
    text = (OUT / "vob_idx_forms.idx").read_text(encoding="utf-8")
    stamps = [line for line in text.split("\n") if line.startswith("timestamp")]
    odd = ["# VobSub index file, v7 (do not modify this line!)", "  size:   ١٦٠x٦٠  ", "size: 99", "org: 3, 4", f"palette: {PALETTE}", "id: 日本語, index: ٣",
           "id: en index: 0", "", "   " + stamps[0] + "   ", stamps[1].replace("timestamp: ", "timestamp:"), stamps[2].replace(", filepos:", ",filepos:  "),
           stamps[3].replace("filepos: ", "filepos: 0000").upper().replace("TIMESTAMP", "timestamp").replace("FILEPOS", "filepos"),
           "timestamp: 00:00:20:1234, filepos: " + stamps[4].split("filepos: ")[1], "timestamp: 00:00:25, filepos: 000000000", "timestamp: aa:bb:cc:ddd, filepos: 0",
           "timestamp: 00:00:30:000, filepos: xyz", "Timestamp: 00:00:31:000, filepos: 000000000", "timestamp: 00:00:40:000, filepos: " + f"{sub_size + 5000:x}",
           "timestamp: 00:00:45:000 filepos: 000000000", stamps[5] + " trailing words"]
    (OUT / "vob_idx_forms.idx").write_bytes("\r\n".join(odd).encode("utf-8") + b"\rsize: 160x60\rtimestamp: 00:01:00:000, filepos: 000000000\n\xff\xfe bad bytes\n")
    names.append("vob_idx_forms.idx")
    # given by its .sub; an index with no subtitles; one of the two files missing
    names.append("vob_text.sub")
    vobsub("vob_empty", [])
    names.append("vob_empty.idx")
    (OUT / "vob_alone.idx").write_text(idx_text([(1000, 0)]), encoding="utf-8")
    names.append("vob_alone.idx")
    (OUT / "vob_orphan.sub").write_bytes(good)
    names.append("vob_orphan.sub")
    names.append("vob_missing.idx")
    return names


# ------------------------------------------------------------------- PGS ----

def segment(kind: int, pts_ms: float, payload: bytes = b"") -> bytes:
    return b"PG" + struct.pack(">II", round(pts_ms * 90), 0) + bytes([kind]) + struct.pack(">H", len(payload)) + payload


def pcs(pts_ms: float, objects: list[dict], state: int = 0x80, palette_id: int = 0, size=(96, 54), palette_update: bool = False, number: int = 0,
        count: int | None = None) -> bytes:
    payload = struct.pack(">HHBHBBB", size[0], size[1], 0x10, number, state, 0x80 if palette_update else 0, palette_id)
    payload += bytes([len(objects) if count is None else count])
    for o in objects:
        flags = (0x80 if "crop" in o else 0) | (0x40 if o.get("forced") else 0)
        payload += struct.pack(">HBBHH", o.get("id", 0), o.get("window", 0), flags, o["x"], o["y"])
        if "crop" in o:
            payload += struct.pack(">HHHH", *o["crop"])
    return segment(0x16, pts_ms, payload)


def wds(pts_ms: float, windows: list[tuple[int, int, int, int]]) -> bytes:
    payload = bytes([len(windows)])
    for i, w in enumerate(windows):
        payload += bytes([i]) + struct.pack(">HHHH", *w)
    return segment(0x17, pts_ms, payload)


def pds(pts_ms: float, entries: list[tuple[int, int, int, int, int]], palette_id: int = 0) -> bytes:
    return segment(0x14, pts_ms, bytes([palette_id, 0]) + b"".join(bytes(e) for e in entries))


def pgs_rle(rows: list[list[tuple[int, int]]], end_marks: bool = True) -> bytes:
    out = b""
    for row in rows:
        for length, colour in row:
            if colour:
                if length == 1:
                    out += bytes([colour])
                elif length <= 63:
                    out += bytes([0, 0x80 | length, colour])
                else:
                    out += bytes([0, 0xC0 | length >> 8, length & 0xFF, colour])
            elif length <= 63:
                out += bytes([0, length])
            else:
                out += bytes([0, 0x40 | length >> 8, length & 0xFF])
        if end_marks:
            out += b"\x00\x00"
    return out


def pgs_rows(width: int, height: int, colours: int = 8, kind: str = "text") -> list[list[tuple[int, int]]]:
    rows = []
    for _ in range(height):
        row, x = [], 0
        while x < width:
            length = min(width - x, RNG.choice([1, 1, 2, 5, 20, 63, 64, 65, 300] if kind == "text" else [1, 2, 3]))
            row.append((length, RNG.choice([0, 0, 0] + list(range(1, colours)))))
            x += length
        rows.append(row)
    return rows


def ods(pts_ms: float, object_id: int, width: int, height: int, rle: bytes, pieces: int = 1, drop_last: bool = False, length_off: int = 0) -> bytes:
    """An object's picture in one segment, or in several."""
    step = max(1, -(-len(rle) // pieces))
    parts = [rle[i:i + step] for i in range(0, max(len(rle), 1), step)]
    out = b""
    for i, part in enumerate(parts):
        last = i == len(parts) - 1
        if last and drop_last and len(parts) > 1:
            break
        flag = (0x80 if i == 0 else 0) | (0x40 if last else 0)
        payload = struct.pack(">HBB", object_id, 0, flag)
        if i == 0:
            payload += struct.pack(">I", len(rle) + 4 + length_off)[1:] + struct.pack(">HH", width, height)
        out += segment(0x15, pts_ms, payload + part)
    return out


def end(pts_ms: float) -> bytes:
    return segment(0x80, pts_ms)


def colours_for(count: int = 8, alpha: int = 255) -> list[tuple[int, int, int, int, int]]:
    return [(i, RNG.randrange(16, 236), RNG.randrange(256), RNG.randrange(256), alpha) for i in range(1, count)]


def shown(pts_ms: float, objects: list[dict], pictures: dict[int, tuple[int, int]], state: int = 0x80, palette=None, **options) -> bytes:
    """A whole display set: what is shown, its window, its colours, the objects' pictures, the end."""
    out = pcs(pts_ms, objects, state, **options) + wds(pts_ms, [(0, 0, 96, 54)])
    out += pds(pts_ms, colours_for() if palette is None else palette, options.get("palette_id", 0))
    for object_id, (width, height) in pictures.items():
        out += ods(pts_ms, object_id, width, height, pgs_rle(pgs_rows(width, height)))
    return out + end(pts_ms)


def cleared(pts_ms: float, **options) -> bytes:
    """A display set that shows nothing: it ends what was shown before it."""
    return pcs(pts_ms, [], 0x00, **options) + wds(pts_ms, [(0, 0, 96, 54)]) + end(pts_ms)


def pgs_cases() -> list[str]:
    names = []

    def add(name: str, data: bytes):
        (OUT / f"{name}.sup").write_bytes(data)
        names.append(f"{name}.sup")

    one = lambda x=10, y=30, **more: [{"id": 0, "x": x, "y": y, **more}]  # noqa: E731
    add("pgs_plain", b"".join(shown(1000 + 3000 * i, one(), {0: (70, 12)}) + cleared(2500 + 3000 * i) for i in range(5)))
    add("pgs_no_clears", b"".join(shown(1000 + 2000 * i, one(), {0: (40, 8)}) for i in range(4)))
    add("pgs_two_objects", shown(1000, [{"id": 0, "x": 5, "y": 40}, {"id": 1, "x": 30, "y": 2, "forced": True}], {0: (80, 10), 1: (50, 8)}) + cleared(3000)
        + shown(5000, [{"id": 1, "x": 20, "y": 20}, {"id": 0, "x": 25, "y": 22}], {0: (40, 10), 1: (40, 10)}) + cleared(7000))
    add("pgs_forced", shown(1000, one(forced=True), {0: (40, 8)}) + cleared(2000) + shown(3000, one(), {0: (40, 8)}) + cleared(4000))
    add("pgs_crops", shown(1000, one(crop=(5, 2, 30, 6)), {0: (60, 12)}) + cleared(2000) + shown(3000, one(crop=(50, 8, 30, 20)), {0: (60, 12)}) + cleared(4000)
        + shown(5000, one(crop=(70, 2, 10, 5)), {0: (60, 12)}) + cleared(6000) + shown(7000, one(crop=(0, 0, 0, 0)), {0: (60, 12)}) + cleared(8000)
        + shown(9000, one(crop=(0, 20, 10, 5)), {0: (60, 12)}) + cleared(10000))
    add("pgs_off_the_frame", shown(1000, one(x=60, y=50), {0: (70, 12)}) + cleared(2000) + shown(3000, one(x=200, y=10), {0: (30, 8)}) + cleared(4000)
        + shown(5000, one(x=10, y=300), {0: (30, 8)}) + cleared(6000) + shown(7000, one(x=0, y=0), {0: (200, 100)}) + cleared(8000))
    # an object's picture in pieces; one that never ends; more of one that never began; a length that is wrong
    rle = pgs_rle(pgs_rows(80, 14))
    add("pgs_pieces", pcs(1000, one()) + pds(1000, colours_for()) + ods(1000, 0, 80, 14, rle, pieces=3) + end(1000) + cleared(2000)
        + pcs(3000, one()) + pds(3000, colours_for()) + ods(3000, 0, 80, 14, rle, pieces=4, drop_last=True) + end(3000) + cleared(4000)
        + pcs(5000, one()) + pds(5000, colours_for()) + segment(0x15, 5000, struct.pack(">HBB", 7, 0, 0x40) + rle) + end(5000) + cleared(6000)
        + pcs(7000, one()) + pds(7000, colours_for()) + ods(7000, 0, 80, 14, rle, pieces=2, drop_last=True, length_off=-len(rle)) + end(7000) + cleared(8000)
        + pcs(9000, one()) + pds(9000, colours_for()) + segment(0x15, 9000, struct.pack(">HBB", 0, 0, 0xC0) + b"\x00\x00") + end(9000) + cleared(10000))
    # objects and colours kept from one display set to the next, until an epoch starts
    add("pgs_kept", shown(1000, one(), {0: (50, 8), 1: (30, 8)}) + cleared(2000)
        + pcs(3000, [{"id": 1, "x": 40, "y": 10}], 0x00) + end(3000) + cleared(4000)                      # an object and the colours of before
        + pcs(5000, one(), 0x00, palette_id=3) + end(5000) + cleared(6000)                              # colours under a number never sent
        + pcs(7000, one(), 0x00) + pds(7000, colours_for(4)) + end(7000) + cleared(8000)                # some colours sent anew over the old ones
        + pcs(9000, one(), 0x40) + end(9000) + cleared(10000)                                           # an acquisition point keeps them too
        + pcs(11000, one(), 0x80) + end(11000)                                                          # an epoch start forgets everything:
        + pcs(11300, one(), 0x00) + end(11300)                                                          # the object of before is gone,
        + pcs(11600, one(), 0x00) + ods(11600, 0, 20, 4, pgs_rle([[(10, 3), (10, 1)]] * 4)) + end(11600) + cleared(12000)  # and so are the colours
        + shown(13000, one(), {0: (50, 8)}, palette_id=2) + pcs(14000, one(), 0x00, palette_id=2) + end(14000)
        + pcs(15000, one(), 0x00, palette_id=0) + end(15000) + cleared(16000))
    add("pgs_palette_update", shown(1000, one(), {0: (50, 8)}) + pcs(1500, one(), 0x00, palette_update=True) + pds(1500, colours_for()) + end(1500)
        + cleared(3000) + shown(4000, one(), {0: (50, 8)}) + cleared(5000))
    # colours: nearly see-through ones count as nothing, colour 255 is nothing, values off the scale are cut
    add("pgs_colours", shown(1000, one(), {0: (60, 10)}, palette=[(1, 235, 128, 128, 255), (2, 16, 128, 128, 13), (3, 16, 128, 128, 14), (4, 255, 255, 255, 200),
                                                                  (5, 0, 0, 0, 255), (6, 81, 240, 90, 1), (7, 145, 34, 54, 128)]) + cleared(2000)
        + pcs(3000, one()) + pds(3000, [(255, 200, 128, 128, 255), (1, 200, 128, 128, 255)])
        + ods(3000, 0, 20, 4, pgs_rle([[(10, 255), (10, 1)]] * 4)) + end(3000) + cleared(4000)
        + pcs(5000, one()) + ods(5000, 0, 20, 4, pgs_rle([[(10, 3), (10, 1)]] * 4)) + end(5000) + cleared(6000))   # no colours at all
    # run lengths: rows too long, rows with no end, data cut off in each kind of code
    rows = pgs_rows(40, 6)
    full = pgs_rle(rows)
    add("pgs_runs", pcs(1000, one()) + pds(1000, colours_for()) + ods(1000, 0, 30, 6, full) + end(1000) + cleared(2000)          # rows longer than the picture
        + pcs(3000, one()) + pds(3000, colours_for()) + ods(3000, 0, 40, 9, full) + end(3000) + cleared(4000)                    # fewer rows than its height
        + pcs(5000, one()) + pds(5000, colours_for()) + ods(5000, 0, 40, 4, full) + end(5000) + cleared(6000)                    # more rows than its height
        + pcs(7000, one()) + pds(7000, colours_for()) + ods(7000, 0, 40, 6, pgs_rle(rows, end_marks=False)) + end(7000) + cleared(8000)
        + b"".join(pcs(9000 + 2000 * i, one()) + pds(9000 + 2000 * i, colours_for()) + ods(9000 + 2000 * i, 0, 40, 6, cut) + end(9000 + 2000 * i)
                   + cleared(10000 + 2000 * i) for i, cut in enumerate([full[:len(full) // 2], b"\x00", b"\x00\x41", b"\x00\x85", b"\x00\xc1\x10", b""])))
    add("pgs_fine", b"".join(pcs(1000 + 2000 * i, one()) + pds(1000 + 2000 * i, colours_for(200)) + ods(1000 + 2000 * i, 0, 33, 7,
                                                                                                    pgs_rle(pgs_rows(33, 7, 200, "fine")))
                             + end(1000 + 2000 * i) for i in range(3)))
    # the times: sets at one and the same time, the last set, a time that is no whole millisecond
    add("pgs_times", shown(1000.5, one(), {0: (30, 6)}) + shown(1000.5, one(), {0: (30, 6)}) + shown(1000.5, one(), {0: (30, 6)}) + cleared(2345.6789)
        + shown(4000.011, one(), {0: (30, 6)}) + shown(3000, one(), {0: (30, 6)}) + shown(9999.99, one(), {0: (30, 6)}))
    add("pgs_last_cleared", shown(1000, one(), {0: (30, 6)}) + cleared(2000))
    add("pgs_only_clears", cleared(1000) + cleared(2000))
    # sizes: the first display set's size is the track's
    add("pgs_sizes", shown(1000, one(), {0: (30, 6)}, size=(64, 36)) + cleared(2000, size=(64, 36)) + shown(3000, one(x=50, y=30), {0: (30, 6)}, size=(192, 108))
        + cleared(4000, size=(192, 108)))
    add("pgs_empty_objects", pcs(1000, one()) + pds(1000, colours_for()) + ods(1000, 0, 0, 5, b"\x00\x00") + end(1000)
        + pcs(3000, one()) + pds(3000, colours_for()) + ods(3000, 0, 5, 0, b"\x00\x00") + end(3000)
        + pcs(5000, [{"id": 9, "x": 1, "y": 1}]) + pds(5000, colours_for()) + end(5000) + cleared(6000))
    # what is not as it should be: rubbish between segments, an unknown kind of segment, segments too short, a file cut off
    good = shown(1000, one(), {0: (30, 6)}) + cleared(2000)
    add("pgs_rubbish", good[:40] + b"\x01\x02PPG\x03" * 3 + good[40:] + b"junk at the end, with PG in it")
    add("pgs_rubbish_first", b"XX" + bytes(30) + shown(1000, one(), {0: (30, 6)}) + b"PX" + bytes(11) + cleared(2000) + shown(3000, one(), {0: (30, 6)}))
    add("pgs_unknown_segments", segment(0x99, 500, b"abc") + shown(1000, one(), {0: (30, 6)}) + segment(0x00, 1500) + cleared(2000))
    add("pgs_short_segments", segment(0x16, 1000, bytes(5)) + pds(1000, colours_for()) + ods(1000, 0, 30, 6, pgs_rle(pgs_rows(30, 6))) + end(1000)
        + pcs(3000, one(), count=3) + segment(0x14, 3000, b"\x00") + segment(0x15, 3000, b"\x00\x00\x00") + segment(0x15, 3000, struct.pack(">HBB", 0, 0, 0xC0) + bytes(5))
        + segment(0x17, 3000) + segment(0x17, 3000, b"\x05\x00") + end(3000) + shown(5000, one(), {0: (30, 6)}) + cleared(6000))
    whole = shown(1000, one(), {0: (30, 6)}) + cleared(2000) + shown(3000, one(), {0: (30, 6)})
    add("pgs_cut_in_payload", whole[:-20])
    add("pgs_cut_in_header", whole + b"PG" + bytes(6))
    add("pgs_no_end_segments", pcs(1000, one()) + pds(1000, colours_for()) + ods(1000, 0, 30, 6, pgs_rle(pgs_rows(30, 6)))
        + pcs(3000, [], 0x00) + pcs(5000, one(), 0x00))
    add("pgs_empty", b"")
    add("pgs_not_pgs", b"this is no subtitle file at all, though it is long enough to hold a header or two")
    names.append("pgs_missing.sup")
    return names


# ----------------------------------------------------------------------------

def read(path: Path) -> dict:
    """A track as the Python app's parsers read it (the app asks for the pictures in the disc's own colours)."""
    result = SubtitleImageParser.detect_parser(path, raw=True).parse(path)
    info = result.format_info
    subs = []
    for s in result.subtitles:
        objects = None if not s.pgs_objects else [[o["pgs_x"], o["pgs_y"], o["obj_w"], o["obj_h"]] for o in s.pgs_objects]
        palette = None if not s.palette else [list(c) for c in s.palette]
        subs.append([s.index, s.start_ms, s.end_ms, s.x, s.y, s.width, s.height, s.frame_width, s.frame_height, bool(s.is_forced),
                     int(s.image.shape[1]), int(s.image.shape[0]), hashlib.sha256(s.image.tobytes()).hexdigest(), objects, palette])
    folder = str(path.parent) + "/"
    return {"format": info.get("format", ""), "frame_size": list(info.get("frame_size", (0, 0))), "language": info.get("language", ""),
            "entry_count": info.get("subtitle_count", info.get("display_set_count", 0)),
            "normalize": [info.get("normalize_total", 0), info.get("normalized_to_full_frame", 0), info.get("normalize_clamped", 0)],
            "errors": [e.replace(folder, "") for e in result.errors], "warnings": result.warnings, "success": result.success, "subtitles": subs}


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("*"):
        old.unlink()
    names = vobsub_cases() + pgs_cases()
    cases = [{"file": name, "expected": read(OUT / name)} for name in names]
    target = ROOT / "tests" / "data" / "image_subs.json"
    target.write_text(json.dumps({"cases": cases}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    size = sum(p.stat().st_size for p in OUT.glob("*"))
    print(f"{len(cases)} tracks, {sum(len(c['expected']['subtitles']) for c in cases)} subtitles; {len(list(OUT.glob('*')))} files, {size // 1024} KiB "
          f"-> {target} ({target.stat().st_size // 1024} KiB)")
    for c in cases:
        e = c["expected"]
        print(f"  {c['file']:28} {e['format'] or '-':7} {len(e['subtitles']):3} of {e['entry_count']:3}  {'; '.join(e['errors'] + e['warnings'])[:90]}")


if __name__ == "__main__":
    main()
