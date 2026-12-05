"""Writes tests/data/chapters.json: what the Python app's chapter code makes of a chapter file (vsg_core/chapters/
process.py, keyframes.py), for src/mux/chapters.h.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_chapters.py

Three kinds of question, each asked of the Python code itself:

  times      a written time as nanoseconds and back, and the two forms the log has (_parse_ns, _fmt_ns,
             _fmt_ns_for_log, _fmt_delta_for_log)
  keyframes  ffprobe's answers read as keyframe times and as a file's length (probe_keyframes_ns, probe_duration_ns)
  process    a chapter file through process_chapters: moved by another source's offset and by the global shift, the
             first chapter put back at 0, snapped to keyframes, tidied up, renamed; the file it writes, every line
             it logs, and whether the first chapter was put back

The tools are stood in for (the file mkvextract would print, the answers ffprobe would give): the code under them is
the app's own.
"""

from __future__ import annotations

import json
import random
import sys
import tempfile
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.chapters import process as chapters  # noqa: E402
from vsg_core.chapters.keyframes import probe_duration_ns, probe_keyframes_ns  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "chapters"


class Tools:
    """In the tool runner's place: the answers written for a case, and the lines logged."""

    def __init__(self, xml: str | None = None, keyframes: str | None = None, duration: str | None = None) -> None:
        self.xml, self.keyframes, self.duration, self.lines = xml, keyframes, duration, []

    def run(self, cmd, tool_paths):
        if cmd[0] == "mkvextract":
            return self.xml
        return self.keyframes if any("packet=pts" in part for part in cmd) else self.duration

    def _log_message(self, message: str) -> None:
        self.lines.append(message)


def atom(start: str | None, end: str | None = None, name: str | None = "A chapter", language: str | None = "eng", ietf: str | None = "en",
         more: str = "") -> str:
    out = "    <ChapterAtom>\n      <ChapterUID>1234</ChapterUID>\n"
    if start is not None:
        out += f"      <ChapterTimeStart>{start}</ChapterTimeStart>\n"
    if end is not None:
        out += f"      <ChapterTimeEnd>{end}</ChapterTimeEnd>\n"
    out += "      <ChapterFlagHidden>0</ChapterFlagHidden>\n      <ChapterFlagEnabled>1</ChapterFlagEnabled>\n"
    if name is not None:
        out += f"      <ChapterDisplay>\n        <ChapterString>{name}</ChapterString>\n"
        if language is not None:
            out += f"        <ChapterLanguage>{language}</ChapterLanguage>\n"
        if ietf is not None:
            out += f"        <ChapLanguageIETF>{ietf}</ChapLanguageIETF>\n"
        out += "      </ChapterDisplay>\n"
    return out + more + "    </ChapterAtom>\n"


def document(*atoms: str, comment: bool = True, mark: bool = False) -> str:
    return (("﻿" if mark else "") + '<?xml version="1.0"?>\n' + ('<!-- <!DOCTYPE Chapters SYSTEM "matroskachapters.dtd"> -->\n' if comment else "")
            + "<Chapters>\n  <EditionEntry>\n    <EditionFlagHidden>0</EditionFlagHidden>\n    <EditionUID>99</EditionUID>\n" + "".join(atoms)
            + "  </EditionEntry>\n</Chapters>\n")


def packets(times_ms: list[int], every: int = 1, base: str = "1/1000") -> str:
    """ffprobe's packets: a picture every 40 ms, the listed ones keyframes."""
    out = [{"pts": t, "flags": "K__"} for t in times_ms] + [{"pts": t + 20, "flags": "___"} for t in times_ms[::every]] + [{"flags": "K__"}]
    return json.dumps({"packets": out, "streams": [{"time_base": base}]})


PLAIN = document(atom("00:00:00.000000000", name="Opening"), atom("00:00:10.010000000", name="Part A"), atom("00:00:25.000000000", name="Part B"))
FILES = {
    "plain": PLAIN,
    "with ends": document(atom("00:00:00.000000000", "00:00:10.010000000", "One"), atom("00:00:10.010000000", "00:00:30.000000000", "Two")),
    "ends that do not meet": document(atom("00:00:00.000000000", "00:00:05.000000000", "One"), atom("00:00:10.010000000", "00:01:40.000000000", "Two")),
    "out of order, with doubles": document(atom("00:00:25.000000000", name="Third"), atom("00:00:00.000000000", name="First"),
                                           atom("00:00:10.010000000", name="Second"), atom("00:00:10.010000000", name="Second again"),
                                           atom("00:00:00.000000000", name="First again")),
    "short fractions": document(atom("00:00:00", name="None"), atom("0:1:2.5", name="Half"), atom("00:02:03.123456789123", name="Long")),
    "no name, no language": document(atom("00:00:00.000000000", name=None), atom("00:00:05.000000000", name="Only a name", language=None, ietf=None),
                                     atom("00:00:09.000000000", name="jpn", language="jpn", ietf=None), atom("00:00:12.000000000", name="xx", language=" fra ", ietf=None),
                                     atom("00:00:15.000000000", name="", language="zzz", ietf=" de-CH ")),
    "two names": document(atom("00:00:00.000000000", name="English", more="      <ChapterDisplay>\n        <ChapterString>Deutsch</ChapterString>\n"
                                                                           "        <ChapterLanguage>ger</ChapterLanguage>\n      </ChapterDisplay>\n"),
                          atom("00:00:20.000000000", name="Second")),
    "an atom without a start": document(atom(None, name="Lost"), atom("00:00:03.000000000", name="Found")),
    "chapters inside a chapter": document(atom("00:00:00.000000000", name="Outer", more="  " + atom("00:00:04.000000000", name="Inner").replace("\n", "\n  ")
                                               .rstrip(" ")), atom("00:00:08.000000000", name="After")),
    "not at zero": document(atom("00:00:01.500000000", name="Late start"), atom("00:00:10.010000000", name="Two")),
    "text to be escaped": document(atom("00:00:00.000000000", name="Tom &amp; Jerry &lt;3 &gt; \"quoted\" 'single'"), atom("00:00:07.000000000", name="日本語 ünï")),
    "with a mark, without the comment": document(atom("00:00:00.000000000", name="One"), atom("00:00:10.000000000", name="Two"), comment=False, mark=True),
    "one chapter": document(atom("00:00:03.000000000", "00:00:04.000000000", "Alone")),
    "one chapter ending late": document(atom("00:00:03.000000000", "00:05:00.000000000", "Alone")),
    "no chapter": document(),
    "a time that is none": document(atom("soon", name="Bad")),
}
KEYS = {"every half second": packets(list(range(0, 40000, 500))), "sparse": packets([0, 4000, 10000, 10040, 24960, 30000]),
        "none": json.dumps({"packets": [{"pts": 20, "flags": "___"}], "streams": [{"time_base": "1/1000"}]}),
        "a unit that is no whole number": packets([0, 417, 834, 10010, 25025], base="1001/24000"),
        "ninety thousandths": packets([0, 900900, 2250000, 2252250], base="1/90000"), "no answer": None, "not JSON": "{", "no stream": json.dumps({"packets": []})}
LENGTHS = {"forty seconds": json.dumps({"format": {"duration": "40.000000"}}), "shorter than the last chapter": json.dumps({"format": {"duration": "12.345678"}}),
           "none given": json.dumps({"format": {}}), "no answer": None, "not JSON": "nope", "a number": json.dumps({"format": {"duration": 40.5}}),
           "exactly a half": json.dumps({"format": {"duration": "0.0000000005"}})}


def run_case(name: str, file: str, **how) -> dict:
    settings = SimpleNamespace(snap_chapters=how.get("snap", False), snap_mode=how.get("snap_mode", "previous"),
                               snap_threshold_ms=how.get("threshold", 250), snap_starts_only=how.get("starts_only", True),
                               rename_chapters=how.get("rename", False))
    keys, length = how.get("keys", "every half second"), how.get("length", "forty seconds")
    tools = Tools(FILES[file], KEYS[keys], LENGTHS[length])
    telemetry: dict = {}
    WORK.mkdir(parents=True, exist_ok=True)
    out = chapters.process_chapters("film.mkv", WORK, tools, {}, settings, how.get("shift", 0), keyframe_ref_mkv="source1.mkv",
                                    donor_offset_ns=how.get("donor", 0), pin_first_to_zero=how.get("pin", False), pin_telemetry=telemetry)
    return {"name": name, "file": file, "keys": keys, "length": length, "how": how,
            "out": Path(out).read_bytes().decode("utf-8") if out else None, "pinned_from": telemetry.get("from_ns") if telemetry.get("fired") else None,
            "log": [line.replace(str(WORK), "{WORK}") for line in tools.lines]}


def main() -> None:
    rng = random.Random(20261204)
    times = ["00:00:00.000000000", "00:00:10.010000000", "01:02:03.123456789", "99:59:59.999999999", "0:0:0", "1:2:3.4", "00:00:01.1234567891234", " 00:00:02.5 ",
             "00:00:03.5.7", "00:01:02", "00:00:-1.5", "soon", "1:2", "1:2:3:4", "", "00:00:1_0.5", "00:00:+5.25", "aa:00:00.0", "00:00:00.x"]
    ask = []
    for text in times:
        try:
            ask.append({"op": "parse", "text": text, "out": chapters._parse_ns(text)})
        except Exception:  # noqa: BLE001
            ask.append({"op": "parse", "text": text, "out": None})
    values = [0, 1, 999, 1000, 999_999, 1_000_000, 1_500_000, 41_708_333, 10_010_000_000, 3_723_123_456_789, -1, -999, -1000, -41_708_333, -5_000_000_000,
              359_999_999_999_999] + [rng.randrange(-10**13, 10**13) for _ in range(60)]
    for ns in values:
        ask.append({"op": "format", "ns": ns, "out": [chapters._fmt_ns(ns), chapters._fmt_ns_for_log(ns), chapters._fmt_delta_for_log(ns)]})
    for name, answer in KEYS.items():
        tools = Tools()
        tools.run = lambda cmd, paths, answer=answer: answer
        found = probe_keyframes_ns("film.mkv", tools, {})
        ask.append({"op": "keyframes", "name": name, "answer": answer, "out": None if found is None else {"times_ns": found.times_ns, "unit_ns": found.unit_ns},
                    "log": tools.lines})
    for name, answer in LENGTHS.items():
        tools = Tools()
        tools.run = lambda cmd, paths, answer=answer: answer
        ask.append({"op": "duration", "name": name, "answer": answer, "out": probe_duration_ns("film.mkv", tools, {}), "log": tools.lines})

    cases = [run_case(f"{file}: as it is", file) for file in FILES]
    cases += [run_case(f"{file}: renamed", file, rename=True) for file in FILES if file != "a time that is none"]
    for file in ("plain", "with ends", "out of order, with doubles", "chapters inside a chapter", "not at zero"):
        whole = file in ("plain", "out of order, with doubles")  # (every combination for two of the files, a few for the rest)
        for keys in ("every half second", "sparse", "a unit that is no whole number", "ninety thousandths", "none", "no answer", "not JSON") if whole else ("sparse",):
            for mode in ("previous", "nearest"):
                for starts_only in (True, False):
                    cases.append(run_case(f"{file}: snapped ({keys}, {mode}, starts only {starts_only})", file, snap=True, keys=keys, snap_mode=mode,
                                          starts_only=starts_only))
        for threshold in (0, 5, 10, 500, 100000):
            cases.append(run_case(f"{file}: snapped within {threshold} ms", file, snap=True, keys="sparse", snap_mode="nearest", threshold=threshold, starts_only=False))
        for shift in (250, 1, 3_600_000):
            cases.append(run_case(f"{file}: moved by {shift} ms", file, shift=shift))
            cases.append(run_case(f"{file}: snapped, then moved by {shift} ms, renamed", file, snap=True, shift=shift, rename=True))
        for donor in (-250_000_000, 291_666_667, 41_708_333, -41_708_333, 1, -1, -20_000_000_000, 999) if whole else (-250_000_000, 291_666_667):
            for pin in (False, True):
                cases.append(run_case(f"{file}: another source's, {donor} ns apart, first kept at 0: {pin}", file, donor=donor, pin=pin))
                cases.append(run_case(f"{file}: another source's, {donor} ns apart, snapped, moved, first kept at 0: {pin}", file, donor=donor, pin=pin, snap=True,
                                      snap_mode="nearest", shift=250))
        for length in LENGTHS:
            cases.append(run_case(f"{file}: the file's length {length}", file, length=length))
    target = ROOT / "tests" / "data" / "chapters.json"
    target.write_text(json.dumps({"files": FILES, "keys": KEYS, "lengths": LENGTHS, "ask": ask, "cases": cases}, ensure_ascii=False, separators=(",", ":")) + "\n",
                      encoding="utf-8")
    failed = sum(1 for c in cases if c["out"] is None)
    print(f"{len(ask)} questions, {len(cases)} files processed ({failed} without a result) -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
