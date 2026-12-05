#include "mux/plan_json.h"

#include <format>
#include <set>

#include <json.hpp>

namespace vsg::mux {

namespace {

using nlohmann::json;

// Reading with the reason for a failure: every helper throws Invalid with the
// place and what was wrong, and read_plan_json turns that into the Error.
struct Invalid {
    std::string what;
};

[[noreturn]] void bad(const std::string &where, const std::string &what) {
    throw Invalid{std::format("{}: {}", where, what)};
}

// An object whose keys are all known; each field is taken at most once.
class Object {
  public:
    Object(const json &value, std::string where) : value_(value), where_(std::move(where)) {
        if (!value_.is_object()) bad(where_, "must be an object");
    }
    // Call when every field has been read: a key nobody asked for is an error.
    void done() const {
        for (const auto &[key, _] : value_.items())
            if (!taken_.contains(key)) bad(where_, std::format("unknown field '{}'", key));
    }
    const json *find(const char *key) {
        taken_.insert(key);
        auto it = value_.find(key);
        return it == value_.end() ? nullptr : &*it;
    }
    const json &need(const char *key) {
        const json *found = find(key);
        if (!found) bad(where_, std::format("field '{}' is missing", key));
        return *found;
    }
    std::string at(const char *key) const { return where_ + "." + key; }

    std::string need_text(const char *key) {
        const json &v = need(key);
        if (!v.is_string()) bad(at(key), "must be text");
        return v.get<std::string>();
    }
    std::string text(const char *key, std::string fallback) {
        const json *v = find(key);
        if (!v) return fallback;
        if (!v->is_string()) bad(at(key), "must be text");
        return v->get<std::string>();
    }
    std::optional<std::string> optional_text(const char *key) {
        const json *v = find(key);
        if (!v || v->is_null()) return std::nullopt;
        if (!v->is_string()) bad(at(key), "must be text or null");
        return v->get<std::string>();
    }
    bool flag(const char *key, bool fallback) {
        const json *v = find(key);
        if (!v) return fallback;
        if (!v->is_boolean()) bad(at(key), "must be true or false");
        return v->get<bool>();
    }
    int64_t whole(const char *key, int64_t fallback) {
        const json *v = find(key);
        if (!v) return fallback;
        if (!v->is_number_integer()) bad(at(key), "must be a whole number");
        return v->get<int64_t>();
    }
    double number(const char *key, double fallback) {
        const json *v = find(key);
        if (!v) return fallback;
        if (!v->is_number()) bad(at(key), "must be a number");
        return v->get<double>();
    }
    std::map<std::string, double> numbers_by_name(const char *key) {
        std::map<std::string, double> out;
        const json *v = find(key);
        if (!v) return out;
        if (!v->is_object()) bad(at(key), "must be an object of numbers");
        for (const auto &[name, value] : v->items()) {
            if (!value.is_number()) bad(at(key) + "." + name, "must be a number");
            out[name] = value.get<double>();
        }
        return out;
    }

  private:
    const json &value_;
    std::string where_;
    std::set<std::string> taken_;
};

TrackType track_type(const std::string &name, const std::string &where) {
    if (name == "video") return TrackType::Video;
    if (name == "audio") return TrackType::Audio;
    if (name == "subtitles") return TrackType::Subtitles;
    bad(where, std::format("'{}' is not video, audio or subtitles", name));
}

Track read_track(const json &value, const std::string &where) {
    Object o(value, where);
    Track t;
    t.source = o.need_text("source");
    t.id = o.whole("id", 0);
    t.type = track_type(o.need_text("type"), o.at("type"));
    t.codec_id = o.text("codec_id", "");
    t.lang = o.text("lang", "und");
    t.name = o.text("name", "");
    o.done();
    return t;
}

PlanItem read_item(const json &value, const std::string &where) {
    Object o(value, where);
    PlanItem item;
    item.track = read_track(o.need("track"), o.at("track"));
    item.extracted_path = o.optional_text("extracted_path");
    item.is_default = o.flag("is_default", false);
    item.is_forced_display = o.flag("is_forced_display", false);
    item.apply_track_name = o.flag("apply_track_name", false);
    item.is_preserved = o.flag("is_preserved", false);
    item.delay_baked = o.flag("delay_baked", false);
    item.is_corrected = o.flag("is_corrected", false);
    if (const json *v = o.find("mux_sync_ms"); v && !v->is_null()) {
        if (!v->is_number_integer()) bad(o.at("mux_sync_ms"), "must be a whole number or null");
        item.mux_sync = Ms(v->get<int64_t>());
    }
    item.dialnorm_removed = o.flag("dialnorm_removed", false);
    item.keep_dialnorm = o.flag("keep_dialnorm", false);
    item.container_delay_ms = o.number("container_delay_ms", 0);
    item.custom_lang = o.text("custom_lang", "");
    item.custom_name = o.text("custom_name", "");
    item.aspect_ratio = o.optional_text("aspect_ratio").value_or("");
    item.sync_to = o.optional_text("sync_to");
    item.stepping_adjusted = o.flag("stepping_adjusted", false);
    item.frame_adjusted = o.flag("frame_adjusted", false);
    o.done();
    return item;
}

MergePlan read_plan(const json &value) {
    Object o(value, "plan");
    MergePlan plan;
    plan.chapters_xml = o.optional_text("chapters_xml");
    if (const json *v = o.find("attachments")) {
        if (!v->is_array()) bad(o.at("attachments"), "must be a list of paths");
        for (const json &a : *v) {
            if (!a.is_string()) bad(o.at("attachments"), "must be a list of paths");
            plan.attachments.push_back(a.get<std::string>());
        }
    }
    if (const json *v = o.find("delays")) {
        Object d(*v, o.at("delays"));
        plan.delays.source_delays_ms = d.numbers_by_name("source_delays_ms");
        plan.delays.raw_source_delays_ms = d.numbers_by_name("raw_source_delays_ms");
        plan.delays.global_shift = Ms(d.whole("global_shift_ms", 0));
        d.done();
    }
    plan.subtitle_delays_ms = o.numbers_by_name("subtitle_delays_ms");
    const json &items = o.need("items");
    if (!items.is_array()) bad(o.at("items"), "must be a list");
    for (size_t i = 0; i < items.size(); i++)
        plan.items.push_back(read_item(items[i], std::format("plan.items[{}]", i)));
    o.done();
    return plan;
}

} // namespace

Result<MergePlan> read_plan_json(const std::string &text) {
    json value = json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (value.is_discarded()) return fail(Msg::MuxPlanInvalid, "the plan is not valid JSON");
    try {
        return read_plan(value);
    } catch (const Invalid &invalid) {
        return fail(Msg::MuxPlanInvalid, "the plan is not valid: " + invalid.what);
    }
}

} // namespace vsg::mux
