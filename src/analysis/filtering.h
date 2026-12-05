// Filters applied to decoded audio before correlation. Port of the Python
// app's python/vsg_core/analysis/correlation/filtering.py, which leans on
// scipy: the band-pass is scipy.signal.butter and scipy.signal.lfilter.
//
// The design (butter_bandpass) is scipy's own sequence of steps, in its
// order, with numpy's formulas for each (see tests/reference/filter_design.py,
// which is the same steps in Python and is checked against scipy itself).
// The maths functions on the way (tan, sin, cos, hypot, a power) are the
// correctly rounded ones of base/crmath.h, so the coefficients are the same
// on every machine. scipy's own are not: its tan depends on whether the CPU
// has AVX-512, and numpy's complex arithmetic on whether it has a fused
// multiply-add. Where scipy's functions happen to be right in the last digit
// and its arithmetic plain, its coefficients are these to the bit.

#ifndef VSG_ANALYSIS_FILTERING_H
#define VSG_ANALYSIS_FILTERING_H

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "analysis/note.h"
#include "base/error.h"

namespace vsg::analysis {

// A filter as scipy gives it: y[n] = (b[0] x[n] + b[1] x[n-1] + ... - a[1] y[n-1] - ...) / a[0].
struct FilterCoefficients {
    std::vector<double> b, a;
};

// scipy.signal.butter(order, [low, high], btype="band"): a Butterworth
// band-pass. low and high are fractions of the Nyquist frequency. Refused
// (AnalysisFilterInvalid) with scipy's own words for values scipy refuses.
Result<FilterCoefficients> butter_bandpass(int64_t order, double low, double high);

// scipy.signal.lfilter(b, a, x) on 32-bit samples: worked in 64-bit floats,
// each result rounded to 32 bits.
std::vector<float> lfilter(const FilterCoefficients &filter, std::span<const float> x);

// The band-pass that keeps dialogue frequencies, applied in place. When the
// filter cannot be made the samples are left as they are and the log says
// why, as the Python app does.
std::vector<Note> apply_bandpass(std::vector<float> &waveform, int64_t sample_rate, double lowcut, double highcut,
                                 int64_t order);

// scipy.signal.firwin(numtaps, cutoff) with its defaults: a low-pass of that
// many taps, a sinc under a Hamming window, scaled to pass 0 Hz at exactly 1.
// cutoff is a fraction of the Nyquist frequency. Refused with scipy's words
// for values scipy refuses. (scipy's own taps are these to the bit: its sin
// and cos agree with the correctly rounded ones on every value tried.)
Result<std::vector<double>> firwin_lowpass(int64_t numtaps, double cutoff);

// A filter of taps only: y[k] = sum of h[j] * x[k - j], worked in 64-bit
// floats, each sum taken in order of the input samples, oldest first, and
// rounded to 32 bits. The Python app gets this from numpy.convolve, whose
// sums are a linear-algebra library's and in an order that depends on the
// CPU; they differ from these by a last bit of the 64-bit sum at most, and
// gave the same 32-bit samples on every signal compared.
std::vector<float> fir_filter(std::span<const double> h, std::span<const float> x);

// The low-pass applied in place; nothing is done for a cutoff of 0 or less.
// When the filter cannot be made the samples are left as they are and the
// log says why, as the Python app does.
std::vector<Note> apply_lowpass(std::vector<float> &waveform, int64_t sample_rate, int64_t cutoff_hz, int64_t num_taps);

// Which filter both signals get before they are correlated, from settings
// (the Python app's names and defaults). Port of _apply_filtering in
// python/vsg_core/orchestrator/steps/analysis_step.py.
struct FilterSettings {
    std::string filtering_method = "Dialogue Band-Pass Filter"; // or "Low-Pass Filter"; anything else: none
    double filter_bandpass_lowcut_hz = 300.0;
    double filter_bandpass_highcut_hz = 3400.0;
    int64_t filter_bandpass_order = 5;
    int64_t audio_bandlimit_hz = 0; // the low-pass filter's cutoff; 0: no filtering
    int64_t filter_lowpass_taps = 101;
};

// Filters both in place and gives the log lines, the first signal's first.
std::vector<Note> apply_filtering(std::vector<float> &ref, std::vector<float> &tgt, int64_t sample_rate,
                                  const FilterSettings &settings);

} // namespace vsg::analysis

#endif
