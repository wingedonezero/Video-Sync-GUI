"""The Ogg Opus reader and writer (src/audio/ogg_opus.h) against the Python
app.

tests/data/audio_ogg_opus.json holds crafted Ogg files and what the Python
app's code makes of each (written by tests/reference/gen_audio_ogg_opus.py):
the stream read from a file (headers, packets, granules), the file written
for a choice of its packets with a pre-skip and an end granule, the samples
in an Opus packet, the page checksum. vsg-unit runs the native code on the
same bytes."""

import json
import re
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT, vsg

DATA = ROOT / "tests" / "data" / "audio_ogg_opus.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
CASES = LOADED["cases"]
OUTS = LOADED["outs"]

AUDIO_OGG_INVALID = 604

# Where the Python app stops with an exception that is not its own error, the
# native code reports one of these.
INSTEAD = {
    ("read", "struct.error"): r"Ogg page cut short at byte \d+",
    ("read", "IndexError"): r"Ogg page cut short at byte \d+",
    ("write", "struct.error"): r"OpusHead of \d+ bytes has no pre-skip",
    ("write", "IndexError"): r"an Opus packet (is empty|ends before its frame count)",
    ("write", "ValueError"): r"a packet of \d+ bytes does not fit one Ogg page",
    ("packet_samples", "IndexError"): r"an Opus packet (is empty|ends before its frame count)",
}


def expected(case):
    return OUTS[case["out"]] if case["op"] in ("read", "write") else case["out"]


def ours():
    out = subprocess.run([str(VSG_UNIT), "audio", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_python():
    results = ours()
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        theirs = expected(case)
        if isinstance(mine, dict):
            assert mine["msg"] == AUDIO_OGG_INVALID, case
            if isinstance(theirs, str) and (case["op"], theirs) in INSTEAD:
                same = re.fullmatch(INSTEAD[(case["op"], theirs)], mine["error"]) is not None
            else:
                same = theirs == {"error": mine["error"]}
        else:
            same = mine == theirs
        if not same:
            what = {k: v for k, v in case.items() if k != "out"}
            wrong.append(f"{what}:\n    ours   {str(mine)[:300]}\n    Python {str(theirs)[:300]}")
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:10])


def test_every_rule_has_cases():
    kinds = Counter()
    for case in CASES:
        out = expected(case)
        kind = "ok"
        if isinstance(out, dict):
            kind = re.sub(r"-?\d+", "N", out["error"])
        elif isinstance(out, str) and out in ("struct.error", "IndexError", "ValueError"):
            kind = out
        kinds[(case["op"], kind)] += 1
    for wanted in (("read", "ok"), ("read", "no Ogg page at byte N"), ("read", "more than one logical stream (chained Ogg)"),
                   ("read", "stream ends inside a packet"), ("read", "not an Ogg Opus stream"),
                   # a damaged or cut-off file is refused (fixed against the Python app: the plan, "Fixed here")
                   ("read", "Ogg file ends inside the page at byte N"), ("read", "Ogg page at byte N has a wrong checksum"),
                   ("read", "Ogg page N comes where page N should (a page is missing or out of order)"),
                   ("read", "Ogg page at byte N does not go on where the page before it stopped"),
                   ("read", "OpusTags header missing"), ("read", "struct.error"), ("read", "IndexError"),
                   ("write", "ok"), ("write", "pre-skip N does not fit in N bits"), ("write", "struct.error"),
                   ("write", "IndexError"), ("write", "ValueError"), ("packet_samples", "ok"),
                   ("packet_samples", "IndexError"), ("ogg_crc", "ok")):
        assert kinds[wanted] >= 3, wanted

    reads = [expected(c) for c in CASES if c["op"] == "read" and isinstance(expected(c), list)]
    # packets sharing a page (granule -1), packets longer than one segment, a head too short for a pre-skip
    # (counts of whole files: a file cut off inside a page is refused since the reader checks its pages)
    shared, long_ones, no_skip = (sum(1 for r in reads if -1 in r[4]), sum(1 for r in reads if any(len(p) > 510 for p in r[3])),
                                  sum(1 for r in reads if r[5] is None))
    assert shared > 30 and long_ones >= 2 and no_skip >= 1, (shared, long_ones, no_skip)
    # every TOC byte, and a frame count on those that carry one
    tocs = {c["data"][:2] for c in CASES if c["op"] == "packet_samples" and c["data"]}
    assert len(tocs) == 256
    assert {expected(c) for c in CASES if c["op"] == "packet_samples" and isinstance(expected(c), int)} >= {
        0, 120, 240, 480, 960, 1920, 2880, 5760, 2880 * 63}
    # written files too large to hold in full are compared by length and checksum
    assert sum(1 for c in CASES if c["op"] == "write" and isinstance(expected(c), list)) >= 1


FILE_UNREADABLE = 120


def test_the_command_reports_a_file_as_python_reads_it(config, tmp_path):
    plain = {c["stream"]: OUTS[c["out"]] for c in CASES if c["op"] == "read" and not c["patch"] and c["cut"] is None}
    for name in ("one_per_page", "three_per_page", "long_packets", "short_head", "empty_packet"):
        path = tmp_path / f"{name}.opus"
        path.write_bytes(bytes.fromhex(LOADED["streams"][name]))
        run = vsg(config, "audio-opus", str(path))
        assert run.code == 0 and run.status == "ok", (name, run.events)
        _head, _tags, serial, packets, granules, pre_skip, final_granule = plain[name]
        event = run.one("audio_opus")
        samples = event.pop("samples")
        assert event == {"event": "audio_opus", "path": str(path), "serial": serial, "packets": len(packets),
                         "pre_skip": pre_skip, "final_granule": final_granule}, name
        if name == "empty_packet":
            assert samples is None  # an empty packet: its samples cannot be counted
        elif name != "short_head":
            assert samples == granules[-1] == final_granule  # these files' granules count the decoded samples

    for name, text in (("no_head", "not an Ogg Opus stream"), ("chained", "more than one logical stream (chained Ogg)")):
        path = tmp_path / f"{name}.ogg"
        path.write_bytes(bytes.fromhex(LOADED["streams"][name]))
        run = vsg(config, "audio-opus", str(path))
        assert run.code == 1 and run.status == "failed" and not run.of("audio_opus")
        assert [e["text"] for e in run.log(AUDIO_OGG_INVALID)] == [text]
    run = vsg(config, "audio-opus", str(tmp_path / "missing.opus"))
    assert run.code == 1 and run.log(FILE_UNREADABLE)
