#include "jobs/layout.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <span>
#include <sstream>

#include <sys/time.h>

#include <json.hpp>

#include "base/pyjson.h"
#include "base/pytext.h"
#include "media/hash.h"

namespace vsg::jobs {

namespace {

using Json = nlohmann::ordered_json;
namespace fs = std::filesystem;

std::span<const uint8_t> bytes_of(std::string_view text) {
    return {reinterpret_cast<const uint8_t *>(text.data()), text.size()};
}

// ---- JSON in and out ----

Json parsed(const JsonText &text) {
    return text.empty() ? Json() : Json::parse(text, nullptr, false);
}
JsonText as_text(const Json &value) {
    return value.is_null() ? JsonText() : value.dump();
}

// Any JSON value the way Python's json.dump(indent=2) lays it out.
void write_value(py::JsonWriter &w, const Json &v) {
    switch (v.type()) {
    case Json::value_t::boolean: w.truth(v.get<bool>()); break;
    case Json::value_t::number_integer: w.whole(v.get<int64_t>()); break;
    case Json::value_t::number_unsigned: w.out += std::to_string(v.get<uint64_t>()); break;
    case Json::value_t::number_float: w.number(v.get<double>()); break;
    case Json::value_t::string: w.text(v.get_ref<const std::string &>()); break;
    case Json::value_t::array:
        w.open('[');
        for (const Json &one : v) w.item(), write_value(w, one);
        w.close(']');
        break;
    case Json::value_t::object:
        w.open('{');
        for (const auto &[key, one] : v.items()) w.key(key), write_value(w, one);
        w.close('}');
        break;
    default: w.null(); break;
    }
}

void write_blob(py::JsonWriter &w, const JsonText &text) {
    const Json value = parsed(text);
    if (value.is_discarded())
        w.null();
    else
        write_value(w, value);
}

// the fields of an extra object, each as a key of the object being written
void write_extra(py::JsonWriter &w, const JsonText &text) {
    const Json value = parsed(text);
    if (!value.is_object()) return;
    for (const auto &[key, one] : value.items()) w.key(key), write_value(w, one);
}

void write_optional(py::JsonWriter &w, const std::optional<int64_t> &n) {
    if (n)
        w.whole(*n);
    else
        w.null();
}

void write_item(py::JsonWriter &w, const LayoutItem &t) {
    w.open('{');
    // a track that is not a source's (an external subtitle file) was never
    // listed: it has no channel count and no description
    const bool listed = t.source != "External";
    if (listed) {
        w.key("audio_channels");
        if (t.audio_channels)
            w.whole(*t.audio_channels);
        else
            w.text("");
    }
    w.key("codec_id"), w.text(t.codec_id);
    if (listed) w.key("description"), w.text(t.description);
    w.key("id"), w.whole(t.id);
    w.key("lang"), w.text(t.lang);
    w.key("name"), w.text(t.name);
    w.key("original_path"), w.text(t.original_path);
    w.key("source"), w.text(t.source);
    w.key("type"), w.text(t.type);
    write_extra(w, t.extra);
    w.key("is_default"), w.truth(t.is_default);
    w.key("apply_track_name"), w.truth(t.apply_track_name);
    w.key("is_forced_display"), w.truth(t.is_forced_display);
    w.key("perform_ocr"), w.truth(t.perform_ocr);
    w.key("convert_to_ass"), w.truth(t.convert_to_ass);
    w.key("convert_to_flac"), w.truth(t.convert_to_flac);
    w.key("rescale"), w.truth(t.rescale);
    w.key("size_multiplier"), w.number(t.size_multiplier);
    w.key("style_patch"), write_blob(w, t.style_patch);
    w.key("font_replacements"), write_blob(w, t.font_replacements);
    w.key("sync_to");
    if (t.sync_to)
        w.text(*t.sync_to);
    else
        w.null();
    w.key("custom_lang"), w.text(t.custom_lang);
    w.key("custom_name"), w.text(t.custom_name);
    w.key("is_generated"), w.truth(t.is_generated);
    w.key("source_track_id"), write_optional(w, t.source_track_id);
    w.key("filter_config"), write_blob(w, t.filter_config);
    w.key("original_style_list"), w.texts(t.original_style_list);
    w.key("sync_exclusion_styles"), w.texts(t.sync_exclusion_styles);
    w.key("sync_exclusion_mode"), w.text(t.sync_exclusion_mode);
    w.key("sync_exclusion_original_style_list"), w.texts(t.sync_exclusion_original_style_list);
    w.key("user_order_index"), w.whole(t.user_order_index);
    w.key("position_in_source_type"), w.whole(t.position_in_source_type);
    w.close('}');
}

void write_structure_tracks(py::JsonWriter &w, std::string_view name,
                            const std::vector<StructureSignature::Track> &tracks) {
    w.key(name);
    w.open('[');
    for (const auto &t : tracks) {
        w.item();
        w.open('{');
        w.key("id"), w.whole(t.id);
        w.key("codec_id"), w.text(t.codec_id);
        w.key("lang"), w.text(t.lang);
        w.close('}');
    }
    w.close(']');
}

// ---- reading: a field of an object, when it is there and is what it must be ----

// A reader of one object's fields: each field asked for is taken off the
// list of those not yet read, and the first one that is not what it must be
// is kept as the reason the file is refused.
struct Fields {
    const Json &object;
    std::string where; // "Layout item 3" ...
    std::vector<std::string> taken;
    std::string wrong;

    // null is a field that is not set, like one that is not there
    const Json *find(const char *key) {
        taken.emplace_back(key);
        const auto it = object.find(key);
        return it == object.end() || it->is_null() ? nullptr : &*it;
    }
    void refuse(const char *key, const char *must) {
        if (wrong.empty()) wrong = std::format("{}: field '{}' is not {}", where, key, must);
    }
    void text(const char *key, std::string &into) {
        if (const Json *v = find(key)) {
            if (v->is_string())
                into = v->get<std::string>();
            else
                refuse(key, "text");
        }
    }
    void truth(const char *key, bool &into) {
        if (const Json *v = find(key)) {
            if (v->is_boolean())
                into = v->get<bool>();
            else
                refuse(key, "true or false");
        }
    }
    void whole(const char *key, int64_t &into) {
        if (const Json *v = find(key)) {
            if (v->is_number_integer())
                into = v->get<int64_t>();
            else
                refuse(key, "a whole number");
        }
    }
    void whole(const char *key, std::optional<int64_t> &into) {
        if (const Json *v = find(key)) {
            if (v->is_number_integer())
                into = v->get<int64_t>();
            else
                refuse(key, "a whole number");
        }
    }
    void number(const char *key, double &into) {
        if (const Json *v = find(key)) {
            if (v->is_number())
                into = v->get<double>();
            else
                refuse(key, "a number");
        }
    }
    void texts(const char *key, std::vector<std::string> &into) {
        if (const Json *v = find(key)) {
            bool fine = v->is_array();
            if (fine)
                for (const Json &one : *v) fine = fine && one.is_string();
            if (fine)
                into = v->get<std::vector<std::string>>();
            else
                refuse(key, "a list of texts");
        }
    }
    void blob(const char *key, JsonText &into) {
        if (const Json *v = find(key)) into = as_text(*v);
    }
    // every field that was not asked for, as an object's text
    JsonText rest() const {
        Json out = Json::object();
        for (const auto &[key, one] : object.items())
            if (std::find(taken.begin(), taken.end(), key) == taken.end()) out[key] = one;
        return out.empty() ? JsonText() : out.dump();
    }
};

Result<LayoutItem> read_item(const Json &object, size_t index) {
    LayoutItem t;
    Fields f{object, std::format("Layout item {}", index), {}, {}};
    f.text("source", t.source);
    f.text("original_path", t.original_path);
    f.whole("id", t.id);
    f.text("type", t.type);
    f.text("codec_id", t.codec_id);
    f.text("lang", t.lang);
    f.text("name", t.name);
    // a track that is not an audio track has "" here
    if (const Json *v = f.find("audio_channels")) {
        if (v->is_number_integer())
            t.audio_channels = v->get<int64_t>();
        else if (!(v->is_string() && v->get_ref<const std::string &>().empty()))
            f.refuse("audio_channels", "a whole number");
    }
    f.text("description", t.description);
    f.truth("is_default", t.is_default);
    f.truth("apply_track_name", t.apply_track_name);
    f.truth("is_forced_display", t.is_forced_display);
    f.truth("perform_ocr", t.perform_ocr);
    f.truth("convert_to_ass", t.convert_to_ass);
    f.truth("convert_to_flac", t.convert_to_flac);
    f.truth("rescale", t.rescale);
    f.number("size_multiplier", t.size_multiplier);
    f.blob("style_patch", t.style_patch);
    f.blob("font_replacements", t.font_replacements);
    if (const Json *v = f.find("sync_to")) {
        if (v->is_string())
            t.sync_to = v->get<std::string>();
        else
            f.refuse("sync_to", "text");
    }
    f.text("custom_lang", t.custom_lang);
    f.text("custom_name", t.custom_name);
    f.truth("is_generated", t.is_generated);
    f.whole("source_track_id", t.source_track_id);
    f.blob("filter_config", t.filter_config);
    f.texts("original_style_list", t.original_style_list);
    f.texts("sync_exclusion_styles", t.sync_exclusion_styles);
    f.text("sync_exclusion_mode", t.sync_exclusion_mode);
    f.texts("sync_exclusion_original_style_list", t.sync_exclusion_original_style_list);
    f.whole("user_order_index", t.user_order_index);
    f.whole("position_in_source_type", t.position_in_source_type);
    if (!f.wrong.empty()) return fail(Msg::LayoutRefused, f.wrong);
    t.extra = f.rest();
    return t;
}

std::vector<StructureSignature::Track> read_structure_tracks(const Json &of_source, const char *type) {
    std::vector<StructureSignature::Track> out;
    const auto it = of_source.find(type);
    if (it == of_source.end() || !it->is_array()) return out;
    for (const Json &one : *it) {
        if (!one.is_object()) continue;
        StructureSignature::Track t;
        if (const auto id = one.find("id"); id != one.end() && id->is_number_integer()) t.id = id->get<int64_t>();
        if (const auto c = one.find("codec_id"); c != one.end() && c->is_string()) t.codec_id = c->get<std::string>();
        if (const auto l = one.find("lang"); l != one.end() && l->is_string()) t.lang = l->get<std::string>();
        out.push_back(std::move(t));
    }
    return out;
}

// The structure as Python's json.dumps(structure, sort_keys=True) writes it:
// on one line, ", " and ": " between things, every name in order, and every
// character that is not plain ASCII as \uXXXX.
std::string structure_text(const std::vector<StructureSignature::OfSource> &structure) {
    py::JsonWriter w(true);
    const auto tracks = [&](std::string_view name, const std::vector<StructureSignature::Track> &list) {
        w.text(name);
        w.out += ": [";
        for (size_t i = 0; i < list.size(); ++i) {
            if (i) w.out += ", ";
            w.out += "{\"codec_id\": ";
            w.text(list[i].codec_id);
            w.out += ", \"id\": ";
            w.whole(list[i].id);
            w.out += ", \"lang\": ";
            w.text(list[i].lang);
            w.out += "}";
        }
        w.out += "]";
    };
    w.out += "{";
    for (size_t i = 0; i < structure.size(); ++i) {
        if (i) w.out += ", ";
        w.text(structure[i].source);
        w.out += ": {";
        tracks("audio", structure[i].audio);
        w.out += ", ";
        tracks("subtitles", structure[i].subtitles);
        w.out += ", ";
        tracks("video", structure[i].video);
        w.out += "}";
    }
    w.out += "}";
    return w.out;
}

// The time now as Python's datetime.now().isoformat() writes it.
std::string now_isoformat() {
    timeval tv{};
    gettimeofday(&tv, nullptr);
    tm local{};
    localtime_r(&tv.tv_sec, &local);
    std::string out = std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", local.tm_year + 1900, local.tm_mon + 1,
                                  local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    if (tv.tv_usec != 0) out += std::format(".{:06}", static_cast<long>(tv.tv_usec));
    return out;
}

} // namespace

// ---- the job's id and the prints of its tracks ----

std::string job_id(const Job &job) {
    // The sources by name (then by path), one without a path left out, as
    // in the Python app; but each with its file's whole path where the
    // Python app takes only the file's name. Two batches whose files have
    // the same names (1.mkv, 2.mkv, ... in each) are then jobs of their own.
    std::vector<std::pair<std::string, std::string>> sorted;
    for (const Source &s : job.sources) sorted.emplace_back(s.name, s.path);
    std::sort(sorted.begin(), sorted.end());
    std::string text;
    bool first = true;
    for (const auto &[name, path] : sorted) {
        if (path.empty()) continue;
        if (!first) text += '|';
        first = false;
        // the path from the root, as written: no "." parts, no doubled or closing slash, ".." taken out
        std::error_code ec;
        const fs::path whole = fs::absolute(py::path_str(path), ec);
        text += name + ":" + (ec ? py::path_str(path) : whole.lexically_normal().string());
    }
    media::Md5 md5;
    md5.update(bytes_of(text));
    const auto sum = md5.digest();
    std::string hex;
    for (size_t i = 0; i < 8; ++i) hex += std::format("{:02x}", sum[i]);
    return hex;
}

TrackSignature track_signature(const TrackInfo &tracks) {
    TrackSignature out;
    for (const auto &[source, list] : tracks) {
        for (const media::ListedTrack &t : list) {
            const std::string key = t.source + "_" + t.type;
            const auto it =
                std::find_if(out.counts.begin(), out.counts.end(), [&](const auto &c) { return c.first == key; });
            if (it == out.counts.end())
                out.counts.emplace_back(key, 1);
            else
                ++it->second;
            ++out.total_tracks;
        }
    }
    return out;
}

StructureSignature structure_signature(const TrackInfo &tracks) {
    StructureSignature out;
    // the sources by name, as Python sorts text (the last of two with one name stands, as in its dict)
    std::map<std::string, const std::vector<media::ListedTrack> *> by_name;
    for (const auto &[source, list] : tracks) by_name[source] = &list;
    for (const auto &[source, list] : by_name) {
        StructureSignature::OfSource s;
        s.source = source;
        for (const media::ListedTrack &t : *list) {
            auto *into = t.type == "video"       ? &s.video
                         : t.type == "audio"     ? &s.audio
                         : t.type == "subtitles" ? &s.subtitles
                                                 : nullptr;
            if (into) into->push_back({t.id, t.codec_id, t.lang});
        }
        out.structure.push_back(std::move(s));
    }
    media::Sha256 sha;
    sha.update(bytes_of(structure_text(out.structure)));
    out.hash = sha.hex();
    return out;
}

bool structures_compatible(const StructureSignature &a, const StructureSignature &b) {
    return !a.hash.empty() && a.hash == b.hash;
}

// ---- a layout from rows ----

LayoutData make_layout(const Job &job, std::vector<LayoutItem> rows, std::vector<std::string> attachment_sources,
                       const TrackInfo &tracks, std::vector<SourceSettings> source_settings,
                       std::string chapter_source) {
    LayoutData out;
    out.job_id = job_id(job);
    out.sources = job.sources;
    // each row's place in the output, and among the rows of its source and type
    std::vector<std::pair<std::string, int64_t>> seen;
    int64_t index = 0;
    for (LayoutItem &row : rows) {
        const std::string key = row.source + "_" + row.type;
        auto it = std::find_if(seen.begin(), seen.end(), [&](const auto &c) { return c.first == key; });
        if (it == seen.end()) it = seen.insert(seen.end(), {key, 0});
        row.user_order_index = index++;
        row.position_in_source_type = it->second++;
    }
    out.enhanced_layout = std::move(rows);
    out.attachment_sources = std::move(attachment_sources);
    out.track_signature = track_signature(tracks);
    out.structure_signature = structure_signature(tracks);
    out.source_settings = std::move(source_settings);
    out.chapter_source = chapter_source.empty() ? "Source 1" : std::move(chapter_source);
    return out;
}

std::vector<LayoutItem> rows_in_order(const LayoutData &layout) {
    std::vector<LayoutItem> rows = layout.enhanced_layout;
    std::stable_sort(rows.begin(), rows.end(),
                     [](const LayoutItem &a, const LayoutItem &b) { return a.user_order_index < b.user_order_index; });
    return rows;
}

// ---- the file ----

std::string rows_text(const std::vector<LayoutItem> &rows) {
    py::JsonWriter w(false);
    w.open('[');
    for (const LayoutItem &row : rows) w.item(), write_item(w, row);
    w.close(']');
    return w.out;
}

std::string layout_text(const LayoutData &layout) {
    py::JsonWriter w(false);
    w.open('{');
    w.key("job_id"), w.text(layout.job_id);
    w.key("sources");
    w.open('{');
    for (const Source &s : layout.sources) w.key(s.name), w.text(s.path);
    w.close('}');
    w.key("enhanced_layout");
    w.open('[');
    for (const LayoutItem &row : layout.enhanced_layout) w.item(), write_item(w, row);
    w.close(']');
    w.key("attachment_sources"), w.texts(layout.attachment_sources);
    w.key("track_signature");
    w.open('{');
    w.key("signature"), w.counts(layout.track_signature.counts);
    w.key("strict"), w.truth(layout.track_signature.strict);
    w.key("total_tracks"), w.whole(layout.track_signature.total_tracks);
    w.close('}');
    w.key("structure_signature");
    w.open('{');
    w.key("structure");
    w.open('{');
    for (const auto &s : layout.structure_signature.structure) {
        w.key(s.source);
        w.open('{');
        write_structure_tracks(w, "video", s.video);
        write_structure_tracks(w, "audio", s.audio);
        write_structure_tracks(w, "subtitles", s.subtitles);
        w.close('}');
    }
    w.close('}');
    w.key("hash"), w.text(layout.structure_signature.hash);
    w.close('}');
    w.key("source_settings");
    w.open('{');
    for (const SourceSettings &s : layout.source_settings) {
        w.key(s.source);
        w.open('{');
        if (s.source == "Source 1") {
            w.key("correlation_ref_track"), write_optional(w, s.correlation_ref_track);
        } else {
            w.key("correlation_source_track"), write_optional(w, s.correlation_source_track);
            w.key("use_source_separation"), w.truth(s.use_source_separation);
        }
        w.close('}');
    }
    w.close('}');
    w.key("chapter_source"), w.text(layout.chapter_source);
    write_extra(w, layout.extra);
    w.key("saved_timestamp"), w.text(layout.saved_timestamp);
    w.close('}');
    return w.out;
}

Result<LayoutData> parse_layout(std::string_view text) {
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded()) return fail(Msg::LayoutUnreadable, "the layout file is not JSON");
    // the Python app's checks, in its order and with its words
    if (!root.is_object()) return fail(Msg::LayoutRefused, "Layout data is not a dictionary.");
    for (const char *field : {"job_id", "sources", "enhanced_layout", "track_signature", "structure_signature"})
        if (!root.contains(field)) return fail(Msg::LayoutRefused, std::format("Missing required field: {}", field));
    const Json &rows = root["enhanced_layout"];
    if (!rows.is_array()) return fail(Msg::LayoutRefused, "Enhanced layout must be a list.");
    for (size_t i = 0; i < rows.size(); ++i)
        for (const char *field : {"source", "id", "type", "user_order_index"})
            if (!rows[i].is_object() || !rows[i].contains(field))
                return fail(Msg::LayoutRefused, std::format("Layout item {} missing required field: {}", i, field));

    // then what this app needs to read it: every field of the kind it is written as
    LayoutData out;
    Fields f{root, "Layout", {}, {}};
    f.text("job_id", out.job_id);
    if (const Json *v = f.find("sources")) {
        bool fine = v->is_object();
        if (fine)
            for (const auto &[name, path] : v->items()) fine = fine && path.is_string();
        if (!fine) return fail(Msg::LayoutRefused, "Layout: field 'sources' is not names with a path each");
        for (const auto &[name, path] : v->items()) out.sources.push_back({name, path.get<std::string>()});
    }
    f.find("enhanced_layout");
    for (size_t i = 0; i < rows.size(); ++i) {
        auto row = read_item(rows[i], i);
        if (!row) return std::unexpected(row.error());
        out.enhanced_layout.push_back(std::move(*row));
    }
    f.texts("attachment_sources", out.attachment_sources);
    if (const Json *v = f.find("track_signature"); v && v->is_object()) {
        Fields s{*v, "Layout track signature", {}, {}};
        if (const Json *counts = s.find("signature"); counts && counts->is_object())
            for (const auto &[name, count] : counts->items())
                if (count.is_number_integer()) out.track_signature.counts.emplace_back(name, count.get<int64_t>());
        s.truth("strict", out.track_signature.strict);
        s.whole("total_tracks", out.track_signature.total_tracks);
        if (!s.wrong.empty()) return fail(Msg::LayoutRefused, s.wrong);
    }
    if (const Json *v = f.find("structure_signature"); v && v->is_object()) {
        Fields s{*v, "Layout structure signature", {}, {}};
        if (const Json *structure = s.find("structure"); structure && structure->is_object())
            for (const auto &[source, of_source] : structure->items()) {
                if (!of_source.is_object()) continue;
                out.structure_signature.structure.push_back({source, read_structure_tracks(of_source, "video"),
                                                             read_structure_tracks(of_source, "audio"),
                                                             read_structure_tracks(of_source, "subtitles")});
            }
        s.text("hash", out.structure_signature.hash);
        if (!s.wrong.empty()) return fail(Msg::LayoutRefused, s.wrong);
    }
    if (const Json *v = f.find("source_settings")) {
        if (!v->is_object())
            return fail(Msg::LayoutRefused, "Layout: field 'source_settings' is not sources with their settings");
        for (const auto &[source, set] : v->items()) {
            if (!set.is_object())
                return fail(Msg::LayoutRefused,
                            std::format("Layout: the source settings of {} are not settings", source));
            SourceSettings one;
            one.source = source;
            Fields s{set, std::format("Layout source settings of {}", source), {}, {}};
            s.whole("correlation_ref_track", one.correlation_ref_track);
            s.whole("correlation_source_track", one.correlation_source_track);
            s.truth("use_source_separation", one.use_source_separation);
            if (!s.wrong.empty()) return fail(Msg::LayoutRefused, s.wrong);
            out.source_settings.push_back(std::move(one));
        }
    }
    f.text("chapter_source", out.chapter_source);
    f.text("saved_timestamp", out.saved_timestamp);
    if (!f.wrong.empty()) return fail(Msg::LayoutRefused, f.wrong);
    out.extra = f.rest();
    return out;
}

std::string layouts_folder(const std::string &temp_root) {
    return (fs::path(temp_root) / "job_layouts").string();
}
std::string layout_file(const std::string &folder, const std::string &id) {
    return (fs::path(folder) / (id + ".json")).string();
}

Result<void> save_layout(const std::string &folder, LayoutData &layout, const std::string &timestamp) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec)
        return fail(Msg::LayoutSaveFailed,
                    std::format("the layouts folder cannot be made: {}: {}", folder, ec.message()));
    layout.saved_timestamp = timestamp.empty() ? now_isoformat() : timestamp;
    const std::string file = layout_file(folder, layout.job_id);
    const std::string beside = (fs::path(folder) / (layout.job_id + ".tmp")).string();
    {
        std::ofstream out(beside, std::ios::binary | std::ios::trunc);
        out << layout_text(layout);
        out.flush();
        if (!out) {
            const std::string why = std::strerror(errno);
            fs::remove(beside, ec);
            return fail(Msg::LayoutSaveFailed, std::format("the layout cannot be written: {}: {}", beside, why));
        }
    }
    fs::rename(beside, file, ec);
    if (ec) {
        const std::string why = ec.message();
        fs::remove(beside, ec);
        return fail(Msg::LayoutSaveFailed, std::format("the layout cannot be put in place: {}: {}", file, why));
    }
    return {};
}

Result<std::optional<LayoutData>> load_layout(const std::string &folder, const std::string &id) {
    const std::string file = layout_file(folder, id);
    std::error_code ec;
    if (!fs::exists(file, ec)) return std::optional<LayoutData>();
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    if (!in) return fail(Msg::LayoutUnreadable, std::format("the layout cannot be read: {}", file));
    auto layout = parse_layout(text.str());
    if (!layout) return fail(layout.error().code, std::format("{} ({})", layout.error().text, file));
    return std::optional<LayoutData>(std::move(*layout));
}

bool layout_exists(const std::string &folder, const std::string &id) {
    std::error_code ec;
    return fs::exists(layout_file(folder, id), ec);
}

Result<void> delete_layout(const std::string &folder, const std::string &id) {
    std::error_code ec;
    fs::remove(layout_file(folder, id), ec);
    if (ec)
        return fail(Msg::LayoutSaveFailed,
                    std::format("the layout cannot be removed: {}: {}", layout_file(folder, id), ec.message()));
    return {};
}

Result<void> cleanup_layouts(const std::string &folder) {
    std::error_code ec;
    fs::remove_all(folder, ec);
    if (ec)
        return fail(Msg::LayoutSaveFailed, std::format("the layouts cannot be removed: {}: {}", folder, ec.message()));
    return {};
}

// ---- one job's layout onto another job ----

std::vector<LayoutItem> rows_for_target(const std::vector<LayoutItem> &copied, const Job &target) {
    std::vector<LayoutItem> out;
    for (LayoutItem row : copied) {
        // the same source's file of the other job (the last of two with one name, as in Python's dict)
        for (const Source &s : target.sources)
            if (s.name == row.source) row.original_path = s.path;
        // the edited copy the style editor worked on belongs to the job it was made in
        if (Json extra = parsed(row.extra); extra.is_object() && extra.contains("user_modified_path")) {
            extra.erase("user_modified_path");
            row.extra = extra.empty() ? JsonText() : extra.dump();
        }
        // line numbers are the copied job's file's; only the styles carry over
        if (Json filter = parsed(row.filter_config); filter.is_object() && !filter.empty()) {
            filter.erase("kept_indices");
            filter.erase("forced_include");
            filter.erase("forced_exclude");
            row.filter_config = filter.dump();
        }
        out.push_back(std::move(row));
    }
    return out;
}

Result<LayoutData> paste_layout(const LayoutData &copied, const Job &target, const TrackInfo &target_tracks) {
    if (!structures_compatible(copied.structure_signature, structure_signature(target_tracks)))
        return fail(Msg::LayoutIncompatible,
                    std::format("Skipped pasting to {}: Incompatible track structure.",
                                target.sources.empty() ? std::string() : py::path_name(target.sources.front().path)));
    return make_layout(target, rows_for_target(copied.enhanced_layout, target), copied.attachment_sources,
                       target_tracks, copied.source_settings, copied.chapter_source);
}

} // namespace vsg::jobs
