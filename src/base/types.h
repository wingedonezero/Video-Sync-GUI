// Exact value types used everywhere: time in milliseconds and nanoseconds,
// frame and sample counts, and an exact fraction. Each is its own type, so a
// frame count cannot be passed where milliseconds are expected and two
// different units cannot be added by accident. All arithmetic is whole-number;
// nothing here uses floating point.

#ifndef VSG_BASE_TYPES_H
#define VSG_BASE_TYPES_H

#include <compare>
#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <string>

namespace vsg {

// A whole-number quantity of one unit. Tag only tells the units apart.
template <class Tag> struct Quantity {
    int64_t value = 0;

    constexpr Quantity() = default;
    constexpr explicit Quantity(int64_t v) : value(v) {}

    constexpr auto operator<=>(const Quantity &) const = default;
    constexpr Quantity operator+(Quantity o) const { return Quantity(value + o.value); }
    constexpr Quantity operator-(Quantity o) const { return Quantity(value - o.value); }
    constexpr Quantity operator-() const { return Quantity(-value); }
    constexpr Quantity &operator+=(Quantity o) {
        value += o.value;
        return *this;
    }
    constexpr Quantity &operator-=(Quantity o) {
        value -= o.value;
        return *this;
    }
    // Scaling by a plain count keeps the unit.
    constexpr Quantity operator*(int64_t n) const { return Quantity(value * n); }
};

using Ms = Quantity<struct MsTag>;           // milliseconds
using Ns = Quantity<struct NsTag>;           // nanoseconds
using Frames = Quantity<struct FramesTag>;   // video frames
using Samples = Quantity<struct SamplesTag>; // audio samples

constexpr Ns to_ns(Ms ms) { return Ns(ms.value * 1'000'000); }

// An exact fraction, always stored in lowest terms with a positive
// denominator. Intermediate products are computed in 128 bits; a result that
// does not fit 64 bits is an error, never a silent wrap.
class Rational {
  public:
    constexpr Rational() = default;
    constexpr Rational(int64_t num, int64_t den) { *this = reduced(num, den); }
    constexpr explicit Rational(int64_t whole) : num_(whole) {}

    constexpr int64_t num() const { return num_; }
    constexpr int64_t den() const { return den_; }

    constexpr Rational operator+(const Rational &o) const {
        return reduced(wide(num_) * o.den_ + wide(o.num_) * den_, wide(den_) * o.den_);
    }
    constexpr Rational operator-(const Rational &o) const {
        return reduced(wide(num_) * o.den_ - wide(o.num_) * den_, wide(den_) * o.den_);
    }
    constexpr Rational operator*(const Rational &o) const {
        return reduced(wide(num_) * o.num_, wide(den_) * o.den_);
    }
    constexpr Rational operator/(const Rational &o) const {
        if (o.num_ == 0) throw std::domain_error("Rational: division by zero");
        return reduced(wide(num_) * o.den_, wide(den_) * o.num_);
    }
    constexpr bool operator==(const Rational &o) const { return num_ == o.num_ && den_ == o.den_; }
    constexpr std::strong_ordering operator<=>(const Rational &o) const {
        return wide(num_) * o.den_ <=> wide(o.num_) * den_;
    }

    // The largest whole number not above the value.
    constexpr int64_t floor() const {
        int64_t q = num_ / den_;
        return (num_ % den_ != 0 && num_ < 0) ? q - 1 : q;
    }
    // The nearest whole number; an exact half goes up (towards +infinity).
    constexpr int64_t round_half_up() const { return (*this + Rational(1, 2)).floor(); }

    std::string to_string() const { return std::to_string(num_) + "/" + std::to_string(den_); }

  private:
    using Wide = __int128;
    int64_t num_ = 0;
    int64_t den_ = 1;

    static constexpr Wide wide(int64_t v) { return v; }
    static constexpr Wide wide_abs(Wide v) { return v < 0 ? -v : v; }
    static constexpr Wide wide_gcd(Wide a, Wide b) {
        a = wide_abs(a), b = wide_abs(b);
        while (b != 0) {
            Wide t = a % b;
            a = b, b = t;
        }
        return a;
    }
    static constexpr Rational reduced(Wide num, Wide den) {
        if (den == 0) throw std::domain_error("Rational: zero denominator");
        if (den < 0) num = -num, den = -den;
        Wide g = wide_gcd(num, den);
        if (g > 1) num /= g, den /= g;
        if (num > INT64_MAX || num < INT64_MIN || den > INT64_MAX)
            throw std::overflow_error("Rational: result does not fit 64 bits");
        Rational r;
        r.num_ = static_cast<int64_t>(num);
        r.den_ = static_cast<int64_t>(den);
        return r;
    }
};

} // namespace vsg

#endif
