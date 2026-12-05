"""Writes the references for the tool runner, the mkvmerge -J reader and the
extraction code, from the Python app's own functions:

    tests/data/pytext.json     Python's text and number rules (round, strip,
                               splitlines, decoding, shlex.quote, pathlib)
    tests/data/tool_run.json   CommandRunner.run's log lines and return value
    tests/data/mkv_info.json   get_stream_info_with_delays
    tests/data/extract.json    extract_tracks and extract_attachments

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_tools.py

The Python app runs against the stand-in tools of tests/fake_tools.py, in a
temporary folder under build/. Paths in the output are written with <WORK>
and <TOOLS> in place of that folder, so the tests can run the same cases in
a folder of their own. The output is committed; the tests need no Python app.
"""

from __future__ import annotations

import json
import os
import random
import re
import shlex
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(ROOT / "tests"))

sys.path.insert(0, str(ROOT / "tests" / "reference"))

import fake_tools  # noqa: E402
import fixed_here  # noqa: E402

fixed_here.apply()  # (the rules fixed in the native app, before what is run is taken from the module)

from vsg_core.extraction.attachments import extract_attachments  # noqa: E402
from vsg_core.extraction.tracks import extract_tracks, get_stream_info_with_delays  # noqa: E402
from vsg_core.io.runner import CommandRunner  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

DATA = ROOT / "tests" / "data"
BASE = ROOT / "build" / "reference-work"
STAMP = re.compile(r"^\[\d\d:\d\d:\d\d\] ")


def write_cases(name: str, cases: list) -> None:
    lines = ",\n".join(json.dumps(c, ensure_ascii=False) for c in cases)
    (DATA / name).write_text('{"generated_by": "tests/reference/gen_tools.py", "cases": [\n' + lines + "\n]}\n",
                             encoding="utf-8")
    print(f"{len(cases):4d} cases -> tests/data/{name}")


def fresh(name: str) -> Path:
    folder = BASE / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    return folder


class Logged:
    """A CommandRunner whose log lines are kept, without their clock time."""

    def __init__(self, **log_settings) -> None:
        self.lines: list[str] = []
        settings = AppSettings().model_copy(update=log_settings)
        self.runner = CommandRunner(settings, lambda line: self.lines.append(STAMP.sub("", line, count=1)))


def placeholders(value, work: Path, tools: Path):
    """The same value with the two folders written as <WORK> and <TOOLS>."""
    if isinstance(value, str):
        return value.replace(str(tools), "<TOOLS>").replace(str(work), "<WORK>")
    if isinstance(value, list):
        return [placeholders(v, work, tools) for v in value]
    if isinstance(value, dict):
        return {k: placeholders(v, work, tools) for k, v in value.items()}
    return value


# ---------------------------------------------------------------------------
# Python's own text and number rules
# ---------------------------------------------------------------------------
def hexed(text: str) -> str:
    return text.encode("utf-8").hex()


def pytext_cases() -> list[dict]:
    rng = random.Random(7)
    spaces = ["", " ", "\t", "\n", "\r", "\x0b", "\x0c", "\x1c", "\x1d", "\x1e", "\x1f", "\x85", "\xa0", "\u1680",
              "\u2000", "\u200a", "\u2028", "\u2029", "\u202f", "\u205f", "\u3000", "\u200b", "\ufeff", "\x00"]
    words = ["a", "Progress:", "50%", "日本語", "x y", "é", "tab\there", "'", '"', "$HOME", "a'b", "-", "_", "~", "a=b"]
    texts = set(spaces + words)
    for _ in range(400):
        texts.add("".join(rng.choice(spaces + words + ["\r\n", "\n\r"]) for _ in range(rng.randint(1, 7))))
    texts = sorted(texts)

    cases = []
    floats = [0.0, 0.5, 1.5, 2.5, 3.5, -0.5, -1.5, -2.5, 0.49999999999999994, 0.5000000000000001, 1e15 + 0.5,
              -1001.5, 1001.5, 2.675, 119.5, 119.49999, 1e-9, -1e-9, 4503599627370497.5, 123456.5, -123456.5]
    floats += [rng.uniform(-5000, 5000) for _ in range(100)] + [rng.randint(-5000, 5000) + 0.5 for _ in range(100)]
    for x in floats:
        cases.append({"op": "round_half_even", "in": repr(float(x)), "out": round(float(x))})
    for t in texts:
        cases.append({"op": "is_blank", "in": hexed(t), "out": not t.strip()})
        cases.append({"op": "strip", "in": hexed(t), "out": hexed(t.strip())})
        cases.append({"op": "rstrip", "in": hexed(t), "out": hexed(t.rstrip())})
        cases.append({"op": "rstrip_newlines", "in": hexed(t), "out": hexed(t.rstrip("\n"))})
        cases.append({"op": "split", "in": hexed(t), "out": [hexed(p) for p in t.split()]})
        cases.append({"op": "splitlines_keepends", "in": hexed(t), "out": [hexed(p) for p in t.splitlines(keepends=True)]})
        cases.append({"op": "shell_quote", "in": hexed(t), "out": hexed(shlex.quote(t))})
        # what a text-mode pipe does: \r\n and \r to \n
        cases.append({"op": "universal_newlines", "in": hexed(t), "out": hexed(t.replace("\r\n", "\n").replace("\r", "\n"))})

    pieces = [b"a", b"\xc3\xa9", b"\xe2\x82\xac", b"\xf0\x9f\x98\x80", b"\x80", b"\xbf", b"\xc0", b"\xc1", b"\xc2",
              b"\xe0", b"\xe0\x80", b"\xe0\xa0", b"\xed\xa0\x80", b"\xed\x9f\xbf", b"\xef\xbf\xbd", b"\xf0", b"\xf0\x90",
              b"\xf0\x90\x80", b"\xf0\x80\x80\x80", b"\xf4\x8f\xbf\xbf", b"\xf4\x90\x80\x80", b"\xf5", b"\xff", b"\xfe",
              b"\xe2\x82", b"\xe2", b"\n", b"\xc2\x85", b"\xc2\xa0", b"\x00"]
    blobs = list(pieces) + [b"".join(rng.choice(pieces) for _ in range(rng.randint(1, 6))) for _ in range(500)]
    blobs += [bytes(rng.randrange(256) for _ in range(rng.randint(1, 12))) for _ in range(500)]
    for b in blobs:
        cases.append({"op": "decode_utf8_replace", "in": b.hex(), "out": hexed(b.decode("utf-8", errors="replace"))})

    numbers = ["0", "5", "+5", "-5", "007", "1_0", "1__0", "_1", "1_", "", "+", "-", "5%", "abc", "1.0", " 5", "५",
               "9223372036854775807", "-9223372036854775808", "1_000_000", "0x10", "1e3", "--5", "+-5", "5 "]
    for n in numbers:
        try:
            value = int(n)
            # beyond 64 bits the native function answers "not a number" (documented)
            value = value if -(2**63) <= value < 2**63 else None
        except ValueError:
            value = None
        cases.append({"op": "to_int", "in": hexed(n), "out": value})

    for t in ["", "a", "A", "aBc", "ABC", "vIDEO", "audio", "é", "1a", "ÉA", "subtitles", "a b"]:
        if t.isascii():
            cases.append({"op": "capitalize_ascii", "in": hexed(t), "out": hexed(t.capitalize())})
            cases.append({"op": "upper_ascii", "in": hexed(t), "out": hexed(t.upper())})
            cases.append({"op": "lower_ascii", "in": hexed(t), "out": hexed(t.lower())})

    paths = ["", ".", "..", "/", "//", "///", "a", "a/", "a//b", "a/./b", "./a", "a/..", "/a/b/", "//a//b", "///a",
             "a.b", "a.b.c", ".hidden", ".hidden.txt", "name.", "dir.d/file", "dir/.x", "My Movie.2024.mkv",
             "/tmp/x y/film.mkv", "a/b.c/d", "..a", "a..", "/a/./b/../c", "日本語.mkv", "a.tar.gz", "/.", "./."]
    names = ["x", "x.bin", "a/b", "/abs/path", "", ".", "x//y.ttf", "../up", "Source 1_att_1_font.ttf", "a b.c"]
    for p in paths:
        pp = Path(p)
        cases.append({"op": "path_str", "in": hexed(p), "out": hexed(str(pp))})
        cases.append({"op": "path_name", "in": hexed(p), "out": hexed(pp.name)})
        cases.append({"op": "path_stem", "in": hexed(p), "out": hexed(pp.stem)})
        if pp.name:
            cases.append({"op": "path_with_suffix", "in": hexed(p), "arg": hexed(".wav"),
                          "out": hexed(str(pp.with_suffix(".wav")))})
        for n in names:
            cases.append({"op": "path_join", "in": hexed(p), "arg": hexed(n), "out": hexed(str(pp / n))})

    # sum() of floats (Python 3.12 and later: with a running correction). The values and the sum as the hex of their
    # 8 bytes each. Lists where the plain left-to-right sum differs from Python's: large and small values mixed.
    adder = random.Random(71)
    lists = [[], [0.0], [-0.0], [-0.0, -0.0], [1e100, 1.0, -1e100], [1.0, 1e100, 1.0, -1e100], [0.1] * 10, [1e16, 1.0, 1.0],
             [float("inf"), 1.0], [float("inf"), float("-inf")], [1e308, 1e308, -1e308], [5e-324, 5e-324], [1.5, -1.5]]
    for _ in range(250):
        n = adder.randint(1, 60)
        scale = adder.choice([1.0, 1.0, 1e-3, 1e6, 1e15])
        lists.append([adder.choice([adder.uniform(-2000, 2000), adder.gauss(145.3, 0.05), adder.uniform(-1, 1) * 1e12,
                                    adder.uniform(-1, 1) * 1e-9]) * scale for _ in range(n)])
    for values in lists:
        cases.append({"op": "sum", "in": hexed("".join(struct.pack(">d", v).hex() for v in values)),
                      "out": struct.pack(">d", sum(values) if values else 0.0).hex()})

    # repr() of a str (ASCII: what the native function covers)
    for t in ["", "stereo", "5.1(side)", "it's", 'say "hi"', "both ' and \"", "back\\slash", "tab\there", "line\nbreak",
              "cr\rhere", "\x00\x01\x1f\x7f", " spaced ", "2 channels", "'", '"', "\\'", "a'b'c", 'a"b"c']:
        cases.append({"op": "repr_str", "in": hexed(t), "out": hexed(repr(t))})

    # repr() of a float (the number as the hex of its 8 bytes): whole numbers, where the exponent form
    # starts and ends, the shortest digits, the smallest and largest, and what is not a number
    floats = random.Random(97)
    values = [0.0, -0.0, 1.0, -1.0, 10.0, 2.0, 0.5, 0.1, 0.2, 0.30000000000000004, 1e-4, 0.00012345, 9.999e-5, 1e-5, 1.5e-5,
              1e15, 1e16, 9999999999999998.0, 1.2345e16, 123456789012345680.0, 1e22, 1e23, 1.7976931348623157e308, 5e-324,
              2.2250738585072014e-308, 100.0, 12345.678, 0.0075, 0.0125, 3.3, 1e100, 1e-100, 2.5, 1234567.0, 0.001,
              float("inf"), float("-inf"), float("nan"), 4.35, 2.675, 1e21, 1e-7, 123456.7e-10]
    for _ in range(300):
        values.append(floats.choice([floats.uniform(-1e3, 1e3), floats.uniform(-1, 1) * 10 ** floats.randint(-320, 308),
                                     float(floats.randint(-10**17, 10**17)), round(floats.uniform(0, 100), floats.randint(0, 6)),
                                     struct.unpack(">d", floats.randbytes(8))[0]]))
    for v in values:
        cases.append({"op": "repr_float", "in": hexed(struct.pack(">d", v).hex()), "out": hexed(repr(v))})

    # round(x, ndigits) of a float: halves that are not halves in binary (2.675 is a little below), exact
    # halves (0.125, 2.5), values a float cannot hold with that many decimals, large and tiny ones
    rounder = random.Random(131)
    pairs = [(2.675, 2), (2.665, 2), (0.125, 2), (0.375, 2), (2.5, 0), (3.5, 0), (-2.5, 0), (1.00005, 4), (1.00015, 4),
             (0.00005, 4), (0.00015, 4), (-0.00005, 4), (661.7916666666666, 4), (-1001.3958333333334, 4), (1e-9, 4), (0.0, 4),
             (-0.0, 4), (123456789.123456789, 4), (1e22, 4), (1.7976931348623157e308, 4), (5e-324, 4), (0.30000000000000004, 1),
             (9.99995, 4), (9.99994999, 4), (99999.99995, 4), (0.1, 0), (float("inf"), 4), (float("-inf"), 2)]
    for _ in range(300):
        digits = rounder.choice([4, 4, 4, 0, 1, 2, 3, 6])
        value = rounder.choice([rounder.uniform(-2000, 2000), rounder.randint(-10**7, 10**7) / 10**5 + 5 / 10 ** (digits + 1),
                                rounder.uniform(-1, 1) * 10 ** rounder.randint(-12, 12)])
        pairs.append((value, digits))
    for value, digits in pairs:
        cases.append({"op": "round_digits", "in": hexed(struct.pack(">d", value).hex()), "arg": hexed(str(digits)),
                      "out": struct.pack(">d", round(value, digits)).hex()})

    # int / int: one rounding of the exact quotient. The numbers are written
    # in decimal, the float as the hex of its 8 bytes. Halves between two
    # floats (2**53 + 1 over 1, and over powers of two), quotients just above
    # and below them, and numerators past 64 bits (samples times 10**9).
    div = random.Random(53)
    pairs = [(0, 1), (0, -7), (1, 1), (-1, 1), (1, 3), (-1, 3), (2, 3), (1, 10), (10**9, 48000), (-(10**9), 44100),
             (2**53 + 1, 1), (2**53 + 3, 1), (2**54 + 2, 1), (2**54 + 6, 1), (2**53 + 1, 2), (2**53 + 1, 4),
             (2**60 + 2**7, 2**10), (2**60 + 3 * 2**7, 2**10), ((2**53 + 1) * 3, 3), ((2**53 + 1) * 3 + 1, 3),
             ((2**53 + 1) * 3 - 1, 3), ((2**53 + 3) * 48000, 48000), ((2**53 + 3) * 48000 - 1, 48000),
             (2**126, 1), (2**126 + 2**73, 1), (2**126 + 2**73 + 1, 1), (-(2**126), 2**63 - 1), (1, 2**63 - 1),
             (1, -(2**63)), (2**63 - 1, 2**63 - 1), (3, 2**62), (10**27, 7)]
    for _ in range(300):
        samples = div.randint(-(2**63) + 1, 2**63 - 1) >> div.randint(0, 62)
        pairs.append((samples * 10**9, div.choice([8000, 44100, 48000, 96000, 192000, div.randint(1, 10**9)])))
    for _ in range(200):
        pairs.append((div.randint(-(2**126), 2**126) >> div.randint(0, 120),
                      div.choice([1, -1]) * (div.randint(1, 2**63 - 1) >> div.randint(0, 62) or 1)))
    for a, b in pairs:
        cases.append({"op": "int_true_divide", "in": hexed(str(a)), "arg": hexed(str(b)),
                      "out": struct.pack(">d", a / b).hex()})
    return cases


# ---------------------------------------------------------------------------
# CommandRunner.run
# ---------------------------------------------------------------------------
def tool_run_cases() -> list[dict]:
    work = fresh("tool_run")
    progress = b"".join(b"Progress: %d%%\n" % p for p in range(0, 101, 5))
    outputs = {
        "plain": b"line one\nline two\n",
        "empty": b"",
        "no final newline": b"first\nlast without newline",
        "progress": b"mkvmerge v1\n" + progress + b"Multiplexing took 1 second.\n",
        "progress with carriage returns": b"start\r" + progress.replace(b"\n", b"\r") + b"done\n",
        "progress crlf": progress.replace(b"\n", b"\r\n"),
        "odd progress lines": (b"Progress: abc\nProgress: \nProgress:\nProgress: 1_0%\nProgress: +5%\n"
                               b"Progress: 50%%\nProgress: 60 %\nProgress: 7\nProgress: -3%\nProgress: 100%\n"
                               b"Progress: 100%\n Progress: 10%\nprogress: 20%\nProgress: 30% extra\n"),
        "progress going down": b"Progress: 90%\nProgress: 10%\nProgress: 30%\nProgress: 29%\nProgress: 100%\n",
        "other line endings": b"a\x0bb\x0cc\x1cd\x1de\x1ef\xc2\x85g\xe2\x80\xa8h\xe2\x80\xa9i\x1fj\n",
        "bad bytes": b"ok \xff\xfe bad\n\xe2\x82 cut\ntail \xf0\x90\n\xc3",
        "many lines": b"".join(b"line %d\n" % i for i in range(60)),
        "blank tail": b"real line\n\n   \n\t\n",
        "long": b"x" * 70000 + b"\nend\n",
    }
    for name, data in outputs.items():
        (work / (re.sub(r"\W", "_", name) + ".bin")).write_bytes(data)

    def run(label: str, argv: list[str], **log_settings) -> dict:
        logged = Logged(**log_settings)
        result = logged.runner.run(argv, {})
        return {"name": label, "argv": placeholders(argv, work, work), "settings": log_settings,
                "expected": {"ok": result is not None, "output": result,
                             "log": placeholders(logged.lines, work, work)}}

    settings_sets = [
        {"log_compact": True, "log_tail_lines": 0, "log_error_tail": 20, "log_progress_step": 20},
        {"log_compact": False, "log_tail_lines": 0, "log_error_tail": 20, "log_progress_step": 20},
        {"log_compact": True, "log_tail_lines": 3, "log_error_tail": 2, "log_progress_step": 1},
        {"log_compact": True, "log_tail_lines": 100, "log_error_tail": 0, "log_progress_step": 50},
        {"log_compact": True, "log_tail_lines": 1, "log_error_tail": 1, "log_progress_step": 100},
    ]
    cases = []
    for name in outputs:
        path = str(work / (re.sub(r"\W", "_", name) + ".bin"))
        for settings in settings_sets:
            for code in (0, 3):
                cases.append(run(f"{name}, exit {code}, {settings}",
                                 ["/bin/sh", "-c", f'cat "$0"; exit {code}', path], **settings))
    both = str(work / "plain.bin")
    cases.append(run("stdout then stderr then stdout, in order",
                     ["/bin/sh", "-c", 'echo one; echo two >&2; echo three; echo four >&2; cat "$0"', both],
                     log_compact=False))
    cases.append(run("only stderr, failing", ["/bin/sh", "-c", "echo problem >&2; exit 2"]))
    cases.append(run("killed by a signal", ["/bin/sh", "-c", "echo before; kill -TERM $$"]))
    cases.append(run("killed by a signal, not compact", ["/bin/sh", "-c", "echo before; kill -KILL $$"], log_compact=False))
    cases.append(run("arguments that need quoting",
                     ["/bin/echo", "", "a b", "it's", 'say "hi"', "$HOME", "a;b", "日本語", "safe-._/:=+@%,", "~", "*"]))
    return cases


# ---------------------------------------------------------------------------
# get_stream_info_with_delays
# ---------------------------------------------------------------------------
def mkv_info_cases() -> list[dict]:
    work = fresh("mkv_info")
    tools = fake_tools.write(work / "tools")

    def track(tid: int, kind: str, **props) -> dict:
        return {"id": tid, "type": kind, "codec": "codec name", "properties": props}

    stamps = [0, 1, 499_999, 500_000, 500_001, 1_500_000, 2_500_000, 3_500_000, 1_001_825_000, 41_708_333,
              83_416_666, 999_999, 1_000_000, 2_499_999, 2_500_001, 10_500_000, 11_500_000, 7_200_000_500_000]
    texts = {
        "typical": json.dumps({
            "file_name": "/media/film.mkv", "container": {"type": "Matroska", "recognized": True},
            "attachments": [{"id": 1, "file_name": "Font.ttf", "content_type": "font/ttf", "size": 1234}],
            "tracks": [
                track(0, "video", codec_id="V_MPEG4/ISO/AVC", language="jpn", minimum_timestamp=41_708_333,
                      default_track=True),
                track(1, "audio", codec_id="A_AC3", language="jpn", track_name="Stereo", audio_channels=2,
                      audio_sampling_frequency=48000, minimum_timestamp=2_500_000),
                track(2, "audio", codec_id="A_TRUEHD", audio_channels=6, audio_bits_per_sample=24, forced_track=True),
                track(3, "subtitles", codec_id="S_TEXT/ASS", language="eng", minimum_timestamp=5_000_000_000),
                track(4, "buttons", codec_id="B_VOBBTN", minimum_timestamp=9_000_000),
            ]}),
        "no tracks key": json.dumps({"file_name": "x", "container": {"type": "Matroska"}}),
        "empty tracks": json.dumps({"tracks": [], "attachments": []}),
        "track without properties": json.dumps({"tracks": [{"id": 0, "type": "audio"}]}),
        "null properties": json.dumps({"tracks": [{"id": 0, "type": "audio", "properties": None}]}) ,
        "not json": "mkvmerge: this is not JSON\n",
        "empty output": "",
        # Not here: output that is JSON but not an object ("[1, 2]"). The Python
        # app crashes on it (AttributeError); the native reader reports it as
        # unreadable. There is nothing to compare.
    }
    texts["null properties"] = json.dumps({"tracks": [{"id": 0, "type": "audio", "properties": {}}]})
    for kind in ("audio", "video", "subtitles"):
        texts[f"every rounding case, {kind}"] = json.dumps(
            {"tracks": [track(i, kind, codec_id="X", minimum_timestamp=s) for i, s in enumerate(stamps)]})

    cases = []
    for name, text in texts.items():
        for exit_code in (0, 1, 2) if name == "typical" else (0,):
            source = work / "out.json"
            source.write_text(text, encoding="utf-8")
            os.environ["VSG_FAKE_MKVMERGE_JSON"] = str(source)
            os.environ["VSG_FAKE_MKVMERGE_EXIT"] = str(exit_code)
            logged = Logged()
            info = get_stream_info_with_delays("/media/film.mkv", logged.runner, {"mkvmerge": tools["mkvmerge"]})
            expected = None
            if info is not None and isinstance(info, dict):
                expected = {"tracks": [
                    {"id": t["id"], "type": t["type"], "container_delay_ms": t["container_delay_ms"],
                     "codec_id": (t.get("properties") or {}).get("codec_id") or "",
                     "language": (t.get("properties") or {}).get("language", "und"),
                     "track_name": (t.get("properties") or {}).get("track_name", "")}
                    for t in info.get("tracks", [])],
                    "attachments": [{"id": a["id"], "file_name": a["file_name"], "content_type": a["content_type"]}
                                    for a in info.get("attachments", [])]}
            cases.append({"name": f"{name}, mkvmerge exit {exit_code}", "mkvmerge_output": text,
                          "mkvmerge_exit": exit_code, "expected": expected,
                          "log": placeholders(logged.lines, work, work / "tools")})
    return cases


# ---------------------------------------------------------------------------
# extract_tracks and extract_attachments
# ---------------------------------------------------------------------------
def extract_cases() -> list[dict]:
    def track(tid: int, kind: str, codec: str, **props) -> dict:
        return {"id": tid, "type": kind, "properties": {"codec_id": codec, **props}}

    film = {"tracks": [
        track(0, "video", "V_MPEG4/ISO/AVC", language="jpn"),
        track(1, "audio", "A_AC3", language="jpn", track_name="Stereo"),
        track(2, "audio", "A_EAC3", language="eng", track_name="Signs ID 9, Songs"),
        track(3, "audio", "A_TRUEHD"),
        track(4, "subtitles", "S_TEXT/ASS", language="eng", track_name="Full"),
        track(5, "subtitles", "S_HDMV/PGS"),
        track(6, "subtitles", "S_VOBSUB", language="fre"),
    ]}
    every_codec = {"tracks": [track(i, kind, codec) for i, (kind, codec) in enumerate([
        ("video", "V_MPEGH/ISO/HEVC"), ("video", "V_MPEG4/ISO/AVC"), ("video", "V_MPEG2"), ("video", "V_MPEG1"),
        ("video", "V_VP9"), ("video", "V_AV1"), ("video", "V_MS/VFW/FOURCC"), ("video", "v_mpeg4/iso/avc"),
        ("audio", "A_TRUEHD"), ("audio", "A_EAC3"), ("audio", "A_AC3"), ("audio", "A_DTS"), ("audio", "A_AAC"),
        ("audio", "A_FLAC"), ("audio", "A_OPUS"), ("audio", "A_VORBIS"), ("audio", "A_PCM/INT/LIT"),
        ("audio", "A_MPEG/L3"), ("audio", ""), ("subtitles", "S_TEXT/ASS"), ("subtitles", "S_TEXT/SSA"),
        ("subtitles", "S_TEXT/UTF8"), ("subtitles", "S_HDMV/PGS"), ("subtitles", "S_VOBSUB"),
        ("subtitles", "S_TEXT/WEBVTT"), ("buttons", "B_VOBBTN")])]}
    acm = {"tracks": [
        track(0, "video", "V_MPEG2"),
        track(1, "audio", "A_AC3"),
        track(2, "audio", "A_MS/ACM", track_name="Old codec", audio_bits_per_sample=24),
        track(3, "audio", "a_ms/acm", bit_depth=32),
        track(4, "audio", "A_MS/ACM", audio_bits_per_sample=0, bit_depth=64),
        track(5, "audio", "A_MS/ACM"),
    ]}
    fonts = {"tracks": [track(0, "video", "V_MPEG2")], "attachments": [
        {"id": 1, "file_name": "Regular.TTF", "content_type": "application/x-truetype-font", "size": 1},
        {"id": 2, "file_name": "cover.jpg", "content_type": "image/jpeg", "size": 1},
        {"id": 3, "file_name": "odd name.otf", "content_type": "application/octet-stream", "size": 1},
        {"id": 4, "file_name": "data.bin", "content_type": "application/octet-stream", "size": 1},
        {"id": 5, "file_name": "noext", "content_type": "Font/Woff2", "size": 1},
        {"id": 6, "file_name": "type1.pfb", "content_type": "application/postscript", "size": 1},
        {"id": 7, "file_name": "readme.txt", "content_type": "text/plain", "size": 1},
        {"id": 8, "file_name": "x.fon", "content_type": "", "size": 1},
        {"id": 9, "file_name": "日本語.ttc", "content_type": "application/vnd.ms-opentype", "size": 1},
        {"id": 10, "file_name": "weird", "content_type": "x-my-opentype-thing", "size": 1},
    ]}

    scenarios = [
        # name, kind, mkvmerge json, movie file name, role, specific tracks, environment
        ("every track", "tracks", film, "My Movie.2024.mkv", "Source 2", None, {}),
        ("chosen tracks", "tracks", film, "film.mkv", "Source 1", [1, 4, 6], {}),
        ("chosen tracks that are not there", "tracks", film, "film.mkv", "Source 3", [42], {}),
        ("every codec's extension", "tracks", every_codec, "a.b.c.mkv", "Source 1", None, {}),
        ("a role with several spaces", "tracks", film, "film.mkv", "My Own Source", [0, 1], {}),
        ("mkvextract fails, some files missing or empty", "tracks", film, "film.mkv", "Source 2", None,
         {"VSG_FAKE_EXTRACT": "2=missing 5=empty 6=missing 3=missing", "VSG_FAKE_EXTRACT_EXIT": "2"}),
        ("mkvextract fails though every file is there", "tracks", film, "film.mkv", "Source 2", None,
         {"VSG_FAKE_EXTRACT_EXIT": "1"}),
        ("mkvextract fails, everything missing", "tracks", film, "film.mkv", "Source 2", [1],
         {"VSG_FAKE_EXTRACT": "1=missing", "VSG_FAKE_EXTRACT_EXIT": "2"}),
        ("mkvextract succeeds but a file is missing and one is empty", "tracks", film, "film.mkv", "Source 2", None,
         {"VSG_FAKE_EXTRACT": "4=missing 5=empty 3=missing"}),
        ("mkvmerge fails", "tracks", film, "film.mkv", "Source 2", None, {"VSG_FAKE_MKVMERGE_EXIT": "2"}),
        ("ACM audio copied by ffmpeg", "tracks", acm, "old.avi.mkv", "Source 2", None, {}),
        ("ACM audio decoded when the copy is refused", "tracks", acm, "old.mkv", "Source 2", None,
         {"VSG_FAKE_FFMPEG": "copy-fails"}),
        ("ACM audio that ffmpeg cannot handle", "tracks", acm, "old.mkv", "Source 2", None, {"VSG_FAKE_FFMPEG": "fail"}),
        ("ACM audio, only some tracks chosen", "tracks", acm, "old.mkv", "Source 2", [3, 5], {}),
        ("only ACM audio chosen", "tracks", acm, "old.mkv", "Source 2", [2], {"VSG_FAKE_FFMPEG": "copy-fails"}),
        ("font attachments", "attachments", fonts, "film.mkv", "Source 2", None, {}),
        ("font attachments, mkvextract failing", "attachments", fonts, "film.mkv", "Source 1", None,
         {"VSG_FAKE_EXTRACT_EXIT": "2"}),
        ("no font among the attachments", "attachments",
         {"tracks": [], "attachments": [{"id": 1, "file_name": "cover.jpg", "content_type": "image/jpeg", "size": 1}]},
         "film.mkv", "Source 1", None, {}),
        ("no attachments at all", "attachments", film, "film.mkv", "Source 1", None, {}),
        ("attachments when mkvmerge fails", "attachments", fonts, "film.mkv", "Source 1", None,
         {"VSG_FAKE_MKVMERGE_EXIT": "2"}),
    ]

    fake_env = ("VSG_FAKE_MKVMERGE_JSON", "VSG_FAKE_MKVMERGE_EXIT", "VSG_FAKE_EXTRACT", "VSG_FAKE_EXTRACT_EXIT",
                "VSG_FAKE_FFMPEG")
    cases = []
    for n, (name, kind, info, movie, role, chosen, env) in enumerate(scenarios):
        work = fresh(f"extract_{n}")
        tools_dir = work / "tools"
        tools = fake_tools.write(tools_dir)
        out_dir = work / "out"
        out_dir.mkdir()
        (work / "info.json").write_text(json.dumps(info, ensure_ascii=False), encoding="utf-8")
        mkv = str(work / movie)
        for key in fake_env:
            os.environ.pop(key, None)
        os.environ["VSG_FAKE_MKVMERGE_JSON"] = str(work / "info.json")
        os.environ.update(env)

        logged = Logged()
        expected: dict = {}
        try:
            if kind == "tracks":
                expected["tracks"] = extract_tracks(mkv, out_dir, logged.runner, tools, role, chosen)
            else:
                expected["files"] = extract_attachments(mkv, out_dir, logged.runner, tools, role)
        except (RuntimeError, ValueError) as error:
            expected["error"] = str(error)
        expected["log"] = logged.lines
        expected["written"] = {p.name: p.stat().st_size for p in sorted(out_dir.iterdir())}
        cases.append({"name": name, "kind": kind, "mkvmerge_json": info, "movie": movie, "role": role,
                      "tracks": chosen, "env": env, "expected": placeholders(expected, work, tools_dir)})
    return cases


def main() -> None:
    DATA.mkdir(parents=True, exist_ok=True)
    write_cases("pytext.json", pytext_cases())
    write_cases("tool_run.json", tool_run_cases())
    write_cases("mkv_info.json", mkv_info_cases())
    write_cases("extract.json", extract_cases())
    shutil.rmtree(BASE, ignore_errors=True)


if __name__ == "__main__":
    main()
