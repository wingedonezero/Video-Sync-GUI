"""Subtitle data and the ASS, SRT and WebVTT readers and writers
(src/subtitles) against the Python app.

tests/data/subtitles.json is written by tests/reference/gen_subtitles.py:
files read by the Python app's parsers, changed, and written by its writers.
`vsg-unit subtitles` runs the native code on the same cases."""

import hashlib
import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "subtitles.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]
FILES = [c for c in CASES if c["op"] == "file"]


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


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == {"file": 377, "srt_to_ass": 65, "vtt_to_ass": 65, "ass_to_srt": 27, "ass_time": 42}
    read = [c for c in FILES if "read" in c["out"]]
    assert len(read) == 354 and len(FILES) - len(read) == 23
    assert Counter(c["name"].rsplit(".", 1)[1].lower() for c in FILES) == {"ass": 275, "srt": 72, "vtt": 29, "ssa": 1}
    # every codec of the readers' lists is found for some file, the app's two odd outcomes among them:
    # UTF-8 without a mark recorded as "utf-8-sig", and a file in an older encoding read as UTF-16
    assert Counter(c["out"]["read"]["encoding"] for c in read) == {"utf-8-sig": 304, "utf-16-le": 24, "cp1252": 13, "gbk": 4, "shift_jis": 2, "big5": 2,
                                                                           "utf-16-be": 2, "latin1": 2, "utf-16": 1}
    by_name = {c["name"]: c["out"] for c in FILES}
    assert by_name["typical.ass"]["read"]["has_bom"] is True
    assert by_name["shift_jis_0.ass"]["read"]["encoding"] == "utf-16-le" and by_name["shift_jis_0.ass"]["read"]["events"] == []
    assert by_name["shift_jis_1.ass"]["read"]["encoding"] == "shift_jis" and len(by_name["shift_jis_1.ass"]["read"]["events"]) == 4
    # a UTF-16 file with its mark: the mark stays in the text and hides the first section's name
    assert by_name["utf16le_mark.ass"]["read"]["script_info"] == [] and by_name["utf16le_mark.ass"]["read"]["header_lines"][0] == "\ufeff[Script Info]"
    assert len(by_name["utf16le_mark.srt"]["read"]["events"]) == 2 and len(by_name["typical.srt"]["read"]["events"]) == 3
    writes = [v for c in read for k, v in c["out"].items() if k[:4] in ("ass:", "srt:")]
    assert len(writes) == 1216 and sum(isinstance(v, dict) and "fails" in v for v in writes) == 45
    assert sum("edits" in c for c in FILES) == 130
    assert sum(len(c["out"]["read"]["events"]) for c in read) == 1455
