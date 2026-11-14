"""Writes tests/data/decode.json: what the Python app's audio decode
(decode_audio in vsg_core/analysis/correlation/decode.py) makes of ffmpeg's
output, for src/analysis/decode.h, and what its runner logs for a tool run
with binary output, for media::binary_run_log.

Run it with a Python that can import the Python app, from the repo root:

    python tests/reference/gen_decode.py

Cases:
  command     a file, a stream, a rate, the soxr switch -> ffmpeg's arguments
  sink        the bytes ffmpeg gave (hex) -> how many samples, the SHA-256 of them, the log lines;
              or the error when there are none
  binary_log  what a tool wrote to its error output (hex) and its exit code -> the runner's log lines
"""

from __future__ import annotations

import hashlib
import json
import random
import re
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.analysis.correlation.decode import decode_audio  # noqa: E402
from vsg_core.io.runner import CommandRunner  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402

WORK = ROOT / "build" / "reference-work" / "decode"
STAMP = re.compile(r"^\[\d\d:\d\d:\d\d\] ")


class Gives:
    """A runner that answers a binary run with fixed bytes and keeps what is logged and what was run."""

    def __init__(self, data):
        self.data, self.lines, self.cmd = data, [], None

    def run(self, cmd, tool_paths, is_binary=False):
        self.cmd = cmd
        return self.data

    def _log_message(self, message):
        self.lines.append(message)


def main() -> None:
    rng = random.Random(113)
    cases = []
    for file, stream, rate, soxr in (("/media/Show - 01.mkv", 0, 48000, False), ("a b/it's.mkv", 2, 48000, True),
                                     ("x.flac", 11, 44100, False), ("日本語.mka", 1, 8000, True)):
        runner = Gives(struct.pack("<4f", 0.5, -0.5, 1.0, 0.0))
        decode_audio(file, stream, rate, soxr, runner, {})
        cases.append({"op": "command", "file": file, "stream": stream, "rate": rate, "soxr": soxr, "out": runner.cmd})

    floats = lambda n: b"".join(struct.pack("<f", rng.uniform(-1, 1)) for _ in range(n))
    blobs = [b"", floats(1), floats(2), floats(25), floats(26), floats(200), floats(3000), bytes(400), bytes(3), bytes(1),
             floats(10) + b"\x01", floats(10) + b"\x01\x02", floats(10) + b"\x01\x02\x03", bytes(48) + floats(20),
             bytes(50) + floats(20), bytes(51) + b"\x80" + floats(20), b"Error opening input file: No such file" + bytes(40),
             b"it's \"text\"\twith\nlines\r and \\ a \x7f" + bytes(20), b"only single ' quote" + bytes(40),
             b'only double " quote' + bytes(40), bytes(range(0, 128)), bytes(range(100, 228)), b"\xff" * 7, b"abc",
             bytes(49) + b"\x80" + bytes(60), bytes(99) + b"\xfe" + floats(3), bytes(100) + b"\xfe" + floats(3)]
    blobs += [bytes(rng.randrange(256) for _ in range(rng.randint(1, 300))) for _ in range(60)]
    blobs += [bytes(rng.randrange(128) for _ in range(rng.randint(1, 120))) for _ in range(40)]
    for data in blobs:
        runner = Gives(data)
        try:
            samples = decode_audio("/some folder/Episode 01.mkv", 0, 48000, False, runner, {})
            out = [len(samples), hashlib.sha256(samples.tobytes()).hexdigest(), runner.lines]
        except RuntimeError as error:
            out = {"error": str(error)}
        cases.append({"op": "sink", "data": data.hex(), "out": out})
    cases.append({"op": "sink", "data": None, "out": {"error": "ffmpeg decode failed for Episode 01.mkv"}})  # the run itself failed

    WORK.mkdir(parents=True, exist_ok=True)
    tempfile.tempdir = str(WORK)
    script = WORK / "tool.sh"
    script.write_text("#!/bin/sh\nprintf '%s' \"$1\" >&2\nprintf 'data'\nexit \"$2\"\n")
    script.chmod(0o755)
    for text, rc in (("", 0), ("", 1), ("a warning", 0), ("fatal: no such stream\n", 1), ("  padded \n\n", 0), ("two\nlines", 3),
                     ("ünïcödé", 0), ("x" * 3000, 2), ("\n", 0), ("tab\there", 255)):
        lines: list[str] = []
        runner = CommandRunner(AppSettings(), lambda line, lines=lines: lines.append(STAMP.sub("", line, count=1)))
        got = runner.run(["ffmpeg", text, str(rc)], {"ffmpeg": str(script)}, is_binary=True)
        assert (got == b"data") == (rc == 0)
        cases.append({"op": "binary_log", "text": text.encode().hex(), "rc": rc, "out": lines[1:]})

    out = ROOT / "tests" / "data" / "decode.json"
    out.write_text('{"generated_by": "tests/reference/gen_decode.py", "cases": [\n' +
                   ",\n".join(json.dumps(c, separators=(",", ":")) for c in cases) + "\n]}\n", encoding="utf-8")
    print(f"{len(cases)} cases -> tests/data/decode.json ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
