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

} // namespace vsg::analysis

#endif
