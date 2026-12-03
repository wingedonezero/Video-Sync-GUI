// `vsg-unit edit <cases.json>`: runs src/jobs/setup.h's edit_request and
// src/subtitles/editor.h on the cases of tests/data/edit_track.json and
// prints what each gave, as one JSON object. tests/test_edit_track.py
// compares that with what the Python app's set-up window and its style
// editor gave.

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "jobs/setup.h"
#include "subtitles/editor.h"
#include "subtitles/files.h"

namespace {

using nlohmann::json;
using namespace vsg;

// What the editor shows, laid out as the reference has it: a line as the
// cells of the Python table, a style with its values under Python's names.
json shown(const subtitles::EditorView &view) {
    json rows = json::array();
    for (const subtitles::EditorLine &l : view.lines)
        rows.push_back({{"cells",
                         {std::to_string(l.number), std::to_string(l.layer), l.start, l.end, l.cps.text, l.style,
                          l.actor, l.text}},
                        {"cps_color", {l.cps.red, l.cps.green, l.cps.blue}},
                        {"cps_tip", l.cps.tip},
                        {"grey", l.comment},
                        {"start_ms", l.start_ms},
                        {"end_ms", l.end_ms}});
    json styles = json::array();
    for (const subtitles::EditorStyle &e : view.styles) {
        const subtitles::Style &s = e.style;
        const auto colour = [](const std::optional<std::string> &c) { return c ? json(*c) : json(nullptr); };
        styles.push_back({{"name", s.name},
                          {"lines", e.lines},
                          {"values",
                           {{"name", s.name},
                            {"fontname", s.fontname},
                            {"fontsize", s.fontsize},
                            {"primary_color", s.primary_color},
                            {"secondary_color", s.secondary_color},
                            {"outline_color", s.outline_color},
                            {"back_color", s.back_color},
                            {"bold", s.bold},
                            {"italic", s.italic},
                            {"underline", s.underline},
                            {"strike_out", s.strike_out},
                            {"scale_x", s.scale_x},
                            {"scale_y", s.scale_y},
                            {"spacing", s.spacing},
                            {"angle", s.angle},
                            {"border_style", s.border_style},
                            {"outline", s.outline},
                            {"shadow", s.shadow},
                            {"alignment", s.alignment},
                            {"margin_l", s.margin_l},
                            {"margin_r", s.margin_r},
                            {"margin_v", s.margin_v},
                            {"encoding", s.encoding}}},
                          {"qt",
                           {{"primary", colour(e.primary)},
                            {"secondary", colour(e.secondary)},
                            {"outline", colour(e.outline)},
                            {"back", colour(e.back)}}}});
    }
    return {{"rows", std::move(rows)}, {"styles", std::move(styles)}};
}

} // namespace

int run_edit_cases(const char *path) {
    std::ifstream in(path, std::ios::binary);
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
    json out;

    // a set-up with the row alone, and each source with one track (its file)
    out["requests"] = json::array();
    for (const json &c : data["requests"]) {
        jobs::Setup setup;
        for (const auto &[name, file] : c["sources"].items()) {
            media::ListedTrack track;
            track.source = name;
            track.original_path = file;
            setup.tracks.emplace_back(name, std::vector<media::ListedTrack>{track});
        }
        jobs::LayoutItem row;
        row.source = c["row"]["source"];
        row.original_path = c["row"]["original_path"];
        row.id = c["row"]["id"];
        row.type = c["row"]["type"];
        row.codec_id = c["row"]["codec_id"];
        row.perform_ocr = c["row"]["perform_ocr"];
        row.is_generated = c["row"].value("is_generated", false);
        setup.rows.push_back(row);
        const auto request = jobs::edit_request(setup, 0);
        if (!request)
            out["requests"].push_back({{"outcome", "message"},
                                       {"said", request.error().text},
                                       {"code", static_cast<int>(request.error().code)}});
        else
            out["requests"].push_back({{"outcome", request->ocr_first ? "ocr" : "editor"},
                                       {"file", request->file},
                                       {"track", request->track ? json(*request->track) : json(nullptr)},
                                       {"video", request->video}});
    }
    // rows the button is not on, and rows that are not there
    {
        jobs::Setup setup;
        media::ListedTrack track;
        track.source = "Source 1";
        track.original_path = "/a.mkv";
        setup.tracks.emplace_back("Source 1", std::vector<media::ListedTrack>{track});
        json codes = json::array();
        for (const char *type : {"video", "audio"}) {
            jobs::LayoutItem row;
            row.source = "Source 1";
            row.original_path = "/a.mkv";
            row.type = type;
            setup.rows = {row};
            const auto request = jobs::edit_request(setup, 0);
            codes.push_back(request ? 0 : static_cast<int>(request.error().code));
        }
        const auto none = jobs::edit_request(setup, 1);
        codes.push_back(none ? 0 : static_cast<int>(none.error().code));
        // a row whose source has no file
        jobs::LayoutItem row;
        row.source = "Source 2";
        row.original_path = "/b.mkv";
        row.type = "subtitles";
        row.codec_id = "S_TEXT/ASS";
        setup.rows = {row};
        const auto lost = jobs::edit_request(setup, 0);
        codes.push_back(lost ? 0 : static_cast<int>(lost.error().code));
        out["other_rows"] = std::move(codes);
    }

    out["views"] = json::array();
    for (const json &c : data["views"]) {
        const std::string name = c["name"];
        const std::string text = c["text"];
        const bool srt = name.ends_with(".srt");
        auto read = srt ? subtitles::read_srt(text, name) : subtitles::read_ass(text, name);
        bool converted = false;
        if (read) read = subtitles::editor_data(std::move(*read), name, &converted);
        if (!read) {
            out["views"].push_back({{"loaded", false}, {"said", read.error().text}});
            continue;
        }
        json view = shown(subtitles::editor_view(*read));
        view["loaded"] = true;
        view["converted"] = converted;
        const auto script = subtitles::ass_bytes(*read);
        view["script"] = script ? json(*script) : json(nullptr);
        out["views"].push_back(std::move(view));
    }
    std::cout << out.dump() << "\n";
    return 0;
}
