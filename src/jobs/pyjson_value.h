// Any JSON value written the way Python's json.dump(indent=2) lays it out:
// for files that hold more than the app itself puts there (a layout's
// extras, a favourite colour's own fields), which are written back as they
// were read.

#ifndef VSG_JOBS_PYJSON_VALUE_H
#define VSG_JOBS_PYJSON_VALUE_H

#include <json.hpp>

#include "base/pyjson.h"

namespace vsg::jobs {

inline void write_python_value(py::JsonWriter &w, const nlohmann::ordered_json &v) {
    using Json = nlohmann::ordered_json;
    switch (v.type()) {
    case Json::value_t::boolean: w.truth(v.get<bool>()); break;
    case Json::value_t::number_integer: w.whole(v.get<int64_t>()); break;
    case Json::value_t::number_unsigned: w.out += std::to_string(v.get<uint64_t>()); break;
    case Json::value_t::number_float: w.number(v.get<double>()); break;
    case Json::value_t::string: w.text(v.get_ref<const std::string &>()); break;
    case Json::value_t::array:
        w.open('[');
        for (const Json &one : v) w.item(), write_python_value(w, one);
        w.close(']');
        break;
    case Json::value_t::object:
        w.open('{');
        for (const auto &[key, one] : v.items()) w.key(key), write_python_value(w, one);
        w.close('}');
        break;
    default: w.null(); break;
    }
}

} // namespace vsg::jobs

#endif
