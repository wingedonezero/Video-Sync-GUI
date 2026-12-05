// The exact value types (base/types.h). Expected values are worked out by
// hand or come from Python's fractions.Fraction, which the Python app uses
// for the same arithmetic.

#include <stdexcept>
#include <type_traits>

#include "base/types.h"
#include "check.h"

using vsg::Frames;
using vsg::Ms;
using vsg::Ns;
using vsg::Rational;

template <class A, class B>
concept Addable = requires(A a, B b) { a + b; };
template <class A, class B>
concept Comparable = requires(A a, B b) { a == b; };

TEST(quantity_arithmetic_stays_in_its_unit) {
    Ms a(1500), b(250);
    CHECK_EQ((a + b).value, 1750);
    CHECK_EQ((a - b).value, 1250);
    CHECK_EQ((-b).value, -250);
    CHECK_EQ((b * 4).value, 1000);
    CHECK(a > b);
    CHECK(Ms(5) == Ms(5));
    a += b;
    CHECK_EQ(a.value, 1750);
    CHECK_EQ(vsg::to_ns(Ms(1001)).value, 1'001'000'000);
    // Different units are different types: mixing them must not compile.
    static_assert(Addable<Ms, Ms>);
    static_assert(!Addable<Ms, Frames>);
    static_assert(!Comparable<Ms, Ns>);
    static_assert(!std::is_convertible_v<int64_t, Ms>); // no silent "5 is 5 ms"
}

TEST(rational_is_kept_in_lowest_terms) {
    Rational r(48000, 2002);
    CHECK_EQ(r.num(), 24000);
    CHECK_EQ(r.den(), 1001);
    Rational negative(3, -6);
    CHECK_EQ(negative.num(), -1);
    CHECK_EQ(negative.den(), 2);
    CHECK_EQ(Rational(0, 7).den(), 1);
    CHECK_EQ(Rational(5).num(), 5);
    CHECK_EQ(Rational(24000, 1001).to_string(), std::string("24000/1001"));
}

TEST(rational_arithmetic_is_exact) {
    Rational fps(24000, 1001);
    // Fraction(1) / Fraction(24000, 1001) == Fraction(1001, 24000)
    Rational frame = Rational(1) / fps;
    CHECK(frame == Rational(1001, 24000));
    // 24000 frames last exactly 1001 seconds.
    CHECK(frame * Rational(24000) == Rational(1001));
    CHECK(Rational(1, 3) + Rational(1, 6) == Rational(1, 2));
    CHECK(Rational(1, 3) - Rational(1, 2) == Rational(-1, 6));
    CHECK(Rational(1, 3) < Rational(1, 2));
    CHECK(Rational(-1, 2) < Rational(-1, 3));
    // Frame 1000 at 24000/1001 starts at 41708333333.33.. ns: Fraction(1000 * 1001 * 10**9, 24000)
    Rational start_ns = Rational(1000) * frame * Rational(1'000'000'000);
    CHECK(start_ns == Rational(125125000000, 3));
    CHECK_EQ(start_ns.floor(), 41708333333);
    CHECK_EQ(start_ns.round_half_up(), 41708333333);
}

TEST(rational_floor_and_round_half_up) {
    CHECK_EQ(Rational(7, 2).floor(), 3);
    CHECK_EQ(Rational(-7, 2).floor(), -4);
    CHECK_EQ(Rational(6, 2).floor(), 3);
    CHECK_EQ(Rational(-6, 2).floor(), -3);
    // An exact half goes up, on both sides of zero.
    CHECK_EQ(Rational(5, 2).round_half_up(), 3);
    CHECK_EQ(Rational(-5, 2).round_half_up(), -2);
    CHECK_EQ(Rational(7, 3).round_half_up(), 2);
    CHECK_EQ(Rational(8, 3).round_half_up(), 3);
    CHECK_EQ(Rational(-7, 3).round_half_up(), -2);
    CHECK_EQ(Rational(-8, 3).round_half_up(), -3);
}

TEST(rational_refuses_what_it_cannot_hold) {
    bool threw = false;
    try {
        Rational bad(1, 0);
        (void)bad;
    } catch (const std::domain_error &) {
        threw = true;
    }
    CHECK(threw);

    threw = false;
    try {
        (void)(Rational(1) / Rational(0));
    } catch (const std::domain_error &) {
        threw = true;
    }
    CHECK(threw);

    // Two large coprime denominators: the exact sum needs more than 64 bits.
    threw = false;
    try {
        (void)(Rational(1, 4'000'000'007) + Rational(1, 4'000'000'009));
    } catch (const std::overflow_error &) {
        threw = true;
    }
    CHECK(threw);

    // Large values that do fit are exact: the intermediate product is 128-bit.
    Rational big(INT64_MAX, 3);
    CHECK(big * Rational(3) == Rational(INT64_MAX));
}
