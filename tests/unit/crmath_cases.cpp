// `vsg-unit crmath <cases.json>`: runs the correctly rounded maths functions
// (src/base/crmath.h) on the values of tests/data/exact_math.json and prints
// each result as the hex of its 8 bytes ("nan" for not-a-number), one per
// line. tests/test_exact_math.py compares them with the true values.

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/crmath.h"

namespace {

double from_bits(const std::string &hex) {
    return hex == "nan" ? std::nan("") : std::bit_cast<double>(std::stoull(hex, nullptr, 16));
}

} // namespace

int run_crmath_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const nlohmann::json data =
        nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    namespace cr = vsg::cr;
    for (const nlohmann::json &c : data["cases"]) {
        const std::string f = c["f"];
        const double x = from_bits(c["x"]);
        double y = 0;
        if (f == "sin")
            y = cr::sin(x);
        else if (f == "cos")
            y = cr::cos(x);
        else if (f == "tan")
            y = cr::tan(x);
        else if (f == "exp")
            y = cr::exp(x);
        else if (f == "log")
            y = cr::log(x);
        else if (f == "log10")
            y = cr::log10(x);
        else if (f == "atan")
            y = cr::atan(x);
        else if (f == "pow")
            y = cr::pow(x, from_bits(c["y"]));
        else
            y = cr::hypot(x, from_bits(c["y"]));
        if (std::isnan(y))
            std::printf("nan\n");
        else
            std::printf("%016llx\n", static_cast<unsigned long long>(std::bit_cast<uint64_t>(y)));
    }
    return 0;
}
