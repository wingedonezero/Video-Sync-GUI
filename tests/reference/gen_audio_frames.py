"""Writes tests/data/audio_frames.json: what the Python app's packet parsers
(vsg_core/audio_processing/frames.py) make of crafted raw audio streams, for
src/audio/frames.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audio_frames.py

The file holds a set of named streams (hex) and cases. A case names a stream,
bytes to overwrite in it and a length to cut it to, so thousands of damaged
variants cost a line each. The streams are headers with filler: only what the
parsers read is real. Every header field is swept through all its values, each
stream is cut at many lengths (every length for the small ones), and bytes are
overwritten at random.

Where the Python app stops with an IndexError (a header that the data ends
inside), the case records that; the native parser reports a problem there.
"""

from __future__ import annotations

import json
import random
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.audio_processing import frames  # noqa: E402


def pack(*fields: tuple[int, int]) -> bytes:
    """Fields of (value, bits), the first in the highest bits; padded to a byte."""
    value = bits = 0
    for v, n in fields:
        assert 0 <= v < (1 << n), (v, n)
        value, bits = (value << n) | v, bits + n
    pad = -bits % 8
    return (value << pad).to_bytes((bits + pad) // 8, "big")


def filled(header: bytes, size: int, seed: int) -> bytes:
    """header, then filler up to size. The filler never holds 0x0B, 0x77, 0xFF,
    0x7F, 0x64 or 0xF8, so no sync word turns up in it by chance."""
    body = bytearray(header[:size])
    i = len(body)
    while len(body) < size:
        byte = (seed * 37 + i * 11 + 1) & 0xFF
        body.append(byte if byte not in (0x0B, 0x77, 0xFF, 0x7F, 0x64, 0xF8, 0x54, 0x49) else 0x21)
        i += 1
    return bytes(body)


# ---- stream builders ----------------------------------------------------------------


def ac3(fscod: int = 0, frmsizecod: int = 0, bsid: int = 8, seed: int = 0) -> bytes:
    size = frames._AC3_FRAME_WORDS[frmsizecod][fscod] * 2
    return filled(bytes([0x0B, 0x77, 0, 0, (fscod << 6) | frmsizecod, bsid << 3]), size, seed)


def eac3(strmtyp: int = 0, substream: int = 0, size: int = 40, fscod: int = 0, fscod2: int = 3, bsid: int = 16,
         seed: int = 0) -> bytes:
    words = size // 2 - 1
    head = bytes([0x0B, 0x77, (strmtyp << 6) | (substream << 3) | (words >> 8), words & 0xFF,
                  (fscod << 6) | (fscod2 << 4) | 4, bsid << 3])
    return filled(head, size, seed)


def thd(major: bool, size: int = 16, rate_bits: int = 0, mlp: bool = False, nibble: int = 0xF, seed: int = 0) -> bytes:
    head = bytearray([(nibble << 4) | ((size // 2) >> 8), (size // 2) & 0xFF, 0x12, 0x34])
    if major:
        head += bytes.fromhex("f8726fbb" if mlp else "f8726fba")
        head += bytes([0x01, rate_bits << 4]) if mlp else bytes([rate_bits << 4, 0x01])
    return filled(bytes(head), size, seed)


def dts_core(fsize: int = 96, nblks: int = 16, sfreq: int = 13, normal: int = 1, deficit: int = 31, seed: int = 0) -> bytes:
    head = bytes.fromhex("7ffe8001") + pack((normal, 1), (deficit, 5), (0, 1), (nblks - 1, 7), (fsize - 1, 14),
                                           (9, 6), (sfreq, 4), (0, 2))
    return filled(head, fsize, seed)


def dts_exss(size: int = 40, header_size: int = 16, static: bool = True, clock: int = 2, duration: int = 7,
             wide: bool = False, asset: bytes = b"", seed: int = 0) -> bytes:
    fields = [(0, 8), (0, 2), (1 if wide else 0, 1), (header_size - 1, 12 if wide else 8),
              (size - 1, 20 if wide else 16), (1 if static else 0, 1)]
    if static:
        fields += [(clock, 2), (duration, 3)]
    head = filled(bytes.fromhex("64582025") + pack(*fields), header_size, seed) + asset
    return filled(head, size, seed + 1)


XLL = bytes.fromhex("41a29547")


def lbr(code: int) -> bytes:
    return bytes.fromhex("0a801921") + bytes([code])


def adts(length: int = 24, freq: int = 4, protection_absent: int = 1, raw_blocks: int = 0, seed: int = 0) -> bytes:
    head = bytes([0xFF, 0xF0 | protection_absent, (1 << 6) | (freq << 2), 0x80 | (length >> 11),
                  (length >> 3) & 0xFF, ((length & 7) << 5) | 0x1F, 0xFC | raw_blocks])
    return filled(head, length, seed)


def mpa(version_bits: int = 3, layer_bits: int = 1, bitrate: int = 1, rate: int = 1, padding: int = 0, seed: int = 0) -> bytes:
    head = pack((0x7FF, 11), (version_bits, 2), (layer_bits, 2), (1, 1), (bitrate, 4), (rate, 2), (padding, 1), (0, 9))
    size = frames._mpa_header(head, 0)[0]
    return filled(head, size, seed)


def streams() -> dict[str, tuple[str, bytes]]:
    """name -> (family, bytes)."""
    s: dict[str, tuple[str, bytes]] = {}

    def put(name: str, family: str, *parts: bytes) -> None:
        s[name] = (family, b"".join(parts))

    put("ac3_48", "ac3", ac3(seed=1), ac3(seed=2), ac3(seed=3))
    put("ac3_44", "ac3", ac3(1, 0, seed=1), ac3(1, 1, seed=2), ac3(1, 0, seed=3))
    put("ac3_32", "ac3", ac3(2, 0, seed=1), ac3(2, 2, bsid=6, seed=2))
    put("ac3_rate_change", "ac3", ac3(0, seed=1), ac3(1, seed=2), ac3(0, seed=3))
    put("ac3_one", "ac3", ac3(seed=5))
    put("ac3_garbage_first", "ac3", b"\0", ac3(seed=1), ac3(seed=2))
    put("ac3_garbage_between", "ac3", ac3(seed=1), b"\x21\x22\x23", ac3(seed=2), ac3(seed=3))
    put("ac3_swapped", "ac3", ac3(seed=1), b"\x77\x0b" + ac3(seed=2)[2:])
    put("eac3_ind", "ac3", *[eac3(seed=i) for i in range(4)])
    put("eac3_dep", "ac3", eac3(seed=1), eac3(1, seed=2), eac3(1, seed=3), eac3(seed=4), eac3(1, seed=5))
    put("eac3_starts_dep", "ac3", eac3(1, seed=1), eac3(seed=2), eac3(1, seed=3))
    put("eac3_only_dep", "ac3", eac3(1, seed=1), eac3(1, seed=2))
    put("eac3_low_rates", "ac3", eac3(fscod=3, fscod2=0, seed=1), eac3(fscod=3, fscod2=0, seed=2))
    put("eac3_22", "ac3", eac3(fscod=3, fscod2=1, seed=1), eac3(fscod=3, fscod2=1, seed=2))
    put("eac3_16", "ac3", eac3(fscod=3, fscod2=2, seed=1))
    put("eac3_blocks", "ac3", eac3(fscod2=0, seed=1), eac3(fscod2=1, seed=2), eac3(fscod2=2, seed=3), eac3(seed=4))
    put("eac3_substream1", "ac3", eac3(seed=1), eac3(0, 1, seed=2), eac3(seed=3))
    put("eac3_dep_substream", "ac3", eac3(seed=1), eac3(1, 3, seed=2), eac3(seed=3))
    put("eac3_dep_other_rate", "ac3", eac3(seed=1), eac3(1, fscod=1, seed=2), eac3(seed=3))
    put("eac3_rate_change", "ac3", eac3(seed=1), eac3(fscod=1, seed=2))
    put("eac3_converted", "ac3", eac3(2, seed=1), eac3(2, seed=2))
    put("eac3_reserved", "ac3", eac3(seed=1), eac3(3, seed=2))
    put("eac3_tiny", "ac3", eac3(size=2, seed=1), eac3(size=18, seed=2), eac3(size=20, seed=3), eac3(seed=4))
    put("ac3_then_eac3", "ac3", ac3(seed=1), eac3(seed=2), eac3(1, seed=3), ac3(seed=4))
    put("eac3_bsid", "ac3", eac3(bsid=11, seed=1), eac3(bsid=12, seed=2), eac3(bsid=15, seed=3))

    put("thd_48", "truehd", thd(True, seed=1), thd(False, seed=2), thd(False, 24, seed=3), thd(False, seed=4),
        thd(True, 20, seed=5), thd(False, 8, seed=6), thd(False, seed=7))
    put("thd_96", "truehd", thd(True, rate_bits=1, seed=1), thd(False, seed=2), thd(True, rate_bits=1, seed=3))
    put("thd_192", "truehd", thd(True, rate_bits=2, seed=1), thd(False, seed=2))
    put("thd_441", "truehd", thd(True, rate_bits=8, seed=1), thd(False, seed=2))
    put("thd_1764", "truehd", thd(True, rate_bits=10, seed=1), thd(False, seed=2))
    put("mlp_48", "truehd", thd(True, mlp=True, seed=1), thd(False, seed=2), thd(True, mlp=True, seed=3))
    put("mlp_96", "truehd", thd(True, rate_bits=1, mlp=True, seed=1), thd(False, seed=2))
    put("thd_no_major", "truehd", thd(False, seed=1), thd(True, seed=2), thd(False, seed=3))
    put("thd_rate_change", "truehd", thd(True, seed=1), thd(False, seed=2), thd(True, rate_bits=1, seed=3))
    put("thd_bad_rate", "truehd", thd(True, rate_bits=15, seed=1), thd(False, seed=2))
    put("thd_bad_rate_later", "truehd", thd(True, seed=1), thd(True, rate_bits=15, seed=2))
    put("thd_ac3_inside", "truehd", thd(True, seed=1), thd(False, seed=2), ac3(seed=3), thd(False, seed=4))
    put("thd_short_length", "truehd", thd(True, seed=1), thd(False, 6, seed=2), thd(False, seed=3))
    put("thd_zero_length", "truehd", thd(True, seed=1), bytes(8), thd(False, seed=2))
    put("thd_nibbles", "truehd", thd(True, nibble=0, seed=1), thd(False, nibble=7, seed=2), thd(False, nibble=0xA, seed=3))
    put("thd_major_8_at_end", "truehd", thd(True, seed=1), thd(False, seed=2), thd(True, 8, seed=3))
    put("mlp_major_8_at_end", "truehd", thd(True, mlp=True, seed=1), thd(True, 8, mlp=True, seed=3))
    put("mlp_major_8_then_1", "truehd", thd(True, mlp=True, seed=1), thd(True, 8, mlp=True, seed=3), b"\x10")
    put("mlp_major_8_then_2", "truehd", thd(True, mlp=True, seed=1), thd(True, 8, mlp=True, seed=3), b"\x10\x10")
    put("thd_major_10", "truehd", thd(True, 10, seed=1), thd(False, seed=2))
    put("thd_long", "truehd", thd(True, 0x1FFE, seed=1), thd(False, seed=2))

    core = [dts_core(seed=i) for i in range(4)]
    put("dts_core", "dts", *core[:3])
    put("dts_core_sizes", "dts", dts_core(96, 8, seed=1), dts_core(100, 8, seed=2), dts_core(97, 8, seed=3))
    put("dts_core_44", "dts", dts_core(sfreq=8, seed=1), dts_core(sfreq=8, seed=2))
    put("dts_rate_change", "dts", dts_core(seed=1), dts_core(sfreq=8, seed=2))
    put("dts_small_frame", "dts", dts_core(seed=1), dts_core(95, seed=2))
    put("dts_bad_rate", "dts", dts_core(seed=1), dts_core(sfreq=4, seed=2))
    put("dts_termination", "dts", dts_core(seed=1), dts_core(normal=0, deficit=9, seed=2))
    put("dts_termination_all", "dts", dts_core(nblks=1, normal=0, deficit=30, seed=1), dts_core(normal=0, deficit=31, seed=2))
    put("dts_hd", "dts", core[0], dts_exss(asset=XLL, seed=1), core[1], dts_exss(48, asset=XLL, seed=2), core[2])
    put("dts_hd_no_static", "dts", core[0], dts_exss(static=False, seed=1), core[1], dts_exss(static=False, seed=2))
    put("dts_hd_wide", "dts", core[0], dts_exss(wide=True, seed=1), core[1], dts_exss(wide=True, seed=2))
    put("dts_hd_last_cut", "dts", core[0], dts_exss(seed=1), core[1], dts_exss(seed=2)[:9])
    put("dts_x96", "dts", core[0], bytes.fromhex("1d95f262"), filled(b"", 20, 3))
    put("dts_core_then_exss_twice", "dts", core[0], dts_exss(seed=1), dts_exss(asset=XLL, seed=2), core[1])
    put("dts_xll", "dts", dts_exss(asset=XLL, seed=1), dts_exss(52, asset=XLL, seed=2), dts_exss(asset=XLL, seed=3))
    put("dts_xll_clocks", "dts", dts_exss(clock=0, duration=0, asset=XLL, seed=1), dts_exss(clock=0, duration=3, asset=XLL, seed=2))
    put("dts_xll_44", "dts", dts_exss(clock=1, asset=XLL, seed=1), dts_exss(clock=1, asset=XLL, seed=2))
    put("dts_xll_rate_change", "dts", dts_exss(asset=XLL, seed=1), dts_exss(clock=1, asset=XLL, seed=2))
    put("dts_xll_wide", "dts", dts_exss(wide=True, asset=XLL, seed=1), dts_exss(wide=True, asset=XLL, seed=2))
    put("dts_lbr", "dts", dts_exss(asset=lbr(2), seed=1), dts_exss(asset=lbr(2), seed=2))
    put("dts_lbr_sync_only", "dts", dts_exss(asset=lbr(2), seed=1), dts_exss(asset=lbr(1), seed=2))
    put("dts_lbr_unknown", "dts", dts_exss(asset=lbr(2), seed=1), dts_exss(asset=lbr(3), seed=2))
    put("dts_lbr_code_missing", "dts", dts_exss(20, asset=lbr(2)[:4], seed=1))
    put("dts_coreless_no_static", "dts", dts_exss(static=False, asset=XLL, seed=1))
    put("dts_coreless_clock3", "dts", dts_exss(clock=3, asset=XLL, seed=1))
    put("dts_coreless_other", "dts", dts_exss(asset=b"\x01\x02\x03\x04", seed=1))
    put("dts_coreless_header_past_end", "dts", dts_exss(30, header_size=28, asset=XLL, seed=1))
    put("dts_switch_to_coreless", "dts", core[0], core[1], dts_exss(asset=XLL, seed=1), dts_exss(asset=XLL, seed=2))
    put("dts_switch_to_core", "dts", dts_exss(asset=XLL, seed=1), core[0])
    put("dts_xll_then_lbr", "dts", dts_exss(asset=XLL, seed=1), dts_exss(asset=lbr(2), seed=2))
    put("dts_garbage", "dts", core[0], filled(b"", 20, 9), core[1])

    put("aac_44", "aac", adts(24, seed=1), adts(20, seed=2), adts(40, seed=3), adts(8, seed=4))
    put("aac_48", "aac", adts(16, 3, seed=1), adts(16, 3, seed=2))
    put("aac_crc", "aac", adts(24, protection_absent=0, seed=1), adts(10, protection_absent=0, seed=2))
    put("aac_crc_too_short", "aac", adts(24, protection_absent=0, seed=1), adts(9, protection_absent=0, seed=2))
    put("aac_too_short", "aac", adts(24, seed=1), adts(7, seed=2), adts(24, seed=3))
    put("aac_rate_change", "aac", adts(24, seed=1), adts(24, 3, seed=2))
    put("aac_raw_blocks", "aac", adts(24, seed=1), adts(24, raw_blocks=1, seed=2), adts(24, raw_blocks=3, seed=3))
    put("aac_bad_rate", "aac", adts(24, 13, seed=1))
    put("aac_long", "aac", adts(8191, seed=1), adts(24, seed=2))
    put("aac_garbage", "aac", adts(24, seed=1), b"\x21\x22", adts(24, seed=2))

    for version, vname in ((3, "v1"), (2, "v2"), (0, "v25")):
        for layer, lname in ((3, "l1"), (2, "l2"), (1, "l3")):
            put(f"mpa_{vname}_{lname}", "mpa", mpa(version, layer, 1, 1, seed=1), mpa(version, layer, 1, 1, 1, seed=2),
                mpa(version, layer, 2, 1, seed=3))
    put("mpa_l1_then_l2", "mpa", mpa(3, 3, 1, 1, seed=1), mpa(3, 2, 1, 1, seed=2), mpa(3, 1, 1, 1, seed=3))
    put("mpa_l3_then_l1", "mpa", mpa(3, 1, 1, 1, seed=1), mpa(3, 3, 1, 1, seed=2))
    put("mpa_rate_change", "mpa", mpa(3, 1, 1, 1, seed=1), mpa(3, 1, 1, 0, seed=2))
    put("mpa_version_change", "mpa", mpa(3, 1, 1, 1, seed=1), mpa(2, 1, 1, 1, seed=2))
    put("mpa_id3", "mpa", b"ID3\x04\x00\x00\x00\x00\x00\x00", mpa(seed=1))
    put("mpa_tag_first", "mpa", b"TAG", filled(b"", 125, 1), mpa(seed=1))
    put("mpa_tag_last", "mpa", mpa(seed=1), mpa(seed=2), b"TAG", filled(b"", 125, 3))
    put("mpa_tag_last_127", "mpa", mpa(seed=1), b"TAG", filled(b"", 124, 3))
    put("mpa_tag_last_129", "mpa", mpa(seed=1), b"TAG", filled(b"", 126, 3))
    put("mpa_tag_only_after_cut", "mpa", mpa(seed=1), filled(b"", 5, 2), b"TAG", filled(b"", 125, 3))
    put("mpa_garbage", "mpa", mpa(seed=1), b"\x21\x22\x23\x24\x25", mpa(seed=2))
    put("mpa_free_format", "mpa", mpa(seed=1), pack((0x7FF, 11), (3, 2), (1, 2), (1, 1), (0, 4), (1, 2), (0, 10)))
    put("mpa_bad_bitrate", "mpa", mpa(seed=1), pack((0x7FF, 11), (3, 2), (1, 2), (1, 1), (15, 4), (1, 2), (0, 10)))
    put("id", "mpa", b"ID")
    put("empty", "ac3", b"")
    return s


# ---- cases --------------------------------------------------------------------------


def changed(data: bytes, patch: list[list[int]], cut: int | None) -> bytes:
    body = bytearray(data)
    for offset, value in patch:
        if offset < len(body):
            body[offset] = value
    return bytes(body if cut is None else body[:cut])


def parsed(family: str, data: bytes):
    """[rate, file size, end, positions, sizes, samples, entry flags as text, problems]."""
    try:
        m = frames.parse_buffer(family, data)
    except IndexError:
        return "IndexError"
    return [m.rate, m.file_size, m.end, list(m.pos), list(m.size), list(m.samples), "".join(map(str, m.entry)),
            list(m.problems)]


# Streams cut at every length; the others are cut at lengths picked at random.
CUT_EVERYWHERE = {"ac3_one", "eac3_dep", "eac3_tiny", "thd_48", "mlp_major_8_then_2", "thd_major_8_at_end", "dts_core",
                  "dts_hd", "dts_hd_wide", "dts_xll", "dts_lbr", "aac_44", "aac_crc", "mpa_v1_l3", "mpa_v25_l1",
                  "mpa_tag_last"}


def main() -> None:
    rng = random.Random(17)
    named = streams()
    cases: list[dict] = []

    def case(name: str, patch: list[list[int]] | None = None, cut: int | None = None, family: str | None = None) -> None:
        own, data = named[name]
        family = family or own
        patch = patch or []
        cases.append({"op": "frames", "family": family, "stream": name, "patch": patch, "cut": cut,
                      "out": parsed(family, changed(data, patch, cut))})

    def sweep(name: str, offset: int, patch: list[list[int]] | None = None) -> None:
        """One byte through all 256 values (after the fixed patch)."""
        family, data = named[name]
        patch = patch or []
        cases.append({"op": "sweep", "family": family, "stream": name, "patch": patch, "offset": offset,
                      "outs": [parsed(family, changed(data, [*patch, [offset, v]], None)) for v in range(256)]})

    assert CUT_EVERYWHERE <= set(named)
    for name, (own, data) in named.items():
        case(name)
        # every stream through every parser: what one family makes of another's data
        for family in ("ac3", "truehd", "dts", "aac", "mpa"):
            if family != own:
                case(name, family=family)
        lengths = range(len(data)) if name in CUT_EVERYWHERE else sorted(rng.sample(range(len(data)), min(len(data), 24)))
        for cut in lengths:
            case(name, cut=cut)
        for _ in range(16):
            patch = [[rng.randrange(len(data)), rng.randrange(256)] for _ in range(rng.randint(1, 3))] if data else []
            case(name, patch=patch, cut=rng.choice([None, None, rng.randint(0, len(data))]))

    # Every value of every header byte the parsers read, in the first unit and
    # in a later one.
    sweeps = {
        "ac3_48": [0, 1, 4, 5, 128, 129, 132, 133], "ac3_44": [4, 5], "eac3_dep": [2, 3, 4, 5, 40, 41, 42, 43, 44, 45],
        "eac3_low_rates": [4, 44], "eac3_tiny": [2, 3, 5],
        "thd_48": [0, 1, 4, 5, 6, 7, 8, 16, 17, 20, 21, 22, 23, 76, 77, 80, 83, 84], "mlp_48": [7, 8, 9],
        "dts_core": [0, 3, 4, 5, 6, 7, 8, 96, 99, 100, 101, 102, 103, 104],
        "dts_hd": [96, 99, 100, 101, 102, 103, 104, 105, 106], "dts_hd_wide": [101, 102, 103, 104, 105, 106],
        "dts_xll": [3, 4, 5, 6, 7, 8, 9, 10, 16, 19, 20, 45, 46, 47, 48, 49, 50],
        "dts_lbr": [16, 19, 20, 56, 59, 60], "dts_xll_wide": [5, 6, 7, 8, 9, 10, 11],
        "aac_44": [0, 1, 2, 3, 4, 5, 6, 24, 25, 26, 27, 28, 29, 30], "aac_crc": [1, 3, 4, 5, 6],
        "mpa_v1_l3": [0, 1, 2, 3], "mpa_v2_l2": [1, 2], "mpa_v25_l1": [1, 2],
    }
    for name, offsets in sweeps.items():
        for offset in offsets:
            sweep(name, offset)
    # an MPEG audio header in full: every version, layer, bitrate, rate, padding (second frame)
    first = len(mpa(seed=1))
    for b1 in range(0xE0, 0x100):
        sweep("mpa_v1_l3", first + 2, [[first + 1, b1]])

    # the AC-3 header alone, at places inside and at the end of the data
    for name in ("ac3_48", "eac3_dep", "ac3_then_eac3", "eac3_tiny", "eac3_low_rates"):
        data = named[name][1]
        for pos in sorted({0, 1, 2, 40, 80, 128, 256, len(data) - 19, len(data) - 18, len(data) - 17, len(data)}):
            if pos < 0:
                continue
            for patch in [[]] + [[[pos + rng.choice([2, 4, 5]), rng.randrange(256)]] for _ in range(12)]:
                h = frames.ac3_header(changed(data, patch, None), pos)
                cases.append({"op": "ac3_header", "stream": name, "patch": patch, "cut": None, "pos": pos,
                              "out": None if h is None else [h.size, h.samples, h.rate, h.frame_type, h.substream_id,
                                                             h.is_eac3]})

    # bytes at random, alone and after a real sync word
    syncs = {"ac3": bytes.fromhex("0b77"), "truehd": bytes.fromhex("f010"), "dts": bytes.fromhex("7ffe8001"),
             "aac": bytes.fromhex("fff1"), "mpa": bytes.fromhex("fffb")}
    extra = {}
    for family, sync in syncs.items():
        for i in range(80):
            noise = bytes(rng.randrange(256) for _ in range(rng.randint(0, 70)))
            extra[f"noise_{family}_{i}"] = (family, noise if i % 3 == 0 else sync + noise)
    for i in range(50):
        extra[f"noise_exss_{i}"] = ("dts", bytes.fromhex("64582025") + bytes(rng.randrange(256) for _ in range(rng.randint(0, 70))))
        extra[f"noise_major_{i}"] = ("truehd", bytes.fromhex("f0100000f8726fba") + bytes(rng.randrange(256) for _ in range(rng.randint(0, 40))))
    named.update(extra)
    for name in extra:
        case(name)

    # Each different result is written once, in "outs"; a case names it by its place there.
    table: dict[str, int] = {}

    def place(result) -> int:
        return table.setdefault(json.dumps(result, separators=(",", ":")), len(table))

    count = crashes = 0
    for c in cases:
        results = c["outs"] if c["op"] == "sweep" else [c["out"]]
        count += len(results)
        crashes += sum(1 for r in results if r == "IndexError")
        if c["op"] == "sweep":
            c["outs"] = [place(r) for r in results]
        else:
            c["out"] = place(c["out"])

    out = ROOT / "tests" / "data" / "audio_frames.json"
    with out.open("w", encoding="utf-8") as f:
        f.write('{"generated_by": "tests/reference/gen_audio_frames.py", "streams": {\n')
        f.write(",\n".join(f'{json.dumps(name)}: "{data.hex()}"' for name, (_, data) in named.items()))
        f.write('\n},\n"outs": [\n')
        f.write(",\n".join(table))
        f.write('\n],\n"cases": [\n')
        f.write(",\n".join(json.dumps(c, separators=(",", ":")) for c in cases))
        f.write("\n]}\n")
    print(f"{len(named)} streams, {count} cases with {len(table)} different results ({crashes} where Python stops "
          f"with an IndexError) -> tests/data/audio_frames.json ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
