// Sums and statistics as numpy works them out. The Python app does its
// arithmetic on arrays with numpy, and numpy does not add an array up from
// left to right: it keeps eight running sums and halves long arrays, which
// gives other last digits than a plain loop. Each function here is the numpy
// operation named in its comment, step for step, so the result is the same
// number numpy gives (numpy's own sums do not depend on the CPU).

#ifndef VSG_BASE_NPMATH_H
#define VSG_BASE_NPMATH_H

#include <span>

namespace vsg::np {

// numpy.sum of an array of 64-bit or of 32-bit floats (the 32-bit one adds
// in 32 bits, as numpy does).
double sum(std::span<const double> values);
float sum(std::span<const float> values);

// numpy.mean: the sum over the count. Not a number for no values.
double mean(std::span<const double> values);

// numpy.median: the middle value, or the mean of the two middle ones. Not a
// number for no values, or when one of them is not a number.
double median(std::span<const double> values);

// numpy.std (the whole set, not a sample of one): the square root of the
// mean squared distance from the mean. Not a number for no values.
double std(std::span<const double> values);
// The same of 32-bit floats, worked out in 32 bits as numpy does it.
float std(std::span<const float> values);

} // namespace vsg::np

#endif
