"""The passthrough cuts (src/audio/passthrough.h) against the Python app.

tests/data/audio_passthrough.json holds crafted audio files and what the
Python app's code does with them (written by
tests/reference/gen_audio_passthrough.py): which units or samples a delay and
a video end keep, where a WAV file's samples are, the header written for a
cut WAV, whole cuts of AC-3 / E-AC-3, TrueHD / MLP, DTS, AAC, MPEG audio, WAV
and Opus files with everything the cut reports and the file it writes, and
what the check of a written file says when the file is spoiled. vsg-unit runs
the native code on the same inputs, cutting real files in a test folder."""

import json
import re
import subprocess
import wave
from collections import Counter

from helpers import ROOT, VSG, VSG_UNIT, vsg

DATA = ROOT / "tests" / "data" / "audio_passthrough.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
CASES = LOADED["cases"]
OUTS = LOADED["outs"]

AUDIO_CUT_REFUSED = 605

# Where the Python app stops with an exception that is not its own refusal,
# the native code refuses with one of these.
INSTEAD = {
    ("cut", "IndexError"): r"an Opus packet (is empty|ends before its frame count)",
    ("cut", "struct.error"): r"OpusHead of \d+ bytes has no pre-skip",
    ("wav_layout", "struct.error"): r"WAV ds64 chunk is cut short|WAV fmt chunk of \d+ bytes is too short",
    ("wav_layout", "ZeroDivisionError"): r"unusual PCM packing: \d+-bit, block align 0, \d+ ch",
}


def expected(case):
    return OUTS[case["out"]] if case["op"] in ("cut", "verify", "wav_layout") else case["out"]


def test_same_as_python(tmp_path):
    out = subprocess.run([str(VSG_UNIT), "audio", str(DATA), str(tmp_path)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = []
    for case, mine in zip(CASES, results):
        theirs = expected(case)
        if isinstance(mine, dict):
            assert mine["msg"] == AUDIO_CUT_REFUSED, (case, mine)
            if isinstance(theirs, str) and (case["op"], theirs) in INSTEAD:
                same = re.fullmatch(INSTEAD[(case["op"], theirs)], mine["error"]) is not None
            else:
                same = theirs == {"error": mine["error"]}
        else:
            same = mine == theirs
        if not same:
            what = {k: (v if len(str(v)) < 200 else str(v)[:200] + "...") for k, v in case.items() if k != "out"}
            wrong.append(f"{what}:\n    ours   {str(mine)[:400]}\n    Python {str(theirs)[:400]}")
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:10])


def test_every_rule_has_cases():
    kinds = Counter()
    for case in CASES:
        out = expected(case)
        kind = "ok"
        if isinstance(out, dict):
            kind = re.sub(r"-?\d+", "N", out["error"])
        elif isinstance(out, str) and case["op"] in ("cut", "verify", "wav_layout"):
            kind = out
        kinds[(case["op"], kind)] += 1
    seen = {text for (_op, text) in kinds}
    for text in ("no audio units", "the delay removes the whole track", "no audio is left before the video end",
                 "not a RIFF/RFN WAVE file", "WAVE_FORMAT_EXTENSIBLE that is not integer PCM",
                 "WAV format tag NxN is not integer PCM", "unusual PCM packing: N-bit, block align N, N ch",
                 "WAV fmt/data chunk not found", "Ogg granule at packet N does not match its samples", "no audible samples",
                 "not an Ogg Opus stream", "empty file",
                 "cut file failed its check: cut file is not byte-identical to the source range",
                 "cut file failed its check: unit sizes or durations differ from the plan",
                 "cut file failed its check: major-sync positions differ from the source",
                 "cut file failed its check: units from N: bytes other than dialnorm/CRC changed",
                 "cut file failed its check: units from N: a dialnorm field is not N",
                 "cut file failed its check: units from N: a frame has a bad checksum after the edit"):
        assert text in seen, text
    assert any(text.startswith("cut file failed its check: N units, planned N") for text in seen)
    for crash in (("cut", "IndexError"), ("cut", "struct.error"), ("wav_layout", "struct.error"),
                  ("wav_layout", "ZeroDivisionError")):
        assert kinds[crash] >= 3, crash

    cuts = [(c, expected(c)) for c in CASES if c["op"] == "cut" and isinstance(expected(c), list)]
    assert len(cuts) > 1500
    # every kind; files written and files left alone; an end overrun and none; the dialnorm edit at work
    assert {out[0] for _, out in cuts} == {"ac3", "truehd", "dts", "aac", "mpa", "pcm", "opus"}
    assert {out[10] for _, out in cuts} == {"frames", "access units", "packets", "samples"}
    assert sum(1 for _, out in cuts if out[11] is None) > 100 and sum(1 for _, out in cuts if out[11]) > 1000
    assert sum(1 for _, out in cuts if out[7] is not None) > 500 and sum(1 for _, out in cuts if out[9] > 0) > 50
    assert sum(1 for _, out in cuts if out[4] > 0) > 500 and sum(1 for _, out in cuts if out[5] > 0) > 500
    # the codec ids: every kind and "left to mkvmerge"
    assert {c["out"] for c in CASES if c["op"] == "kind"} == {"ac3", "truehd", "dts", "aac", "mpa", "pcm", "opus", None}
    # WAV headers written as RIFF and as RF64
    headers = [c["out"] for c in CASES if c["op"] == "wav_header"]
    assert any(h.startswith("52494646") for h in headers) and any(h.startswith("52463634") for h in headers)


FILE_UNREADABLE, KIND_UNKNOWN = 120, 602


def ms_text(ns):
    """A delay in ns as the ms text that reads back to exactly that."""
    text = f"{ns / 1e6:.6f}"
    assert round(float(text) * 1_000_000) == ns
    return text


def test_the_command_cuts_as_python_does(config, tmp_path):
    """vsg audio-cut on files, for a few cuts of every kind: the report, and the file written."""
    wanted = {"ac3": "A_AC3", "eac3": "ac3", "truehd": "A_TRUEHD", "dts_hd": "dts", "aac": "A_AAC", "mp3": "A_MPEG/L3",
              "wav24_51_extensible": "A_PCM/INT/LIT", "opus": "A_OPUS"}
    done = Counter()
    for case in CASES:
        out = expected(case) if case["op"] == "cut" else None
        if not isinstance(out, list) or case["file"] not in wanted or done[case["file"]] >= 12 or abs(case["delay"]) > 10**12:
            continue
        done[case["file"]] += 1
        src, dst = tmp_path / f'{case["file"]}.src', tmp_path / "cut.out"
        src.write_bytes(bytes.fromhex(LOADED["files"][case["file"]]))
        dst.unlink(missing_ok=True)
        args = (["--remove-dialnorm"] if case["dialnorm"] else []) + [
            "audio-cut", wanted[case["file"]], ms_text(case["delay"]), str(src), str(dst)]
        run = vsg(config, *args, *([str(case["end"])] if case["end"] is not None else []))
        assert run.code == 0 and run.status == "ok", (case, run.events)
        kind, rate, sync, total, start, end, first_kept, overrun, longest, dialnorm_frames, unit, written = out
        assert run.one("audio_cut") == {
            "event": "audio_cut", "source": str(src), "delay_ns": case["delay"], "video_end_ns": case["end"], "kind": kind,
            "unit": unit, "rate": rate, "sync_ms": sync, "output": str(dst) if written else None, "units_total": total,
            "dropped_start": start, "dropped_end": end, "first_kept_ns": first_kept, "end_overrun_ns": overrun,
            "longest_unit_ns": longest, "dialnorm_frames": dialnorm_frames}, case
        assert dst.exists() == bool(written)
        if written:
            assert len(dst.read_bytes()) == written[0]
    assert len(done) == len(wanted) and all(count >= 8 for count in done.values())


def test_the_command_refuses_as_python_does(config, tmp_path):
    src = tmp_path / "a.ac3"
    src.write_bytes(bytes.fromhex(LOADED["files"]["ac3"]))
    dst = tmp_path / "out.ac3"
    for args, text in ((["ac3", "-99999", str(src), str(dst)], "the delay removes the whole track"),
                       (["ac3", "0", str(src), str(dst), "0"], "no audio is left before the video end"),
                       (["dts", "-5", str(src), str(dst)], "no DTS sync at byte 0 (mkvmerge would skip it)"),
                       (["pcm", "-5", str(src), str(dst)], "not a RIFF/RF64 WAVE file"),
                       (["A_OPUS", "-5", str(src), str(dst)], "no Ogg page at byte 0")):
        run = vsg(config, "audio-cut", *args)
        assert run.code == 1 and run.status == "failed" and not run.of("audio_cut"), args
        assert [e["text"] for e in run.log(AUDIO_CUT_REFUSED)] == [text]
        assert not dst.exists()
    run = vsg(config, "audio-cut", "A_FLAC", "-5", str(src), str(dst))
    assert run.code == 1 and run.log(KIND_UNKNOWN)
    run = vsg(config, "audio-cut", "ac3", "-5", str(tmp_path / "missing.ac3"), str(dst))
    assert run.code == 1 and run.log(FILE_UNREADABLE)
    for args in (["audio-cut", "ac3", "-5", str(src)], ["audio-cut", "ac3", "soon", str(src), str(dst)],
                 ["audio-cut", "ac3", "-5", str(src), str(dst), "end"]):
        out = subprocess.run([str(VSG), *args], capture_output=True, text=True)
        assert out.returncode == 2 and out.stdout == "" and "vsg:" in out.stderr


def test_a_cut_or_a_flac_is_never_written_over_the_file_it_reads(config, tmp_path):
    ac3 = tmp_path / "a.ac3"
    ac3.write_bytes(bytes.fromhex(LOADED["files"]["ac3"]))
    wav = tmp_path / "a.wav"  # (a FLAC is made of what ffmpeg decodes: a second of silence)
    with wave.open(str(wav), "wb") as w:
        w.setnchannels(2), w.setsampwidth(2), w.setframerate(48000), w.writeframes(bytes(4 * 48000))
    for src, command in ((ac3, ["audio-cut", "ac3", "-5"]), (wav, ["audio-finish"])):
        original = src.read_bytes()
        linked = src.with_name("linked" + src.suffix)
        linked.hardlink_to(src)
        for out in (src, linked):  # the file itself, and the same file under another name
            args = [*command, str(src), str(out)] if command[0] == "audio-cut" else [*command, str(src), "-5", str(out)]
            run = vsg(config, *args)
            assert run.code == 1 and len(run.log(612)) == 1, (args, run.events[-3:])
            assert src.read_bytes() == original, args
