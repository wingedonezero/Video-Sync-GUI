#include "analysis/filtering.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>

#include "base/crmath.h"
#include "base/npmath.h"

namespace vsg::analysis {

namespace {

// A complex number as numpy holds it. The operations below are numpy's own
// formulas, each kept as it is: the last bit of a coefficient depends on them.
struct C {
    double re, im;
};

C mul(C a, C b) {
    return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
}

// Smith's method, as numpy's division loop does it. Dividing by a real
// number therefore multiplies by its reciprocal.
C div(C a, C b) {
    if (std::fabs(b.re) >= std::fabs(b.im)) {
        const double rat = b.im / b.re;
        const double scl = 1.0 / (b.re + b.im * rat);
        return {(a.re + a.im * rat) * scl, (a.im - a.re * rat) * scl};
    }
    const double rat = b.re / b.im;
    const double scl = 1.0 / (b.im + b.re * rat);
    return {(a.re * rat + a.im) * scl, (a.im * rat - a.re) * scl};
}

// The C library's method (glibc's csqrt) for ordinary values.
C csqrt(C z) {
    if (z.im == 0.0) {
        if (z.re < 0.0) return {0.0, std::copysign(std::sqrt(-z.re), z.im)};
        return {std::fabs(std::sqrt(z.re)), std::copysign(0.0, z.im)};
    }
    if (z.re == 0.0) {
        const double r = std::sqrt(0.5 * std::fabs(z.im));
        return {r, std::copysign(r, z.im)};
    }
    const double d = cr::hypot(z.re, z.im);
    double r, s;
    if (z.re > 0.0) {
        r = std::sqrt(0.5 * (d + z.re));
        s = 0.5 * (z.im / r);
    } else {
        s = std::sqrt(0.5 * (d - z.re));
        r = std::fabs(0.5 * (z.im / s));
    }
    return {r, std::copysign(s, z.im)};
}

// The BLAS dot product of short complex vectors (no conjugate): the four
// kinds of product are summed apart, then combined.
C dot(const C *x, const C *y, size_t n) {
    double rr = 0, ii = 0, ri = 0, ir = 0;
    for (size_t i = 0; i < n; i++) {
        rr += x[i].re * y[i].re;
        ii += x[i].im * y[i].im;
        ri += x[i].re * y[i].im;
        ir += x[i].im * y[i].re;
    }
    return {0.0 + (rr - ii), 0.0 + (ri + ir)};
}

// The polynomial with these roots, highest power first: numpy.convolve with
// (1, -root) for each root in turn.
std::vector<C> poly(const std::vector<C> &roots) {
    std::vector<C> a = {{1.0, 0.0}};
    for (const C &root : roots) {
        std::vector<C> v = {{1.0, 0.0}, {-root.re, -root.im}};
        if (v.size() > a.size()) std::swap(a, v); // numpy.convolve puts the longer one first
        const std::vector<C> rev(v.rbegin(), v.rend());
        const size_t n1 = a.size(), n2 = rev.size();
        std::vector<C> out;
        for (size_t k = 0; k < n1 + n2 - 1; k++) { // every overlap of rev on a
            const size_t lo = k + 1 > n2 ? k + 1 - n2 : 0;
            const size_t hi = std::min(n1 - 1, k);
            // a[lo..hi] against the part of rev that lies over it
            out.push_back(dot(&a[lo], &rev[lo + n2 - 1 - k], hi - lo + 1));
        }
        a = std::move(out);
    }
    return a;
}

std::unexpected<Error> refused(std::string text) {
    return fail(Msg::AnalysisFilterInvalid, std::move(text));
}

} // namespace

Result<FilterCoefficients> butter_bandpass(int64_t order, double low, double high) {
    // scipy's checks, in its order and with its words.
    if (low <= 0 || high <= 0) return refused("filter critical frequencies must be greater than 0");
    if (!(low < high)) return refused("Wn[0] must be less than Wn[1]");
    if (order < 0) return refused("Filter order must be a nonnegative integer");
    if (low >= 1 || high >= 1) return refused("Digital filter critical frequencies must be 0 < Wn < 1");
    const size_t n = static_cast<size_t>(order);
    if (n == 0) return FilterCoefficients{{1.0}, {1.0}}; // no poles: the signal passes as it is
    const double pi = std::numbers::pi;

    // The poles of the analogue prototype: -exp(1j*pi*m/(2n)) for m = -n+1, -n+3, ..., n-1.
    std::vector<C> poles;
    for (int64_t m = -order + 1; m < order; m += 2) {
        const C t = div(mul({0.0, pi}, {static_cast<double>(m), 0.0}), {static_cast<double>(2 * order), 0.0});
        // exp of a number with no real part: (cos, sin) of the imaginary part
        const C e = std::fabs(t.im) > 2.2250738585072014e-308 ? C{cr::cos(t.im), cr::sin(t.im)} : C{1.0, t.im};
        poles.push_back({-e.re, -e.im});
    }
    // The band edges, warped for the bilinear transform (sample rate 2).
    const double w0 = 4.0 * cr::tan(pi * low / 2.0);
    const double w1 = 4.0 * cr::tan(pi * high / 2.0);
    const double bw = w1 - w0;
    const double wo = std::sqrt(w0 * w1);
    const double wo2 = wo * wo;
    // Low-pass to band-pass: each pole becomes two.
    std::vector<C> p_bp(2 * n);
    for (size_t i = 0; i < n; i++) {
        const C p_lp = div(mul(poles[i], {bw, 0.0}), {2.0, 0.0});
        const C squared = {p_lp.re * p_lp.re - p_lp.im * p_lp.im, p_lp.re * p_lp.im + p_lp.im * p_lp.re};
        const C root = csqrt({squared.re - wo2, squared.im - 0.0});
        p_bp[i] = {p_lp.re + root.re, p_lp.im + root.im};
        p_bp[n + i] = {p_lp.re - root.re, p_lp.im - root.im};
    }
    const double k_bp = 1.0 * cr::pow(bw, static_cast<double>(order));
    // The bilinear transform (twice the sample rate: 4). The n zeros at 0
    // land on 1, and n more are added at -1.
    const double fs2 = 4.0;
    std::vector<C> p_z, z_z;
    for (const C &p : p_bp) p_z.push_back(div({fs2 + p.re, 0.0 + p.im}, {fs2 - p.re, 0.0 - p.im}));
    for (size_t i = 0; i < n; i++) z_z.push_back(div({fs2 + 0.0, 0.0 + 0.0}, {fs2 - 0.0, 0.0 - 0.0}));
    for (size_t i = 0; i < n; i++) z_z.push_back({-1.0, 0.0});
    C num = {fs2 - 0.0, 0.0 - 0.0};
    for (size_t i = 1; i < n; i++) num = mul(num, {fs2 - 0.0, 0.0 - 0.0});
    C den = {fs2 - p_bp[0].re, 0.0 - p_bp[0].im};
    for (size_t i = 1; i < p_bp.size(); i++) den = mul(den, {fs2 - p_bp[i].re, 0.0 - p_bp[i].im});
    const double k_z = k_bp * div(num, den).re;

    FilterCoefficients out;
    for (const C &c : poly(z_z)) out.b.push_back(k_z * c.re);
    for (const C &c : poly(p_z)) out.a.push_back(c.re);
    return out;
}

std::vector<float> lfilter(const FilterCoefficients &filter, std::span<const float> x) {
    // scipy's loop (transposed direct form II), the coefficients divided by a[0] once.
    const size_t n = std::max(filter.b.size(), filter.a.size());
    std::vector<double> b(n, 0.0), a(n, 0.0);
    const double a0 = filter.a.empty() ? 1.0 : filter.a[0];
    for (size_t i = 0; i < filter.b.size(); i++) b[i] = filter.b[i] / a0;
    for (size_t i = 0; i < filter.a.size(); i++) a[i] = filter.a[i] / a0;
    std::vector<float> out(x.size());
    if (n == 0) return out;
    if (n == 1) {
        for (size_t k = 0; k < x.size(); k++) out[k] = static_cast<float>(static_cast<double>(x[k]) * b[0]);
        return out;
    }
    std::vector<double> z(n - 1, 0.0);
    for (size_t k = 0; k < x.size(); k++) {
        const double xn = x[k];
        const double yn = z[0] + b[0] * xn;
        for (size_t i = 0; i + 2 < n; i++) z[i] = z[i + 1] + xn * b[i + 1] - yn * a[i + 1];
        z[n - 2] = xn * b[n - 1] - yn * a[n - 1];
        out[k] = static_cast<float>(yn);
    }
    return out;
}

std::vector<Note> apply_bandpass(std::vector<float> &waveform, int64_t sample_rate, double lowcut, double highcut,
                                 int64_t order) {
    auto failed = [](const std::string &why) {
        return std::vector<Note>{
            {LogLevel::Warning, Msg::AnalysisFilterInvalid,
             std::format("[FILTER WARNING] Band-pass filter failed ({}), using unfiltered waveform", why)}};
    };
    const double nyquist = 0.5 * static_cast<double>(sample_rate);
    if (nyquist == 0.0) return failed("float division by zero"); // Python's words for it
    const auto filter = butter_bandpass(order, lowcut / nyquist, highcut / nyquist);
    if (!filter) return failed(filter.error().text);
    waveform = lfilter(*filter, waveform);
    return {};
}

Result<std::vector<double>> firwin_lowpass(int64_t numtaps, double cutoff) {
    if (cutoff <= 0 || cutoff >= 1) // (not-a-number passes, as in scipy, and gives not-a-number taps)
        return fail(Msg::AnalysisFilterInvalid,
                    "Invalid cutoff frequency: frequencies must be greater than 0 and less than fs/2.");
    if (numtaps <= 0)
        return fail(Msg::AnalysisFilterInvalid, std::format("Parameter Nx={} is not a positive integer", numtaps));
    const size_t n = static_cast<size_t>(numtaps);
    const double pi = std::numbers::pi;
    const double eps = 2.220446049250313e-16;
    const double alpha = 0.5 * static_cast<double>(numtaps - 1);
    std::vector<double> m(n), h(n);
    for (size_t i = 0; i < n; i++) {
        m[i] = static_cast<double>(i) - alpha;
        // numpy.sinc: sin(pi x) / (pi x), with 0 replaced by a tiny number
        const double x = pi * (cutoff * m[i]);
        const double y = x != 0.0 ? x : eps;
        h[i] = (0.0 + cutoff * (cr::sin(y) / y)) - 0.0 * (cr::sin(eps) / eps);
    }
    if (n > 1) {
        // The Hamming window, 0.54 + 0.46 cos, over numpy.linspace(-pi, pi, n).
        const double step = (pi - -pi) / static_cast<double>(n - 1);
        const double a1 = 1.0 - 0.54;
        for (size_t i = 0; i < n; i++) {
            const double t = i + 1 == n ? pi : static_cast<double>(i) * step + -pi;
            h[i] *= (0.0 + 0.54 * cr::cos(0.0 * t)) + a1 * cr::cos(1.0 * t);
        }
    }
    std::vector<double> scaled(n);
    for (size_t i = 0; i < n; i++) scaled[i] = h[i] * cr::cos(pi * m[i] * 0.0);
    const double s = np::sum(scaled); // numpy's sum, not a plain loop
    for (double &v : h) v /= s;
    return h;
}

std::vector<float> fir_filter(std::span<const double> h, std::span<const float> x) {
    const size_t n = h.size();
    std::vector<float> out(x.size());
    for (size_t k = 0; k < x.size(); k++) {
        double total = 0.0;
        for (size_t i = k + 1 > n ? k + 1 - n : 0; i <= k; i++) total += static_cast<double>(x[i]) * h[k - i];
        out[k] = static_cast<float>(total);
    }
    return out;
}

std::vector<Note> apply_lowpass(std::vector<float> &waveform, int64_t sample_rate, int64_t cutoff_hz,
                                int64_t num_taps) {
    if (cutoff_hz <= 0) return {};
    auto failed = [](const std::string &why) {
        return std::vector<Note>{
            {LogLevel::Warning, Msg::AnalysisFilterInvalid,
             std::format("[FILTER WARNING] Low-pass filter failed ({}), using unfiltered waveform", why)}};
    };
    const double nyquist = static_cast<double>(sample_rate) / 2;
    const double hz = std::min(static_cast<double>(cutoff_hz), nyquist - 1);
    if (nyquist == 0.0) return failed("float division by zero"); // Python's words for it
    const auto taps = firwin_lowpass(num_taps, hz / nyquist);
    if (!taps) return failed(taps.error().text);
    if (waveform.empty()) return failed("v cannot be empty"); // numpy.convolve's refusal
    waveform = fir_filter(*taps, waveform);
    return {};
}

std::vector<Note> apply_filtering(std::vector<float> &ref, std::vector<float> &tgt, int64_t sample_rate,
                                  const FilterSettings &settings) {
    std::vector<Note> log;
    auto add = [&log](std::vector<Note> notes) { log.insert(log.end(), notes.begin(), notes.end()); };
    if (settings.filtering_method == "Dialogue Band-Pass Filter") {
        log.push_back({LogLevel::Info, Msg::None, "Applying Dialogue Band-Pass filter..."});
        for (std::vector<float> *signal : {&ref, &tgt})
            add(apply_bandpass(*signal, sample_rate, settings.filter_bandpass_lowcut_hz,
                               settings.filter_bandpass_highcut_hz, settings.filter_bandpass_order));
    } else if (settings.filtering_method == "Low-Pass Filter" && settings.audio_bandlimit_hz > 0) {
        log.push_back({LogLevel::Info, Msg::None,
                       std::format("Applying Low-Pass filter at {} Hz...", settings.audio_bandlimit_hz)});
        for (std::vector<float> *signal : {&ref, &tgt})
            add(apply_lowpass(*signal, sample_rate, settings.audio_bandlimit_hz, settings.filter_lowpass_taps));
    }
    return log;
}

} // namespace vsg::analysis
