// Correctly rounded maths functions (CORE-MATH, libs/core-math): for every
// input the double nearest the true value, so the same answer on every
// machine and with every compiler.
//
// The system's own sin, tan, log10 and the rest are within about one step of
// that but not always on it, and their results change with the CPU's
// features (measured: docs/plans/native-rewrite.md, "the Python app's own
// maths depends on the CPU"). Wherever the last digit of such a function
// matters, such as a filter's coefficients, use these. sqrt and fma need no
// replacement: the standard already requires them to be exact.

#ifndef VSG_BASE_CRMATH_H
#define VSG_BASE_CRMATH_H

extern "C" {
double cr_sin(double);
double cr_cos(double);
double cr_tan(double);
double cr_exp(double);
double cr_log(double);
double cr_log10(double);
double cr_atan(double);
double cr_hypot(double, double);
double cr_pow(double, double);
}

namespace vsg::cr {

inline double sin(double x) {
    return cr_sin(x);
}
inline double cos(double x) {
    return cr_cos(x);
}
inline double tan(double x) {
    return cr_tan(x);
}
inline double exp(double x) {
    return cr_exp(x);
}
inline double log(double x) {
    return cr_log(x);
}
inline double log10(double x) {
    return cr_log10(x);
}
inline double atan(double x) {
    return cr_atan(x);
}
// sqrt(x*x + y*y) without the overflow or the loss of the plain formula.
inline double hypot(double x, double y) {
    return cr_hypot(x, y);
}
// x to the power y.
inline double pow(double x, double y) {
    return cr_pow(x, y);
}

} // namespace vsg::cr

#endif
