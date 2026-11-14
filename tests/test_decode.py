"""The audio decode (src/analysis/decode.h) against the Python app, and
against the real ffmpeg.

tests/data/decode.json (written by tests/reference/gen_decode.py) holds
ffmpeg's arguments for a decode, what the Python app makes of the bytes
ffmpeg gives (the samples and the log lines), and what its runner logs for a
tool run with binary output. vsg-unit runs the native code on the same
inputs."""

import json
import subprocess
from collections import Counter

import hashlib

from helpers import FFMPEG, ROOT, VSG, VSG_UNIT, vsg

DATA = ROOT / "tests" / "data" / "decode.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-3000:]
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = [f"{ {k: str(v)[:80] for k, v in c.items() if k != 'out'} }:\n    ours   {str(mine)[:500]}\n    Python {str(c['out'])[:500]}"
             for c, mine in zip(CASES, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:8])


def test_every_rule_has_cases():
    by_op = Counter(c["op"] for c in CASES)
    assert by_op["command"] >= 4 and by_op["sink"] > 100 and by_op["binary_log"] >= 10
    sinks = [c["out"] for c in CASES if c["op"] == "sink"]
    lines = [line for out in sinks if isinstance(out, list) for line in out[2]]
    assert sum(1 for line in lines if line.startswith("[BUFFER ALIGNMENT] Trimmed")) > 30
    assert sum(1 for line in lines if line.startswith("[DECODE RAW] WARNING: First bytes decode as ASCII:")) > 30
    assert any("\\x00" in line for line in lines) and any('"' in line and "\\'" not in line for line in lines)
    assert sum(1 for out in sinks if isinstance(out, dict)) >= 2
    assert any(isinstance(out, list) and out[0] == 0 for out in sinks)   # bytes, but not one whole sample
    logs = [c["out"] for c in CASES if c["op"] == "binary_log"]
    assert [] in logs and any(len(log) == 2 for log in logs) and any(log and log[0].startswith("[ffmpeg stderr] ") for log in logs)


DECODE_FAILED = 707


def test_the_command_decodes_what_ffmpeg_decodes(config, sample_mkv):
    """vsg decode on a real file: the samples are the bytes ffmpeg gives for the same arguments."""
    direct = subprocess.run([str(FFMPEG), "-nostdin", "-v", "error", "-i", str(sample_mkv), "-map", "0:a:0", "-ac", "1", "-ar",
                             "48000", "-f", "f32le", "-"], capture_output=True, timeout=120)
    assert direct.returncode == 0 and len(direct.stdout) > 4000
    whole = len(direct.stdout) // 4 * 4
    run = vsg(config, "decode", str(sample_mkv))
    assert run.code == 0 and run.status == "ok", run.events
    assert run.one("decoded") == {"event": "decoded", "path": str(sample_mkv), "stream": 0, "rate": 48000,
                                  "samples": whole // 4, "sha256": hashlib.sha256(direct.stdout[:whole]).hexdigest()}
    texts = [e["text"] for e in run.of("log")]
    assert f"[DECODE RAW] Received {len(direct.stdout)} bytes for {sample_mkv.name}" in texts
    assert any(t.startswith("$ ") and " -map 0:a:0 -ac 1 -ar 48000 -f f32le -" in t for t in texts)


def test_the_command_fails_on_a_stream_that_is_not_there(config, sample_mkv, tmp_path):
    for args in ([str(sample_mkv), "7"], [str(tmp_path / "missing.mkv")]):
        run = vsg(config, "decode", *args)
        assert run.code == 1 and run.status == "failed" and not run.of("decoded"), args
        name = sample_mkv.name if len(args) == 2 else "missing.mkv"
        assert [e["text"] for e in run.log(DECODE_FAILED)] == [f"ffmpeg decode failed for {name}"]
        texts = [e["text"] for e in run.of("log")]
        assert any(t.startswith("[ffmpeg stderr] ") for t in texts) and any(t.startswith("[!] Command failed with exit code") for t in texts)
    for args in (["decode"], ["decode", "a", "b", "c"], ["decode", "a", "x"], ["decode", "a", "-1"]):
        out = subprocess.run([str(VSG), *args], capture_output=True, text=True)
        assert out.returncode == 2 and out.stdout == "" and "vsg:" in out.stderr
