// `vsg-unit track-extras <cases.json>`: runs src/subtitles/stepping.h,
// json_form.h and diagnostics.h on the cases of tests/data/track_extras.json
// and prints what each gave, one JSON value per line.
// tests/test_track_extras.py compares that with what the Python app gave.

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "subtitles/diagnostics.h"
#include "subtitles/files.h"
#include "subtitles/json_form.h"
#include "subtitles/stepping.h"
#include "subtitles/style_ops.h"
#include "subtitles/sync.h"
#include "values.h"

namespace {

using nlohmann::json;
using namespace vsg::subtitles;
using unit::float_bits;

std::string unhex(const std::string &hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    return out;
}

std::string hexed(const std::string &text) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : text) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::vector<StepSegment> edl_of(const json &list) {
    std::vector<StepSegment> edl;
    for (const json &s : list)
        edl.push_back({s[0].get<double>(), s[1].get<double>(), s[2].get<int64_t>(), s[3].get<double>()});
    return edl;
}

json run(const json &c) {
    const std::string op = c["op"];
    std::vector<std::string> log;
    if (op == "stepping") {
        Data data;
        for (const json &line : c["lines"]) {
            Event e;
            e.start_ms = line[0];
            e.end_ms = line[1];
            e.is_comment = line[2];
            e.text = "x";
            data.events.push_back(std::move(e));
        }
        const OperationResult result = apply_stepping(data, edl_of(c["edl"]), c["mode"], log);
        json record = nullptr, events = json::array();
        if (!data.operations.empty()) {
            const OperationRecord &r = data.operations.back();
            record = {r.operation, unit::fields_json(r.parameters), r.events_affected, r.styles_affected, r.summary};
        }
        for (const Event &e : data.events) events.push_back({float_bits(e.start_ms), float_bits(e.end_ms)});
        return {{"result",
                 {result.success, result.operation, result.events_affected, result.styles_affected, result.summary,
                  unit::fields_json(result.details), result.error ? json(*result.error) : json(nullptr)}},
                {"record", record},
                {"log", log},
                {"events", events}};
    }
    if (op == "json") {
        const std::string kind = c["kind"], path = c["path"];
        vsg::Result<Data> data = Data();
        if (kind == "lines") { // a track made, not read
            for (const json &line : c["lines"]) {
                Event e;
                e.start_ms = line[0];
                e.end_ms = line[1];
                e.is_comment = line[2];
                e.text = line[3];
                data->events.push_back(std::move(e));
            }
        } else {
            // (read under the reference's own file name, which decides ASS or SSA; then named as the case says)
            const std::string text = unhex(c["text"]);
            data = kind == "srt"   ? read_srt(text, "in.srt")
                   : kind == "vtt" ? read_vtt(text, "in.vtt")
                                   : read_ass(text, "in.ass");
            if (!data) return {{"fails", "read"}};
            data->source_path = path;
        }
        for (const json &step : c["steps"]) {
            const std::string what = step[0];
            if (what == "sync") time_based_sync(*data, step[1], step[2], log);
            if (what == "rescale")
                (void)apply_rescale(*data, {step[1][0].get<int64_t>(), step[1][1].get<int64_t>()}, log);
            if (what == "filter") apply_style_filter(*data, step[1], step[2], step[3], step[4], log);
            if (what == "stepping") apply_stepping(*data, edl_of(step[1]), step[2], log);
            if (what == "size") apply_size_multiplier(*data, step[1], log);
            if (what == "font") {
                std::vector<std::pair<std::string, std::string>> fonts;
                for (const json &pair : step[1])
                    fonts.emplace_back(pair[0].get<std::string>(), pair[1].get<std::string>());
                apply_font_replacement(*data, fonts, log);
            }
        }
        for (OperationRecord &record : data->operations) record.timestamp = c["when"].get<std::string>();
        return hexed(json_text(*data));
    }
    if (op == "raw_times") {
        json out = json::array();
        for (const RawTimes &t :
             raw_ass_timestamps(vsg::py::universal_newlines(unhex(c["text"])), c["max"].get<int64_t>()))
            out.push_back({t.start, t.end, t.style});
        return out;
    }
    json out = json::array();
    for (const std::string time : c["times"]) {
        if (op == "precision")
            out.push_back(timestamp_precision(time));
        else
            out.push_back(float_bits(parse_ass_time_text(time)));
    }
    return out;
}

} // namespace

int run_extras_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &c : file["cases"]) std::printf("%s\n", run(c).dump().c_str());
    return 0;
}
