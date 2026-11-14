"""Reference for src/base/pycodecs.cpp and the text rules added to
src/base/pytext.cpp for the subtitle reader: Python itself gives the answers.

    cd tests/reference && <python> gen_pycodecs.py

Writes tests/data/pycodecs.json. Decoding is done the way open(path,
encoding=...).read() does it (a text wrapper over the bytes, with its
newline handling switched off so only the decoding shows), encoding the way
open(path, "w", encoding=...).write() does.

Ops:
  decode, encode       one text
  decode_each          every single byte and every pair of bytes, each on its
                       own: the SHA-256 of all the answers
  encode_each          every character there is, each on its own: the same
  to_float, to_int, is_digit, splitlines
  lower_equals, lower_startswith   text.lower() compared with an ASCII word
  digits_each          int() and str.isdigit() of every character: the SHA-256
"""

import hashlib
import io
import json
import random
import struct
import sys
import unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
CODECS = ["utf-8", "utf-8-sig", "utf-16", "utf-16-le", "utf-16-be", "shift_jis", "gbk", "gb2312", "big5", "cp1252", "latin1"]
LEGACY = ["shift_jis", "gbk", "gb2312", "big5", "cp1252"]


def decode(raw: bytes, codec: str) -> str | None:
    try:
        return io.TextIOWrapper(io.BytesIO(raw), encoding=codec, newline="").read()
    except UnicodeDecodeError:
        return None


def encode(text: str, codec: str) -> bytes | None:
    buffer = io.BytesIO()
    try:
        wrapper = io.TextIOWrapper(buffer, encoding=codec, newline="")
        wrapper.write(text)
        wrapper.flush()
    except UnicodeEncodeError:
        return None
    return buffer.getvalue()


def hexed(value: str | bytes | None):
    if value is None:
        return None
    return (value.encode("utf-8") if isinstance(value, str) else value).hex()


def decode_each(codec: str) -> str:
    """Every single byte and every pair, decoded on its own: "!" for a refusal, "=" and the text otherwise, a line each."""
    sha = hashlib.sha256()
    for raw in [bytes([a]) for a in range(256)] + [bytes([a, b]) for a in range(256) for b in range(256)]:
        text = decode(raw, codec)
        sha.update(b"!\n" if text is None else b"=" + text.encode("utf-8") + b"\n")
    return sha.hexdigest()


def encode_each(codec: str) -> str:
    """Every character but the surrogates, written on its own: "!" or "=" and the bytes in hex, a line each."""
    sha = hashlib.sha256()
    for cp in range(0x110000):
        if 0xD800 <= cp <= 0xDFFF:
            continue
        raw = encode(chr(cp), codec)
        sha.update(b"!\n" if raw is None else b"=" + raw.hex().encode() + b"\n")
    return sha.hexdigest()


def digits_each() -> str:
    """For every character: its value as a decimal digit (int() of it; "-" when int() refuses) and whether isdigit()."""
    sha = hashlib.sha256()
    for cp in range(0x110000):
        ch = chr(cp)
        value = str(unicodedata.decimal(ch)) if unicodedata.category(ch) == "Nd" else "-"
        sha.update(f"{value}{int(ch.isdigit())}\n".encode())
    return sha.hexdigest()


def bits(x: float) -> str:
    return "nan" if x != x else struct.pack(">d", x).hex()


def main() -> None:
    rng = random.Random(20261114)
    cases = []

    def add_decode(raw: bytes, codec: str) -> None:
        cases.append({"op": "decode", "in": raw.hex(), "arg": codec, "out": hexed(decode(raw, codec))})

    def add_encode(text: str, codec: str) -> None:
        cases.append({"op": "encode", "in": hexed(text), "arg": codec, "out": hexed(encode(text, codec))})

    for codec in LEGACY:
        cases.append({"op": "decode_each", "arg": codec, "out": decode_each(codec)})
    for codec in CODECS:
        cases.append({"op": "encode_each", "arg": codec, "out": encode_each(codec)})

    # texts in every codec: some of each codec's own characters, read back by every codec
    samples = ["", "plain ASCII, with\ttabs\r\nand lines\n", "café déjà vu – “quotes” … €", "日本語の字幕です。カタカナ ﾊﾝｶｸ ①", "简体中文字幕，你好",
               "繁體中文字幕，你好", "﻿starts with the mark", "tail mark﻿", "\x00null\x00inside", "emoji 😀 and 𝄞", "aKbİc",
               "\\ yen ¥ overline ‾ tilde ~", "ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏÐÑÒÓÔÕÖ×ØÙÚÛÜÝÞß", "\x80\x81\x8d\x8f\x90\x9d\xa0\xff"]
    for text in samples:
        for codec in CODECS:
            add_encode(text, codec)
            raw = encode(text, codec)
            if raw is None:
                continue
            for reader in CODECS:
                add_decode(raw, reader)
            # the same bytes cut short, and with a byte knocked out
            if len(raw) > 2:
                add_decode(raw[:-1], codec)
                add_decode(raw[1:], codec)
                add_decode(raw[: len(raw) // 2] + raw[len(raw) // 2 + 1:], codec)
    # the byte order mark in every form, on its own and before text
    for mark in (b"", b"\xef\xbb\xbf", b"\xff\xfe", b"\xfe\xff", b"\xef\xbb\xbf\xef\xbb\xbf", b"\xff\xfe\xff\xfe", b"\xff", b"\xfe", b"\xef\xbb"):
        for rest in (b"", b"a", b"a\x00", b"\x00a", b"ab", b"abc", b"a\x00b\x00"):
            for codec in ("utf-8", "utf-8-sig", "utf-16", "utf-16-le", "utf-16-be"):
                add_decode(mark + rest, codec)
    # UTF-16: surrogates alone, in pairs, the wrong way round, cut
    for units in ([0xD800], [0xDC00], [0xD83D, 0xDE00], [0xDE00, 0xD83D], [0xD83D, 0x41], [0x41, 0xD83D], [0xD83D, 0xD83D, 0xDE00], [0xDBFF, 0xDFFF]):
        for order, codec in (("<", "utf-16-le"), (">", "utf-16-be")):
            raw = b"".join(struct.pack(order + "H", u) for u in units)
            add_decode(raw, codec)
            add_decode((b"\xff\xfe" if order == "<" else b"\xfe\xff") + raw, "utf-16")
            add_decode(raw + b"\x00", codec)
    # UTF-8 that is not: overlong forms, surrogates, too high, cut short, stray bytes
    for raw in (b"\xc0\x80", b"\xc1\xbf", b"\xe0\x80\x80", b"\xe0\x9f\xbf", b"\xe0\xa0\x80", b"\xed\x9f\xbf", b"\xed\xa0\x80", b"\xed\xbf\xbf",
                b"\xee\x80\x80", b"\xf0\x80\x80\x80", b"\xf0\x8f\xbf\xbf", b"\xf0\x90\x80\x80", b"\xf4\x8f\xbf\xbf", b"\xf4\x90\x80\x80",
                b"\xf5\x80\x80\x80", b"\xf8\x88\x80\x80\x80", b"\x80", b"\xbf", b"a\xc3", b"a\xe2\x82", b"a\xf0\x9f\x98", b"\xc3\x28", b"\xe2\x28\xa1",
                b"\xff", b"\xfe", b"ok\xc3\xa9ok"):
        for codec in ("utf-8", "utf-8-sig"):
            add_decode(raw, codec)
            add_decode(b"\xef\xbb\xbf" + raw, codec)
    # random bytes for every reader: mostly each codec's own valid text, with a few stray bytes
    valid = {}
    for codec in LEGACY:
        singles = [bytes([b]) for b in range(256) if decode(bytes([b]), codec) is not None]
        pairs = [bytes([a, b]) for a in range(0x80, 256) if decode(bytes([a]), codec) is None for b in range(256)
                 if decode(bytes([a, b]), codec) is not None]
        valid[codec] = (singles, pairs)
    for codec in LEGACY:
        singles, pairs = valid[codec]
        for _ in range(60):
            parts = []
            for _ in range(rng.randint(0, 40)):
                kind = rng.random()
                if kind < 0.45 or not pairs:
                    parts.append(rng.choice(singles))
                elif kind < 0.93:
                    parts.append(rng.choice(pairs))
                else:
                    parts.append(bytes([rng.randrange(256)]))
            raw = b"".join(parts)
            for reader in CODECS:
                add_decode(raw, reader)
    for _ in range(120):
        raw = bytes(rng.randrange(256) for _ in range(rng.randint(0, 24)))
        for reader in CODECS:
            add_decode(raw, reader)
    # random text for every writer
    alphabet = "".join(samples) + "".join(chr(c) for c in (0x3042, 0x30A2, 0x4E00, 0x9FA5, 0xFF21, 0xFF71, 0x00A5, 0x203E, 0x5341, 0x5345, 0xFF0F, 0xFF3C, 0x20AC, 0x0152, 0x1F600))
    for _ in range(150):
        text = "".join(rng.choice(alphabet) for _ in range(rng.randint(0, 20)))
        for codec in CODECS:
            add_encode(text, codec)

    # float(): what the subtitle reader gives it (a style's numbers), and what Python accepts and refuses
    floats = ["48", "48.0", "48.5", " 12 ", "\t7\n", "-0", "+3.25", "1e2", "1E2", "1e+2", "1e-2", "1.e3", ".5", "5.", ".", "", " ", "e5", "1e", "1e+",
              "1_0", "1__0", "_1", "1_", "1_.5", "1._5", "1.5_", "1_0.2_5e1_0", "1e_5", "1e5_", "0x10", "1,5", "1 2", "--1", "+-1", "1.2.3",
              "inf", "-inf", "+inf", "Infinity", "INFINITY", "-infinity", "infinit", "infinityy", "nan", "NaN", "-nan", "+nan", "nan1", "in f",
              "1e308", "1e309", "-1e309", "1e-323", "1e-324", "1e-400", "-1e-400", "0." + "0" * 400 + "1", "1" + "0" * 400, "0e999", "0." + "0" * 30,
              "1.7976931348623157e308", "1.7976931348623159e308", "4.9e-324", "2.5e-324", "2.4e-324", "0.1", "0.30000000000000004",
              "9007199254740993", "123456789012345678901234567890", "١٢", "４８.５", "١e٢", "²", "1 ", "　1.5 ",
              "１_０", "1٠", "−1", "1e٣", "٠.٥", "०१२", "1.5\x00", "\x001.5", "100", "100.0", "22.5", "0", "0.0", "-1", "abc", "12abc", "1e5L", "Arial"]
    for text in floats:
        try:
            out = bits(float(text))
        except ValueError:
            out = None
        cases.append({"op": "to_float", "in": hexed(text), "out": out})
    for _ in range(300):
        text = "".join(rng.choice("0123456789.eE+-_ ٣infa") for _ in range(rng.randint(1, 9)))
        try:
            out = bits(float(text))
        except ValueError:
            out = None
        cases.append({"op": "to_float", "in": hexed(text), "out": out})
    # int() with digits of other scripts (the plain cases are in pytext.json)
    for text in ["١٢", "４８", "1٠", "-٣", "+٣", "٣_٣", "٣__٣", "²", "①", "1²", "๑๒๓",
                 "\U0001d7ce\U0001d7cf", "०१२", "1 2", "", "12", " 12 ", "1_2", "_12", "12_", "९223372036854775807", "९223372036854775808",
                 "-९223372036854775808", "-९223372036854775809", "½", "①", "〇", "一"]:
        try:
            out = int(text)
        except ValueError:
            out = None
        if out is not None and not -2**63 <= out < 2**63:
            out = None  # beyond 64 bits: refused natively
        cases.append({"op": "to_int", "in": hexed(text), "out": out})
    for text in ["", "0", "12", "1 2", " 12", "12 ", "²", "①", "1²", "١٢", "４８", "½", "-1", "+1", "1.0", "一", "〇", "a", "1a",
                 "\U0001d7ce", "①②", "¹²³", "⁰", "₀", "༠", "፩", "\U00010a40", "\U0001f100"]:
        cases.append({"op": "is_digit", "in": hexed(text), "out": text.isdigit()})
    cases.append({"op": "digits_each", "out": digits_each()})

    # lower(), compared with the ASCII words the subtitle reader compares it with
    words = ["format:", "style:", "dialogue:", "comment:", "fontname:", "filename:", "[script info]", "[v4+ styles]", "[v4 styles]", "[events]",
             "[fonts]", "[graphics]", "[aegisub project garbage]", "[aegisub extradata]", "strikeout", "backcolour", "backcolor", "marginl",
             "text", "name", "scripttype", "collisions", "ceil", "round", "floor"]
    swaps = {"k": ["K", "K", "к", "ｋ"], "i": ["I", "İ", "ı", "ｉ"], "s": ["S", "ſ", "ｓ"], "a": ["A", "Å", "Ａ"],
             "f": ["F", "ﬀ"], "t": ["T", "Ｔ"], "o": ["O", "Ø"], ":": ["："], "[": ["［"]}
    for word in words:
        variants = {word, word.upper(), word.title(), word + " tail", "x" + word, word[:-1], ""}
        for i, ch in enumerate(word):
            for swap in swaps.get(ch, []):
                variants.add(word[:i] + swap + word[i + 1:])
                variants.add((word[:i] + swap + word[i + 1:]).upper())
        for text in sorted(variants):
            cases.append({"op": "lower_equals", "in": hexed(text), "arg": hexed(word), "out": text.lower() == word})
            cases.append({"op": "lower_startswith", "in": hexed(text + ",x"), "arg": hexed(word), "out": (text + ",x").lower().startswith(word)})

    for text in ["", "one", "one\n", "one\ntwo", "one\r\ntwo\r\n", "one\rtwo", "a\n\nb", "\n", "\r\n", "\n\r", "a\x0bb\x0cc", "a\x1cb\x1dc\x1ed", "a\x85b",
                 "a b c", "a ", "café\né", "a\r\r\nb", "é", " ", "a\x1fb", "tab\tstays", "a​b"]:
        cases.append({"op": "splitlines", "in": hexed(text), "out": [hexed(line) for line in text.splitlines()]})

    out = {"python": sys.version.split()[0], "unicode": unicodedata.unidata_version, "cases": cases}
    (ROOT / "tests" / "data" / "pycodecs.json").write_text(json.dumps(out, separators=(",", ":")) + "\n", encoding="utf-8")
    from collections import Counter
    print(len(cases), dict(Counter(c["op"] for c in cases)))


if __name__ == "__main__":
    main()
