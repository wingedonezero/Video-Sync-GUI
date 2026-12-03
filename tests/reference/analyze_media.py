"""The made-up files a job's analysis is tried on, built the same way by the
reference script (gen_analyze.py) and by the test (test_gpu_analyze.py), so
the files themselves need not be committed.

Every file is a short Matroska file: a picture track (the same in all but
one) and audio tracks made of gpu_signals' noise, which is whole-number
arithmetic and a fixed hash. One track is that noise as it is; the others are
it moved by a known number of samples, so the delay the analysis has to find
is known. The audio is stored as PCM, so what is decoded is the samples
written here.

build(folder, ffmpeg, mkvmerge) makes them all; CASES says which sources and
settings each case runs with, SOURCE_SETTINGS what a case's job is told of
its sources.
"""

import subprocess
import sys
import wave
from array import array
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gpu_signals  # noqa: E402

RATE = 48000
SECONDS = 40
N = SECONDS * RATE


def ms(value: float) -> int:
    """Milliseconds as samples."""
    return round(value * RATE / 1000)


def write_wav(path: Path, samples: list[int]) -> None:
    data = array("h", samples)
    if sys.byteorder == "big":
        data.byteswap()
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(data.tobytes())


def build(folder: Path, ffmpeg: Path, mkvmerge: str = "mkvmerge") -> None:
    folder.mkdir(parents=True, exist_ok=True)
    parts = folder / "parts"
    parts.mkdir(exist_ok=True)

    def run(*args) -> None:
        done = subprocess.run([str(a) for a in args], capture_output=True, text=True)
        assert done.returncode in (0, 1), f"{args[0]} failed: {done.stdout[-600:]}{done.stderr[-600:]}"  # (mkvmerge: 1 is a warning)

    # the pictures: forty seconds of a moving test picture, and the same starting half a second in
    for name, skip in (("video", 0), ("video_late", 12)):
        run(ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=d={SECONDS}:s=320x240:r=24", "-vf", f"trim=start_frame={skip},setpts=PTS-STARTPTS",
            "-c:v", "mpeg4", "-q:v", "4", "-an", parts / f"{name}.mkv")

    one = gpu_signals.noise("analyze-one", N)
    two = gpu_signals.noise("analyze-two", N)
    stepped = gpu_signals.shifted(one, ms(100))
    stepped[20 * RATE:] = gpu_signals.shifted(one, ms(300))[20 * RATE:]  # 100 ms late for twenty seconds, then 300 ms late
    wobbly = gpu_signals.shifted(one, ms(250))
    wobbly[14 * RATE:26 * RATE] = gpu_signals.shifted(one, ms(252.5))[14 * RATE:26 * RATE]  # 250 ms late, but 252.5 ms for twelve seconds
    sounds = {
        "one": one, "two": two,
        "one_250_later": gpu_signals.shifted(one, ms(250)), "one_80_earlier": gpu_signals.shifted(one, -ms(80)),
        "one_100_later": gpu_signals.shifted(one, ms(100)), "two_300_later": gpu_signals.shifted(two, ms(300)),
        "one_stepped": stepped, "one_wobbly": wobbly,
    }
    for name, samples in sounds.items():
        write_wav(parts / f"{name}.wav", samples)

    def mux(name: str, video: str | None, tracks: list[tuple[str, str, int]]) -> None:
        """tracks: (sound, language, container delay in ms)."""
        args = [mkvmerge, "-q", "-o", folder / name]
        if video:
            args += [parts / f"{video}.mkv"]
        for sound, language, delay in tracks:
            args += ["--language", f"0:{language}", *(["--sync", f"0:{delay}"] if delay else []), parts / f"{sound}.wav"]
        run(*args)

    mux("ref.mkv", "video", [("one", "jpn", 0)])
    mux("later.mkv", "video", [("one_250_later", "eng", 0)])
    mux("earlier.mkv", "video", [("one_80_earlier", "eng", 0)])
    mux("ref_container.mkv", "video", [("one", "jpn", 120)])           # its audio starts 120 ms into the file
    mux("ref_two_tracks.mkv", "video", [("one", "jpn", 0), ("two", "eng", 40)])
    mux("two_tracks.mkv", "video", [("one_100_later", "eng", 0), ("two_300_later", "jpn", 0)])
    mux("no_audio.mkv", "video", [])
    mux("audio_only.mka", None, [("one_250_later", "und", 0)])
    mux("other.mkv", "video", [("two", "eng", 0)])                     # nothing in common with ref
    mux("stepped.mkv", "video", [("one_stepped", "eng", 0)])
    mux("wobbly.mkv", "video", [("one_wobbly", "eng", 0)])
    mux("late_pictures.mkv", "video_late", [("one", "eng", 0)])
    (folder / "no_media.mkv").write_text("This is no media file, whatever its name says.\n" * 40, encoding="utf-8")


# name, the sources (Source 1 first), settings that differ from the defaults (by their native names)
CASES: list[tuple[str, list[str], dict[str, str]]] = [
    ("one source later", ["ref.mkv", "later.mkv"], {}),
    ("one source earlier", ["ref.mkv", "earlier.mkv"], {}),
    ("negative delays allowed", ["ref.mkv", "later.mkv"], {"analysis.sync_mode": "allow_negative"}),
    ("three sources", ["ref.mkv", "later.mkv", "earlier.mkv"], {}),
    ("Source 1 only", ["ref.mkv"], {}),
    ("Source 1's audio has a container delay", ["ref_container.mkv", "later.mkv"], {}),
    ("first tracks of files with two", ["ref_two_tracks.mkv", "two_tracks.mkv"], {}),
    ("tracks by language", ["ref_two_tracks.mkv", "two_tracks.mkv"], {"analysis.lang_source1": "eng", "analysis.lang_others": "jpn"}),
    ("a language in two letters", ["ref_two_tracks.mkv", "two_tracks.mkv"], {"analysis.lang_source1": "en", "analysis.lang_others": "ja"}),
    ("a language no track has", ["ref_two_tracks.mkv", "two_tracks.mkv"], {"analysis.lang_source1": "fra", "analysis.lang_others": "ger"}),
    ("a source without audio", ["ref.mkv", "no_audio.mkv", "later.mkv"], {}),
    ("a source that is only audio", ["ref.mkv", "audio_only.mka"], {}),
    ("Source 1 without audio", ["no_audio.mkv", "later.mkv"], {}),
    ("nothing in common", ["ref.mkv", "other.mkv"], {}),
    ("delays in steps, correction off", ["ref.mkv", "stepped.mkv"], {}),
    ("delays in steps, correction on", ["ref.mkv", "stepped.mkv"], {"analysis.stepping_enabled": "true"}),
    ("another method and another way to choose", ["ref.mkv", "later.mkv"], {"analysis.correlation_method": "Standard Correlation (SCC)",
                                                                           "analysis.delay_selection_mode": "Average"}),
    ("by the pictures", ["ref.mkv", "late_pictures.mkv"], {"analysis.correlation_method": "VideoDiff"}),
    ("a delay that varies", ["ref.mkv", "wobbly.mkv", "later.mkv"], {}),
    ("any variance at all is reported", ["ref.mkv", "wobbly.mkv", "stepped.mkv"], {"analysis.sync_stability_variance_threshold": "0.0",
                                                                               "analysis.sync_stability_outlier_mode": "any"}),
    ("stability is not looked at", ["ref.mkv", "later.mkv"], {"analysis.sync_stability_enabled": "false"}),
    ("a source that is no media file", ["ref.mkv", "no_media.mkv", "later.mkv"], {}),
    ("Source 1 is no media file", ["no_media.mkv", "later.mkv"], {}),
    # with what a job's set-up says of its sources (SOURCE_SETTINGS below)
    ("a reference track and the sources' tracks chosen for the job", ["ref_two_tracks.mkv", "two_tracks.mkv", "other.mkv"], {}),
    ("a source's track chosen, Source 1's by its language", ["ref_two_tracks.mkv", "two_tracks.mkv"], {"analysis.lang_source1": "eng"}),
    ("a source's track chosen that it has not", ["ref.mkv", "two_tracks.mkv"], {}),
    ("a reference track chosen that Source 1 has not", ["ref.mkv", "later.mkv"], {}),
    ("source separation asked for a source, with no separation mode set", ["ref.mkv", "later.mkv", "earlier.mkv"], {}),
]

# What the job's set-up says of its sources, for the cases that have it: which audio track of a source is measured
# (its place among the source's audio tracks), and whether the two are separated first.
SOURCE_SETTINGS: dict[str, dict[str, dict]] = {
    # Source 1's second track ("two", 40 ms into the file) against the second of Source 2 (it, 300 ms later) and the only one of Source 3 (it)
    "a reference track and the sources' tracks chosen for the job": {"Source 1": {"correlation_ref_track": 1},
                                                                     "Source 2": {"correlation_source_track": 1, "use_source_separation": False},
                                                                     "Source 3": {"correlation_source_track": 0, "use_source_separation": False}},
    "a source's track chosen, Source 1's by its language": {"Source 2": {"correlation_source_track": 1, "use_source_separation": False}},
    "a source's track chosen that it has not": {"Source 2": {"correlation_source_track": 5, "use_source_separation": False}},
    "a reference track chosen that Source 1 has not": {"Source 1": {"correlation_ref_track": 3}},
    "source separation asked for a source, with no separation mode set": {"Source 3": {"correlation_source_track": None, "use_source_separation": True}},
}

# The Python app's name of a native setting used above.
PYTHON_NAMES = {
    "analysis.sync_mode": "sync_mode", "analysis.lang_source1": "analysis_lang_source1", "analysis.lang_others": "analysis_lang_others",
    "analysis.stepping_enabled": "stepping_enabled", "analysis.correlation_method": "correlation_method",
    "analysis.delay_selection_mode": "delay_selection_mode",
    "analysis.sync_stability_variance_threshold": "sync_stability_variance_threshold",
    "analysis.sync_stability_outlier_mode": "sync_stability_outlier_mode", "analysis.sync_stability_enabled": "sync_stability_enabled",
}
