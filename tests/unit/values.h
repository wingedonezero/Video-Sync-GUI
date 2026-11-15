// An operation's values (subtitles/data.h) to and from the JSON of the
// reference files: a float as its 8 bytes in hex on the way out, named values
// as a list of [name, value] pairs so that their order is kept.

#ifndef VSG_TESTS_UNIT_VALUES_H
#define VSG_TESTS_UNIT_VALUES_H

#include <bit>
#include <cstdio>
#include <string>

#include <json.hpp>

#include "subtitles/data.h"

namespace unit {

inline std::string float_bits(double x) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(x)));
    return text;
}

inline nlohmann::json value_json(const vsg::subtitles::Value &value);

inline nlohmann::json fields_json(const vsg::subtitles::Fields &fields) {
    nlohmann::json out = nlohmann::json::array();
    for (const auto &[key, value] : fields) out.push_back({key, value_json(value)});
    return out;
}

inline nlohmann::json value_json(const vsg::subtitles::Value &value) {
    using namespace vsg::subtitles;
    if (std::holds_alternative<std::nullptr_t>(value)) return nullptr;
    if (const bool *b = std::get_if<bool>(&value)) return *b;
    if (const int64_t *i = std::get_if<int64_t>(&value)) return *i;
    if (const double *d = std::get_if<double>(&value)) return float_bits(*d);
    if (const std::string *s = std::get_if<std::string>(&value)) return *s;
    if (const ValueList *list = std::get_if<ValueList>(&value)) {
        nlohmann::json out = nlohmann::json::array();
        for (const Value &item : *list) out.push_back(value_json(item));
        return out;
    }
    return {{"named", fields_json(std::get<Fields>(value))}};
}

// The other way, for a case's inputs: JSON objects become named values.
inline vsg::subtitles::Value value_of(const nlohmann::json &j) {
    using namespace vsg::subtitles;
    if (j.is_null()) return nullptr;
    if (j.is_boolean()) return j.get<bool>();
    if (j.is_number_integer()) return j.get<int64_t>();
    if (j.is_number()) return j.get<double>();
    if (j.is_string()) return j.get<std::string>();
    if (j.is_array()) {
        ValueList list;
        for (const auto &item : j) list.push_back(value_of(item));
        return list;
    }
    Fields fields;
    for (const auto &[key, item] : j.items()) fields.emplace_back(key, value_of(item));
    return fields;
}

} // namespace unit

#endif
