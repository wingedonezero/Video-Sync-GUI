"""What a video is (frame rate, interlaced, soft telecine, DVD) and how two
videos compare (src/media/video_properties.h) against the Python app.

tests/data/video_properties.json is written by
tests/reference/gen_video_properties.py: the Python app's detection, with
ffprobe and mediainfo replaced by stand-ins that print what each case says.
`vsg-unit video-props` gives the native code the same printed text."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "video_properties.json"
FILE = json.loads(DATA.read_text(encoding="utf-8"))
CASES = FILE["cases"]
# What the file holds, from a run: a change to the generator shows here.
OPS = {"props": 663, "fps": 81, "compare": 1632}
KINDS = {"progressive/high": 330, "progressive/None": 87, "interlaced/low": 29, "interlaced/high": 38, "soft_telecine/high": 61, "soft_telecine/medium": 16, "progressive/medium": 40, "unknown/low": 15, "interlaced/medium": 38, "soft_telecine/low": 9}
SOURCES = {"ffprobe": 189, "ffprobe+mediainfo": 450, "fallback": 24}
STRATEGIES = {"frame-based": 560, "cross-fps": 329, "timestamp-based": 671, "scale": 72}
WITH_A_CLOCK = 279  # videos that may be given the exact constant-rate grid


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "video-props", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    commands, *results = [json.loads(line) for line in out.stdout.split("\n") if line]
    # the command lines the two programs are run with
    assert commands == FILE["commands"]
    assert len(results) == len(CASES)
    wrong = []
    for c, mine in zip(CASES, results):
        if mine != c["out"]:
            key = next(k for k in c["out"] if mine.get(k) != c["out"][k])
            a, b = mine.get(key), c["out"][key]
            if isinstance(b, dict):
                inner = next(k for k in b if a.get(k) != b[k])
                key, a, b = f"{key}.{inner}", a.get(inner), b[inner]
            elif isinstance(b, list) and isinstance(a, list):
                at = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
                key, a, b = f"{key}[{at}]", a[at:at + 1], b[at:at + 1]
            wrong.append(f"{c['op']} {c.get('label', c.get('name', c.get('source')))}: {key}: ours {str(a)[:200]} | Python {str(b)[:200]}")
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:15])


def test_every_rule_has_cases():
    props = [c for c in CASES if c["op"] == "props"]
    assert Counter(c["op"] for c in CASES) == OPS
    assert Counter(f"{c['out']['props']['content_type']}/{c['out']['props']['detection_confidence']}" for c in props) == KINDS
    assert Counter(c["out"]["props"]["detection_source"] for c in props) == SOURCES
    assert Counter(c["out"]["result"][0] for c in CASES if c["op"] == "compare") == STRATEGIES
    assert sum(c["out"]["clock"] is not None for c in props) == WITH_A_CLOCK
