"""VideoDiff after the frames are read (src/analysis/videodiff.h) and numpy's
random whole numbers (src/base/nprandom.h), against the Python app.

tests/data/videodiff.json is written by tests/reference/gen_videodiff.py:
fingerprints of made-up frames, matching, and the whole analysis with the
frame reading replaced by described fingerprints. vsg-unit runs the native
code on the same inputs. Reading frames from a real video is in
test_videodiff_command.py."""

import json
import struct
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "videodiff.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def of(op: str) -> list[dict]:
    return [c for c in CASES if c["op"] == op]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = [f"{ {k: str(v)[:120] for k, v in c.items() if k != 'out'} }:\n    ours   {str(mine)[:700]}\n    Python {str(c['out'])[:700]}"
             for c, mine in zip(CASES, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:6])


def test_what_differs_from_python_on_purpose():
    """Among reference frames equally near a target frame the native code
    takes the earliest; the Python app takes whichever numpy's sort puts
    first. The reference is the Python app with that sort made stable; as it
    is, on the machine the reference was made on, it gives another answer in
    these cases, every one of them with still pictures or heavy differences."""
    assert Counter(c["python"] for c in of("analyze")) == {"same": 75, "another answer": 8}
    assert Counter(c["python"] for c in of("match")) == {"same": 13, "another answer": 1}
    for c in of("analyze"):
        if c["python"] != "same":
            assert c["videos"]["static"] or c["videos"]["max_flips"] > 5


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == {"np_integers": 162, "dhash": 246, "match": 14, "analyze": 83, "probe_fps": 30}
    # the frame rate: read, or the stand-in of 23.976 for a line it cannot read, a comma after the rate among them
    stand_in = struct.pack(">d", 23.976).hex()
    rates = {c["text"]: c["out"][0] for c in of("probe_fps")}
    assert sum(v == stand_in for v in rates.values()) == 14 and rates["30000/1001,\n"] == stand_in != rates["24000/1001\n"]
    # numpy's numbers: the seed the app uses at length, others, ranges that fit 32 bits and ranges that do not
    drawn = of("np_integers")
    assert sum(len(c["out"]) for c in drawn) == 12960 and {c["seed"] for c in drawn} >= {"42", "0", str(2**64 - 1)}
    assert {c["n"] for c in drawn} >= {"1", "2", str(2**32 - 1), str(2**32), str(2**32 + 1), str(2**63 - 1)}
    assert {c["n"] for c in drawn} >= {str(2**31 + 1), str(3 * 2**30), str(3 * 2**61)}  # where draws are thrown away and redone
    # fingerprints: many different ones, and frames with no brighter neighbour anywhere
    prints = [c["out"] for c in of("dhash")]
    assert len(set(prints)) == 140 and prints.count("0" * 16) == 59
    # the analysis: every error, every confidence, offsets to both sides, different speeds
    analyzed = [c["out"] for c in of("analyze")]
    errors = Counter(o["error"].split(":")[0] for o in analyzed if "error" in o)
    assert errors == {"[VideoDiff] Insufficient frame matches": 8, "[VideoDiff] No frames extracted from reference": 2,
                      "[VideoDiff] No frames extracted from target": 1}
    results = [o["result"] for o in analyzed if "result" in o]
    assert Counter(r[6] for r in results) == {"HIGH": 40, "LOW": 21, "MEDIUM": 11}
    assert (sum(r[0] > 0 for r in results), sum(r[0] < 0 for r in results), sum(r[0] == 0 for r in results)) == (40, 18, 14)
    assert sum(r[9] for r in results) == 8 and sum(r[3] == 0 for r in results) == 1 and max(r[2] for r in results) == 2057
    # exactly as many inliers, and exactly the share of them, as each confidence asks for, and one fewer
    by_count = {(r[2], r[3]): r[6] for r in results}
    assert by_count[100, 100] == "HIGH" and by_count[99, 99] == "MEDIUM" and by_count[50, 50] == "MEDIUM" and by_count[49, 49] == "LOW"
    assert by_count[200, 170] == "HIGH" and by_count[200, 169] == "MEDIUM" and by_count[100, 70] == "MEDIUM" and by_count[100, 69] == "LOW"
    lines = [line for o in analyzed for line in o["log"]]
    for text, times in (("sample rate: native", 81), ("sample rate: 2.0fps", 1), ("sample rate: 0.5fps", 1), ("WARNING: Speed drift", 8),
                        ("threshold ≤0 bits", 2), ("threshold ≤64 bits", 1)):
        assert sum(text in line for line in lines) == times, text
