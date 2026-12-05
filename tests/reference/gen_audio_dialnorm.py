"""Writes tests/data/audio_dialnorm.json: what the Python app's dialogue
normalisation removal (vsg_core/audio_processing/dialnorm.py) does to crafted
AC-3 and E-AC-3 frames, for src/audio/dialnorm.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_audio_dialnorm.py

Cases:
  crc16  bytes -> the CRC
  frame  a frame ->
           crc        [CRC1, CRC2, both stored CRCs right (AC-3), CRC2 right (E-AC-3)]
           positions  [is E-AC-3, bit positions of dialnorm(s)], or the refusal
           remove     [changed, the bytes that differ afterwards as [offset, value]]

Frames are headers with filler; every channel mode with every optional header
field present and absent, every level, frames cut short, every bsid, bytes
overwritten at random, and frames whose new CRC2 would read as a sync word.
Where the Python app stops with an IndexError (a frame that ends inside its
header) the case records that. The app's many-frames-at-once path (numpy) is
run on the same frames here and must give the same bytes as one at a time.
"""

from __future__ import annotations

import json
import random
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.audio_processing import dialnorm  # noqa: E402


def pack(*fields: tuple[int, int]) -> bytes:
    value = bits = 0
    for v, n in fields:
        assert 0 <= v < (1 << n), (v, n)
        value, bits = (value << n) | v, bits + n
    pad = -bits % 8
    return (value << pad).to_bytes((bits + pad) // 8, "big")


def filler(head: bytes, size: int, seed: int) -> bytearray:
    body = bytearray(head[:size])
    while len(body) < size:
        body.append((seed * 41 + len(body) * 13 + 5) & 0xFF)
    return body


def stamp(frame: bytearray, is_eac3: bool) -> bytearray:
    """Writes the frame's CRCs, so it is a frame a decoder would accept."""
    if len(frame) >= 8:
        frame[len(frame) - 3] &= 0xFE
        if not is_eac3:
            frame[2:4] = dialnorm.ac3_crc1(frame).to_bytes(2, "big")
        frame[-2:] = dialnorm.ac3_crc2(frame).to_bytes(2, "big")
    return frame


def ac3(acmod: int = 2, dn: int = 27, compre: int = 0, langcode: int = 0, audprodie: int = 0, dn2: int = 27,
        size: int = 128, seed: int = 0, bsid: int = 8, lfeon: int = 0) -> bytearray:
    fields = [(0x0B77, 16), (0, 16), (0, 2), (0, 6), (bsid, 5), (0, 3), (acmod, 3)]
    if (acmod & 1) and acmod != 1:
        fields.append((1, 2))
    if acmod & 4:
        fields.append((2, 2))
    if acmod == 2:
        fields.append((1, 2))
    fields += [(lfeon, 1), (dn, 5), (compre, 1)]
    if compre:
        fields.append((0xA5, 8))
    fields.append((langcode, 1))
    if langcode:
        fields.append((0x3C, 8))
    fields.append((audprodie, 1))
    if audprodie:
        fields.append((0x55, 7))
    if acmod == 0:
        fields += [(dn2, 5), (1, 1), (0x5A, 8)]
    return stamp(filler(pack(*fields), size, seed), False)


def eac3(acmod: int = 2, dn: int = 27, compre: int = 0, dn2: int = 27, size: int = 64, seed: int = 0, bsid: int = 16,
         strmtyp: int = 0) -> bytearray:
    fields = [(0x0B77, 16), (strmtyp, 2), (0, 3), (max(size // 2 - 1, 0) & 0x7FF, 11), (0, 2), (3, 2), (acmod, 3),
              (0, 1), (bsid, 5), (dn, 5), (compre, 1)]
    if compre:
        fields.append((0xA5, 8))
    if acmod == 0:
        fields += [(dn2, 5), (1, 1), (0x5A, 8)]
    return stamp(filler(pack(*fields), size, seed), True)


def attempt(make):
    try:
        return make()
    except IndexError:
        return "IndexError"
    except ValueError as error:
        return {"error": str(error)}


def positions_case(frame: bytes) -> dict:
    out = attempt(lambda: dialnorm.dialnorm_positions(frame))
    return {"op": "positions", "frame": frame.hex(), "out": [out[0], out[1]] if isinstance(out, tuple) else out}


def crc_case(frame: bytes) -> dict:
    if len(frame) < 4:  # the Python app's CRC1 never returns on these
        return {"op": "crc", "frame": frame.hex(),
                "out": [None, dialnorm.ac3_crc2(frame), None, dialnorm.checksums_ok(frame, True)]}
    return {"op": "crc", "frame": frame.hex(),
            "out": [dialnorm.ac3_crc1(frame), dialnorm.ac3_crc2(frame), dialnorm.checksums_ok(frame, False),
                    dialnorm.checksums_ok(frame, True)]}


BATCH: list[bytes] = []  # every frame the one-at-a-time edit accepted, for the many-at-once check


def remove_case(frame: bytes) -> dict:
    edited = bytearray(frame)
    out = attempt(lambda: dialnorm.remove_dialnorm_frame(edited))
    if isinstance(out, bool):
        BATCH.append(bytes(frame))
        out = [out, [[i, b] for i, (a, b) in enumerate(zip(frame, edited)) if a != b]]
        assert out[0] or not out[1]
    return {"op": "remove", "frame": frame.hex(), "out": out}


def collide(make, is_eac3: bool) -> bytes:
    """A frame whose CRC2 after the edit is the sync word: two filler bytes are
    tried until it is."""
    base = make()
    for tweak in range(1 << 16):
        frame = bytearray(base)
        # in the last 3/8: an AC-3 frame's CRC1 makes the CRC of the first 5/8 zero
        # whatever is in them, so only bytes after that move CRC2
        frame[-10], frame[-9] = tweak >> 8, tweak & 0xFF
        stamp(frame, is_eac3)
        edited = bytearray(frame)
        dialnorm.remove_dialnorm_frame(edited)
        if edited[len(edited) - 3] & 1:
            return bytes(frame)
    raise AssertionError("no colliding frame found")


def main() -> None:
    rng = random.Random(23)
    cases: list[dict] = []

    for n in list(range(0, 24)) + [rng.randint(24, 300) for _ in range(60)]:
        data = bytes(rng.randrange(256) for _ in range(n))
        cases.append({"op": "crc16", "frame": data.hex(), "out": dialnorm.crc16(data)})
    for word in (b"\x0b\x77", b"\x00" * 9, b"\xff" * 9, b"\x80\x05"):
        cases.append({"op": "crc16", "frame": word.hex(), "out": dialnorm.crc16(word)})

    frames: list[bytes] = []
    for acmod in range(8):
        for flags in range(8):
            for dn in (0, 27, 31):
                for dn2 in ((31, 5) if acmod == 0 else (27,)):
                    frames.append(bytes(ac3(acmod, dn, flags & 1, (flags >> 1) & 1, flags >> 2, dn2,
                                            size=rng.choice([128, 96, 97, 130, 141]), seed=len(frames))))
        for compre in (0, 1):
            for dn in (0, 27, 31):
                for dn2 in ((31, 5) if acmod == 0 else (27,)):
                    frames.append(bytes(eac3(acmod, dn, compre, dn2, size=rng.choice([64, 40, 41, 80]), seed=len(frames))))
    frames += [bytes(ac3(dn=dn, lfeon=1, size=1792, seed=dn)) for dn in range(32)]      # every level, a real frame size
    frames += [bytes(eac3(dn=dn, size=512, seed=dn, strmtyp=dn % 3)) for dn in range(32)]
    frames += [bytes(ac3(bsid=bsid, seed=bsid)) for bsid in range(32)]                  # every bsid, both header shapes
    frames += [bytes(eac3(bsid=bsid, seed=bsid)) for bsid in range(32)]
    frames += [bytes(ac3(acmod=rng.randrange(8), dn=rng.randrange(32), size=n, seed=n)) for n in range(11, 70)]  # every 5/8 split
    frames += [bytes(eac3(acmod=rng.randrange(8), dn=rng.randrange(32), size=n, seed=n)) for n in range(8, 40)]
    # stored CRCs that are wrong: the edit rewrites them, a frame already at 31 keeps them
    for dn in (27, 31):
        for spoil in (2, 3, -2, -1, -3):
            for make in (ac3, eac3):
                frame = make(dn=dn, seed=dn + spoil)
                frame[spoil] ^= 0x41
                frames.append(bytes(frame))
    # the new CRC2 would be a sync word: crcrsv is set and CRC2 computed again
    frames.append(collide(lambda: ac3(seed=1), False))
    frames.append(collide(lambda: ac3(acmod=0, dn=31, dn2=3, seed=2), False))
    frames.append(collide(lambda: eac3(seed=3), True))
    frames.append(collide(lambda: eac3(acmod=0, dn=4, dn2=31, compre=1, size=90, seed=4), True))
    # the same four with crcrsv already set in the source
    for frame in list(frames[-4:]):
        body = bytearray(frame)
        body[len(body) - 3] |= 1
        frames.append(bytes(body))
    # cut short: every length up to past the header
    for make in (lambda: ac3(acmod=0, compre=1, langcode=1, audprodie=1), lambda: ac3(acmod=7), lambda: ac3(acmod=1),
                 lambda: eac3(acmod=0, compre=1), lambda: eac3(acmod=2), lambda: eac3(acmod=0, dn=31, dn2=31)):
        whole = bytes(make())
        frames += [whole[:n] for n in range(0, 16)]
    # bytes overwritten at random, mostly in the header
    for _ in range(400):
        frame = bytearray(rng.choice([ac3, eac3])(acmod=rng.randrange(8), dn=rng.randrange(32), compre=rng.randrange(2),
                                                  dn2=rng.randrange(32), size=rng.randint(12, 150), seed=rng.randrange(999)))
        for _ in range(rng.randint(1, 3)):
            frame[rng.randrange(min(len(frame), 12)) if rng.random() < 0.8 else rng.randrange(len(frame))] = rng.randrange(256)
        frames.append(bytes(frame))
    frames += [bytes(rng.randrange(256) for _ in range(rng.randint(0, 60))) for _ in range(150)]

    for frame in frames:
        cases.append({"op": "frame", "frame": frame.hex(), "crc": crc_case(frame)["out"],
                      "positions": positions_case(frame)["out"], "remove": remove_case(frame)["out"]})

    # The app edits a film's frames many at once (numpy); the bytes must be the
    # same as one at a time. Frames shorter than a real one are left out: the
    # numpy path needs a frame to hold its own header.
    batch = [bytearray(f) for f in BATCH if len(f) >= 16]
    one_by_one = [bytearray(f) for f in batch]
    changed = sum(1 for f in one_by_one if dialnorm.remove_dialnorm_frame(f))
    assert dialnorm.remove_dialnorm_frames(batch) == changed and batch == one_by_one, "the two paths differ"

    out = ROOT / "tests" / "data" / "audio_dialnorm.json"
    out.write_text('{"generated_by": "tests/reference/gen_audio_dialnorm.py", "cases": [\n' +
                   ",\n".join(json.dumps(c, separators=(",", ":")) for c in cases) + "\n]}\n", encoding="utf-8")
    removed = [{"out": c["remove"]} for c in cases if c["op"] == "frame"]
    print(f"{len(cases)} cases -> tests/data/audio_dialnorm.json ({out.stat().st_size // 1024} KB); "
          f"edits: {sum(1 for c in removed if isinstance(c['out'], list) and c['out'][0])} changed, "
          f"{sum(1 for c in removed if isinstance(c['out'], list) and not c['out'][0])} left alone, "
          f"{sum(1 for c in removed if c['out'] == 'IndexError')} IndexError, "
          f"{sum(1 for c in removed if isinstance(c['out'], dict))} refused; "
          f"many-at-once path checked on {len(batch)} frames")


if __name__ == "__main__":
    main()
