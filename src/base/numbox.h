// The value a Qt number box with two decimals holds for a number it is
// given (QDoubleSpinBox::setValue): the number written with two decimals
// and read back, then kept in the box's range. Qt writes the nearest
// two-decimal number and sends an exact half away from zero (0.125 is
// 0.13), where the C library sends it to the even digit; the exact halves
// are the odd eighths, and are done here. Plain arithmetic: the windows of
// the Python app let such a box decide what a setting is, so the rule is
// needed where no window is (a steps file, the command line).

#ifndef VSG_BASE_NUMBOX_H
#define VSG_BASE_NUMBOX_H

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <string>

namespace vsg {

inline double two_decimal_box(double value, double low, double high) {
    if (!(value > low)) return low; // (also what is not a number)
    if (value >= high) return high;
    double rounded = low;
    const double eighths = value * 8.0; // exact
    if (eighths == std::floor(eighths) && std::fmod(eighths, 2.0) == 1.0) {
        // value * 100 is a whole number and a half: the next whole number, as hundredths
        rounded = (eighths * 25.0 + 1.0) / 2.0 / 100.0;
    } else {
        const std::string printed = std::format("{:.2f}", value);
        std::from_chars(printed.data(), printed.data() + printed.size(), rounded);
    }
    return std::clamp(rounded, low, high);
}

} // namespace vsg

#endif
