"""How a subtitle file's encoding is found (src/subtitles/detect.h): the
rules, one at a time.

The truth here is the text a file was made from: its bytes are produced with
Python's codecs for the Windows code pages, and the native reader must give
the text back. That whole files in older encodings then read exactly like
their UTF-8 twins is in test_subtitles.py; the tables are in test_encoding.py.

The last step, for a file that is neither marked nor UTF-8, is a judgement
(uchardet's). The cases with little text show what that is worth: they are
pinned as what happens, not as what is right."""

import json
import subprocess
import sys

import pytest

from helpers import ROOT, VSG_UNIT

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import subtitle_samples as samples  # noqa: E402

FFFD = "�"


def detect(tmp_path, raw: bytes) -> dict:
    path = tmp_path / "cases.json"
    path.write_text(json.dumps({"cases": [{"op": "detect", "in": raw.hex()}]}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "subtitles", str(path)], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr[-2000:]
    found = json.loads(out.stdout)
    found["text"] = bytes.fromhex(found["text"]).decode("utf-8")
    return found


def is_found(found: dict, encoding: str, how: str, text: str, mark: bool = False, replaced: int = 0) -> bool:
    return (found["encoding"], found["found_by"], found["mark"], found["replaced"], found["text"]) == (encoding, how, mark, replaced, text)


TEXT = samples.srt(samples.LINES["japanese"])


@pytest.mark.parametrize("mark, codec, name", [(b"\xef\xbb\xbf", "utf-8", "UTF-8"), (b"\xff\xfe", "utf-16-le", "UTF-16LE"),
                                               (b"\xfe\xff", "utf-16-be", "UTF-16BE"), (b"\xff\xfe\x00\x00", "utf-32-le", "UTF-32LE"),
                                               (b"\x00\x00\xfe\xff", "utf-32-be", "UTF-32BE")])
def test_a_byte_order_mark_decides_and_is_not_text(tmp_path, mark, codec, name):
    assert is_found(detect(tmp_path, mark + TEXT.encode(codec)), name, "mark", TEXT, mark=True)
    assert is_found(detect(tmp_path, mark), name, "mark", "", mark=True)
    # a second mark is a character like any other
    assert is_found(detect(tmp_path, mark + "﻿x".encode(codec)), name, "mark", "﻿x", mark=True)


def test_bytes_that_are_no_text_in_the_marked_encoding_are_replaced(tmp_path):
    """The mark is believed; what does not fit is replaced and counted. (The Python app refused such a UTF-8 file.)"""
    assert is_found(detect(tmp_path, b"\xef\xbb\xbfcaf\xe9 ok"), "UTF-8", "mark", f"caf{FFFD} ok", mark=True, replaced=1)
    assert is_found(detect(tmp_path, b"\xff\xfea\x00b"), "UTF-16LE", "mark", f"a{FFFD}", mark=True, replaced=1)  # a byte left over
    assert is_found(detect(tmp_path, b"\xff\xfe\x00\xd8a\x00"), "UTF-16LE", "mark", f"{FFFD}a", mark=True, replaced=1)  # half a pair
    assert is_found(detect(tmp_path, b"\xff\xfe\x3d\xd8\x00\xde"), "UTF-16LE", "mark", "\U0001f600", mark=True)
    assert is_found(detect(tmp_path, b"\xff\xfe\x00\x00" + b"\x00\x00\x11\x00" + b"a\x00\x00\x00" + b"\x00\xd8\x00\x00" + b"zz"), "UTF-32LE", "mark",
                    f"{FFFD}a{FFFD}{FFFD}", mark=True, replaced=3)  # above the last character, a surrogate, a character cut short
    # a replacement character that is in the text already is not counted
    assert is_found(detect(tmp_path, f"a{FFFD}b".encode()), "UTF-8", "utf-8", f"a{FFFD}b")
    assert is_found(detect(tmp_path, b"\xef\xbb\xbf" + f"a{FFFD}b".encode() + b"\xe9"), "UTF-8", "mark", f"a{FFFD}b{FFFD}", mark=True, replaced=1)


def test_utf8_without_a_mark(tmp_path):
    for text in ("", "plain", TEXT, "\x00", "tab\tand\r\nlines\n", "\U0001f600 beyond the first plane"):
        assert is_found(detect(tmp_path, text.encode()), "UTF-8", "utf-8", text)


def test_utf16_without_a_mark_is_known_by_its_zero_bytes(tmp_path):
    latin = samples.srt(samples.LINES["german"])
    assert is_found(detect(tmp_path, latin.encode("utf-16-le")), "UTF-16LE", "pattern", latin)
    assert is_found(detect(tmp_path, latin.encode("utf-16-be")), "UTF-16BE", "pattern", latin)
    # Japanese text too, in a subtitle file: its numbers and times are ASCII
    assert is_found(detect(tmp_path, TEXT.encode("utf-16-le")), "UTF-16LE", "pattern", TEXT)
    # at least 64 bytes
    assert detect(tmp_path, ("a" * 32).encode("utf-16-le"))["found_by"] == "pattern"
    assert detect(tmp_path, ("a" * 31).encode("utf-16-le"))["found_by"] == "utf-8"  # (zero bytes are valid UTF-8)
    # a zero in more than 40 % of the second bytes, and in fewer than 2 % of the first: 100 pairs
    pairs = lambda zeros_second, zeros_first: b"".join((b"\x00" if i < zeros_first else b"a") + (b"\x00" if i < zeros_second else b"b") for i in range(100))  # noqa: E731
    assert detect(tmp_path, pairs(41, 1))["found_by"] == "pattern" and detect(tmp_path, pairs(41, 1))["encoding"] == "UTF-16LE"
    assert detect(tmp_path, pairs(40, 1))["found_by"] == "utf-8"
    assert detect(tmp_path, pairs(41, 2))["found_by"] == "utf-8"
    swapped = lambda data: b"".join(data[i + 1:i + 2] + data[i:i + 1] for i in range(0, len(data), 2))  # noqa: E731
    assert detect(tmp_path, swapped(pairs(41, 1)))["encoding"] == "UTF-16BE"


@pytest.mark.parametrize("language, codec, name", [
    ("japanese", "cp932", "Shift_JIS"), ("japanese_plain", "euc_jp", "EUC-JP"), ("japanese_plain", "iso2022_jp", "ISO-2022-JP"),
    ("chinese_simplified", "gbk", "gb18030"), ("chinese_simplified", "gb18030", "gb18030"), ("chinese_traditional", "cp950", "Big5"),
    ("chinese_traditional", "big5hkscs", "Big5"), ("korean", "cp949", "EUC-KR"), ("korean", "euc_kr", "EUC-KR"),
    ("russian", "cp1251", "windows-1251"), ("russian", "koi8_r", "KOI8-R"), ("russian", "cp866", "IBM866"), ("russian", "iso8859_5", "ISO-8859-5"),
    ("russian", "mac_cyrillic", "x-mac-cyrillic"), ("french", "cp1252", "windows-1252"), ("german", "cp1252", "windows-1252"),
    ("german", "iso8859_1", "windows-1252"), ("polish", "cp1250", "windows-1250"), ("polish", "iso8859_2", "ISO-8859-2"),
    ("czech", "cp1250", "windows-1250"), ("czech", "iso8859_2", "ISO-8859-2"), ("greek", "cp1253", "ISO-8859-7"), ("greek", "iso8859_7", "ISO-8859-7"),
    ("turkish", "cp1254", "windows-1254"), ("hebrew", "cp1255", "windows-1255"), ("arabic", "cp1256", "windows-1256"), ("thai", "cp874", "windows-874"),
])
def test_an_older_encoding_is_judged_from_the_text(tmp_path, language, codec, name):
    """Six lines of dialogue are enough for each of these. (The Greek file in
    Windows' code page is called ISO-8859-7: the two agree on every letter of
    the sample.)"""
    for text in (samples.srt(samples.LINES[language]), samples.ass(samples.LINES[language])):
        assert is_found(detect(tmp_path, text.encode(codec)), name, "detector", text)


def test_seven_bit_text_with_escape_bytes(tmp_path):
    """ISO-2022-JP passes for ASCII; only text the detector calls that is read as it."""
    assert is_found(detect(tmp_path, b"plain \x1b[31mred\x1b[0m text\n"), "UTF-8", "utf-8", "plain \x1b[31mred\x1b[0m text\n")
    assert is_found(detect(tmp_path, b"\x1b"), "UTF-8", "utf-8", "\x1b")
    assert is_found(detect(tmp_path, "~{<:Ky2;S{#,NpJ)l6HK!#~}".encode()), "UTF-8", "utf-8", "~{<:Ky2;S{#,NpJ)l6HK!#~}")  # (HZ: not one the standard reads)


def test_an_encoding_the_standard_has_no_table_for_is_read_as_windows_1252(tmp_path):
    """The detector names it, the app cannot read it: the text comes out wrong, and the reader says what it did."""
    russian = samples.srt(samples.LINES["russian"])
    found = detect(tmp_path, russian.encode("cp855"))
    assert (found["encoding"], found["found_by"], found["detector"]) == ("windows-1252", "fallback", "IBM855") and found["text"] != russian
    found = detect(tmp_path, samples.srt(samples.LINES["polish"]).encode("cp852"))
    assert (found["encoding"], found["found_by"], found["detector"]) == ("windows-1252", "fallback", "IBM852")
    # and bytes the detector has no answer for
    found = detect(tmp_path, b"\x81\x8d\x8f\x90\x9d")
    assert is_found(found, "windows-1252", "fallback", "\x81\x8d\x8f\x90\x9d") and found["detector"] == ""


def test_little_text_is_little_to_judge_by(tmp_path):
    """What happens, not what is right: with a word or two the detector's answer is a guess."""
    assert is_found(detect(tmp_path, b"\xe9"), "windows-1252", "detector", "é")
    assert is_found(detect(tmp_path, b"caf\xe9"), "ISO-8859-2", "detector", "café")  # (the same letter there)
    assert is_found(detect(tmp_path, b"\xef\xbb"), "windows-1252", "detector", "ï»")  # two thirds of a UTF-8 mark
    # UTF-8 with a few bytes of another encoding in it stays UTF-8, the strays replaced
    found = detect(tmp_path, "déjà vu ".encode() + "déjà".encode("cp1252"))
    assert is_found(found, "UTF-8", "detector", f"déjà vu d{FFFD}j{FFFD}", replaced=2)
