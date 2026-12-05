"""A track moved by an audio edit list (stepping), a track's JSON form, and
the timestamp diagnostics (src/subtitles/stepping.h, json_form.h,
diagnostics.h) against the Python app.

tests/data/track_extras.json is written by tests/reference/gen_track_extras.py.
`vsg-unit track-extras` runs the native code on the same cases."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT
from test_frame_timing import first_difference, same

DATA = ROOT / "tests" / "data" / "track_extras.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "track-extras", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = []
    for i, (c, mine) in enumerate(zip(CASES, results)):
        if same(mine, c["out"]):
            continue
        if c["op"] == "json" and isinstance(mine, str):  # a text: where the two first differ
            ours, theirs = bytes.fromhex(mine).decode("utf-8"), bytes.fromhex(c["out"]).decode("utf-8")
            at = next((k for k, (x, y) in enumerate(zip(ours, theirs)) if x != y), min(len(ours), len(theirs)))
            wrong.append(f"json {i} {c['kind']} {c['steps_name']}: ours {ours[max(0, at - 60):at + 60]!r} | Python {theirs[max(0, at - 60):at + 60]!r}")
        else:
            wrong.append(f"{c['op']} {i} {c.get('edl_name', '')} {c.get('mode', '')}: " + first_difference(mine, c["out"]))
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:12])


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == {"stepping": 52, "json": 22, "raw_times": 90, "precision": 1, "time_text": 1}
    stepping = [c for c in CASES if c["op"] == "stepping"]
    # lines moved in all, and edit lists that some line spans a boundary of
    assert sum(c["out"]["result"][2] for c in stepping) == 1698 and sum(any("span" in line for line in c["out"]["log"]) for c in stepping) == 44
