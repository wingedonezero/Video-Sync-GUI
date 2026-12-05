"""`vsg sub-info` and `vsg sub-convert`: a subtitle file read and written
through the engine. What reading and writing give is compared with the
Python app in test_subtitles.py; here the same reference files go through
the commands, by file name, and the failures get their message numbers."""

import hashlib
import json

import pytest

from helpers import ROOT, vsg

CASES = {c["name"]: c for c in json.loads((ROOT / "tests" / "data" / "subtitles.json").read_text(encoding="utf-8"))["cases"] if c["op"] == "file"}
FILE_UNREADABLE, FORMAT_UNSUPPORTED, UNREADABLE, VALUE_INVALID, WRITE_FAILED, ENCODING_GUESSED, BYTES_REPLACED = 120, 800, 801, 802, 803, 804, 805  # src/base/msg.h


def source(tmp_path, name: str):
    path = tmp_path / name
    path.write_bytes(bytes.fromhex(CASES[name]["bytes"]))
    return path


def is_expected(written: bytes, expected) -> bool:
    if isinstance(expected, str):
        return written.hex() == expected
    return len(written) == expected["size"] and hashlib.sha256(written).hexdigest() == expected["sha256"]


def test_what_a_file_holds(config, tmp_path):
    run = vsg(config, "sub-info", str(source(tmp_path, "typical.ass")))
    assert run.code == 0 and run.status == "ok"
    found = run.one("subtitles")
    assert (found["format"], found["encoding"], found["encoding_found"], found["has_mark"], found["replaced"]) == ("ass", "UTF-8", "utf-8", False, 0)
    assert found["detector"] == "" and not run.log(ENCODING_GUESSED) and not run.log(BYTES_REPLACED)
    assert (found["dialogue_lines"], found["comment_lines"]) == (3, 1) and found["written"] is None
    assert found["sections"] == ["[Script Info]", "[Aegisub Project Garbage]", "[V4+ Styles]", "[Events]", "[Fonts]", "[Graphics]",
                                 "[Aegisub Extradata]", "[My Own Section]"]
    assert found["styles"] == ["Default", "Sign"] and found["style_counts"] == [["Default", 2], ["Sign", 1]]
    assert (found["first_ms"], found["last_ms"]) == (1000.0, 3725670.0) and found["warnings"] == []
    # an SRT file, and what looks wrong in one
    run = vsg(config, "sub-info", str(source(tmp_path, "block_28.srt")))
    found = run.one("subtitles")
    assert found["format"] == "srt" and found["styles"] == ["Default"] and found["sections"] == []
    assert found["warnings"] == ["Event 0: end (1000.0) <= start (2000.0)"]


@pytest.mark.parametrize("name", ["typical.ass", "typical.ssa", "typical.srt", "typical.vtt", "french_cp1252_0.ass", "japanese_cp932_1.srt", "russian_koi8_r_0.ass",
                                  "japanese_utf16le_mark.ass", "german_utf16be_no_mark.srt", "typical_utf32be_mark.ass",
                                  "sections_twice.ass", "times.ass", "numbers_kept.srt"])
def test_written_as_the_python_app_writes(config, tmp_path, name):
    """sub-convert is the Python app's save(): the name's ending decides the
    format, and without a rounding it is "floor" for SRT too. Whatever the
    file was in, what is written is UTF-8."""
    path, expected = source(tmp_path, name), CASES[name]["out"]
    for ending, mode, key in ((".ass", None, "ass:floor"), (".SSA", "round", "ass:round"), (".ass", "ceil", "ass:ceil"),
                              (".srt", None, "srt:floor"), (".Srt", "round", "srt:round"), (".srt", "ceil", "srt:ceil")):
        if key not in expected:
            continue
        out = tmp_path / f"out{ending}"
        run = vsg(config, *(("--rounding", mode) if mode else ()), "sub-convert", str(path), str(out))
        assert run.status == "ok", (key, run.events[-2:])
        written = run.one("subtitles")["written"]
        assert written == {"path": str(out), "bytes": out.stat().st_size, "rounding": mode or "floor"}
        assert is_expected(out.read_bytes(), expected[key]), key


def test_what_cannot_be_read_or_written(config, tmp_path):
    def failed(code, *args):
        run = vsg(config, *args)
        assert run.code == 1 and run.status == "failed" and not run.of("subtitles")
        (error,) = run.log(code)
        return error["text"]

    good = source(tmp_path, "typical.ass")
    assert failed(FILE_UNREADABLE, "sub-info", str(tmp_path / "none.ass"))
    (tmp_path / "notes.txt").write_text("x")
    assert failed(FORMAT_UNSUPPORTED, "sub-info", str(tmp_path / "notes.txt")) == "Unsupported subtitle format: .txt"
    (tmp_path / "noending").write_text("x")
    assert failed(FORMAT_UNSUPPORTED, "sub-info", str(tmp_path / "noending")) == "Unsupported subtitle format: "
    assert failed(FORMAT_UNSUPPORTED, "sub-convert", str(good), str(tmp_path / "out.vtt")) == "Unsupported output format: .vtt"
    assert "'abc' is not a number" in failed(VALUE_INVALID, "sub-info", str(source(tmp_path, "styles_bad_0.ass")))
    assert "is not a whole number" in failed(VALUE_INVALID, "sub-info", str(source(tmp_path, "events_bad_0.ass")))
    assert "is not a subtitle number" in failed(VALUE_INVALID, "sub-info", str(source(tmp_path, "block_superscript.srt")))
    # a style's size of "inf" can be read and cannot be written
    infinite = source(tmp_path, "styles_14.ass")
    assert vsg(config, "sub-info", str(infinite)).status == "ok"
    assert failed(WRITE_FAILED, "sub-convert", str(infinite), str(tmp_path / "out.ass"))
    assert not (tmp_path / "out.ass").exists()
    assert "cannot write" in failed(WRITE_FAILED, "sub-convert", str(good), str(tmp_path / "no" / "such" / "folder.ass"))


def test_the_encoding_is_reported(config, tmp_path):
    """Found for certain (a mark, valid UTF-8, UTF-16's zero bytes): said in
    the result. Judged from the text: said in the log too. Not found, or
    bytes that were no text: a warning."""
    def read(name, raw=None):
        path = source(tmp_path, name) if raw is None else tmp_path / name
        if raw is not None:
            path.write_bytes(raw)
        run = vsg(config, "sub-info", str(path))
        assert run.status == "ok"
        found = run.one("subtitles")
        return run, (found["encoding"], found["encoding_found"], found["detector"], found["has_mark"], found["replaced"])

    run, found = read("typical_mark.ass")
    assert found == ("UTF-8", "mark", "", True, 0) and not run.log(ENCODING_GUESSED)
    run, found = read("japanese_utf16le_mark.srt")
    assert found == ("UTF-16LE", "mark", "", True, 0) and not run.log(ENCODING_GUESSED)
    run, found = read("german_utf16le_no_mark.ass")
    assert found == ("UTF-16LE", "pattern", "", False, 0) and not run.log(ENCODING_GUESSED)

    run, found = read("japanese_cp932_0.ass")
    assert found == ("Shift_JIS", "detector", "SHIFT_JIS", False, 0)
    (said,) = run.log(ENCODING_GUESSED)
    assert said["level"] == "info" and "Shift_JIS" in said["text"]

    text = "1\n00:00:01,000 --> 00:00:02,000\nПривет, как дела? Всё хорошо, спасибо большое.\n\n" * 3
    run, found = read("cp855.srt", text.encode("cp855"))
    assert found == ("windows-1252", "fallback", "IBM855", False, 0)
    (said,) = run.log(ENCODING_GUESSED)
    assert said["level"] == "warning" and "IBM855" in said["text"]

    run, found = read("bad.srt", b"\xef\xbb\xbf1\n00:00:01,000 --> 00:00:02,000\ncaf\xe9\n")
    assert found == ("UTF-8", "mark", "", True, 1) and not run.log(ENCODING_GUESSED)
    (said,) = run.log(BYTES_REPLACED)
    assert said["level"] == "warning"


def test_usage(config, tmp_path):
    good = source(tmp_path, "typical.ass")
    for args in (("sub-info",), ("sub-info", "a", "b"), ("sub-convert", str(good)), ("--rounding", "nearest", "sub-convert", str(good), "x.ass"),
                 ("--rounding",)):
        assert vsg(config, *args).code == 2, args
