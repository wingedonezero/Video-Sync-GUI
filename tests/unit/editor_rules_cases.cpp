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

int run_editor_rules_cases(const char *path, const char *fonts_folder) {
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
                setup, 0, {c["style_patch"].dump(), c["font_replacements"].dump(), c["filter_config"].dump(), {}, {}});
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
    // the Fonts panel, with the fonts of the folder given
    out["fonts"] = json::array();
    if (fonts_folder) {
        // (a case with a folder of its own names it: one beside the cases' file)
        const std::string cases_file = path;
        const std::string beside = cases_file.substr(0, cases_file.find_last_of('/') + 1);
        for (const json &c : data["fonts"]) {
            const std::string folder = c.contains("folder") ? beside + c["folder"].get<std::string>() : fonts_folder;
            const std::vector<subtitles::FontFile> fonts = subtitles::scan_fonts(folder, true);
            const auto shorter = [&](const std::string &file) {
                return file.empty() ? json(nullptr) : json("{FONTS}" + file.substr(folder.size()));
            };
            const bool missing = c.value("missing_folder", false);
            json with = {{"style_patch", c["style_patch"]}};
            // (the folder's own place in a replacement's file)
            json replacements = c["replacements"];
            for (auto &[style, r] : replacements.items())
                if (r["font_file_path"].is_string()) {
                    std::string file = r["font_file_path"];
                    if (file.starts_with("{FONTS}")) file = folder + file.substr(7);
                    r["font_file_path"] = file;
                }
            with["font_replacements"] = replacements;
            auto doc = opened("fonts.ass", c["text"], with);
            json one = json::object();
            if (doc) {
                std::vector<subtitles::FontRow> rows =
                    subtitles::font_rows(*doc, missing ? std::vector<subtitles::FontFile>() : fonts);
                one["rows"] = json::array();
                one["offered"] = json::object();
                for (size_t i = 0; i < rows.size(); ++i) {
                    one["rows"].push_back({std::to_string(i + 1), rows[i].style, rows[i].original_font});
                    json choices = json::array();
                    for (const subtitles::FontChoice &choice : rows[i].choices)
                        choices.push_back(
                            {{"shown", choice.shown},
                             {"path", shorter(choice.path)},
                             {"libass_name", choice.libass_name.empty() ? json(nullptr) : json(choice.libass_name)}});
                    one["offered"][rows[i].style] = {{"current", rows[i].choices[rows[i].current].shown},
                                                     {"choices", std::move(choices)}};
                }
                if (c["picks"].is_object()) {
                    for (subtitles::FontRow &row : rows)
                        if (c["picks"].contains(row.style))
                            for (size_t i = 0; i < row.choices.size(); ++i)
                                if (row.choices[i].shown == c["picks"][row.style].get<std::string>()) {
                                    row.current = i;
                                    break;
                                }
                    json applied = json::object();
                    for (const subtitles::FontReplacement &r : subtitles::picked_fonts(rows))
                        applied[r.style] = {
                            {"original_font", r.original_font},
                            {"new_font_name", r.new_font_name},
                            {"font_file_path", r.font_file_path ? shorter(*r.font_file_path) : json(nullptr)}};
                    one["applied"] = std::move(applied);
                }
            }
            out["fonts"].push_back(std::move(one));
        }
    }
    // "Strip Tags": the rule on every text, and what the tab says after each press
    {
        const json &st = data["strips"];
        json after = json::array(), said = json::array();
        for (const json &text : st["before"]) after.push_back(subtitles::strip_style_tags(text.get<std::string>()));
        auto doc = opened("strip.ass", st["text"], json::object());
        if (doc)
            for (const json &press : st["said"]) {
                const std::vector<int64_t> lines = press["lines"];
                const size_t changed = subtitles::strip_tags(*doc, lines);
                json texts = json::array();
                for (const subtitles::Event &event : doc->data.events) texts.push_back(event.text);
                said.push_back({{"said", subtitles::strip_tags_said(lines.size(), changed).text},
                                {"done", subtitles::strip_tags_said(lines.size(), changed).done},
                                {"texts", std::move(texts)}});
            }
        out["strips"] = {{"after", std::move(after)}, {"said", std::move(said)}};
    }

    // sessions with a resample, stripped tags and lines given another style: the script after every step; and at
    // the end the track made anew of the file and the records alone, as the job is to make it
    const auto script_of = [](const subtitles::EditorDoc &doc) {
        const auto bytes = subtitles::ass_bytes(doc.data);
        return bytes ? json(*bytes) : json(nullptr);
    };
    out["edits"] = json::array();
    for (const json &c : data["edits"]["sessions"]) {
        auto doc = opened("edit.ass", c["text"], c["opened_with"]);
        if (!doc) {
            out["edits"].push_back({{"error", doc.error().text}});
            continue;
        }
        json session = {{"opened", script_of(*doc)}, {"steps", json::array()}};
        for (const json &s : c["steps"]) {
            const auto done = subtitles::apply_editor_step(*doc, s["step"].dump());
            json styles = json::array();
            for (const subtitles::Event &event : doc->data.events) styles.push_back(event.style);
            json after = {
                {"script", script_of(*doc)},
                {"kept", subtitles::kept_lines(*doc)},
                {"styles", std::move(styles)},
                {"script_edits", object_or_empty(subtitles::script_edits_json(doc->edits))},
                {"style_patch", object_or_empty(subtitles::style_patch_json(subtitles::style_changes(*doc)))}};
            if (!done) after["refused"] = static_cast<int>(done.error().code);
            session["steps"].push_back(std::move(after));
        }
        // the records alone, on the file as it is
        auto file = subtitles::read_ass(c["text"].get<std::string>(), "edit.ass");
        const auto edits = subtitles::script_edits_of(subtitles::script_edits_json(doc->edits));
        const auto patch = subtitles::style_patch_of(subtitles::style_patch_json(subtitles::style_changes(*doc)));
        if (file && edits && patch) {
            const subtitles::EditorDoc again =
                subtitles::open_editor(std::move(*file), *patch, doc->filter, doc->fonts, *edits);
            session["made_anew"] = script_of(again);
            session["made_anew_kept"] = subtitles::kept_lines(again);
        }
        out["edits"].push_back(std::move(session));
    }
    {
        auto doc = opened("edit.ass", data["edits"]["no_whole_number"]["text"], json::object());
        const auto before = doc ? script_of(*doc) : json(nullptr);
        const auto done = doc ? subtitles::apply_editor_step(*doc, R"({"resample": [1920, 1080]})") : Result<void>();
        // ... and a row that has a resample for such a file (the file was changed): the track without it
        auto file = subtitles::read_ass(data["edits"]["no_whole_number"]["text"].get<std::string>(), "edit.ass");
        subtitles::ScriptEdits kept;
        kept.resample = subtitles::Size{1920, 1080};
        kept.stripped = {3};
        json without = nullptr;
        if (file) {
            const subtitles::EditorDoc opened_with =
                subtitles::open_editor(std::move(*file), {}, std::nullopt, {}, kept);
            without = {{"script_edits", object_or_empty(subtitles::script_edits_json(opened_with.edits))},
                       {"line", opened_with.data.events[3].text}};
        }
        out["no_whole_number"] = {{"refused", done ? json(nullptr) : json(static_cast<int>(done.error().code))},
                                  {"unchanged", doc && script_of(*doc) == before},
                                  {"opened_with_a_resample", std::move(without)}};
    }

    std::cout << out.dump() << "\n";
    return 0;
}
