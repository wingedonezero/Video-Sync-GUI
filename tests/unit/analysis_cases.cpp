// `vsg-unit analysis <cases.json>`: runs the analysis module on reference
// cases and prints what each gave, one JSON value per line.
//
// tests/data/delay_selection.json (tests/test_delay_selection.py): the delay
// chosen from a run's window results, with the raw value as the hex of its 8
// bytes, and every log line.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "analysis/delay_selection.h"

namespace {

using nlohmann::json;
using namespace vsg;
using namespace vsg::analysis;

std::string to_bits(double value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
    return text;
}

json texts(const std::vector<Note> &notes) {
    json out = json::array();
    for (const Note &note : notes) out.push_back(note.text);
    return out;
}

json levels(const std::vector<Note> &notes) {
    json out = json::array();
    for (const Note &note : notes) out.push_back(json::array({static_cast<int>(note.level), static_cast<int>(note.code)}));
    return out;
}

json run(const json &c, const json &runs) {
    std::vector<WindowResult> results;
    double start = 5.0;
    for (const json &w : runs[c["run"].get<size_t>()]) {
        const bool accepted = w[2];
        results.push_back({Ms(w[0].get<int64_t>()), w[1].get<double>(), accepted ? 80.0 : 3.0, start, accepted});
        start += 1.0;
    }
    DelaySettings settings;
    settings.min_accepted_pct = c["settings"]["min_accepted_pct"];
    settings.first_stable_early_pct = c["settings"]["first_stable_early_pct"];
    settings.early_cluster_early_pct = c["settings"]["early_cluster_early_pct"];
    settings.early_cluster_min_presence_pct = c["settings"]["early_cluster_min_presence_pct"];
    if (c["op"] == "first_stable") {
        const auto found = find_first_stable_segment_delay(
            results, settings, c["override"].is_null() ? std::nullopt : std::optional(c["override"].get<double>()));
        return json::array({found.raw ? json(to_bits(*found.raw)) : json(nullptr), found.rounded ? json(*found.rounded) : json(nullptr),
                            texts(found.log)});
    }
    const Selected selected = calculate_delay(results, settings, c["mode"].get<std::string>(), c["role"].get<std::string>());
    json delay = nullptr;
    if (selected.delay)
        delay = json::array({selected.delay->rounded.value, to_bits(selected.delay->raw_ms), selected.delay->selection_method,
                             selected.delay->accepted_windows, selected.delay->total_windows});
    return json::array({std::move(delay), texts(selected.log), levels(selected.log)});
}

} // namespace

int run_analysis_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["cases"]) std::printf("%s\n", run(c, data["runs"]).dump(-1, ' ', true).c_str());
    return 0;
}
