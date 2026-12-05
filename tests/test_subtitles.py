"""Subtitle data and the ASS, SRT and WebVTT readers and writers
(src/subtitles) against the Python app.

tests/data/subtitles.json is written by tests/reference/gen_subtitles.py:
files read by the Python app's parsers, changed, and written by its writers.
`vsg-unit subtitles` runs the native code on the same cases.

One thing is not the Python app's: which encoding a file is in. The Python
app tried a list of codecs in turn and took the first that raised no error,
which reads a Shift-JIS or Windows-1251 file as garbage. The native reader
finds the encoding (src/subtitles/detect.h), so a file in an older encoding
is in the data with the Python app's answer for the same text as UTF-8: the
native reader must give that answer from the older bytes."""

import hashlib
import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "subtitles.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]
FILES = [c for c in CASES if c["op"] == "file"]
# What tests/data/subtitles.json holds, from a run: a change to the generator shows here.
OPS = {"file": 429, "srt_to_ass": 65, "vtt_to_ass": 65, "ass_to_srt": 27, "ass_time": 42}
READ = (408, 21)  # files the Python app reads, and refuses
KINDS = {"ass": 282, "ssa": 1, "srt": 117, "vtt": 29}
WRITES = (1300, 39)  # files written from them, and writes the Python app refuses
EDITED, EVENTS = 116, 1976
# How the native reader found each file's encoding (405 files: three of the 408 it refuses on purpose).
HOW_FOUND = {"utf-8": 281, "mark": 20, "detector": 100, "pattern": 4}
DETECTED = {"Shift_JIS": 8, "EUC-JP": 4, "ISO-2022-JP": 4, "gb18030": 8, "Big5": 4, "EUC-KR": 4, "windows-1251": 4, "KOI8-R": 4, "IBM866": 4,
            "ISO-8859-5": 4, "windows-1252": 12, "windows-1250": 8, "ISO-8859-2": 8, "ISO-8859-7": 8, "windows-1254": 4, "windows-1255": 4,
            "windows-1256": 4, "windows-874": 4}
SOURCES: dict[str, list] = {}  # name -> [encoding, how it was found, had a mark, bytes replaced, the detector's answer], filled by the first test


def same(mine, theirs) -> bool:
    """Equal, where a failure is a failure whatever Python's exception was called."""
    if isinstance(theirs, dict) and "fails" in theirs:
        return isinstance(mine, dict) and "fails" in mine
    if isinstance(theirs, dict) and "sha256" in theirs:  # a long file, kept as its digest
        return isinstance(mine, str) and len(mine) == 2 * theirs["size"] and hashlib.sha256(bytes.fromhex(mine)).hexdigest() == theirs["sha256"]
    if isinstance(theirs, dict):
        return isinstance(mine, dict) and mine.keys() == theirs.keys() and all(same(mine[k], theirs[k]) for k in theirs)
    return mine == theirs


def differences(mine, theirs) -> list[str]:
    if not isinstance(theirs, dict) or "fails" in theirs or "sha256" in theirs or not isinstance(mine, dict):
        return [f"ours {str(mine)[:300]} | Python {str(theirs)[:300]}"]
    out = []
    for key in theirs:
        if key not in mine:
            out.append(f"{key}: missing")
        elif not same(mine[key], theirs[key]):
            if isinstance(theirs[key], dict) and "fails" not in theirs[key] and "sha256" not in theirs[key]:
                out += [f"{key}.{line}" for line in differences(mine[key], theirs[key])]
            else:
                a, b = mine[key], theirs[key]
                if isinstance(a, str) and isinstance(b, str) and key[:4] in ("ass:", "srt:"):
                    a, b = bytes.fromhex(a), bytes.fromhex(b)
                    at = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
                    a, b = a[max(0, at - 40):at + 60], b[max(0, at - 40):at + 60]
                elif isinstance(a, list) and isinstance(b, list):
                    at = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
                    a, b = a[at:at + 1], b[at:at + 1]
                out.append(f"{key}: ours {str(a)[:400]} | Python {str(b)[:400]}")
    return out


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "subtitles", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = []
    for c, mine in zip(CASES, results):
        # what the file was in is no part of the Python app's answer: it is checked in test_what_each_file_was_in
        source = mine.pop("source", None) if isinstance(mine, dict) else None
        if c["op"] == "file" and "read" in mine:
            SOURCES[c["name"]] = source
        if "native" in c:  # the native answer differs on purpose, and this is it
            assert mine == c["native"] != c["out"], c
        elif c.get("native_fails") == ["read"]:  # refused natively on purpose where Python reads the file
            assert mine == {"fails": True} and "read" in c["out"], c["name"]
        elif c.get("native_fails"):  # these writes are refused natively on purpose; everything else is Python's
            refused = set(c["native_fails"])
            assert all(mine[key] == {"fails": True} for key in refused), c["name"]
            rest = [key for key in c["out"] if key not in refused]
            assert same({k: mine[k] for k in rest}, {k: c["out"][k] for k in rest}), c["name"]
        elif not same(mine, c["out"]):
            wrong.append(f"{c.get('name', c['op'] + ' ' + repr(bytes.fromhex(c.get('in', '')).decode()))}: " + "; ".join(differences(mine, c["out"])[:3]))
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:15])


def test_what_each_file_was_in():
    """Every file's encoding is found the way its case says: by a byte order
    mark, as UTF-8, as UTF-16 by its zero bytes, or by the detector, and
    nothing in any of them had to be replaced."""
    assert SOURCES, "runs after test_same_as_python"
    wrong = []
    for c in FILES:
        if c["name"] not in SOURCES:
            continue
        encoding, found_by, mark, replaced, _detector = SOURCES[c["name"]]
        want = c["source"]
        if (found_by, mark, replaced) != (want["found_by"], want["mark"], 0) or ("encoding" in want and encoding != want["encoding"]):
            wrong.append(f"{c['name']}: {SOURCES[c['name']]} against {want}")
    assert not wrong, wrong[:10]
    assert Counter(source[1] for source in SOURCES.values()) == HOW_FOUND
    assert Counter(source[0] for source in SOURCES.values() if source[1] == "detector") == DETECTED


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == OPS
    read = [c for c in FILES if "read" in c["out"]]
    assert (len(read), len(FILES) - len(read)) == READ
    assert Counter(c["name"].rsplit(".", 1)[1].lower() for c in FILES) == KINDS
    # the Python app records every file it reads as UTF-8 with a mark; a file that was not UTF-8 is here as its UTF-8 twin
    assert {(c["out"]["read"]["encoding"], c["out"]["read"]["has_bom"]) for c in read} == {("utf-8-sig", True)}
    writes = [v for c in read for k, v in c["out"].items() if k[:4] in ("ass:", "srt:")]
    assert (len(writes), sum(isinstance(v, dict) and "fails" in v for v in writes)) == WRITES
    assert sum("edits" in c for c in FILES) == EDITED
    assert sum(len(c["out"]["read"]["events"]) for c in read) == EVENTS
