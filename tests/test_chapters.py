"""The chapter rules (src/mux/chapters.h) against the Python app's chapter code: a written time as nanoseconds and
back, ffprobe's answers read as keyframes and as a file's length, and a chapter file moved, snapped, tidied up and
renamed. tests/data/chapters.json holds the questions, the files and what the Python code made of them
(tests/reference/gen_chapters.py).

For every file the native rules must write the same file, byte for byte, and log the same lines. Where the Python
code gives up (a time that is no time), the native rules must give up too; what each says of it is its own.
"""

import json
import subprocess

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "chapters.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
ASK, CASES = LOADED["ask"], LOADED["cases"]


def ours() -> list:
    out = subprocess.run([str(VSG_UNIT), "chapters", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-2000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def reasons_out(lines: list[str]) -> list[str]:
    """An answer of ffprobe that is no JSON: both say that it could not be read; why is each one's own words."""
    return [line.split(" JSON: ")[0] if line.startswith("[WARN] Could not parse ffprobe ") else line for line in lines]


def test_same_as_python():
    mine = ours()
    assert len(mine) == len(ASK) + len(CASES)
    wrong = []
    for question, got in zip(ASK, mine):
        want = question["out"] if question["op"] in ("parse", "format") else {"out": question["out"], "log": question["log"]}
        if question["op"] in ("keyframes", "duration") and any("Could not parse" in line for line in question["log"]):
            # (an answer that is no answer: both give nothing and say so; the reason is each one's own words)
            want, got = (want["out"], len(want["log"])), (got["out"], len(got["log"]))
        if got != want:
            wrong.append((question, got))
    for case, got in zip(CASES, mine[len(ASK):]):
        if case["out"] is None:
            # (given up on: the Python code logs its exception, the native rules give an error)
            if got["out"] is not None or "error" not in got:
                wrong.append((case["name"], got))
            continue
        # (the last line of the Python code, "Chapters XML written to: ...", is the step's: it writes the file)
        if (got["out"], reasons_out(got["log"]), got["pinned_from"]) != (case["out"], reasons_out(case["log"][:-1]), case["pinned_from"]):
            wrong.append((case["name"], {k: got[k] for k in ("log", "pinned_from")}, case["log"][:-1]))
    assert not wrong, f"{len(wrong)} of {len(mine)} differ:\n" + "\n".join(str(w)[:1500] for w in wrong[:6])


def test_every_rule_has_cases():
    said = [line for case in CASES for line in case["log"]]
    for part in ("- Kept '", "- Snapped '", "- Skipped '", "Snap skipped: could not load keyframes", "- Removed duplicate chapter", "(to create seamless chapters)",
                 "(clamped to file duration)", "(start + 1s heuristic; file duration unavailable)", "Pinning first-in-order chapter", "Donor offset: shifting",
                 "Shifting all timestamps by +250ms", "- Renamed chapter 1 (language: eng, IETF: en)", "(language: jpn, IETF: ja)", "(language: und, IETF: und)",
                 "[WARN] ffprobe for keyframes produced no output.", "Chapters XML written to: "):
        assert any(part in line for line in said), part
    assert sum(1 for case in CASES if case["pinned_from"]) >= 4 and sum(1 for case in CASES if case["out"] is None) == 1
    assert {q["op"] for q in ASK} == {"parse", "format", "keyframes", "duration"}
    assert any(q["out"] is None for q in ASK if q["op"] == "parse") and any(q["out"] and q["out"]["unit_ns"] is None for q in ASK if q["op"] == "keyframes")
