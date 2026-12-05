#include "stepping/data_io.h"

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include <json.hpp>

#include "base/pyjson.h"

namespace vsg::stepping {

std::string stepping_data_file_name(std::string_view source_key, int64_t track_id) {
    std::string safe(source_key);
    for (char &c : safe)
        if (c == ' ') c = '_';
    return std::format("{}_{}.json", safe, track_id);
}

std::string stepping_data_text(std::string_view source_key, int64_t track_id,
                               std::span<const analysis::WindowResult> windows, const analysis::Diagnosis &diagnosis) {
    // json.dumps(payload, indent=2): Python's default writes anything outside ASCII as \uXXXX
    py::JsonWriter w(true);
    w.open('{');
    w.key("source_key"), w.text(source_key);
    w.key("track_id"), w.whole(track_id);
    w.key("windows"), w.open('[');
    for (const analysis::WindowResult &r : windows) {
        w.item(), w.open('{');
        w.key("delay_ms"), w.whole(r.delay.value);
        w.key("raw_delay_ms"), w.number(r.raw_delay_ms);
        w.key("match_pct"), w.number(r.match_pct);
        w.key("start_s"), w.number(r.start_s);
        w.key("accepted"), w.truth(r.accepted);
        w.close('}');
    }
    w.close(']');
    w.key("clusters"), w.open('[');
    for (const analysis::ClusterDiagnostic &c : diagnosis.cluster_details) {
        w.item(), w.open('{');
        w.key("cluster_id"), w.whole(c.cluster_id);
        w.key("mean_delay_ms"), w.number(c.mean_delay_ms);
        w.key("std_delay_ms"), w.number(c.std_delay_ms);
        w.key("chunk_count"), w.whole(c.chunk_count);
        w.key("chunk_numbers"), w.wholes(c.chunk_numbers);
        w.key("raw_delays"), w.open('[');
        for (const double d : c.raw_delays) w.item(), w.number(d);
        w.close(']');
        w.key("time_range"), w.open('[');
        w.item(), w.number(c.time_start);
        w.item(), w.number(c.time_end);
        w.close(']');
        w.key("mean_match_pct"), w.number(c.mean_match_pct);
        w.key("min_match_pct"), w.number(c.min_match_pct);
        w.close('}');
    }
    w.close(']');
    w.key("noise_points"), w.open('[');
    for (const auto &[t, d] : diagnosis.noise_points) {
        w.item(), w.open('[');
        w.item(), w.number(t);
        w.item(), w.number(d);
        w.close(']');
    }
    w.close(']');
    w.close('}');
    return std::move(w.out);
}

Result<void> write_stepping_data(const std::string &path, std::string_view source_key, int64_t track_id,
                                 std::span<const analysis::WindowResult> windows,
                                 const analysis::Diagnosis &diagnosis) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << stepping_data_text(source_key, track_id, windows, diagnosis);
    out.close();
    if (!out) return fail(Msg::SteppingDataNotWritten, std::format("the stepping data could not be written: {}", path));
    return {};
}

Result<std::string> save_stepping_data(const std::string &temp_dir, std::string_view source_key, int64_t track_id,
                                       std::span<const analysis::WindowResult> windows,
                                       const analysis::Diagnosis &diagnosis) {
    const std::filesystem::path folder = std::filesystem::path(temp_dir) / "stepping_data";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    const std::string path = (folder / stepping_data_file_name(source_key, track_id)).string();
    if (auto written = write_stepping_data(path, source_key, track_id, windows, diagnosis); !written)
        return std::unexpected(written.error());
    return path;
}

namespace {

// A whole number and a number, and nothing that only can be made one (the
// JSON reader would make 1 of 1.5 and of true).
int64_t whole_of(const nlohmann::json &value) {
    if (!value.is_number_integer()) throw nlohmann::json::type_error::create(302, "a whole number is expected", &value);
    return value.get<int64_t>();
}
double number_of(const nlohmann::json &value) {
    if (!value.is_number()) throw nlohmann::json::type_error::create(302, "a number is expected", &value);
    return value.get<double>();
}

} // namespace

Result<SteppingData> parse_stepping_data(std::string_view text) {
    using nlohmann::json;
    // (anything the file lacks, and anything in it of another kind than expected, is the one error: Python's
    // loader raises on each of them)
    try {
        const json raw = json::parse(text);
        SteppingData data;
        data.source_key = raw.at("source_key").get<std::string>();
        data.track_id = whole_of(raw.at("track_id"));
        for (const json &w : raw.at("windows")) {
            analysis::WindowResult r;
            r.delay = Ms(whole_of(w.at("delay_ms")));
            r.raw_delay_ms = number_of(w.at("raw_delay_ms"));
            r.match_pct = number_of(w.at("match_pct"));
            r.start_s = number_of(w.at("start_s"));
            r.accepted = w.at("accepted").get<bool>();
            data.windows.push_back(r);
        }
        for (const json &c : raw.at("clusters")) {
            analysis::ClusterDiagnostic d;
            d.cluster_id = whole_of(c.at("cluster_id"));
            d.mean_delay_ms = number_of(c.at("mean_delay_ms"));
            d.std_delay_ms = number_of(c.at("std_delay_ms"));
            d.chunk_count = whole_of(c.at("chunk_count"));
            for (const json &n : c.at("chunk_numbers")) d.chunk_numbers.push_back(whole_of(n));
            for (const json &delay : c.at("raw_delays")) d.raw_delays.push_back(number_of(delay));
            d.time_start = number_of(c.at("time_range").at(0));
            d.time_end = number_of(c.at("time_range").at(1));
            d.mean_match_pct = number_of(c.at("mean_match_pct"));
            d.min_match_pct = number_of(c.at("min_match_pct"));
            data.clusters.push_back(std::move(d));
        }
        if (raw.contains("noise_points"))
            for (const json &p : raw.at("noise_points"))
                data.noise_points.emplace_back(number_of(p.at(0)), number_of(p.at(1)));
        return data;
    } catch (const json::exception &problem) {
        return fail(Msg::SteppingDataUnreadable, std::format("the stepping data cannot be read: {}", problem.what()));
    }
}

Result<SteppingData> load_stepping_data(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail(Msg::SteppingDataUnreadable, std::format("the stepping data cannot be opened: {}", path));
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    auto data = parse_stepping_data(text);
    if (!data) return fail(data.error().code, std::format("{} ({})", data.error().text, path));
    return data;
}

} // namespace vsg::stepping
