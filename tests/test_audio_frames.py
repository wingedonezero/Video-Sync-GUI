"""mkvmerge's packet rules for raw audio (src/audio/frames.h) against the
Python app.

tests/data/audio_frames.json holds crafted AC-3 / E-AC-3, TrueHD / MLP, DTS,
AAC and MPEG audio streams and what the Python app's parsers make of each
(written by tests/reference/gen_audio_frames.py): every unit's position,
size, samples and entry flag, the rate, and every problem word for word. A
case names a stream, bytes to overwrite and a length to cut to; a sweep puts
one byte through all 256 values. vsg-unit runs the native parsers on the same
bytes."""

import json
import re
import subprocess
from collections import Counter

from helpers import ROOT, VSG, VSG_UNIT, vsg

DATA = ROOT / "tests" / "data" / "audio_frames.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
OUTS = LOADED["outs"]


def expected():
    """(what the case is, Python's result) for every case, sweeps spread out."""
    listed = []
    for c in LOADED["cases"]:
        if c["op"] == "sweep":
            for value, out in enumerate(c["outs"]):
                listed.append((f'{c["family"]} {c["stream"]} {c["patch"]} byte {c["offset"]} = {value}', OUTS[out]))
        else:
            what = " ".join(str(c.get(k)) for k in ("op", "family", "stream", "patch", "cut", "pos") if k in c)
            listed.append((what, OUTS[c["out"]]))
    return listed


EXPECTED = expected()


def ours():
    out = subprocess.run([str(VSG_UNIT), "audio", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_python():
    results = ours()
    assert len(results) == len(EXPECTED)
    wrong, stopped = [], []
    for (what, theirs), mine in zip(EXPECTED, results):
        if theirs == "IndexError":
            stopped.append((what, mine))
        elif mine != theirs:
            wrong.append(f"{what}:\n    ours   {mine}\n    Python {theirs}")
    assert not wrong, f"{len(wrong)} of {len(EXPECTED)} differ:\n" + "\n".join(wrong[:10])

    # Where the Python app stops with an IndexError (a header the data ends
    # inside), the native parser reports the stream as cut short.
    assert len(stopped) > 20
    for what, mine in stopped:
        problems = mine[7]
        if what.split()[1] == "truehd" or what.startswith("truehd"):
            assert problems and re.fullmatch(r"major sync cut short at byte \d+", problems[0]), (what, mine)
        else:
            assert problems and re.fullmatch(r"truncated last packet at byte \d+", problems[0]), (what, mine)
            assert re.fullmatch(r"\d+ trailing bytes", problems[-1]), (what, mine)


def test_every_rule_has_cases():
    maps = [out for _, out in EXPECTED if isinstance(out, list) and len(out) == 8]
    problems = Counter(re.sub(r"\d+", "N", p) for out in maps for p in out[7])
    for text in (
        "byte-swapped AC-N at byte N", "no valid AC-N header at byte N (mkvmerge would skip it)",
        "truncated last frame at byte N", "sample rate changes at byte N",
        "independent substream N at byte N (mkvmerge mis-times these)", "N trailing bytes",
        "embedded AC-N frame at byte N (mkvmerge drops it)",
        "invalid access unit length at byte N (mkvmerge would resync)", "truncated last access unit at byte N",
        "invalid sample rate at byte N", "stream does not start on a major sync (mkvmerge resyncs and restamps)",
        "invalid DTS core header at byte N", "XN extension after the core at byte N (mkvmerge rejects that header)",
        "coreless DTS packet without a frame duration at byte N",
        "DTS Express packet without a decoder-init header at byte N "
        "(mkvmerge's timing of these is not verified on a real sample)",
        "unknown DTS Express header N at byte N",
        "coreless DTS packet at byte N does not start with XLL or DTS Express data",
        "no DTS sync at byte N (mkvmerge would skip it)",
        "stream switches between core and coreless packets at byte N", "truncated last packet at byte N",
        "no ADTS header at byte N (mkvmerge would skip it)",
        "ADTS frame with N raw data blocks at byte N (mkvmerge times it as one)", "invalid ADTS header at byte N",
        "tag at the start of the raw stream (mkvmerge skips it)", "IDNvN tag at the end",
        "no MPEG audio header at byte N (mkvmerge would skip it)",
    ):
        assert problems[text] >= 10, text
    clean = [out for out in maps if not out[7] and out[3]]
    assert len(clean) > 5000
    # units that are not entry points (TrueHD between major syncs, a stream starting on a dependent frame)
    assert sum(1 for out in clean if "0" in out[6]) > 1000

    # every sample rate and unit length of each codec's tables is reached
    rates, lengths = {}, {}
    for what, out in EXPECTED:
        if isinstance(out, list) and len(out) == 8 and out[3]:
            family = what.split()[1] if what.startswith("frames ") else what.split()[0]
            rates.setdefault(family, set()).add(out[0])
            lengths.setdefault(family, set()).update(out[5])
    assert rates["ac3"] == {48000, 44100, 32000, 24000, 22050, 16000} and lengths["ac3"] == {256, 512, 768, 1536}
    assert rates["aac"] == {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350}
    assert rates["mpa"] == {44100, 48000, 32000, 22050, 24000, 16000, 11025, 12000, 8000} and lengths["mpa"] == {384, 576, 1152}
    assert rates["dts"] == {8000, 16000, 32000, 11025, 22050, 44100, 12000, 24000, 48000}
    assert {512 * n for n in range(1, 9)} <= lengths["dts"] and {32 * n for n in range(1, 65)} <= lengths["dts"]
    assert {48000, 96000, 192000, 44100, 88200, 176400} <= rates["truehd"] and {40, 80, 160} <= lengths["truehd"]
    # the AC-3 header alone: found and not found
    assert sum(1 for _, out in EXPECTED if out is None) > 50
    assert sum(1 for _, out in EXPECTED if isinstance(out, list) and len(out) == 6) > 100


FILE_UNREADABLE, FAMILY_UNKNOWN = 120, 602


def test_the_command_reports_a_file_as_python_parses_it(config, tmp_path):
    """vsg audio-frames on files: a clean stream of each family, and damaged ones."""
    wanted = {"eac3_dep": "ac3", "thd_48": "truehd", "dts_hd": "dts", "aac_44": "aac", "mpa_v1_l3": "mpa",
              "mpa_tag_last": "mpa", "ac3_garbage_between": "ac3", "thd_no_major": "truehd", "dts_garbage": "dts"}
    plain = {c["stream"]: OUTS[c["out"]] for c in LOADED["cases"]
             if c["op"] == "frames" and not c["patch"] and c["cut"] is None and wanted.get(c["stream"]) == c["family"]}
    assert set(plain) == set(wanted)
    for name, family in wanted.items():
        path = tmp_path / f"{name}.raw"
        path.write_bytes(bytes.fromhex(LOADED["streams"][name]))
        run = vsg(config, "audio-frames", family, str(path))
        assert run.code == 0 and run.status == "ok", (name, run.events)
        rate, file_size, end, pos, _size, samples, entry, problems = plain[name]
        assert run.one("audio_frames") == {
            "event": "audio_frames", "path": str(path), "family": family, "rate": rate, "units": len(pos),
            "entry_units": entry.count("1"), "samples": sum(samples), "end": end, "file_size": file_size,
            "problems": problems}, name

    # a file the Python app stops on (the data ends inside an extension header): reported as cut short
    path = tmp_path / "cut.dts"
    path.write_bytes(bytes.fromhex(LOADED["streams"]["dts_hd_last_cut"]))
    event = vsg(config, "audio-frames", "dts", str(path)).one("audio_frames")
    assert event["units"] == 1 and event["problems"] == ["truncated last packet at byte 136", "105 trailing bytes"]


def test_the_command_on_an_empty_or_missing_file_or_an_unknown_family(config, tmp_path):
    empty = tmp_path / "empty.ac3"
    empty.write_bytes(b"")
    run = vsg(config, "audio-frames", "ac3", str(empty))
    assert run.status == "ok" and run.one("audio_frames")["problems"] == ["empty file"]
    assert run.one("audio_frames")["units"] == 0

    for target in (tmp_path / "missing.ac3", tmp_path):
        run = vsg(config, "audio-frames", "ac3", str(target))
        assert run.code == 1 and run.status == "failed" and run.log(FILE_UNREADABLE) and not run.of("audio_frames")

    run = vsg(config, "audio-frames", "flac", str(empty))
    assert run.code == 1 and run.log(FAMILY_UNKNOWN)

    for args in (["audio-frames"], ["audio-frames", "ac3"], ["audio-frames", "ac3", "a", "b"]):
        out = subprocess.run([str(VSG), *args], capture_output=True, text=True)
        assert out.returncode == 2 and out.stdout == "" and "vsg:" in out.stderr
