"""scipy.signal.butter(order, [low, high], btype="band") written out step by
step in plain float arithmetic, with the few maths functions it takes (tan,
sin, cos, hypot, a whole power) passed in.

Why: the native filter design (src/analysis/filtering.cpp) is this same
sequence of steps. With the system's functions passed in, this module gives
scipy's coefficients bit for bit (checked by gen_filters.py against scipy
itself, with numpy's AVX-512 code off). With correctly rounded functions
passed in it gives the reference the native code must equal.

Every step keeps numpy's own formula and order, because the last bit depends
on them:
  - a complex number times or divided by a real one is done as complex by
    complex (the real one gets a zero imaginary part);
  - complex division is Smith's method, as numpy's loop does it (so dividing
    by a real number multiplies by its reciprocal);
  - complex square root is the C library's method (glibc's csqrt);
  - a product of an array is taken left to right;
  - a polynomial from its roots is built by convolving with (1, -root), each
    output a dot product of at most two terms, summed the way the BLAS
    routine sums them (real products together, imaginary products together).
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Callable

Complex = tuple[float, float]


@dataclass(frozen=True)
class Functions:
    tan: Callable[[float], float]
    sin: Callable[[float], float]
    cos: Callable[[float], float]
    hypot: Callable[[float, float], float]
    power: Callable[[float, int], float]  # x ** n for a whole n >= 0
    square: Callable[[float], float]      # x ** 2


SYSTEM = Functions(math.tan, math.sin, math.cos, math.hypot, lambda x, n: x ** n, lambda x: x ** 2)


def c_mul(a: Complex, b: Complex) -> Complex:
    return (a[0] * b[0] - a[1] * b[1], a[0] * b[1] + a[1] * b[0])


def c_div(a: Complex, b: Complex) -> Complex:
    """numpy's complex division (Smith's method)."""
    if abs(b[0]) >= abs(b[1]):
        rat = b[1] / b[0]
        scl = 1.0 / (b[0] + b[1] * rat)
        return ((a[0] + a[1] * rat) * scl, (a[1] - a[0] * rat) * scl)
    rat = b[0] / b[1]
    scl = 1.0 / (b[1] + b[0] * rat)
    return ((a[0] * rat + a[1]) * scl, (a[1] * rat - a[0]) * scl)


def c_sqrt(z: Complex, f: Functions) -> Complex:
    """glibc's csqrt for ordinary values (no overflow or underflow scaling)."""
    re, im = z
    if im == 0.0:
        if re < 0.0:
            return (0.0, math.copysign(math.sqrt(-re), im))
        return (abs(math.sqrt(re)), math.copysign(0.0, im))
    if re == 0.0:
        r = math.sqrt(0.5 * abs(im))
        return (r, math.copysign(r, im))
    d = f.hypot(re, im)
    if re > 0.0:
        r = math.sqrt(0.5 * (d + re))
        s = 0.5 * (im / r)
    else:
        s = math.sqrt(0.5 * (d - re))
        r = abs(0.5 * (im / s))
    return (r, math.copysign(s, im))


def c_exp_unit(z: Complex, f: Functions) -> Complex:
    """exp of a number whose real part is zero: the C library gives (cos, sin) of the imaginary part."""
    assert z[0] == 0.0
    if abs(z[1]) > 2.2250738585072014e-308:
        return (f.cos(z[1]), f.sin(z[1]))
    return (1.0, z[1])


def dot(xs: list[Complex], ys: list[Complex]) -> Complex:
    """The BLAS dot product of complex vectors (no conjugate), as it sums short ones."""
    rr = ii = ri = ir = 0.0
    for x, y in zip(xs, ys):
        rr += x[0] * y[0]
        ii += x[1] * y[1]
        ri += x[0] * y[1]
        ir += x[1] * y[0]
    return (0.0 + (rr - ii), 0.0 + (ri + ir))


def poly(roots: list[Complex]) -> list[Complex]:
    """The polynomial with these roots, highest power first (numpy.convolve with (1, -root) for each)."""
    a: list[Complex] = [(1.0, 0.0)]
    for root in roots:
        v = [(1.0, 0.0), (-root[0], -root[1])]
        if len(v) > len(a):          # numpy.convolve puts the longer one first
            a, v = v, a
        rev = v[::-1]
        n1, n2 = len(a), len(rev)
        out = []
        for k in range(n1 + n2 - 1):  # full mode: every overlap of rev on a
            lo, hi = max(0, k - n2 + 1), min(n1 - 1, k)
            xs = a[lo:hi + 1]
            ys = [rev[i - (k - n2 + 1)] for i in range(lo, hi + 1)]
            out.append(dot(xs, ys))
        a = out
    return a


def butter_bandpass(order: int, low: float, high: float, f: Functions) -> tuple[list[float], list[float]]:
    """(b, a) of scipy.signal.butter(order, [low, high], btype="band"); low and high as fractions of Nyquist."""
    n = order
    # buttap: the poles of the analogue prototype, -exp(1j*pi*m/(2n)) for m = -n+1, -n+3, ..., n-1
    poles = []
    for m in range(-n + 1, n, 2):
        t = c_div(c_mul((0.0, math.pi), (float(m), 0.0)), (float(2 * n), 0.0))
        e = c_exp_unit(t, f)
        poles.append((-e[0], -e[1]))
    # the band edges warped for the bilinear transform (fs = 2)
    w0 = 4.0 * f.tan(math.pi * low / 2.0)
    w1 = 4.0 * f.tan(math.pi * high / 2.0)
    bw = w1 - w0
    wo = math.sqrt(w0 * w1)
    # lp2bp_zpk: each pole becomes two
    wo2 = f.square(wo)
    plus, minus = [], []
    for p in poles:
        p_lp = c_div(c_mul(p, (bw, 0.0)), (2.0, 0.0))
        squared = (p_lp[0] * p_lp[0] - p_lp[1] * p_lp[1], p_lp[0] * p_lp[1] + p_lp[1] * p_lp[0])
        root = c_sqrt((squared[0] - wo2, squared[1] - 0.0), f)
        plus.append((p_lp[0] + root[0], p_lp[1] + root[1]))
        minus.append((p_lp[0] - root[0], p_lp[1] - root[1]))
    p_bp = plus + minus
    k_bp = 1.0 * f.power(bw, n)
    # bilinear_zpk (fs2 = 4): n zeros at 0 become n at 1, and n more are added at -1
    fs2 = 4.0
    p_z = [c_div((fs2 + p[0], 0.0 + p[1]), (fs2 - p[0], 0.0 - p[1])) for p in p_bp]
    z_z = [c_div((fs2 + 0.0, 0.0 + 0.0), (fs2 - 0.0, 0.0 - 0.0))] * n + [(-1.0, 0.0)] * n
    num = (fs2 - 0.0, 0.0 - 0.0)
    for _ in range(n - 1):
        num = c_mul(num, (fs2 - 0.0, 0.0 - 0.0))
    den = (fs2 - p_bp[0][0], 0.0 - p_bp[0][1])
    for p in p_bp[1:]:
        den = c_mul(den, (fs2 - p[0], 0.0 - p[1]))
    k_z = k_bp * c_div(num, den)[0]
    # zpk2tf
    b = [k_z * c[0] for c in poly(z_z)]
    a = [c[0] for c in poly(p_z)]
    return b, a


def lfilter(b: list[float], a: list[float], x: list[float]) -> list[float]:
    """scipy.signal.lfilter for len(a) > 1: the transposed direct form II loop of its C code."""
    a0 = a[0]
    b = [v / a0 for v in b]
    a = [v / a0 for v in a]
    n = len(b)
    z = [0.0] * (n - 1)
    out = []
    for xn in x:
        yn = z[0] + b[0] * xn
        for i in range(n - 2):
            z[i] = z[i + 1] + xn * b[i + 1] - yn * a[i + 1]
        z[n - 2] = xn * b[n - 1] - yn * a[n - 1]
        out.append(yn)
    return out


# ---- the low-pass: scipy.signal.firwin(numtaps, cutoff) with its defaults ----


def pairwise_sum(a: list[float]) -> float:
    """numpy's sum of an array of floats: eight running sums for up to 128 values, halves above that."""
    n = len(a)
    if n < 8:
        total = 0.0
        for v in a:
            total += v
        return total
    if n <= 128:
        r = a[:8]
        i = 8
        while i < n - (n % 8):
            r = [r[j] + a[i + j] for j in range(8)]
            i += 8
        total = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]))
        for v in a[i:]:
            total += v
        return total
    half = n // 2
    half -= half % 8
    return pairwise_sum(a[:half]) + pairwise_sum(a[half:])


def linspace(start: float, stop: float, count: int) -> list[float]:
    """numpy.linspace(start, stop, count) for count > 1."""
    step = (stop - start) / (count - 1)
    values = [i * step + start for i in range(count)]
    values[-1] = stop
    return values


def firwin_lowpass(numtaps: int, cutoff: float, f: Functions) -> list[float]:
    """scipy.signal.firwin(numtaps, cutoff): a Hamming-windowed sinc, scaled to pass 0 Hz at exactly 1.
    cutoff as a fraction of Nyquist; numtaps >= 1."""
    eps = 2.220446049250313e-16
    alpha = 0.5 * (numtaps - 1)
    m = [float(i) - alpha for i in range(numtaps)]
    h = []
    for mv in m:
        x = math.pi * (cutoff * mv)
        y = x if x != 0.0 else eps            # numpy.sinc: sin(pi x) / (pi x), with 0 replaced by a tiny number
        h.append((0.0 + cutoff * (f.sin(y) / y)) - 0.0 * (f.sin(eps) / eps))
    if numtaps > 1:                             # the Hamming window: 0.54 + 0.46 cos over -pi..pi
        fac = linspace(-math.pi, math.pi, numtaps)
        a1 = 1.0 - 0.54
        win = [(0.0 + 0.54 * f.cos(0.0 * t)) + a1 * f.cos(1.0 * t) for t in fac]
    else:
        win = [1.0]
    h = [hv * wv for hv, wv in zip(h, win)]
    s = pairwise_sum([hv * f.cos(math.pi * mv * 0.0) for hv, mv in zip(h, m)])
    return [hv / s for hv in h]


def fir_filter(h: list[float], x: list[float]) -> list[float]:
    """y[k] = sum of h[j] * x[k - j], each sum taken in order of the input samples (oldest first).

    The Python app gets this from numpy.convolve, whose dot products are BLAS's: summed in an order that
    depends on the CPU. This plain order is the native filter's definition; it is not scipy's bits."""
    n = len(h)
    out = []
    for k in range(len(x)):
        total = 0.0
        for i in range(max(0, k - n + 1), k + 1):
            total += x[i] * h[k - i]
        out.append(total)
    return out
