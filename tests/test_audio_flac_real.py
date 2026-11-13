"""The FLAC finisher with the real ffmpeg and ffprobe (ours, next to vsg):
ground truth, not a comparison with the Python app.

A short source is made for each kind of audio, vsg audio-finish makes a FLAC
of it with a delay put into the samples, and the test decodes both files
itself and requires the FLAC's samples to be exactly the source's with the
delay applied: so many samples cut or so many zeros added, the end cut where
asked, a lossy source's samples cut to 24 bits. The file's tags and its own
header are read back too."""

import json
import struct
import subprocess

import pytest

from helpers import DIST, FFMPEG, vsg

FFPROBE = DIST / "ffprobe"
AUDIO_FINISH_FAILED = 606
TONES = "aevalsrc=0.4*sin(440*2*PI*t)+0.01*random(0)|0.3*sin(660*2*PI*t)+0.01*random(1):s=48000:d=1.5"

# name, ffmpeg's arguments for the source, the bits of a sample kept exactly (None: a lossy codec, cut to 24 bits).
# No 20-bit source: ffmpeg's FLAC encoder writes 24-bit whatever depth it is asked for, so none can be made here.
SOURCES = [
    ("pcm16.wav", ["-c:a", "pcm_s16le"], 16),
    ("pcm24.wav", ["-c:a", "pcm_s24le"], 24),
    ("lossless24.flac", ["-c:a", "flac", "-sample_fmt", "s32", "-bits_per_raw_sample", "24"], 24),
    ("lossy.ac3", ["-c:a", "ac3", "-b:a", "192k"], None),
    ("mono16.wav", ["-ac", "1", "-c:a", "pcm_s16le"], 16),
]


def run(*args):
    done = subprocess.run([str(a) for a in args], capture_output=True, timeout=120)
    assert done.returncode == 0, done.stderr.decode(errors="replace")[-2000:]
    return done.stdout


def decoded(path):
    """A file's samples as ffmpeg decodes them: signed 32-bit, channels interleaved."""
    return run(FFMPEG, "-v", "error", "-i", path, "-f", "s32le", "-c:a", "pcm_s32le", "-")


@pytest.fixture(scope="module")
def sources(tmp_path_factory):
    folder = tmp_path_factory.mktemp("flac_sources")
    for name, args, _ in SOURCES:
        run(FFMPEG, "-v", "error", "-f", "lavfi", "-i", TONES, *args, folder / name)
    return folder


@pytest.mark.parametrize("name,depth", [(name, depth) for name, _, depth in SOURCES])
@pytest.mark.parametrize("delay_ms,video_end_ns", [("-10.834789", None), ("5.5", None), ("0", None), ("-250", 1_000_000_000),
                                                   ("41.708333", 700_000_000)])
def test_the_flac_holds_the_source_with_the_delay_in_its_samples(config, sources, tmp_path, name, depth, delay_ms, video_end_ns):
    src, out = sources / name, tmp_path / "out.flac"
    event_run = vsg(config, "audio-finish", str(src), delay_ms, str(out), *([str(video_end_ns)] if video_end_ns else []))
    assert event_run.code == 0 and event_run.status == "ok", event_run.events
    event = event_run.one("audio_finish")
    assert event["ok"] and event["problems"] == [] and out.exists()

    channels, rate = event["channels"], event["rate"]
    frame = 4 * channels
    source = decoded(src)
    assert len(source) // frame == event["source_samples"]

    # the delay in whole samples, a half going away from zero
    delay_ns = round(float(delay_ms) * 1_000_000)
    magnitude = (2 * abs(delay_ns) * rate + 1_000_000_000) // 2_000_000_000
    shift = magnitude if delay_ns >= 0 else -magnitude
    assert event["samples"] == shift
    want = bytes(shift * frame) + source if shift >= 0 else source[-shift * frame:]
    if video_end_ns:
        want = want[: ((2 * video_end_ns * rate + 1_000_000_000) // 2_000_000_000) * frame]
    out_bits = depth or 24
    if depth is None:  # a lossy codec decodes to floating point: the FLAC keeps the top 24 bits of each sample
        want = b"".join(struct.pack("<i", v & -256) for (v,) in struct.iter_unpack("<i", want))
    assert event["requantized"] == (depth is None) and event["out_bits"] == out_bits
    got = decoded(out)
    assert len(got) // frame == event["output_samples"] == len(want) // frame
    assert got == want

    probed = json.loads(run(FFPROBE, "-v", "error", "-show_entries",
                            "format_tags:stream=sample_rate,channels,bits_per_raw_sample,channel_layout", "-of", "json", out))
    stream = probed["streams"][0]
    assert (int(stream["sample_rate"]), stream["channels"], int(stream["bits_per_raw_sample"])) == (rate, channels, out_bits)
    assert stream["channel_layout"] == ("mono" if channels == 1 else "stereo")
    tags = probed["format"]["tags"]
    assert tags["VSG_DELAY_MS"] == f"{float(delay_ms):.6f}"
    assert int(tags["VSG_SILENCE_SAMPLES_ADDED"]) == max(shift, 0) and int(tags["VSG_SAMPLES_TRIMMED_START"]) == max(-shift, 0)
    kept_before_cap = len(source) // frame + shift
    assert int(tags["VSG_SAMPLES_TRIMMED_END"]) == kept_before_cap - len(want) // frame
    assert list(tags) == ["VSG_DELAY_MS", "VSG_SILENCE_SAMPLES_ADDED", "VSG_SAMPLES_TRIMMED_START", "VSG_SAMPLES_TRIMMED_END",
                          "VSG_SOURCE_CODEC", "VSG_EDIT_PLAN"]
    assert [key for key, _ in event["tags"]] == list(tags)


def test_a_delay_that_removes_everything_leaves_no_file(config, sources, tmp_path):
    out = tmp_path / "out.flac"
    run_ = vsg(config, "audio-finish", str(sources / "pcm16.wav"), "-5000", str(out))
    assert run_.code == 1 and run_.status == "failed" and not out.exists()
    event = run_.one("audio_finish")
    assert not event["ok"] and event["output_samples"] == 0
    assert event["problems"] == ["the plan leaves no audio (source has 72000 samples per channel)"]
    assert run_.log(AUDIO_FINISH_FAILED)


def test_a_damaged_source_is_refused_not_encoded(config, sources, tmp_path):
    """Strict decoding: a FLAC source with a spoiled frame fails the track instead of losing the frame quietly."""
    data = bytearray((sources / "lossless24.flac").read_bytes())
    middle = len(data) // 2
    data[middle:middle + 64] = bytes(64)
    damaged, out = tmp_path / "damaged.flac", tmp_path / "out.flac"
    damaged.write_bytes(bytes(data))
    run_ = vsg(config, "audio-finish", str(damaged), "-10", str(out))
    assert run_.code == 1 and run_.status == "failed" and not out.exists() and not run_.of("audio_finish")
    assert any(e["text"].startswith("source does not decode cleanly: ffmpeg failed with exit code")
               for e in run_.log(AUDIO_FINISH_FAILED))


def test_what_is_not_audio_is_refused(config, tmp_path):
    junk, out = tmp_path / "junk.bin", tmp_path / "out.flac"
    junk.write_bytes(b"not audio at all" * 50)
    run_ = vsg(config, "audio-finish", str(junk), "0", str(out))
    assert run_.code == 1 and not out.exists()
    # ffprobe either refuses the file or finds no audio in it
    assert [e["text"] for e in run_.log(AUDIO_FINISH_FAILED)] in ([f"ffprobe failed on {junk}"], [f"no audio stream 0 in {junk}"])
