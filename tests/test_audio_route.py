"""The rules that send an audio track its way before the merge (src/audio/route.h) against the Python app's audio
step: whether a track may become FLAC and why not, where Source 1's audio starts after its pictures, where the
pictures end in the output, the delay a track is given (exact, and as mkvmerge would have rounded it), whether
mkvmerge reads a cut file as the file it was cut from, a track's name in the log.

tests/data/audio_route.json holds the questions and what the Python code answered (tests/reference/gen_audio_route.py).
"""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "audio_route.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "audio-route", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-2000:]
    mine = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(mine) == len(CASES)
    wrong = [(case, got) for case, got in zip(CASES, mine) if got != case["out"]]
    shown = [f'{ {k: v for k, v in c.items() if k != "out"} }: ours {got!r}, Python {c["out"]!r}' for c, got in wrong[:12]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {"flac_skip", "s1_offset", "video_end", "exact_delay", "mkvmerge_delay", "cut_read", "label"}
    reasons = Counter(c["out"].split(" (")[0].split(" '")[0] if c["out"] else None for c in CASES if c["op"] == "flac_skip")
    said = " | ".join(str(r) for r in reasons)
    for part in ("is not lossless", "ffprobe could not read", "object-based audio", "channels exceed FLAC's limit", "DTS profile", "expected PCM data",
                 "floating-point PCM", "-bit audio is not supported", "unknown-bit audio"):
        assert part in said, part
    assert reasons[None] > 20  # (tracks that may become FLAC)
    reads = [c["out"] for c in CASES if c["op"] == "cut_read"]
    assert reads.count(None) >= 5 and any(r and "as nothing" in r for r in reads) and any(r and '"' in r for r in reads)
    assert any(isinstance(c["out"], dict) for c in CASES if c["op"] == "video_end")
