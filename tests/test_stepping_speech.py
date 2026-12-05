"""The speech detector of stepping correction: is anyone speaking where a
stepped source is cut (src/stepping/speech.h, its place in boundary.h, and
the vad task of vsg-gpu), against the Python app.

tests/data/stepping_speech.json holds inputs and what the Python app gave for
each (written by tests/reference/gen_stepping_speech.py): the model's numbers
made into stretches of speech; every track asked at a place, with made audio
and made numbers in the model's stead; the choice of the place with the
detector on; and the real Silero model's numbers for made audio.

The last need the worker (vsg-gpu: the model runs on the CPU, so no graphics
card is needed) and the model file (2.2 MB, not in the repo): the file named
by VSG_SPEECH_MODEL, or .config/models/silero_vad/ beside the programs, or
the deployed Python app's models folder; skipped when it is not the file the
reference was made with. On real speech (three 20-second pieces of a real
episode, 1,874 numbers) the worker's numbers and the Python app's were the
same to the bit; that check is recorded in docs/plans/native-rewrite.md, its
audio is not in the repo."""

import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import wave
from array import array
from collections import Counter
from pathlib import Path

import pytest

from helpers import DIST, FFMPEG, FFPROBE, ROOT, VSG, VSG_GPU, VSG_UNIT, Run

sys.path.insert(0, str(ROOT / "tests" / "reference"))
import gpu_signals  # noqa: E402

DATA_FILE = ROOT / "tests" / "data" / "stepping_speech.json"
DATA = json.loads(DATA_FILE.read_text(encoding="utf-8"))
CASES = DATA["cases"]
SPEECH_MODEL_MISSING = 756  # message number (src/base/msg.h)


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


def speech_model() -> Path | None:
    """The Silero model file the reference was made with, where this machine has it."""
    made_on = DATA["made_on"]
    if not made_on:
        return None
    name = made_on["model_file"]
    places = [Path(os.environ["VSG_SPEECH_MODEL"])] if os.environ.get("VSG_SPEECH_MODEL") else []
    places += [DIST / ".config" / "models" / "silero_vad" / name,
               Path.home() / "Applications" / "Media Tools" / "My Programs" / "Video-Sync-GUI" / "models" / "silero_vad" / name]
    for place in places:
        if place.is_file() and hashlib.sha256(place.read_bytes()).hexdigest() == made_on["model_sha256"]:
            return place
    return None


MODEL = speech_model()
needs_model = pytest.mark.skipif(MODEL is None or not VSG_GPU.exists(), reason="vsg-gpu is not built, or the Silero model of the reference is not on this machine")


@pytest.fixture(scope="module")
def ours():
    out = subprocess.run([str(VSG_UNIT), "stepping-cuts", str(DATA_FILE)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_python(ours):
    assert len(ours) == len(CASES)
    wrong = [(n, case, mine) for n, (case, mine) in enumerate(zip(CASES, ours)) if case["op"] != "model" and mine != case["out"]]
    shown = [f'case {n} ({c["op"]}, {c.get("note", "")}): ours {json.dumps(mine, ensure_ascii=False)[:700]}\n'
             f'  Python {json.dumps(c["out"], ensure_ascii=False)[:700]}' for n, c, mine in wrong[:8]]
    assert not wrong, f"{len(wrong)} differ:\n" + "\n".join(shown)


def test_every_rule_has_cases():
    counts = Counter(c["op"] for c in CASES)
    assert set(counts) == {"regions", "validate", "speech_refine", "model"}
    regions = [c for c in CASES if c["op"] == "regions"]
    assert sum(not c["out"] for c in regions) >= 10 and sum(len(c["out"]) >= 2 for c in regions) >= 20
    words = Counter(t[3] for c in CASES if c["op"] == "validate" for t in c["out"]["tracks"])
    assert set(words) == {"TRUE SILENCE", "SILENCE", "QUIET", "CROSSFADE", "⚠ SPEECH", "DECODE_ERROR"} and min(words.values()) >= 5
    lines = [line for c in CASES if c["op"] in ("validate", "speech_refine") for line in c["out"]["log"]]
    assert sum("VAD=SPEECH  → ⚠ SPEECH" in line for line in lines) >= 30 and sum("VAD= clear  → CROSSFADE" in line for line in lines) >= 10
    # a label of five letters outside ASCII is padded as five, and one longer than the column is not cut
    assert any(line.startswith("    [Tracks]      日本語_PCM:   -1") and line.endswith("dB  VAD=SPEECH  → ⚠ SPEECH") for line in lines)
    assert any(line.startswith("    [Tracks] a_very_long_label_for_a_track: ") for line in lines)
    # the time ffmpeg is given: the whole number 0 for a place in the file's first second
    starts = Counter(cmd[cmd.index("-ss") + 1] for c in CASES if c["op"] == "validate" for cmd in c["out"]["commands"])
    assert starts["0"] >= 5 and starts["99.0"] >= 20 and any("e-" in s or len(s) > 12 for s in starts)
    refines = [c for c in CASES if c["op"] == "speech_refine"]
    points = [p for c in refines for p in c["out"]["points"]]
    assert sum(p["overlaps_speech"] for p in points) >= 10 and sum(not p["overlaps_speech"] and bool(p["tracks"]) for p in points) >= 5
    assert sum(not p["tracks"] for p in points) >= 3 and sum(p["residual"] and p["overlaps_speech"] for p in points) >= 1
    off = [line for c in refines for line in c["out"]["log"] if "Silero VAD not available" in line]
    assert len(off) >= 3


# ---------------------------------------------------------------- the real model

def signal(pieces: list) -> list[int]:
    """The reference script's made audio (gen_stepping_cuts.py), piece by piece."""
    out = []
    for kind, n, level, seed in pieces:
        if kind == "noise":
            x = seed
            for _ in range(n):
                x = (x * 1103515245 + 12345) & 0x7FFFFFFF
                out.append(((x >> 4) % (2 * level + 1)) - level)
        elif kind == "saw":
            out.extend(((i % seed) * 2 * level) // seed - level for i in range(n))
        elif kind == "const":
            out.extend([level] * n)
        else:
            out.extend([0] * n)
    return out


@needs_model
def test_the_models_numbers_are_the_python_apps(tmp_path):
    cases = [c for c in CASES if c["op"] == "model"]
    assert len(cases) >= 20
    wrong, spoken = [], 0
    for n, case in enumerate(cases):
        floats = array("f", [v / 2147483648.0 for v in signal(case["pcm"])][: 3 * 16000])
        if sys.byteorder == "big":
            floats.byteswap()
        (tmp_path / "audio.f32").write_bytes(floats.tobytes())
        (tmp_path / "numbers.f32").write_bytes(bytes(4 * len(case["numbers"])))
        (tmp_path / "request.json").write_text(json.dumps({"model": str(MODEL), "audio": str(tmp_path / "audio.f32"), "samples": len(floats),
                                                           "output": str(tmp_path / "numbers.f32")}), encoding="utf-8")
        done = subprocess.run([str(VSG_GPU), "vad", str(tmp_path / "request.json")], capture_output=True, text=True, timeout=120)
        assert done.returncode == 0, done.stdout[-2000:] + done.stderr[-2000:]
        result = json.loads(done.stdout.strip().split("\n")[-1])
        assert result["type"] == "result" and result["count"] == len(case["numbers"]), (case["note"], result)
        mine = (tmp_path / "numbers.f32").read_bytes()
        got = [mine[4 * i: 4 * i + 4][::-1].hex() for i in range(len(case["numbers"]))]
        if got != case["numbers"]:
            wrong.append((case["note"], sum(a != b for a, b in zip(got, case["numbers"])), len(got)))
        spoken += sum(struct.unpack(">f", bytes.fromhex(v))[0] >= 0.5 for v in case["numbers"])
    assert not wrong, f"the model's numbers differ in {len(wrong)} of {len(cases)} pieces of audio (name, numbers that differ, of): {wrong[:8]}"
    assert spoken >= 10  # (some of the made audio is taken for speech, so both sides of the threshold are there)

    # and the stretches of speech the Python app makes of the real numbers
    asked = tmp_path / "regions.json"
    asked.write_text(json.dumps({"cases": [{"op": "regions", "numbers": c["numbers"], "samples": min(len(signal(c["pcm"])), 3 * 16000),
                                            "threshold": struct.pack(">d", 0.5).hex(), "min_speech": struct.pack(">d", 50.0).hex(),
                                            "min_silence": struct.pack(">d", 50.0).hex()} for c in cases]}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "stepping-cuts", str(asked)], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr[-2000:]
    assert [json.loads(line) for line in out.stdout.split("\n") if line] == [c["regions"] for c in cases]
    assert sum(bool(c["regions"]) for c in cases) >= 3


def test_a_request_the_worker_refuses(tmp_path):
    if not VSG_GPU.exists():
        pytest.skip("vsg-gpu is not built")
    (tmp_path / "audio.f32").write_bytes(bytes(4 * 2000))
    (tmp_path / "numbers.f32").write_bytes(bytes(4 * 3))
    request = {"model": str(tmp_path / "not there.jit"), "audio": str(tmp_path / "audio.f32"), "samples": 2000, "output": str(tmp_path / "numbers.f32")}
    (tmp_path / "request.json").write_text(json.dumps(request), encoding="utf-8")
    done = subprocess.run([str(VSG_GPU), "vad", str(tmp_path / "request.json")], capture_output=True, text=True, timeout=120)
    assert done.returncode != 0 and json.loads(done.stdout.strip().split("\n")[-1])["type"] == "error"
    # more samples asked for than the audio holds
    (tmp_path / "request.json").write_text(json.dumps({**request, "samples": 2001}), encoding="utf-8")
    done = subprocess.run([str(VSG_GPU), "vad", str(tmp_path / "request.json")], capture_output=True, text=True, timeout=120)
    assert done.returncode != 0 and json.loads(done.stdout.strip().split("\n")[-1])["type"] == "error"


# ---------------------------------------------------------------- the command

RATE = 8000


def write_wav(path, samples: list[int]) -> None:
    data = array("h", samples)
    if sys.byteorder == "big":
        data.byteswap()
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(data.tobytes())


def beside(folder: Path, program: Path) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    try:
        os.link(program, folder / program.name)
    except OSError:
        shutil.copy2(program, folder / program.name)
    return folder / program.name


@pytest.fixture(scope="module")
def made(tmp_path_factory):
    """The made source of tests/test_stepping_cuts.py (its first track silent from 10.1 s to 10.55 s of its own time,
    its second loud all the way through), and the programs in a folder of their own, so that the app's model folder
    is the test's."""
    folder = tmp_path_factory.mktemp("stepping_speech")
    base = gpu_signals.noise("stepping cuts", 20 * RATE)
    base[10 * RATE: 10 * RATE + RATE // 2] = [0] * (RATE // 2)
    at = 10 * RATE + 2400
    write_wav(folder / "source.wav", gpu_signals.shifted(base, 800)[:at] + gpu_signals.shifted(base, 400)[at:])
    write_wav(folder / "loud.wav", gpu_signals.noise("the other track", 20 * RATE))
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(folder / "source.wav"), "-i", str(folder / "loud.wav"), "-map", "0:a", "-map", "1:a",
                    "-c:a", "flac", "-metadata:s:a:0", "language=jpn", "-metadata:s:a:1", "language=eng", str(folder / "source.mka")], check=True)
    groups = [(-100.0, 1.0, 8.0), (-50.0, 11.0, 18.0)]
    (folder / "data.json").write_text(json.dumps({
        "source_key": "Source 2", "track_id": 0, "windows": [], "noise_points": [],
        "clusters": [{"cluster_id": i, "mean_delay_ms": delay, "std_delay_ms": 0.0, "chunk_count": 0, "chunk_numbers": [], "raw_delays": [],
                      "time_range": [start, end], "mean_match_pct": 100.0, "min_match_pct": 100.0} for i, (delay, start, end) in enumerate(groups)]}),
        encoding="utf-8")
    app = folder / "app"
    for program in (VSG, VSG_GPU, FFMPEG, FFPROBE):
        if program.exists():
            beside(app, program)
    return folder, app


def run(app: Path, *args: str) -> Run:
    done = subprocess.run([str(app / "vsg"), "--json", *args], capture_output=True, text=True, timeout=600,
                          env={**os.environ, "VSG_FETCH_ONLY_LOCAL": "1"})
    return Run(done)


def test_without_the_model_the_tracks_are_not_asked(made):
    folder, app = made
    done = run(app, "stepping", "cuts", str(folder / "data.json"), str(folder / "source.mka"))
    assert done.status == "ok", done.events
    (point,) = done.one("stepping_cuts")["points"]
    said = [e["text"] for e in done.of("log")]
    warned = done.log(SPEECH_MODEL_MISSING)
    assert len(warned) == 1 and warned[0]["level"] == "warning" and "vsg models fetch speech" in warned[0]["text"]
    assert "    [Tracks] Silero VAD not available — track validation skipped" in said
    assert point["tracks"] == [] and point["overlaps_speech"] is False
    # (the other look at the tracks, their level at the very place, needs no model)
    assert point["multitrack_residual"]["loudest_track"] == "eng_FLAC"
    listed = {m["id"]: m for m in run(app, "models").one("models")["models"]}
    assert listed["speech"]["said"] == "Not downloaded" and listed["speech"]["folder"] == str(app / ".config" / "models" / "silero_vad")


@needs_model
def test_every_track_is_asked_at_the_cut(made):
    folder, app = made
    place = app / ".config" / "models" / "silero_vad"
    place.mkdir(parents=True, exist_ok=True)
    shutil.copy2(MODEL, place / "silero_vad.jit")
    try:
        done = run(app, "stepping", "cuts", str(folder / "data.json"), str(folder / "source.mka"))
        assert done.status == "ok", done.events
        (point,) = done.one("stepping_cuts")["points"]
        said = [e["text"] for e in done.of("log")]
        assert not done.log(SPEECH_MODEL_MISSING) and not any("Silero VAD not available" in line for line in said)
        # the first track is silent where the cut falls (10.12 s); the second is noise there: loud, and no speech
        first, second = point["tracks"]
        assert (first["track"], first["speech"], first["status"]) == ("jpn_FLAC", False, "TRUE SILENCE") and first["db"] == -120.0
        assert (second["track"], second["speech"], second["status"]) == ("eng_FLAC", False, "CROSSFADE") and -25.0 < second["db"] < -10.0
        assert point["overlaps_speech"] is False and point["src2_time_s"] == 80959 / RATE
        assert "    [Tracks]     jpn_FLAC:  -120.0dB  VAD= clear  → TRUE SILENCE" in said
        assert any(line.startswith("    [Tracks]     eng_FLAC:   -1") and line.endswith("dB  VAD= clear  → CROSSFADE") for line in said)
        # the model is told to be there, whole
        listed = {m["id"]: m for m in run(app, "models", "verify").one("models")["models"]}
        assert listed["speech"]["said"] == "Installed" and [f["state"] for f in listed["speech"]["files"]] == ["verified"]
    finally:
        shutil.rmtree(app / ".config" / "models", ignore_errors=True)
