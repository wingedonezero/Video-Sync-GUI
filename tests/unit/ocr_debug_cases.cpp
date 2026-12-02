// `vsg-unit ocr-debug <request.json>`: tracks of made-up subtitles (pictures
// of rectangles, the model's answers as written in the request) read through
// src/ocr/reading.h, recorded through src/ocr/record.h, and the OCR report
// and the debug folder written into a folder of the request. Prints, one
// JSON object per run, the report's summary and the debugger's counts.
// tests/test_ocr_debug.py compares the files written with what the Python
// app's pipeline, report and debugger wrote.
//
// The request: {"runs": [{"track": {...}, "debug": bool, "suggestions": bool, "out": "folder"}]}

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "ocr/debug.h"
#include "ocr/reading.h"
#include "ocr/record.h"
#include "ocr/report.h"
#include "ocr_stand_ins.h"

namespace {

using nlohmann::json;
using namespace vsg::ocr;
using vsg::subtitles::RgbaImage;

json run(const json &request) {
    const json &track = request["track"];
    const std::string out = request["out"];
    const int width = track["width"], height = track["height"];
    const bool pgs = track["pgs"];
    const KeepColours keep{track["keep"][0], track["keep"][1], track["keep"][2]};
    const TextProcessor fixups = unit::stand_in_fixups(nullptr);

    OcrDebugger debugger(out, track["name"], "20261201_120000", request["debug"]);
    OcrReport report("in.idx", "out.ass", "2026-12-01T12:00:00.123456", "eng", request["suggestions"]);
    for (const json &sub : track["subs"]) {
        const RgbaImage image = unit::picture(width, height, sub["rects"]);
        std::vector<vsg::subtitles::PgsObject> objects;
        if (!sub["objects"].is_null())
            for (const json &o : sub["objects"]) objects.push_back({o[0], o[1], o[2], o[3]});
        const std::vector<vsg::subtitles::PgsObject> *given = sub["objects"].is_null() ? nullptr : &objects;
        const Recogniser recogniser{[&](const RgbaImage &) { return unit::canned_answer(sub["spotting"]); },
                                    [&](const RgbaImage &) { return unit::canned_answer(sub["text_only"]); }};
        const auto reading = read_picture(image, given, recogniser);
        if (!reading) return {{"failed", reading.error().text}};
        vsg::subtitles::ImageSubtitle subtitle;
        subtitle.index = sub["index"];
        subtitle.start_ms = sub["start_ms"];
        subtitle.end_ms = sub["end_ms"];
        subtitle.is_forced = sub["forced"];
        record_subtitle(report, debugger, subtitle, image, given, *reading,
                        results_of(*reading, subtitle, image, pgs, keep, fixups));
    }
    // as the Python pipeline goes on once every subtitle is read
    report.pixel_verification = debugger.verification_counts();
    report.finalize();
    report.duration_seconds = 12.5;
    if (const auto saved = report.save(vsg::py::path_join(out, "report.json")); !saved)
        return {{"failed", saved.error().text}};
    if (const auto saved = debugger.save(); !saved) return {{"failed", saved.error().text}};
    return {{"summary", json::parse(report.summary_json())},
            {"verification_counts", debugger.verification_counts()},
            {"grouping_counts", debugger.grouping_counts()}};
}

} // namespace

int run_ocr_debug_cases(const char *path) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &one : request["runs"]) std::printf("%s\n", run(one).dump().c_str());
    return 0;
}
