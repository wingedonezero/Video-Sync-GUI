"""Our FFmpeg has the SoX resampler (libs/soxr, mk/soxr.mk), which the
analysis decodes with when the setting analysis.use_soxr is on, as the Python
app does through an FFmpeg built with it.

A tone at 44.1 kHz is brought to 48 kHz. With the setting on, what `vsg
decode` gets must be what our ffmpeg gives when asked for that resampler
itself, and another thing than FFmpeg's own resampler gives. Where the
machine's ffmpeg has SoXR too (the Python app is run with such a one), its
samples must be the same to the bit: the library is the same release."""

import hashlib
import shutil
import subprocess

import pytest

from helpers import FFMPEG, vsg


@pytest.fixture(scope="module")
def tone(tmp_path_factory):
    path = tmp_path_factory.mktemp("soxr") / "tone44.wav"
    subprocess.run([str(FFMPEG), "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=5:r=44100:f=440", str(path)], check=True)
    return path


def resampled(ffmpeg, path, soxr: bool) -> bytes:
    args = [str(ffmpeg), "-nostdin", "-v", "error", "-i", str(path), "-map", "0:a:0", *(["-resampler", "soxr"] if soxr else []), "-ac", "1", "-ar", "48000",
            "-f", "f32le", "-"]
    done = subprocess.run(args, capture_output=True)
    assert done.returncode == 0, done.stderr.decode()[-500:]
    return done.stdout


def test_our_ffmpeg_is_built_with_soxr_and_carries_it_itself():
    build = subprocess.run([str(FFMPEG), "-hide_banner", "-buildconf"], capture_output=True, text=True).stdout
    assert "--enable-libsoxr" in build
    linked = subprocess.run(["ldd", str(FFMPEG)], capture_output=True, text=True).stdout
    assert "soxr" not in linked and "gomp" not in linked  # inside the program, and without OpenMP


def test_a_decode_uses_the_resampler_the_setting_names(config, tone):
    plain, sox = resampled(FFMPEG, tone, False), resampled(FFMPEG, tone, True)
    assert len(plain) == len(sox) == 240000 * 4 and plain != sox
    off = vsg(config, "decode", str(tone)).one("decoded")
    on = vsg(config, "--set", "analysis.use_soxr=true", "decode", str(tone))
    assert on.status == "ok" and on.one("decoded")["samples"] == off["samples"] == 240000
    assert off["sha256"] == hashlib.sha256(plain).hexdigest() and on.one("decoded")["sha256"] == hashlib.sha256(sox).hexdigest()
    assert any("-resampler soxr" in e["text"] for e in on.of("log")) and not any("-resampler" in e["text"] for e in vsg(config, "decode", str(tone)).of("log"))


def test_the_samples_are_those_of_the_machines_ffmpeg_with_soxr(tone):
    system = shutil.which("ffmpeg")
    if not system or "--enable-libsoxr" not in subprocess.run([system, "-hide_banner", "-buildconf"], capture_output=True, text=True).stdout:
        pytest.skip("the machine has no ffmpeg built with SoXR")
    assert resampled(system, tone, True) == resampled(FFMPEG, tone, True)
