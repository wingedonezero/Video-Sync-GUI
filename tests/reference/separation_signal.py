"""Made-up audio for the separation reference, built the same way by the
generator (gen_separation.py) and by the test (test_gpu_separate.py), so the
samples themselves need not be committed.

Only whole-number arithmetic and a fixed hash go into a sample (the noise of
gpu_signals.py), so every machine builds the same 32-bit floats. The level
changes every 4,000 samples, and some stretches are silent.
"""

from array import array

import gpu_signals


def build(name: str, n: int) -> array:
    """n mono samples as 32-bit floats."""
    if name == "silent":
        return array("f", [0.0] * n)
    if name == "flat":
        return array("f", [0.25] * n)
    values = gpu_signals.noise("separation/" + name, n)
    return array("f", [v * (((i // 4000) * 5 + 3) % 9) * 2.0**-17 for i, v in enumerate(values)])
