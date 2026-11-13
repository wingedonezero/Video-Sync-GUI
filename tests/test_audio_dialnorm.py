"""Removing dialogue normalisation from AC-3 / E-AC-3 (src/audio/dialnorm.h)
against the Python app.

tests/data/audio_dialnorm.json holds crafted frames and what the Python app's
code makes of each (written by tests/reference/gen_audio_dialnorm.py): the
CRCs, where dialnorm sits, and exactly which bytes the edit changes. vsg-unit
runs the native code on the same frames."""

import json
import subprocess

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "audio_dialnorm.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]

AUDIO_FRAME_INVALID = 603


def ours():
    out = subprocess.run([str(VSG_UNIT), "audio", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def same(mine, theirs):
    """Ours against Python's for one result. A refusal is the same text with our
    number; where the Python app stops with an IndexError (the frame ends
    inside its header), ours is a refusal too."""
    if isinstance(mine, dict):
        assert mine["msg"] == AUDIO_FRAME_INVALID
        if theirs == "IndexError":
            return mine["error"].endswith("ends inside its header")
        return theirs == {"error": mine["error"]}
    return mine == theirs


def test_same_as_python():
    results = ours()
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        if case["op"] == "crc16":
            if mine != case["out"]:
                wrong.append(f'crc16({case["frame"]}): ours {mine}, Python {case["out"]}')
            continue
        for name, got in zip(("crc", "positions", "remove"), mine):
            if not same(got, case[name]):
                wrong.append(f'{name} of {case["frame"][:60]}... ({len(case["frame"]) // 2} bytes):\n'
                             f'    ours   {got}\n    Python {case[name]}')
    assert not wrong, f"{len(wrong)} differ:\n" + "\n".join(wrong[:10])


def test_every_rule_has_cases():
    frames = [c for c in CASES if c["op"] == "frame"]
    edits = [c["remove"] for c in frames]
    changed = [e for e in edits if isinstance(e, list) and e[0]]
    assert len(changed) > 500 and sum(1 for e in edits if isinstance(e, list) and not e[0]) > 50
    assert sum(1 for e in edits if e == "IndexError") > 30
    assert sum(1 for e in edits if isinstance(e, dict) and e["error"].startswith("not an AC-3 / E-AC-3 frame")) > 50

    found = [c["positions"] for c in frames if isinstance(c["positions"], list)]
    # both kinds, one level and two (dual mono), and every place the optional fields can push it to
    assert {(p[0], len(p[1])) for p in found} == {(False, 1), (False, 2), (True, 1), (True, 2)}
    assert {tuple(p[1]) for p in found if not p[0]} >= {(52,), (54,), (56,), (52, 60), (52, 67), (52, 68), (52, 75),
                                                         (52, 76), (52, 83)}
    assert {tuple(p[1]) for p in found if p[0]} >= {(45,), (45, 51), (45, 59)}

    # the new CRC2 would be a sync word: the edit sets the crcrsv bit (last bit of the byte before CRC2)
    def sets_crcrsv(case):
        size = len(case["frame"]) // 2
        before = int(case["frame"][2 * (size - 3): 2 * (size - 3) + 2], 16)
        return any(offset == size - 3 and value & 1 and not before & 1 for offset, value in case["remove"][1])

    collided = [c for c in frames if isinstance(c["remove"], list) and c["remove"][0] and sets_crcrsv(c)]
    assert len(collided) >= 4 and {isinstance(c["positions"], list) and c["positions"][0] for c in collided} == {True, False}
    # stored CRCs right and wrong, for both kinds
    assert {(c["crc"][2], c["crc"][3]) for c in frames} >= {(True, True), (False, True), (False, False)}
