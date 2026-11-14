"""Reference for the GPU correlation (src/gpu/correlate.cpp): the Python app's
own methods, on its own torch and on the GPU, give the delay and the
confidence of every window. Needs the GPU; run by hand:

    cd tests/reference && HIP_VISIBLE_DEVICES=0 <python with the app's packages> gen_gpu_correlate.py

Writes tests/data/gpu_correlate.json. The signals are made by gpu_signals.py
and are not stored: the test builds them again.

The values depend on torch and on the card's own libraries; the file records
which made it. The same values came from the worker built against torch
2.12.1 and 2.14.1 on the card named in the file.
"""

import json
import os
import sys
from pathlib import Path

os.environ.setdefault("HIP_VISIBLE_DEVICES", "0")
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

import numpy as np
import torch

import gpu_signals
from vsg_core.analysis.correlation.methods.gcc_phat import GccPhat
from vsg_core.analysis.correlation.methods.scc import Scc

assert torch.cuda.is_available(), "this reference is made on the GPU"
torch.zeros(1, device="cuda")
torch.cuda.set_per_process_memory_fraction(0.75, 0)  # this machine: 12 GiB of 16

ALL = ["later", "earlier", "unrelated", "same", "silence_both", "silence_one", "constant", "square", "quiet", "clipped",
       "inverted", "not_a_number", "infinite"]
# A faint copy is found with a confidence between "noise" and "certain" only
# near one level, which depends on the window's length: a ladder around it.
FAINT = {1000: [2, 3, 4, 5, 6, 8, 10, 12], 4096: [4, 6, 8, 10, 12, 16, 20, 24], 48000: [16, 24, 32, 40, 48, 64, 80, 96],
         480000: [80, 110, 140, 180]}
REQUESTS = [  # window, rate, the SCC peak fit, kinds
    (1000, 48000, False, ALL), (1000, 48000, True, ALL),
    (4096, 44100, False, ALL), (4096, 44100, True, ALL),
    (48000, 48000, False, ALL), (48000, 48000, True, ALL),
    (480000, 48000, True, ["later", "unrelated"]),
]

requests = []
for window, rate, peak_fit, kinds in REQUESTS:
    kinds = kinds + [f"faint/{n}" for n in FAINT[window]]
    seed = f"w{window}"
    ref_a, tgt_a = gpu_signals.build(seed, window, kinds)
    ref, tgt = np.frombuffer(ref_a.tobytes(), dtype="<f4"), np.frombuffer(tgt_a.tobytes(), dtype="<f4")
    starts = gpu_signals.window_starts(window, len(kinds))
    runs = {"gcc_phat": {"delay_ms": [], "confidence": []}, "scc": {"delay_ms": [], "confidence": []}}
    for start in starts:
        r, t = ref[start:start + window], tgt[start:start + window]
        for name, method in (("gcc_phat", GccPhat()), ("scc", Scc(peak_fit=peak_fit))):
            delay, confidence = method.find_delay(r, t, rate)
            runs[name]["delay_ms"].append(float(delay).hex())
            runs[name]["confidence"].append(float(confidence).hex())
    requests.append({"seed": seed, "window": window, "rate": rate, "scc_peak_fit": peak_fit, "kinds": kinds,
                     "starts": starts, "runs": runs})
    between = sum(0 < float.fromhex(v) < 100 for v in runs["gcc_phat"]["confidence"])
    print(f"window {window} rate {rate} fit {peak_fit}: {len(starts)} windows, {between} GCC-PHAT confidences between 0 and 100")

out = ROOT / "tests" / "data" / "gpu_correlate.json"
out.write_text(json.dumps({"torch": torch.__version__, "device": torch.cuda.get_device_name(0), "requests": requests},
                          indent=1) + "\n", encoding="utf-8")
print(f"{out}: {len(requests)} requests, {sum(len(r['starts']) for r in requests)} windows, {out.stat().st_size} bytes")
