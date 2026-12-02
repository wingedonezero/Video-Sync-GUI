// `vsg-unit frame-audit <cases.json>`: runs src/subtitles/frame_audit.h on the
// cases of tests/data/frame_audit.json and prints what each gave, as one JSON
// object. tests/test_frame_audit.py compares that with what the Python app
// gave. Reports are written under "reports" in the folder the program is run in.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "media/hash.h"
#include "subtitles/frame_audit.h"

namespace {

using nlohmann::json;
using namespace vsg::subtitles;

std::string bits(double x) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(x)));
    return text;
}

std::string read_file(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

json run(const json &c, const json &timelines, const std::tm &when) {
    std::unique_ptr<FrameGrid> grid;
    if (c["grid"].contains("clock"))
        grid = std::make_unique<FrameClock>(c["grid"]["clock"][0].get<int64_t>(), c["grid"]["clock"][1].get<int64_t>());
    else
        grid = std::make_unique<FrameTable>(*FrameTable::from_timestamps(
            timelines[c["grid"]["table"].get<std::string>()].get<std::vector<double>>(), "ffms2 index"));
    Data data;
    for (const json &line : c["lines"]) {
        Event e;
        e.start_ms = line[0];
        e.end_ms = line[1];
        e.is_comment = line[2];
        e.text = line[3];
        data.events.push_back(std::move(e));
    }
    std::vector<std::string> log;
    FrameAudit audit = run_frame_audit(data, *grid, c["rounding"], c["offset"], c["job"], &log, &when);
    const auto written = write_frame_audit_report(audit, "reports", &log);
    const std::string report = written ? read_file(*written) : std::string();
    json issues = json::array();
    for (const FrameAuditIssue &i : audit.issues)
        issues.push_back({i.line_index, i.text_preview, i.timestamp_display, bits(i.exact_start_ms), i.rounded_start_ms,
                          i.target_start_frame, i.actual_start_frame, i.start_drift, i.start_fix_needed_ms,
                          bits(i.exact_end_ms), i.rounded_end_ms, i.target_end_frame, i.actual_end_frame, i.end_drift,
                          i.end_fix_needed_ms, bits(i.original_duration_ms), i.rounded_duration_ms, i.duration_delta_ms,
                          i.issue_type()});
    const json counts = {audit.total_events,
                         audit.audited_events,
                         audit.start_ok,
                         audit.start_early,
                         audit.start_late,
                         audit.end_ok,
                         audit.end_early,
                         audit.end_late,
                         audit.span_ok,
                         audit.span_changed,
                         audit.duration_unchanged,
                         audit.duration_delta_10ms,
                         audit.duration_delta_frame_time,
                         audit.duration_delta_20ms,
                         audit.duration_delta_large,
                         audit.floor_issues,
                         audit.round_issues,
                         audit.ceil_issues,
                         audit.predicted_corrections,
                         audit.predicted_correction_events};
    const std::vector<std::string> summary = frame_audit_summary(audit);
    for (std::string &line : log)
        if (const size_t at = line.find("reports/"); at != std::string::npos)
            line = line.substr(0, at) + "<folder>" + line.substr(at + 7);
    audit.apply_correction_stats(surgical_round_batch(data.events, *grid).stats);
    return {{"fps", bits(audit.fps)},
            {"frame_duration_ms", bits(audit.frame_duration_ms)},
            {"grid_label", audit.grid_label},
            {"counts", counts},
            {"issues", issues},
            {"log", log},
            {"report_name", written ? vsg::py::path_name(*written) : std::string()},
            {"report", report},
            {"summary", summary},
            {"report_after_save", frame_audit_report(audit)}};
}

} // namespace

int run_audit_cases(const char *path) {
    std::ifstream in(path);
    const json data = json::parse(in);
    std::tm when{};
    when.tm_year = data["when"][0].get<int>() - 1900;
    when.tm_mon = data["when"][1].get<int>() - 1;
    when.tm_mday = data["when"][2];
    when.tm_hour = data["when"][3];
    when.tm_min = data["when"][4];
    when.tm_sec = data["when"][5];
    json answers = json::array();
    for (const json &c : data["cases"]) answers.push_back(run(c, data["timelines"], when));
    // Python's str.isalnum() of every character there is
    vsg::media::Sha256 sum;
    std::string flags(0x110000, '0');
    for (char32_t c = 0; c < 0x110000; c++)
        if (vsg::py::is_alnum(c)) flags[c] = '1';
    sum.update(std::span(reinterpret_cast<const uint8_t *>(flags.data()), flags.size()));
    std::printf("%s\n", json{{"cases", answers}, {"alnum_each", sum.hex()}}.dump().c_str());
    return 0;
}
