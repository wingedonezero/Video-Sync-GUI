"""Reference for source separation with an HTDemucs model (src/gpu/separate.cpp,
src/gpu/htdemucs.cpp, src/analysis/separation.cpp): the Python app's own code
and the audio-separator library it uses give the answers. Needs the GPU; run
by hand:

    cd tests/reference && HIP_VISIBLE_DEVICES=0 <python with the app's packages> gen_separation.py

Writes
  tests/data/separation_tiny/   a small HTDemucs model with made-up weights
                                (tiny.yaml and its weights file), in the form
                                the library reads
  tests/data/separation.json    what the stems of a window become ("finish"),
                                and whole separations with the small model
                                ("runs")
  tests/data/separation_plan.json   the windows a track is cut into, and the
                                time its separation may take

What runs here is the app's worker script (run_separation and the functions
under it, out of python/vsg_core/analysis/source_separation.py) and the
library's DemucsSeparator, apply_model, HTDemucs and stem writing. One thing
stands in for library code: the Separator class, which picks a model from the
library's list of downloads; the stand-in builds the DemucsSeparator for the
small model the way Separator.load_model does.

Three things are held still, as the native code has them:
  * the two shifts the library draws at random are 0 and half of the most;
  * attention uses plain matrix products, not the GPU library's own kernel;
  * for "finish", the model is skipped and the stems are given.

The values of "runs" depend on torch and on the card's own libraries; the
file records which made it.
"""

import base64
import hashlib
import importlib.metadata
import json
import logging
import os
import shutil
import sys
from pathlib import Path

os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")
for _name in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS"):  # as the app sets them
    os.environ.setdefault(_name, "1")
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

import numpy as np
import torch
from scipy.io import wavfile

import audio_separator.separator.uvr_lib_v5 as uvr
import audio_separator.separator.uvr_lib_v5.demucs.apply as apply
from audio_separator.separator.architectures.demucs_separator import DemucsSeparator

sys.path.insert(0, os.path.dirname(uvr.__file__))  # the library loads its models as "demucs.<module>"
from demucs.htdemucs import HTDemucs
from demucs.states import save_with_checksum

import separation_signal
from vsg_core.analysis.source_separation import SEPARATION_MODES, _WORKER_SCRIPT, _read_audio_file

DATA = ROOT / "tests" / "data"
TMP = ROOT / "build" / "gen-separation-tmp"  # on disk, never the system temp folder
MODEL_DIR = DATA / "separation_tiny"
RATE = 48000

assert torch.cuda.is_available(), "this reference is made on the GPU"
torch.zeros(1, device="cuda")
torch.cuda.set_per_process_memory_fraction(0.75, 0)  # this machine: 12 GiB of 16
torch.backends.cuda.enable_flash_sdp(False)
torch.backends.cuda.enable_mem_efficient_sdp(False)


class FixedShifts:
    """random.randint for apply_model: draw k of a call is k/2 of the most."""

    def __init__(self):
        self.drawn = 0

    def randint(self, low, high):
        value = (self.drawn % 2) * high // 2
        self.drawn += 1
        return value


apply.random = FixedShifts()

# the worker script's functions, without running it
worker = {"__name__": "separation_worker"}
exec(compile(_WORKER_SCRIPT, "worker.py", "exec"), worker)


class Demucs(DemucsSeparator):
    given = None  # stems to hand back in place of running the model: (4, 2, samples), in the model's order
    kept = []     # every window's stems as the model gave them, in the model's order

    def demix_demucs(self, mix):
        if Demucs.given is None:
            stems = super().demix_demucs(mix)
            Demucs.kept.append(np.ascontiguousarray(stems[[1, 0, 2, 3]], dtype="<f4"))  # (the library swaps the first two)
            return stems
        return Demucs.given[[1, 0, 2, 3]].copy()


class Shell:
    """Where the library's Separator stands in the worker script."""

    def __init__(self, output_dir, output_format, sample_rate, model_file_dir):
        self.output_dir, self.output_format, self.sample_rate, self.model_file_dir = output_dir, output_format, sample_rate, model_file_dir

    def load_model(self, model_filename):
        log = logging.getLogger("gen_separation")
        log.setLevel(logging.ERROR)
        self.inner = Demucs(arch_config={}, common_config={
            "logger": log, "log_level": logging.ERROR, "torch_device": torch.device("cuda"), "torch_device_cpu": torch.device("cpu"),
            "torch_device_mps": None, "onnx_execution_provider": None, "model_name": model_filename.split(".")[0],
            "model_path": os.path.join(self.model_file_dir, model_filename), "model_data": {}, "output_format": self.output_format,
            "output_bitrate": None, "output_dir": self.output_dir, "normalization_threshold": 0.9, "amplification_threshold": 0.0,
            "output_single_stem": None, "invert_using_spec": False, "sample_rate": self.sample_rate, "use_soundfile": False})

    def separate(self, path):
        return self.inner.separate(path)


worker["Separator"] = Shell


def b64(values) -> str:
    return base64.b64encode(np.ascontiguousarray(values, dtype="<f4").tobytes()).decode()


def app_separation(pcm, mode: str, window_seconds: int, context_seconds: int):
    """The app's separation of one mono signal: its answer, or how it failed."""
    work = TMP / "work"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    wavfile.write(work / "input.wav", RATE, np.ascontiguousarray(pcm, dtype=np.float32))
    try:
        with np.errstate(all="ignore"):
            path = worker["run_separation"]({"input_path": str(work / "input.wav"), "output_dir": str(work / "output"),
                                             "target_stem": SEPARATION_MODES[mode], "sample_rate": RATE, "model_filename": "tiny.yaml",
                                             "model_dir": str(MODEL_DIR), "chunk_seconds": window_seconds,
                                             "chunk_overlap_seconds": context_seconds})
        if not Path(path).exists():  # separate_audio: "Output file not found"
            return {"fails": "no file"}
        rate, separated = _read_audio_file(Path(path))
        assert rate == RATE and separated.dtype == np.float32 and separated.shape == (len(pcm),)
        return {"answer": separated}
    except Exception as error:  # the app then goes on with the audio as it was
        return {"fails": type(error).__name__}
    finally:
        shutil.rmtree(work, ignore_errors=True)


def python_windows(samples: int, rate: int, window_seconds: int, context_seconds: int) -> list[list[int]]:
    """The windows run_separation cuts a signal into: [start, end, from, to]
    each. Found by running it on a signal whose sample i is the number i, with
    the separation itself replaced by one that hands its input back with the
    window's number in the upper bits."""
    work = TMP / "plan"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    step = 1 << max(1, samples).bit_length()
    wavfile.write(work / "input.wav", rate, np.arange(samples, dtype=np.float32))
    calls = []

    def hands_back(separator, output_dir, input_path, target_stem, verbose=True):
        rate_read, x = wavfile.read(input_path)
        calls.append([int(x[0]) if len(x) else 0, len(x)])
        assert (len(calls) - 1) * step + samples < 2**24  # 32-bit floats hold these numbers exactly
        path = Path(output_dir) / "selected.wav"
        wavfile.write(path, rate_read, (x + step * (len(calls) - 1)).astype(np.float32))
        return str(path)

    real, real_shell = worker["_separate_file"], worker["Separator"]
    worker["_separate_file"] = hands_back
    worker["Separator"] = lambda **given: type("NoModel", (), {"load_model": lambda self, **k: None})()
    try:
        path = worker["run_separation"]({"input_path": str(work / "input.wav"), "output_dir": str(work / "output"), "target_stem": "Vocals",
                                         "sample_rate": rate, "model_filename": "tiny.yaml", "model_dir": None,
                                         "chunk_seconds": window_seconds, "chunk_overlap_seconds": context_seconds})
        out = wavfile.read(path)[1].astype(np.int64)
    finally:
        worker["_separate_file"], worker["Separator"] = real, real_shell
        shutil.rmtree(work, ignore_errors=True)
    assert len(out) == samples and np.array_equal(out % step, np.arange(samples))  # every sample is its own
    windows = []
    for number, (first, length) in enumerate(calls):
        own = np.nonzero(out // step == number)[0]
        start = int(own[0]) if len(own) else 0
        assert len(own) == 0 or np.array_equal(own, np.arange(start, start + len(own)))
        windows.append([start, start + len(own), first, first + length])
    return windows


def make_model() -> str:
    """A small HTDemucs with made-up weights, written as the library writes
    its own: half precision, the checksum in the file's name. The settings are
    the installed model's with fewer channels, a narrower transformer and a
    segment of 2 seconds."""
    shutil.rmtree(MODEL_DIR, ignore_errors=True)
    MODEL_DIR.mkdir(parents=True)
    settings = dict(
        sources=["drums", "bass", "other", "vocals"], audio_channels=2, samplerate=44100, segment=2, channels=8, channels_time=None,
        growth=2, nfft=4096, wiener_iters=0, end_iters=0, wiener_residual=False, cac=True, depth=4, rewrite=True, multi_freqs=[],
        multi_freqs_depth=3, freq_emb=0.2, emb_scale=10, emb_smooth=True, kernel_size=8, stride=4, time_stride=2, context=1,
        context_enc=0, norm_starts=4, norm_groups=4, dconv_mode=3, dconv_depth=2, dconv_comp=8, dconv_init=0.001, bottom_channels=32,
        t_layers=5, t_hidden_scale=4.0, t_heads=4, t_dropout=0.02, t_layer_scale=True, t_gelu=True, t_emb="sin", t_max_positions=10000,
        t_max_period=10000.0, t_weight_pos_embed=1.0, t_cape_mean_normalize=True, t_cape_augment=True,
        t_cape_glob_loc_scale=[5000.0, 1.0, 1.4], t_sin_random_shift=0, t_norm_in=True, t_norm_in_group=False, t_group_norm=False,
        t_norm_first=True, t_norm_out=True, t_weight_decay=0.0, t_lr=None, t_sparse_self_attn=False, t_sparse_cross_attn=False,
        t_mask_type="diag", t_mask_random_seed=42, t_sparse_attn_window=400, t_global_window=100, t_sparsity=0.95, t_auto_sparsity=False,
        t_cross_first=False, rescale=0.1)
    torch.manual_seed(20261114)
    model = HTDemucs(**settings)
    with torch.no_grad():
        # A new model's side branches start at almost nothing (scales of 0.0001) and its biases at 0:
        # a mistake in one would not show. Give them weight.
        for name, value in model.named_parameters():
            if name.endswith("scale"):
                value.uniform_(0.2, 0.6)
            elif name.endswith("bias"):
                value.normal_(0.0, 0.1)
    state = {name: value.to(device="cpu", dtype=torch.half) for name, value in model.state_dict().items()}
    save_with_checksum({"klass": HTDemucs, "args": (), "kwargs": settings, "state": state, "training_args": {}}, MODEL_DIR / "5e9a7a10.th")
    (weights,) = MODEL_DIR.glob("5e9a7a10-*.th")
    (MODEL_DIR / "tiny.yaml").write_text("models: ['5e9a7a10']\n", encoding="utf-8")
    return weights.name


def finish_cases() -> list[dict]:
    rng = np.random.default_rng(7)
    f32 = np.float32
    peak, silent = f32(0.9), f32(1e-6)

    def noise(samples, levels):
        return np.stack([rng.standard_normal((2, samples)).astype(f32) * f32(level) for level in levels])

    def with_peak(stems, stem, value):
        """That stem's largest sample made exactly `value` (its sign kept)."""
        wave = stems[stem]
        wave *= f32(0.5) * abs(value) / np.abs(wave).max()
        wave[1, wave.shape[1] // 3] = value
        return stems

    DRUMS, BASS, OTHER, VOCALS = 0, 1, 2, 3
    cases = {
        "usual": noise(240, [0.1, 0.2, 0.3, 0.25]),
        "loud_all": noise(240, [0.6, 0.7, 0.8, 0.9]),
        "loud_other": noise(240, [0.1, 0.1, 0.9, 0.1]),
        "far_too_loud": noise(240, [30, 40, 50, 60]),
        "quiet_all": noise(240, [1e-4, 2e-4, 3e-4, 1e-4]),
        # the peak rule's own edge: exactly 0.9 is left alone, the next number above it is lowered
        "peak_exactly": with_peak(with_peak(with_peak(noise(240, [0.2] * 4), BASS, peak), VOCALS, -peak), OTHER, peak),
        "peak_just_above": with_peak(with_peak(with_peak(noise(240, [0.2] * 4), BASS, np.nextafter(peak, f32(1))),
                                               VOCALS, -np.nextafter(peak, f32(1))), DRUMS, np.nextafter(peak, f32(1))),
        "peak_just_below": with_peak(with_peak(noise(240, [0.2] * 4), BASS, np.nextafter(peak, f32(0))), VOCALS, np.nextafter(peak, f32(0))),
        # a stem too quiet to be written
        "silent_vocals": noise(240, [0.1, 0.2, 0.3, 1e-9]),
        "silent_bass": noise(240, [0.1, 0.0, 0.3, 0.2]),
        "silent_drums_and_vocals": noise(240, [0.0, 0.2, 0.3, 0.0]),
        "silent_all": noise(240, [0.0, 0.0, 0.0, 0.0]),
        "silent_edge_exactly": with_peak(with_peak(noise(240, [0.2] * 4), OTHER, silent), VOCALS, -silent),
        "silent_edge_just_below": with_peak(with_peak(noise(240, [0.2] * 4), OTHER, np.nextafter(silent, f32(0))),
                                            VOCALS, np.nextafter(silent, f32(0))),
        "silent_edge_just_above": with_peak(with_peak(noise(240, [0.2] * 4), OTHER, np.nextafter(silent, f32(1))),
                                            VOCALS, np.nextafter(silent, f32(1))),
        "one_sample": noise(1, [0.1, 0.2, 0.3, 0.25]),
        "two_samples": noise(2, [0.1, 0.2, 0.3, 0.25]),
        # numbers that are not numbers: Python goes on with them, the native code refuses
        "not_a_number": noise(240, [0.1, 0.2, 0.3, 0.25]),
        "infinite": noise(240, [0.1, 0.2, 0.3, 0.25]),
    }
    # where the cut to 16 bits falls: numbers a hair to either side of a whole 16-bit step, both signs, both channels
    steps = np.arange(-120, 120, dtype=np.float64)
    near = np.stack([np.stack([((steps + a) / 32767).astype(f32), ((-steps + b) / 32767).astype(f32)])
                     for a, b in [(0.0, 0.5), (0.999, -0.999), (1e-4, -1e-4), (0.5, 0.25)]])
    cases["cut_towards_zero"] = near
    cases["not_a_number"][DRUMS, 0, 5] = np.nan
    cases["not_a_number"][VOCALS, 1, 7] = np.nan
    cases["infinite"][OTHER, 1, 9] = np.inf
    cases["infinite"][VOCALS, 0, 9] = -np.inf

    out = []
    for name, stems in cases.items():
        stems = np.ascontiguousarray(stems, dtype=f32)
        samples = stems.shape[2]
        entry = {"name": name, "samples": samples, "stems": b64(stems), "targets": {}}
        for mode in ("instrumental", "vocals"):
            Demucs.given = stems.copy()
            result = app_separation(np.full(samples, 0.25, dtype=f32), mode, 300, 15)
            Demucs.given = None
            if "answer" in result:
                result["answer"] = b64(result["answer"])
            # a stem with a number that is not finite is refused natively, whichever stems the target is made of
            if not np.isfinite(stems).all():
                result = {"python": result, "native": "not_finite"}
            entry["targets"][mode] = result
        out.append(entry)
    return out


def run_cases(weights: str) -> list[dict]:
    out = []
    for name, samples, window, context in [
        ("three_windows", 100000, 1, 1),   # longer than a window and its context: 1 s windows with 1 s of context
        ("one_pass", 60000, 1, 1),         # shorter than that; still several of the model's 2 s segments per run
        ("shorter_than_a_segment", 30000, 300, 15),
        ("shorter_than_the_shift", 9000, 300, 15),
        ("silent", 20000, 300, 15),        # the library refuses a file of zeros
        ("flat", 20000, 300, 15),          # no spread: the division by it gives no numbers, and a check inside the model fails
    ]:
        pcm = np.frombuffer(separation_signal.build(name, samples).tobytes(), dtype=np.float32)
        entry = {"name": name, "samples": samples, "windows": python_windows(samples, RATE, window, context), "targets": {}}
        for mode in ("instrumental", "vocals"):
            Demucs.kept.clear()
            result = app_separation(pcm, mode, window, context)
            if "answer" in result:
                answer = np.ascontiguousarray(result["answer"], dtype="<f4")
                result = {"sha256": hashlib.sha256(answer.tobytes()).hexdigest(), "first": [float(v).hex() for v in answer[:6]],
                          "largest": float(np.abs(answer).max()).hex(),
                          # the model's own numbers, before anything is cut to 16 bits: one digest per window
                          "stems_sha256": [hashlib.sha256(stems.tobytes()).hexdigest() for stems in Demucs.kept]}
                assert len(Demucs.kept) == len(entry["windows"])
            entry["targets"][mode] = result
            print(f"  {name} {mode}: {result}", flush=True)
        out.append(entry)
    return out


def python_timeout(samples: int, rate: int, timeout_seconds: int) -> dict:
    """The time separate_audio gives its worker for a track, and what it logs
    about it: it is run up to the point where it starts the worker."""
    import vsg_core.analysis.source_separation as module

    class Reached(Exception):
        pass

    seen, lines = {}, []
    real = module.subprocess.run

    def run(command, **given):
        if not str(command[1]).endswith("worker.py"):
            return real(command, **given)
        seen["timeout"] = given["timeout"]
        raise Reached

    module.subprocess.run = run
    try:
        module.separate_audio(np.zeros(samples, dtype=np.float32), rate, "vocals", "tiny.yaml", lines.append, "auto", timeout_seconds,
                              str(MODEL_DIR), str(TMP))
    finally:
        module.subprocess.run = real
    return {"seconds": seen["timeout"], "log": [line for line in lines if "timeout" in line.lower()]}


def plan_cases() -> list[dict]:
    out = []
    # the time a track's separation may take (the rate is 10 here: five minutes are 3,000 samples)
    for samples in (0, 1, 2999, 3000, 3001, 5999, 6000, 6001, 9001, 24000, 24001, 100000):
        for timeout in (-5, 0, 1, 7, 900, 3600, 7200, 9000):
            out.append({"op": "timeout", "samples": samples, "rate": 10, "timeout": timeout, "out": python_timeout(samples, 10, timeout)})
    for window, context in [(30, 5), (7, 3), (10, 15), (1, 1), (0, 15)]:
        sizes = sorted({0, 1, 2, window - 1, window, window + 1, window + context - 1, window + context, window + context + 1,
                        2 * window - 1, 2 * window, 2 * window + 1, 2 * window + context, 2 * window + context + 1, 3 * window,
                        3 * window + 1, 10 * window + 3, 500} - {-1})
        for samples in sizes:
            out.append({"op": "windows", "samples": samples, "window": window, "context": context,
                        "out": python_windows(samples, 1, window, context)})
    # the app's own numbers: five minutes and fifteen seconds at 48 kHz, lengths about the first cut (kept small: the rate is 8 here)
    for samples in (8 * 315, 8 * 315 + 1, 8 * 600, 8 * 600 + 1, 8 * 1500):
        out.append({"op": "windows", "samples": samples, "window": 8 * 300, "context": 8 * 15,
                    "out": python_windows(samples, 8, 300, 15)})
    return out


def main() -> None:
    TMP.mkdir(parents=True, exist_ok=True)
    weights = make_model()
    made_on = {"card": torch.cuda.get_device_name(0), "torch": torch.__version__,
               "audio_separator": importlib.metadata.version("audio-separator"), "numpy": np.__version__}
    finish = finish_cases()
    runs = run_cases(weights)
    (DATA / "separation.json").write_text(json.dumps({"made_on": made_on, "rate": RATE, "weights": f"separation_tiny/{weights}",
                                                     "finish": finish, "runs": runs}, indent=None, separators=(",", ":")) + "\n",
                                          encoding="utf-8")
    plan = plan_cases()
    (DATA / "separation_plan.json").write_text(json.dumps({"separation": True, "cases": plan}, separators=(",", ":")) + "\n", encoding="utf-8")
    shutil.rmtree(TMP, ignore_errors=True)
    print(f"{len(finish)} stem sets, {len(runs)} runs with the small model ({weights}), {len(plan)} cases of windows and time limits")


if __name__ == "__main__":
    main()
