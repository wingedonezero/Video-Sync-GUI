"""The OCR report and the debug folder (src/ocr/report.h, debug.h, record.h,
annotate.h, png.h) against the Python app's report.py, debug.py, annotator.py
and the pipeline's bookkeeping, on the tracks of tests/data/ocr_reading.json
and one more (tests/data/ocr_debug.json, made by
tests/reference/gen_ocr_debug.py).

For every run the native folder must hold exactly the files the Python app
wrote. A text or JSON file must be the same byte for byte. A picture must be
a PNG file of the same kind (grey, RGB, RGBA) and size holding the same
pixels: the file is read here with nothing but zlib, every chunk's check sum
included (the PNG bytes themselves are each writer's own). The labels on the
pictures are OpenCV's, so the reference is made with the release in
libs/opencv.

One file is compared entry by entry, in any order: low_confidence.txt lists
its subtitles least sure first, and among equally sure ones the Python app's
order is that of a set of numbers (not rising for every set); the native
order is by number.

The run that asks the machine's spell checker for suggestions is compared
only where its dictionaries are the ones the reference was made with."""

import hashlib
import json
import struct
import subprocess
import zlib
from pathlib import Path

import pytest

from helpers import VSG_UNIT
from test_ocr_tools import same_dictionaries

DATA = Path(__file__).parent / "data"
REFERENCE = json.loads((DATA / "ocr_debug.json").read_text(encoding="utf-8"))
TRACKS = {t["name"]: t for t in json.loads((DATA / "ocr_reading.json").read_text(encoding="utf-8"))["tracks"]}
RUNS = REFERENCE["runs"]
SAME_DICTIONARIES = same_dictionaries(REFERENCE["machine"])


def track_of(run) -> dict:
    track = run["track"]
    if isinstance(track, str):
        track = {k: v for k, v in TRACKS[track].items() if k != "expected"}
    return track


def name_of(run) -> str:
    return f"{track_of(run)['name']} debug {'on' if run['debug'] else 'off'}{' machine' if run['suggestions'] else ''}"


def read_png(data: bytes) -> list:
    """A PNG file as its kind, size and a digest of its pixels, read with zlib alone."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at, chunks = 8, []
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        assert struct.unpack(">I", data[at + 8 + length:at + 12 + length])[0] == zlib.crc32(kind + body), kind
        chunks.append((kind, body))
        at += 12 + length
    assert chunks[0][0] == b"IHDR" and chunks[-1] == (b"IEND", b"")
    width, height, depth, colour, packing, filtering, interlace = struct.unpack(">IIBBBBB", chunks[0][1])
    assert (depth, packing, filtering, interlace) == (8, 0, 0, 0)
    channels, mode = {0: (1, "L"), 2: (3, "RGB"), 6: (4, "RGBA")}[colour]
    raw = zlib.decompress(b"".join(body for kind, body in chunks if kind == b"IDAT"))
    row = width * channels
    assert len(raw) == (row + 1) * height
    pixels = bytearray()
    for y in range(height):
        assert raw[y * (row + 1)] == 0  # the row is stored as it is
        pixels += raw[y * (row + 1) + 1:(y + 1) * (row + 1)]
    return ["png", mode, width, height, hashlib.sha256(pixels).hexdigest()]


def entries(text: str) -> list:
    """low_confidence.txt as its heading and its entries, the entries in a fixed order."""
    head, *rest = text.split("-" * 50 + "\n")
    # (the file's last entry has no line end after it; whichever entry that is)
    return [head, *sorted(entry.rstrip("\n") + "\n" for entry in rest)]


@pytest.fixture(scope="module")
def native(tmp_path_factory):
    work = tmp_path_factory.mktemp("ocr_debug")
    request, compared = [], []
    for number, run in enumerate(RUNS):
        if run["suggestions"] and not SAME_DICTIONARIES:
            continue
        out = work / f"run{number}"
        out.mkdir()
        request.append({"track": track_of(run), "debug": run["debug"], "suggestions": run["suggestions"], "out": str(out)})
        compared.append((run, out))
    (work / "request.json").write_text(json.dumps({"runs": request}), encoding="utf-8")
    done = subprocess.run([str(VSG_UNIT), "ocr-debug", str(work / "request.json")], capture_output=True, text=True, timeout=1200)
    assert done.returncode == 0, done.stderr[-3000:]
    results = [json.loads(line) for line in done.stdout.split("\n") if line]
    assert len(results) == len(compared)
    return [(run, out, got) for (run, out), got in zip(compared, results)]


def test_the_reference_is_whole():
    assert REFERENCE["made_with"]["opencv"] == "5.1.0"  # the release in libs/opencv draws the labels
    assert len(RUNS) == 12 and sum(r["debug"] for r in RUNS) == 10 and sum(r["suggestions"] for r in RUNS) == 1
    files = [name for r in RUNS for name in r["expected"]["files"]]
    pictures = [v for r in RUNS for v in r["expected"]["files"].values() if isinstance(v, list)]
    assert len(files) > 1500 and {p[1] for p in pictures} == {"RGB", "RGBA"}
    folders = {name.split("/")[1] for name in files if name.count("/") >= 2}
    assert folders == {"all_subtitles", "unknown_words", "fixes_applied", "low_confidence", "paddle_lines", "pixel_lines", "regions", "pixel_verification",
                       "grouping", "pgs_objects"}
    caught = {name.split("/")[2] for name in files if "/pixel_verification/" in name and name.count("/") == 3}
    assert caught == {"paddle_empty", "outside", "bleed"}
    # with the debug folder off only the report is written, and the pixel check's counts are all nothing
    off = next(r for r in RUNS if not r["debug"])["expected"]
    assert list(off["files"]) == ["report.json"] and all(count == 0 for name, count in off["verification_counts"] if name != "paddle_empty_recovered")
    # the machine's spell checker gave suggestions in its run and none elsewhere
    def suggested(run):
        return [w["suggestions"] for w in json.loads(run["expected"]["files"]["report.json"])["unknown_words"]]
    assert any(suggested(next(r for r in RUNS if r["suggestions"]))) and not any(any(suggested(r)) for r in RUNS if not r["suggestions"])


def test_every_file_of_the_folder_is_the_python_apps(native):
    wrong, compared = [], 0
    for run, out, got in native:
        assert "failed" not in got, f"{name_of(run)}: {got}"
        expected = run["expected"]["files"]
        written = {str(p.relative_to(out)): p for p in sorted(out.rglob("*")) if p.is_file()}
        if sorted(written) != sorted(expected):
            wrong.append(f"{name_of(run)}: files only here {sorted(set(written) - set(expected))[:5]}, only in Python's {sorted(set(expected) - set(written))[:5]}")
            continue
        for name, want in expected.items():
            compared += 1
            if isinstance(want, list):
                have = read_png(written[name].read_bytes())
                if have != want:
                    wrong.append(f"{name_of(run)}: {name}: {have[:4]} against Python's {want[:4]}, or other pixels")
            else:
                have = written[name].read_bytes().decode("utf-8")
                if name.endswith("low_confidence.txt"):
                    have, want = entries(have), entries(want)
                if have != want:
                    have, want = "".join(have), "".join(want)
                    at = next((i for i, (a, b) in enumerate(zip(have, want)) if a != b), min(len(have), len(want)))
                    wrong.append(f"{name_of(run)}: {name} differs at character {at}: {have[max(0, at - 30):at + 30]!r} against {want[max(0, at - 30):at + 30]!r}")
    assert compared == sum(len(run["expected"]["files"]) for run, _, _ in native)
    assert not wrong, f"{len(wrong)} of {compared} files: " + "; ".join(wrong[:6])


def test_the_summary_and_the_counts(native):
    for run, _, got in native:
        expected = run["expected"]
        assert got["summary"] == expected["summary"], name_of(run)
        assert got["verification_counts"] == expected["verification_counts"], name_of(run)
        assert got["grouping_counts"] == expected["grouping_counts"], name_of(run)
