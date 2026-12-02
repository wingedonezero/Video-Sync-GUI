"""Our FFmpeg has the `rubberband` filter (libs/rubberband, mk/rubberband.mk):
time stretching without a change of pitch. The Python app runs it for the
drift corrections and as one of stepping's ways to resample a segment;
nothing native uses it yet.

A four-second tone is stretched and squeezed: the samples that come out must
be as many as the tempo says, to the sample.

Not checked here, because it needs the FFmpeg the Python app is run with:
that one (the same FFmpeg, on the machine's librubberband 3.3.0, built on
FFTW and libsamplerate) gave the same samples to the bit for this tone at
tempo 1.25, plainly and with smoothing on, when the library was added
(4.0.0, 2026-12-02)."""

import subprocess

import pytest

from helpers import FFMPEG

RATE, SECONDS = 48000, 4


def stretched(ffmpeg, tempo: str) -> bytes:
    done = subprocess.run([str(ffmpeg), "-nostdin", "-v", "error", "-f", "lavfi", "-i", f"sine=d={SECONDS}:r={RATE}:f=440", "-af",
                           f"rubberband=tempo={tempo}", "-ac", "1", "-f", "s16le", "-"], capture_output=True)
    assert done.returncode == 0, done.stderr.decode()[-500:]
    return done.stdout


def test_our_ffmpeg_has_the_filter_and_carries_the_library_itself():
    filters = subprocess.run([str(FFMPEG), "-hide_banner", "-filters"], capture_output=True, text=True).stdout
    assert any(line.split()[1:2] == ["rubberband"] for line in filters.splitlines())
    linked = subprocess.run(["ldd", str(FFMPEG)], capture_output=True, text=True).stdout
    assert not any(name in linked for name in ("rubberband", "fftw", "samplerate"))  # inside the program, on its own FFT and resampler


@pytest.mark.parametrize("tempo, samples", [("1.25", 153600), ("0.8", 240000), ("1.0", 192000),
                                            # with the options the Python app's settings can add to the filter
                                            ("1.25:smoothing=on:pitchq=quality:transients=crisp", 153600)])
def test_a_tone_comes_out_as_long_as_the_tempo_says(tempo, samples):
    out = stretched(FFMPEG, tempo)
    assert len(out) == samples * 2
    assert any(out)  # sound, not silence
