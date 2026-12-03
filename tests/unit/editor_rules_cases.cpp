// `vsg-unit editor-rules <cases.json>`: runs the style editor's rules
// (src/subtitles/editor.h: the editor's document; src/jobs/setup.h: what OK
// puts on a row, copy and paste of style edits, the queue's checks) on the
// cases of tests/data/editor_rules.json and prints what each gave, as one
// JSON object. tests/test_editor_rules.py compares that with what the
// Python app's editor, set-up window and queue gave.

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "jobs/setup.h"
#include "subtitles/editor.h"
#include "subtitles/files.h"

namespace {

// (in the order a case gives its names: the order of a record's styles is part of what is checked)
using json = nlohmann::ordered_json;
using namespace vsg;

json object_or_empty(const std::string &text) {
    return text.empty() ? json::object() : json::parse(text);
}

std::string text_of(const json &holder, const char *key) {
    return holder.contains(key) && !holder[key].is_null() ? holder[key].dump() : std::string();
}

// A style's form under the names of the Python tab's controls.
json form_json(const std::optional<subtitles::StyleForm> &form) {
    if (!form) return nullptr;
    return {{"fontname", form->fontname},
            {"fontsize", form->fontsize},
            {"primarycolor", form->primary},
            {"secondarycolor", form->secondary},
            {"outlinecolor", form->outline_color},
            {"backcolor", form->back},
            {"bold", form->bold},
            {"italic", form->italic},
            {"underline", form->underline},
            {"strikeout", form->strikeout},
            {"outline", form->outline},
            {"shadow", form->shadow},
            {"marginl", form->margin_l},
            {"marginr", form->margin_r},
            {"marginv", form->margin_v}};
}

// What the editor would hand back now, laid out as the reference has it.
json records(const subtitles::EditorDoc &doc) {
    json filter = json::parse(subtitles::filter_config_json(doc.filter));
    std::sort(filter["filter_styles"].begin(), filter["filter_styles"].end());
    json names = json::object();
    for (const subtitles::Style &style : doc.data.styles) names[style.name] = style.fontname;
    return {{"style_patch", object_or_empty(subtitles::style_patch_json(subtitles::style_changes(doc)))},
            {"font_replacements", object_or_empty(subtitles::font_replacements_json(doc.fonts))},
            {"filter_config", std::move(filter)},
            {"kept", subtitles::kept_lines(doc)},
            {"fontnames", std::move(names)}};
}

Result<subtitles::EditorDoc> opened(const std::string &name, const std::string &text, const json &with) {
    auto data = subtitles::read_ass(text, name);
    if (!data) return std::unexpected(data.error());
    const auto patch = subtitles::style_patch_of(text_of(with, "style_patch"));
    const auto fonts = subtitles::font_replacements_of(text_of(with, "font_replacements"));
    const auto filter = subtitles::filter_config_of(text_of(with, "filter_config"));
    if (!patch || !fonts || !filter) return fail(Msg::StyleEditsRefused, "records that are no records");
    return subtitles::open_editor(std::move(*data), *patch, *filter, *fonts);
}

// A row of a set-up or a layout, of what a case gives for it.
jobs::LayoutItem item_of(const json &row) {
    jobs::LayoutItem item;
    item.source = row.value("source", "Source 1");
    item.id = row.value("id", int64_t{0});
    item.type = row.value("type", "subtitles");
    item.codec_id = row.value("codec_id", "");
    item.name = row.value("name", "");
    item.description = row.value("description", "");
    item.custom_name = row.value("custom_name", "");
    item.original_path = row.value("original_path", "");
    item.perform_ocr = row.value("perform_ocr", false);
    item.is_generated = row.value("is_generated", false);
    if (row.contains("source_track_id") && row["source_track_id"].is_number_integer())
        item.source_track_id = row["source_track_id"].get<int64_t>();
    if (row.contains("original_style_list"))
        item.original_style_list = row["original_style_list"].get<std::vector<std::string>>();
    item.style_patch = text_of(row, "style_patch");
    item.font_replacements = text_of(row, "font_replacements");
    item.filter_config = text_of(row, "filter_config");
    if (row.value("needs_configuration", false)) item.extra = R"({"needs_configuration":true})";
    return item;
}

json edits_on(const jobs::LayoutItem &item) {
    json out = json::object();
    if (!item.style_patch.empty()) out["style_patch"] = json::parse(item.style_patch);
    if (!item.font_replacements.empty()) out["font_replacements"] = json::parse(item.font_replacements);
    if (!item.filter_config.empty()) out["filter_config"] = json::parse(item.filter_config);
    if (!item.pasted_warnings.empty()) out["pasted_warnings"] = item.pasted_warnings;
    if (item.extra.find("needs_configuration") != std::string::npos) out["needs_configuration"] = true;
    if (item.is_generated) out["is_generated"] = true;
    return out;
}

} // namespace

int run_editor_rules_cases(const char *path) {
    std::ifstream in(path, std::ios::binary);
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
    json out;

    out["forms"] = json::array();
    for (const json &c : data["forms"]) {
        const auto read = subtitles::read_ass(c["text"].get<std::string>(), c["name"].get<std::string>());
        json forms = json::array();
        if (read)
            for (const subtitles::Style &style : read->styles)
                forms.push_back({{"style", style.name}, {"form", form_json(subtitles::style_form(style))}});
        out["forms"].push_back(std::move(forms));
    }

    out["sessions"] = json::array();
    for (const json &c : data["sessions"]) {
        auto doc = opened(c["file"], c["text"], c["opened_with"]);
        if (!doc) {
            out["sessions"].push_back({{"error", doc.error().text}});
            continue;
        }
        json session = {{"opened", records(*doc)}, {"steps", json::array()}};
        for (const json &s : c["steps"]) {
            const auto done = subtitles::apply_editor_step(*doc, s["step"].dump());
            json after = records(*doc);
            if (!done) after["refused"] = static_cast<int>(done.error().code);
            session["steps"].push_back(std::move(after));
        }
        out["sessions"].push_back(std::move(session));
    }

    // the editor opened a second time on a row: on the track as the file has it, with the row's records
    out["reopened"] = json::array();
    for (const json &c : data["reopened"]) {
        auto first = opened("reopened.ass", c["text"], json::object());
        for (const json &step : c["first"]) (void)subtitles::apply_editor_step(*first, step.dump());
        const std::string after_first = subtitles::style_patch_json(subtitles::style_changes(*first));
        auto second = opened("reopened.ass", c["text"], {{"style_patch", object_or_empty(after_first)}});
        for (const json &step : c["second"]) (void)subtitles::apply_editor_step(*second, step.dump());
        out["reopened"].push_back(
            {{"after_first", object_or_empty(after_first)},
             {"after_second", object_or_empty(subtitles::style_patch_json(subtitles::style_changes(*second)))}});
    }

    out["rows"] = json::array();
    for (const json &c : data["rows"]) {
        jobs::Setup setup;
        setup.rows.push_back(item_of(c["before"]));
        if (c["accepted"].get<bool>()) {
            const auto done = jobs::set_style_edits(
                setup, 0, {c["style_patch"].dump(), c["font_replacements"].dump(), c["filter_config"].dump(), {}});
            if (!done) {
                out["rows"].push_back({{"error", done.error().text}});
                continue;
            }
        }
        out["rows"].push_back(edits_on(setup.rows[0]));
    }
    {
        // rows the editor's result is not for, and a row that is not there
        jobs::Setup setup;
        jobs::LayoutItem audio;
        audio.type = "audio";
        setup.rows.push_back(audio);
        const auto wrong = jobs::set_style_edits(setup, 0, {});
        const auto none = jobs::set_style_edits(setup, 3, {});
        const auto copied = jobs::copy_style_edits(setup, 0);
        const auto pasted = jobs::paste_style_edits(setup, 0, {});
        out["other_rows"] = {
            wrong ? 0 : static_cast<int>(wrong.error().code), none ? 0 : static_cast<int>(none.error().code),
            copied ? 0 : static_cast<int>(copied.error().code), pasted ? 0 : static_cast<int>(pasted.error().code)};
    }

    out["pastes"] = json::array();
    for (const json &c : data["pastes"]) {
        jobs::Setup setup;
        setup.rows.push_back(item_of(c["source"]));
        setup.rows.push_back(item_of(c["target"]));
        json one = json::object();
        if (const auto copied = jobs::copy_style_edits(setup, 0))
            one["copy_said"] = *copied;
        else
            one["copy_refused"] = {{"code", static_cast<int>(copied.error().code)}, {"text", copied.error().text}};
        if (const auto pasted = jobs::paste_style_edits(setup, 1, c["target_styles"].get<std::vector<std::string>>())) {
            one["paste_said"] = pasted->said;
            one["warnings"] = pasted->warnings;
        } else {
            one["paste_refused"] = {{"code", static_cast<int>(pasted.error().code)}, {"text", pasted.error().text}};
        }
        one["after"] = edits_on(setup.rows[1]);
        one["source_after"] = edits_on(setup.rows[0]);
        out["pastes"].push_back(std::move(one));
    }

    out["checks"] = json::array();
    for (const json &c : data["checks"]) {
        jobs::LayoutData layout;
        for (const json &row : c["layout"]["enhanced_layout"]) layout.enhanced_layout.push_back(item_of(row));
        jobs::Job job;
        for (const auto &[name, file] : c["sources"].items()) job.sources.push_back({name, file});
        const json &table = c["styles"];
        const auto styles_of = [&](const std::string &file, std::optional<int64_t> track) {
            jobs::TrackStyles styles;
            const std::string key = file + "#" + (track ? std::to_string(*track) : std::string("None"));
            if (!table.contains(key)) {
                styles.taken_out = false;
            } else if (table[key].is_string()) {
                styles.error = "the file cannot be read";
            } else {
                styles.used = table[key].get<std::vector<std::string>>();
                styles.defined = styles.used;
            }
            return styles;
        };
        const jobs::LayoutCheck check = jobs::check_layout(layout, job, styles_of);
        json lists = nullptr;
        if (check.changed) {
            lists = json::array();
            for (const jobs::LayoutItem &row : layout.enhanced_layout) lists.push_back(row.original_style_list);
        }
        out["checks"].push_back(
            {{"issues", check.issues}, {"tip", jobs::issues_tip(check.issues)}, {"saved_lists", std::move(lists)}});
    }
    // the lines table with a filter
    out["tables"] = json::array();
    for (const json &c : data["tables"]) {
        auto doc = opened(c["file"], c["text"], {{"filter_config", c["filter"]}});
        json one = json::object();
        if (doc) {
            const auto lines = static_cast<int64_t>(doc->data.events.size());
            one["overlaps"] = json::array();
            one["effects"] = json::array();
            for (int64_t i = 0; i < lines; ++i) {
                one["overlaps"].push_back(subtitles::overlapping_lines(doc->data, i));
                one["effects"].push_back(subtitles::has_effect_tags(doc->data.events[static_cast<size_t>(i)].text));
            }
            const std::vector<int64_t> flagged = subtitles::flagged_lines(*doc);
            one["flagged"] = flagged;
            one["kept"] = subtitles::kept_lines(*doc);
            one["said"] = subtitles::filter_said(*doc);
            one["jumps"] = json::array();
            for (int64_t picked = -1; picked < lines; ++picked) {
                const int64_t next = subtitles::next_flagged(flagged, picked);
                one["jumps"].push_back(next < 0 ? json(nullptr) : json(next));
            }
            one["outside"] = {subtitles::overlapping_lines(doc->data, -1),
                              subtitles::overlapping_lines(doc->data, lines)};
        }
        out["tables"].push_back(std::move(one));
    }
    std::cout << out.dump() << "\n";
    return 0;
}
