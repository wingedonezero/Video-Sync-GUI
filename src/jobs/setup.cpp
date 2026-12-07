#include "jobs/setup.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>
#include <tuple>

#include <json.hpp>

#include "base/numbox.h"
#include "base/pytext.h"

namespace vsg::jobs {

namespace {

// The first run of ASCII digits in a name as a number; 0 when there is none
// (Python: int(re.search(r"\d+", k).group()) for the names the app gives).
int64_t number_in(std::string_view name) {
    size_t at = 0;
    while (at < name.size() && !(name[at] >= '0' && name[at] <= '9')) ++at;
    int64_t n = 0;
    for (; at < name.size() && name[at] >= '0' && name[at] <= '9'; ++at) {
        if (n > (INT64_MAX - 9) / 10) return INT64_MAX;
        n = n * 10 + (name[at] - '0');
    }
    return n;
}

Result<void> no_row(const Setup &setup, size_t row) {
    return fail(Msg::SetupNoSuchRow, std::format("the set-up has no row {} (it has {})", row, setup.rows.size()));
}

} // namespace

std::vector<std::string> available_sources(const TrackInfo &tracks) {
    std::vector<std::string> out;
    for (const auto &[source, list] : tracks) out.push_back(source);
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string &a, const std::string &b) { return number_in(a) < number_in(b); });
    return out;
}

bool is_blocked_video(std::string_view type, std::string_view source) {
    return type == "video" && source != "Source 1";
}

LayoutItem item_of(const media::ListedTrack &track) {
    LayoutItem row;
    row.source = track.source;
    row.original_path = track.original_path;
    row.id = track.id;
    row.type = track.type;
    row.codec_id = track.codec_id;
    row.lang = track.lang;
    row.name = track.name;
    row.audio_channels = track.audio_channels;
    row.description = track.description;
    return row;
}

double size_box(double value) {
    // Qt's QDoubleSpinBox with two decimals, from 0.1 to 10 (base/numbox.h)
    return two_decimal_box(value, 0.1, 10.0);
}

void clean_item(LayoutItem &item) {
    const bool subs = item.type == "subtitles", audio = item.type == "audio";
    if (!subs) {
        item.is_forced_display = false;
        item.perform_ocr = false;
        item.convert_to_ass = false;
        item.rescale = false;
        item.size_multiplier = 1.0;
    } else {
        item.size_multiplier = size_box(item.size_multiplier);
    }
    if (!audio) item.convert_to_flac = false;
    // the list of sources to time to is shown for an external subtitle only; its first choice is Source 1
    if (subs && item.source == "External") {
        if (!item.sync_to) item.sync_to = "Source 1";
    } else {
        item.sync_to.reset();
    }
}

void normalize_single_default(std::vector<LayoutItem> &rows, std::string_view type, bool force_if_none) {
    LayoutItem *first = nullptr;
    for (LayoutItem &row : rows)
        if (row.type == type && row.is_default) {
            first = &row;
            break;
        }
    if (!first && force_if_none)
        for (LayoutItem &row : rows)
            if (row.type == type) {
                row.is_default = true;
                first = &row;
                break;
            }
    for (LayoutItem &row : rows)
        if (row.type == type && &row != first) row.is_default = false;
}

void normalize_forced_subtitles(std::vector<LayoutItem> &rows) {
    bool seen = false;
    for (LayoutItem &row : rows) {
        if (row.type != "subtitles" || !row.is_forced_display) continue;
        if (seen) row.is_forced_display = false;
        seen = true;
    }
}

std::vector<LayoutItem> final_rows(std::vector<LayoutItem> rows) {
    normalize_single_default(rows, "audio", true);
    normalize_single_default(rows, "subtitles", false);
    normalize_forced_subtitles(rows);
    for (LayoutItem &row : rows) clean_item(row);
    return rows;
}

std::vector<LayoutItem> prepopulate(const std::vector<LayoutItem> &saved, const TrackInfo &tracks) {
    // the tracks there are, each by its source, its type and its place among those
    using Place = std::tuple<std::string, std::string, int64_t>;
    std::map<Place, const media::ListedTrack *> pool;
    std::map<std::pair<std::string, std::string>, int64_t> counted;
    for (const auto &[source, list] : tracks)
        for (const media::ListedTrack &t : list) pool[{source, t.type, counted[{source, t.type}]++}] = &t;

    std::vector<LayoutItem> out;
    counted.clear();
    for (const LayoutItem &row : saved) {
        if (row.is_generated) {
            // made of another track's lines: there is no track of its own to find, only the one it is made of
            if (!row.source_track_id) continue;
            bool there = false;
            for (const auto &[source, list] : tracks)
                if (source == row.source)
                    for (const media::ListedTrack &t : list) there = there || t.id == *row.source_track_id;
            if (there) out.push_back(row);
            continue;
        }
        const int64_t place = counted[{row.source, row.type}]++;
        if (!pool.contains({row.source, row.type, place})) continue;
        // the saved row stands as it is (the Python app fills in from the track only what the row lacks)
        out.push_back(row);
    }
    std::erase_if(out, [](const LayoutItem &row) { return is_blocked_video(row.type, row.source); });
    // as the window's row shows it: a subtitle's size in the number box
    for (LayoutItem &row : out)
        if (row.type == "subtitles") row.size_multiplier = size_box(row.size_multiplier);
    return out;
}

Setup open_setup(TrackInfo tracks, const LayoutData *saved, std::vector<ChapterChoice> chapter_choices) {
    Setup setup;
    setup.tracks = std::move(tracks);
    const std::vector<std::string> sources = available_sources(setup.tracks);
    // a choice for every source in the window's order (one not looked at cannot be used), then "None"
    for (const std::string &source : sources) {
        const auto it = std::find_if(chapter_choices.begin(), chapter_choices.end(),
                                     [&](const ChapterChoice &c) { return c.source == source; });
        if (it != chapter_choices.end())
            setup.chapter_choices.push_back(*it);
        else
            setup.chapter_choices.push_back({source, source == "Source 1", "", source == "Source 1"});
    }
    setup.chapter_choices.push_back({"None", true, "", true});
    if (!saved) return setup;

    const std::vector<LayoutItem> rows = rows_in_order(*saved);
    setup.from_saved = !rows.empty();
    setup.rows = prepopulate(rows, setup.tracks);
    for (const std::string &source : sources)
        if (std::find(saved->attachment_sources.begin(), saved->attachment_sources.end(), source) !=
            saved->attachment_sources.end())
            setup.attachment_sources.push_back(source);
    setup.source_settings = saved->source_settings;
    const auto choice = std::find_if(setup.chapter_choices.begin(), setup.chapter_choices.end(),
                                     [&](const ChapterChoice &c) { return c.source == saved->chapter_source; });
    setup.chapter_source = choice != setup.chapter_choices.end() && choice->usable ? saved->chapter_source : "Source 1";
    return setup;
}

namespace {

// A track to take: a source's by its id, an external file's by its place among the files added.
const media::ListedTrack *track_of(const Setup &setup, std::string_view source, int64_t id) {
    if (source == "External")
        return id >= 0 && static_cast<size_t>(id) < setup.external.size() ? &setup.external[static_cast<size_t>(id)]
                                                                          : nullptr;
    for (const auto &[name, list] : setup.tracks) {
        if (name != source) continue;
        for (const media::ListedTrack &t : list)
            if (t.id == id) return &t;
    }
    return nullptr;
}

} // namespace

Result<media::ListedTrack> external_track(const std::string &file, std::string_view ffprobe_json) {
    const std::string name = py::path_name(file);
    if (ffprobe_json.empty())
        return fail(Msg::ExternalSubtitleRefused, std::format("[WARN] ffprobe found no subtitle stream in {}", name));
    const nlohmann::json root = nlohmann::json::parse(ffprobe_json, nullptr, false);
    if (root.is_discarded() || !root.is_object())
        return fail(Msg::ExternalSubtitleRefused,
                    std::format("[ERROR] Failed to process external file {}: ffprobe's answer is not JSON", file));
    const auto streams = root.find("streams");
    if (streams == root.end() || !streams->is_array() || streams->empty() || !streams->front().is_object())
        return fail(Msg::ExternalSubtitleRefused, std::format("[WARN] No subtitle streams found in {}", name));
    const nlohmann::json &info = streams->front();
    const auto text_of = [&](const nlohmann::json &object, const char *key) -> std::optional<std::string> {
        const auto it = object.find(key);
        return it != object.end() && it->is_string() ? std::optional<std::string>(it->get<std::string>())
                                                     : std::nullopt;
    };
    const std::optional<std::string> kind = text_of(info, "codec_type");
    if (kind != "subtitle")
        return fail(Msg::ExternalSubtitleRefused,
                    std::format("[WARN] {} stream is not a subtitle (got: {})", name, kind.value_or("None")));
    const std::optional<std::string> codec = text_of(info, "codec_name");
    media::ListedTrack track;
    track.source = "External";
    track.original_path = file;
    track.id = 0;
    track.type = "subtitles";
    track.codec_id = codec == "subrip"              ? "S_TEXT/UTF8"
                     : codec == "ssa"               ? "S_TEXT/SSA"
                     : codec == "ass"               ? "S_TEXT/ASS"
                     : codec == "hdmv_pgs_subtitle" ? "S_HDMV/PGS"
                                                    : "S_" + py::upper_ascii(codec.value_or("UNKNOWN"));
    track.lang = "und";
    if (const auto tags = info.find("tags"); tags != info.end() && tags->is_object())
        track.lang = text_of(*tags, "language").value_or("und");
    track.name = py::path_stem(file);
    return track;
}

Result<media::ListedTrack> probe_external_subtitle(const std::string &file, const std::string &ffprobe,
                                                   const media::ToolLogOptions &log, const std::atomic<bool> *cancel) {
    const auto printed =
        media::run_tool({ffprobe, "-v", "error", "-select_streams", "s:0", "-show_entries",
                         "stream=codec_name,codec_long_name,codec_type:stream_tags=language", "-of", "json", file},
                        log, cancel);
    return external_track(file, printed ? std::string_view(*printed) : std::string_view());
}

void add_external(Setup &setup, media::ListedTrack track) {
    setup.external.push_back(std::move(track));
}

std::vector<std::pair<std::string, std::string>> sync_to_choices(const Setup &setup) {
    std::vector<std::pair<std::string, std::string>> out = {{"Default (Source 1)", "Source 1"}};
    for (const std::string &source : available_sources(setup.tracks))
        if (source != "Source 1") out.emplace_back(source, source);
    return out;
}

Result<void> set_sync_to(Setup &setup, size_t row, std::string_view source) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    LayoutItem &item = setup.rows[row];
    if (item.type != "subtitles" || item.source != "External")
        return fail(Msg::SetupNotForType,
                    std::format("row {} is no external subtitle: only such a one is timed to a source of choice", row));
    const auto choices = sync_to_choices(setup);
    if (std::none_of(choices.begin(), choices.end(), [&](const auto &c) { return c.second == source; }))
        return fail(Msg::SetupStepUnknown, std::format("sync-to: the job has no source {}", source));
    item.sync_to = std::string(source);
    return {};
}

Result<EditRequest> edit_request(const Setup &setup, size_t row) {
    if (row >= setup.rows.size())
        return fail(Msg::SetupNoSuchRow, std::format("the set-up has no row {} (it has {})", row, setup.rows.size()));
    const LayoutItem &item = setup.rows[row];
    if (item.type != "subtitles")
        return fail(Msg::SetupNotForType,
                    std::format("the style editor is for a subtitle row: row {} is {}", row, item.type));
    EditRequest request;
    // the preview plays the row's own source; a file that is in no source is shown on Source 1
    const std::string_view plays =
        item.source == "External" ? std::string_view("Source 1") : std::string_view(item.source);
    for (const auto &[name, tracks] : setup.tracks)
        if (name == plays && !tracks.empty()) request.video = tracks.front().original_path;
    if (request.video.empty())
        return fail(Msg::EditTrackRefused, std::format("Reference video path is missing for {}.", plays));
    const std::string codec = py::upper_ascii(item.codec_id);
    const bool image = codec.find("VOBSUB") != std::string::npos || codec.find("PGS") != std::string::npos ||
                       codec.find("HDMV") != std::string::npos;
    if (image && !item.perform_ocr)
        return fail(Msg::EditTrackRefused,
                    "This is an image-based subtitle (VobSub/PGS) which cannot be edited directly.\n\n"
                    "To use the Style Editor, enable 'Perform OCR' in Track Settings first. "
                    "This will convert the images to editable text.");
    request.ocr_first = image;
    request.file = item.original_path;
    if (item.source != "External") request.track = item.id;
    return request;
}

// ---- the style editor's result on a row ----

namespace {

using Ordered = nlohmann::ordered_json;

// A record's text as an object: nothing for no text, text that is no JSON, null, or an empty object ("falsy" in
// Python).
std::optional<Ordered> record_of(const JsonText &text) {
    if (text.empty()) return std::nullopt;
    Ordered value = Ordered::parse(text, nullptr, false);
    if (value.is_discarded() || !value.is_object() || value.empty()) return std::nullopt;
    return value;
}

Result<void> not_a_subtitle_row(const Setup &setup, size_t row, std::string_view what) {
    return fail(Msg::SetupNotForType,
                std::format("{} is for a subtitle row: row {} is {}", what, row, setup.rows[row].type));
}

std::string joined(const std::vector<std::string> &parts, std::string_view with) {
    std::string out;
    for (const std::string &part : parts) {
        if (!out.empty()) out += with;
        out += part;
    }
    return out;
}

std::vector<std::string> sorted_names(std::vector<std::string> names) {
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

bool among(const std::vector<std::string> &names, const std::string &name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

} // namespace

std::vector<std::string> script_edit_marks(const JsonText &script_edits) {
    std::vector<std::string> marks;
    const auto script = record_of(script_edits);
    if (!script) return marks;
    if (const auto size = script->find("resample"); size != script->end() && size->is_array() && size->size() == 2 &&
                                                    (*size)[0].is_number_integer() && (*size)[1].is_number_integer())
        marks.push_back(std::format("Resampled {}x{}", (*size)[0].get<int64_t>(), (*size)[1].get<int64_t>()));
    size_t lines = 0;
    if (const auto stripped = script->find("stripped_lines"); stripped != script->end() && stripped->is_array())
        lines += stripped->size();
    if (const auto styles = script->find("line_styles"); styles != script->end() && styles->is_object())
        lines += styles->size();
    if (lines > 0) marks.push_back(std::format("Line edits: {}", lines));
    return marks;
}

Result<void> set_style_edits(Setup &setup, size_t row, const StyleEdits &edits) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    if (setup.rows[row].type != "subtitles") return not_a_subtitle_row(setup, row, "the style editor");
    LayoutItem &item = setup.rows[row];
    const auto patch = record_of(edits.style_patch), fonts = record_of(edits.font_replacements),
               filter = record_of(edits.filter_config);
    item.style_patch = patch ? patch->dump() : JsonText();
    item.font_replacements = fonts ? fonts->dump() : JsonText();
    const auto script = record_of(edits.script_edits);
    item.script_edits = script ? script->dump() : JsonText();
    if (filter) {
        item.filter_config = filter->dump();
        // a signs track is no longer marked as still to be configured, and keeps the styles its source has now
        if (item.is_generated && !edits.styles_in_use.empty())
            item.original_style_list = sorted_names(edits.styles_in_use);
        if (item.is_generated) {
            if (auto extra = record_of(item.extra); extra && extra->contains("needs_configuration")) {
                extra->erase("needs_configuration");
                item.extra = extra->empty() ? JsonText() : extra->dump();
            }
        }
    }
    return {};
}

Result<std::string> copy_style_edits(Setup &setup, size_t row) {
    if (row >= setup.rows.size()) return std::unexpected(no_row(setup, row).error());
    if (setup.rows[row].type != "subtitles")
        return std::unexpected(not_a_subtitle_row(setup, row, "Copy Style Edits").error());
    const LayoutItem &item = setup.rows[row];
    const auto patch = record_of(item.style_patch), fonts = record_of(item.font_replacements);
    if (!patch && !fonts)
        return fail(Msg::StyleEditsRefused,
                    "No style edits found on this track.\n\nUse the Style Editor to make changes first.");
    // (a resample goes with the style changes: their sizes are the resampled script's)
    const auto script = record_of(item.script_edits);
    setup.style_clip =
        Setup::StyleClip{patch ? patch->dump() : JsonText(), fonts ? fonts->dump() : JsonText(),
                         script && script->contains("resample") ? (*script)["resample"].dump() : JsonText(),
                         !item.custom_name.empty()   ? item.custom_name
                         : !item.description.empty() ? item.description
                                                     : std::string("Unknown")};
    std::vector<std::string> parts;
    if (patch) parts.push_back(std::format("{} style patch(es)", patch->size()));
    if (fonts) parts.push_back(std::format("{} font replacement(s)", fonts->size()));
    return std::format("✅ Copied {} to clipboard.", joined(parts, ", "));
}

Result<StyleEditsPasted> paste_style_edits(Setup &setup, size_t row, const std::vector<std::string> &track_styles) {
    if (row >= setup.rows.size()) return std::unexpected(no_row(setup, row).error());
    if (setup.rows[row].type != "subtitles")
        return std::unexpected(not_a_subtitle_row(setup, row, "Paste Style Edits").error());
    if (!setup.style_clip)
        return fail(Msg::StyleEditsRefused, "Clipboard is empty.\n\nCopy style edits from another track first.");
    const auto patch = record_of(setup.style_clip->style_patch), fonts = record_of(setup.style_clip->font_replacements);
    if (!patch && !fonts) return fail(Msg::StyleEditsRefused, "Clipboard contains no style edits.");

    StyleEditsPasted out;
    Ordered fitting_patch = Ordered::object(), fitting_fonts = Ordered::object();
    if (patch)
        for (const auto &[style, values] : patch->items()) {
            if (among(track_styles, style))
                fitting_patch[style] = values;
            else
                out.warnings.push_back(std::format("Style patch: '{}' not found", style));
        }
    if (fonts)
        for (const auto &[style, values] : fonts->items()) {
            if (among(track_styles, style))
                fitting_fonts[style] = values;
            else
                out.warnings.push_back(std::format("Font replacement: '{}' not found", style));
        }
    if (fitting_patch.empty() && fitting_fonts.empty())
        return fail(Msg::StyleEditsRefused,
                    "None of the styles in the clipboard exist in the target track.\n\nMissing styles:\n" +
                        joined(out.warnings, "\n"));

    LayoutItem &item = setup.rows[row];
    // onto what the row has: a style the row has edits for takes the copied ones, where it stands
    const auto merged = [](const JsonText &has, const Ordered &more) {
        Ordered all = record_of(has).value_or(Ordered::object());
        for (const auto &[style, values] : more.items()) all[style] = values;
        return all.empty() ? JsonText() : all.dump();
    };
    if (const JsonText all = merged(item.style_patch, fitting_patch); !all.empty()) item.style_patch = all;
    if (const JsonText all = merged(item.font_replacements, fitting_fonts); !all.empty()) item.font_replacements = all;
    // the size the copied changes were made at: the row's script is resampled to it too
    if (!setup.style_clip->resample.empty()) {
        Ordered script = record_of(item.script_edits).value_or(Ordered::object());
        script["resample"] = Ordered::parse(setup.style_clip->resample, nullptr, false);
        item.script_edits = script.dump();
    }

    std::vector<std::string> parts;
    if (!fitting_patch.empty()) parts.push_back(std::format("{} style patch(es)", fitting_patch.size()));
    if (!fitting_fonts.empty()) parts.push_back(std::format("{} font replacement(s)", fitting_fonts.size()));
    out.said = std::format("✅ Applied {}.", joined(parts, ", "));
    if (!out.warnings.empty()) {
        out.said += std::format(" ({} skipped)", out.warnings.size());
        item.pasted_warnings = out.warnings;
    }
    return out;
}

// ---- the queue's checks of a configured job ----

LayoutCheck check_layout(LayoutData &layout, const Job &job, const TrackStylesProbe &styles_of) {
    LayoutCheck out;
    const auto file_of = [&](const std::string &source) {
        for (const Source &s : job.sources)
            if (s.name == source) return s.path;
        return std::string();
    };
    const auto names_in = [](const JsonText &text) {
        std::vector<std::string> names;
        if (const auto record = record_of(text))
            for (const auto &[name, value] : record->items()) names.push_back(name);
        return names;
    };
    const auto not_in = [](const std::vector<std::string> &names, const std::vector<std::string> &have) {
        std::vector<std::string> missing;
        for (const std::string &name : names)
            if (!among(have, name)) missing.push_back(name);
        return missing;
    };

    // the signs tracks: against the styles their source had when they were set up
    for (LayoutItem &track : layout.enhanced_layout) {
        if (!track.is_generated || track.original_style_list.empty()) continue;
        const std::string name = !track.custom_name.empty() ? track.custom_name : track.name;
        const auto say = [&](const std::string &what) {
            out.issues.push_back(std::format("Generated: '{}': {}", name, what));
        };
        const std::string file = file_of(track.source);
        if (file.empty()) {
            say(std::format("Source '{}' not found", track.source));
            continue;
        }
        const TrackStyles styles = styles_of(file, track.source_track_id);
        if (!styles.error.empty()) {
            say(std::format("Could not validate styles ({})", styles.error));
            continue;
        }
        if (!styles.taken_out) {
            say("Could not extract source track for validation");
            continue;
        }
        std::vector<std::string> filter_styles;
        if (const auto filter = record_of(track.filter_config);
            filter && filter->contains("filter_styles") && (*filter)["filter_styles"].is_array())
            for (const Ordered &style : (*filter)["filter_styles"])
                if (style.is_string()) filter_styles.push_back(style);
        // A style the file has but no line uses (its lines are all comments) is not "not found": it filters
        // nothing and is no fault. (The Python queue holds the filter against the styles in use, and so says of a
        // style that is there, with only comment lines, that it is not in the file. Fixed here.)
        std::vector<std::string> in_file = styles.used;
        in_file.insert(in_file.end(), styles.defined.begin(), styles.defined.end());
        if (const auto gone = not_in(filter_styles, in_file); !gone.empty())
            say(std::format("Filter styles not found in target file: {} - Generated track may not filter any events",
                            joined(gone, ", ")));
        const std::vector<std::string> had = sorted_names(track.original_style_list), has = sorted_names(styles.used);
        if (had == has) continue;
        const std::vector<std::string> missing = not_in(had, has), extra = not_in(has, had);
        if (extra.empty()) {
            // only fewer styles than before: nothing unwanted can come in, so the list is brought up to date
            track.original_style_list = has;
            out.changed = true;
        } else {
            std::vector<std::string> parts;
            if (!missing.empty()) parts.push_back("Missing: " + joined(missing, ", "));
            parts.push_back("Extra: " + joined(extra, ", "));
            say(std::format("Style set mismatch ({})", joined(parts, "; ")));
        }
    }

    // the style changes and font replacements: for styles the track uses
    for (const LayoutItem &track : layout.enhanced_layout) {
        if (track.type != "subtitles") continue;
        const std::vector<std::string> patched = names_in(track.style_patch),
                                       replaced = names_in(track.font_replacements);
        if (patched.empty() && replaced.empty()) continue;
        const std::string name = !track.custom_name.empty() ? track.custom_name : track.description;
        const auto say = [&](const std::string &what) {
            out.issues.push_back(std::format("Style Edit: '{}'{}", name, what));
        };
        if (track.perform_ocr) {
            // what OCR makes has these two styles, whatever the track
            const std::vector<std::string> made = {"Default", "Top"};
            if (const auto gone = sorted_names(not_in(patched, made)); !gone.empty())
                say(std::format(
                    " (OCR): Style patch references styles not in OCR output: {} (OCR only has: Default, Top)",
                    joined(gone, ", ")));
            if (const auto gone = sorted_names(not_in(replaced, made)); !gone.empty())
                say(std::format(
                    " (OCR): Font replacements reference styles not in OCR output: {} (OCR only has: Default, Top)",
                    joined(gone, ", ")));
            continue;
        }
        const std::string file = file_of(track.source);
        if (file.empty()) {
            say(std::format(": Source '{}' not found", track.source));
            continue;
        }
        const TrackStyles styles = styles_of(file, track.id);
        if (!styles.error.empty()) {
            say(std::format(": Could not validate style edits ({})", styles.error));
            continue;
        }
        if (!styles.taken_out) {
            say(": Could not extract track for style validation");
            continue;
        }
        if (const auto gone = sorted_names(not_in(patched, styles.used)); !gone.empty())
            say(std::format(": Style patch references missing styles: {}", joined(gone, ", ")));
        if (const auto gone = sorted_names(not_in(replaced, styles.used)); !gone.empty())
            say(std::format(": Font replacements reference missing styles: {}", joined(gone, ", ")));
    }
    return out;
}

std::string issues_tip(const std::vector<std::string> &issues) {
    return issues.empty() ? std::string() : "Layout validation warnings:\n" + joined(issues, "\n");
}

bool can_make_signs(std::string_view type, std::string_view codec_id) {
    const std::string codec = py::upper_ascii(codec_id);
    return type == "subtitles" && (codec == "S_TEXT/UTF8" || codec == "S_TEXT/ASS" || codec == "S_TEXT/SSA");
}

Result<void> add_generated_track(Setup &setup, std::string_view source, int64_t id) {
    const media::ListedTrack *track = track_of(setup, source, id);
    if (!track) return fail(Msg::SetupNoSuchTrack, std::format("{} has no track {}", source, id));
    if (!can_make_signs(track->type, track->codec_id))
        return fail(Msg::SetupNotForType,
                    std::format("a signs track is made of a text subtitle track (SRT, ASS, SSA): {} track {} is {} {}",
                                source, id, track->type, track->codec_id));
    LayoutItem row = item_of(*track);
    row.is_generated = true;
    row.source_track_id = track->id;
    row.extra = R"({"needs_configuration":true})"; // which styles it keeps is still to be chosen (the style editor)
    setup.rows.push_back(std::move(row));
    return {};
}

Result<void> add_track(Setup &setup, std::string_view source, int64_t id) {
    if (source == "External") {
        const media::ListedTrack *track = track_of(setup, source, id);
        if (!track)
            return fail(Msg::SetupNoSuchTrack,
                        std::format("there is no external subtitle file {} (there are {})", id, setup.external.size()));
        setup.rows.push_back(item_of(*track));
        return {};
    }
    for (const auto &[name, list] : setup.tracks) {
        if (name != source) continue;
        for (const media::ListedTrack &t : list) {
            if (t.id != id) continue;
            if (is_blocked_video(t.type, t.source))
                return fail(Msg::SetupVideoBlocked,
                            "Video from other sources is disabled. Only Source 1 video is allowed.");
            setup.rows.push_back(item_of(t));
            return {};
        }
    }
    return fail(Msg::SetupNoSuchTrack, std::format("{} has no track {}", source, id));
}

Result<void> click_default(Setup &setup, size_t row) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    const bool ticked = !setup.rows[row].is_default;
    const std::string type = setup.rows[row].type;
    for (LayoutItem &other : setup.rows)
        if (other.type == type) other.is_default = false;
    setup.rows[row].is_default = ticked;
    return {};
}

Result<void> click_forced(Setup &setup, size_t row) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    if (setup.rows[row].type != "subtitles")
        return fail(Msg::SetupNotForType, std::format("row {} is no subtitle track: Forced is a subtitle's", row));
    const bool ticked = !setup.rows[row].is_forced_display;
    for (LayoutItem &other : setup.rows)
        if (other.type == "subtitles") other.is_forced_display = false;
    setup.rows[row].is_forced_display = ticked;
    return {};
}

Result<void> click_name(Setup &setup, size_t row) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    setup.rows[row].apply_track_name = !setup.rows[row].apply_track_name;
    return {};
}

Result<void> move_row(Setup &setup, size_t row, int by) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    if (by != -1 && by != 1) return fail(Msg::SetupStepUnknown, "a row moves one place up (-1) or down (1)");
    if ((by < 0 && row == 0) || (by > 0 && row + 1 == setup.rows.size())) return {};
    std::swap(setup.rows[row], setup.rows[by < 0 ? row - 1 : row + 1]);
    return {};
}

Result<void> remove_row(Setup &setup, size_t row) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    setup.rows.erase(setup.rows.begin() + static_cast<std::ptrdiff_t>(row));
    return {};
}

const std::vector<LanguageChoice> &language_choices() {
    static const std::vector<LanguageChoice> choices = {
        {"Keep Original", "", false},       {"Undetermined (und)", "und", true}, {"English (eng)", "eng", true},
        {"Japanese (jpn)", "jpn", false},   {"Chinese (zho)", "zho", false},     {"Spanish (spa)", "spa", false},
        {"French (fra)", "fra", false},     {"German (deu)", "deu", false},      {"Italian (ita)", "ita", false},
        {"Portuguese (por)", "por", false}, {"Russian (rus)", "rus", false},     {"Korean (kor)", "kor", false},
        {"Arabic (ara)", "ara", false},     {"Turkish (tur)", "tur", false},     {"Polish (pol)", "pol", false},
        {"Dutch (nld)", "nld", false},      {"Swedish (swe)", "swe", false},     {"Norwegian (nor)", "nor", false},
        {"Finnish (fin)", "fin", false},    {"Danish (dan)", "dan", false},      {"Czech (ces)", "ces", false},
        {"Hungarian (hun)", "hun", false},  {"Greek (ell)", "ell", false},       {"Hebrew (heb)", "heb", false},
        {"Thai (tha)", "tha", false},       {"Vietnamese (vie)", "vie", false},  {"Hindi (hin)", "hin", false},
    };
    return choices;
}

TrackSettingsOffer track_settings_offer(std::string_view type, std::string_view codec_id) {
    const std::string codec = py::upper_ascii(codec_id);
    const auto has = [&](std::string_view part) { return codec.find(part) != std::string::npos; };
    TrackSettingsOffer offer;
    if (type == "audio") {
        offer.saved_names = true;
        offer.audio_options = true;
        // a lossless codec (PCM, TrueHD, MLP, DTS: whether a DTS track is lossless is found out when the job runs);
        // a FLAC track needs no box, it is encoded again whenever its delay changes it
        offer.to_flac =
            !has("A_FLAC") && (has("A_PCM") || has("A_MS/ACM") || has("A_TRUEHD") || has("A_MLP") || has("A_DTS"));
    } else if (type == "subtitles") {
        offer.saved_names = true;
        offer.subtitle_options = true;
        offer.ocr = has("VOBSUB") || has("PGS");
        offer.to_ass = has("S_TEXT/UTF8");
        offer.sync_exclusions = has("S_TEXT/ASS") || has("S_TEXT/SSA");
    }
    return offer;
}

TrackSettings track_settings_of(const LayoutItem &row) {
    // the row as it would be saved (what is not its kind's is off), then as the window's controls take it
    LayoutItem as_saved = row;
    clean_item(as_saved);
    const TrackSettingsOffer offer = track_settings_offer(row.type, row.codec_id);
    TrackSettings out;
    const auto &choices = language_choices();
    const bool offered = std::any_of(choices.begin(), choices.end(),
                                     [&](const LanguageChoice &c) { return c.code == as_saved.custom_lang; });
    out.custom_lang = offered ? as_saved.custom_lang : std::string();
    out.custom_name = as_saved.custom_name;
    out.perform_ocr = as_saved.perform_ocr;
    out.convert_to_ass = as_saved.convert_to_ass;
    out.convert_to_flac = as_saved.convert_to_flac && !(row.type == "audio" && !offer.to_flac);
    out.rescale = as_saved.rescale;
    out.size_multiplier = size_box(as_saved.size_multiplier);
    return out;
}

Result<void> set_track_settings(Setup &setup, size_t row, const TrackSettings &values) {
    if (row >= setup.rows.size()) return no_row(setup, row);
    LayoutItem &item = setup.rows[row];
    const TrackSettingsOffer offer = track_settings_offer(item.type, item.codec_id);
    const TrackSettings opened = track_settings_of(item);
    const auto refused = [&](std::string_view what, std::string_view why) {
        return fail(Msg::TrackSettingRefused,
                    std::format("row {} ({}, {}): {} {}", row, item.type, item.codec_id, what, why));
    };
    const auto &choices = language_choices();
    if (std::none_of(choices.begin(), choices.end(),
                     [&](const LanguageChoice &c) { return c.code == values.custom_lang; }))
        return refused(values.custom_lang, "is not a language the track settings offer");
    if (values.convert_to_flac != opened.convert_to_flac && !offer.to_flac)
        return refused("to FLAC", item.type == "audio" ? "is for a lossless codec that is not FLAC already"
                                                       : "is an audio track's");
    if (values.perform_ocr != opened.perform_ocr && !offer.ocr)
        return refused("OCR", item.type == "subtitles" ? "is for an image subtitle track (VobSub, PGS)"
                                                       : "is a subtitle track's");
    if (values.convert_to_ass != opened.convert_to_ass && !offer.to_ass)
        return refused("to ASS", item.type == "subtitles" ? "is for an SRT track" : "is a subtitle track's");
    if (values.rescale != opened.rescale && !offer.subtitle_options) return refused("rescale", "is a subtitle track's");
    if (size_box(values.size_multiplier) != opened.size_multiplier && !offer.subtitle_options)
        return refused("the size", "is a subtitle track's");

    item.perform_ocr = values.perform_ocr;
    item.convert_to_ass = values.convert_to_ass;
    item.convert_to_flac = values.convert_to_flac;
    item.rescale = values.rescale;
    item.size_multiplier = size_box(values.size_multiplier);
    item.custom_lang = values.custom_lang;
    item.custom_name = py::strip(values.custom_name);
    // with no style named, what belongs to the styles goes too (the Python row drops the three together)
    if (item.sync_exclusion_styles.empty()) {
        item.sync_exclusion_mode = "exclude";
        item.sync_exclusion_original_style_list.clear();
    }
    return {};
}

void set_attachments(Setup &setup, const std::vector<std::string> &sources) {
    setup.attachment_sources.clear();
    for (const std::string &source : available_sources(setup.tracks))
        if (std::find(sources.begin(), sources.end(), source) != sources.end())
            setup.attachment_sources.push_back(source);
}

Result<void> set_chapter_source(Setup &setup, std::string_view source) {
    for (const ChapterChoice &choice : setup.chapter_choices) {
        if (choice.source != source) continue;
        if (!choice.usable)
            return fail(Msg::SetupStepUnknown,
                        choice.probed
                            ? std::format("Cannot use {} as chapter donor: {}.", source, choice.why_not)
                            : std::format("Could not probe video stream of {} for compatibility check.", source));
        setup.chapter_source = std::string(source);
        return {};
    }
    return fail(Msg::SetupStepUnknown,
                std::format("chapters cannot be taken from {}: the job has no such source", source));
}

std::optional<SourceSettingsOffer> source_settings_offer(const Setup &setup, std::string_view source) {
    for (const auto &[name, list] : setup.tracks) {
        if (name != source) continue;
        SourceSettingsOffer offer;
        offer.source = name;
        offer.is_source1 = name == "Source 1";
        offer.separation = !offer.is_source1;
        offer.tracks.push_back({std::nullopt, "Auto (Language Fallback)"});
        int64_t index = 0;
        for (const media::ListedTrack &t : list) {
            if (t.type != "audio") continue;
            std::string label;
            if (!t.description.empty()) {
                label = std::format("Track {}: {}", index, t.description);
            } else {
                // a track with nothing said of it: put together from what is known
                label = std::format("Track {}", index);
                if (!t.lang.empty() && t.lang != "und") label += std::format(" [{}]", py::upper_ascii(t.lang));
                if (!t.name.empty()) label += std::format(" \"{}\"", t.name);
                if (t.audio_channels && *t.audio_channels != 0) label += std::format(" ({}ch)", *t.audio_channels);
                if (!t.codec_id.empty()) {
                    // the codec without its "A_" and what follows a slash ("A_PCM/INT/LIT" is "PCM")
                    std::string codec = t.codec_id;
                    for (size_t at = codec.find("A_"); at != std::string::npos; at = codec.find("A_", at))
                        codec.erase(at, 2);
                    label += std::format(" - {}", codec.substr(0, codec.find('/')));
                }
            }
            offer.tracks.push_back({index++, std::move(label)});
        }
        return offer;
    }
    return std::nullopt;
}

SourceSettings source_settings_of(const Setup &setup, std::string_view source) {
    SourceSettings out;
    out.source = std::string(source);
    const auto offer = source_settings_offer(setup, source);
    const auto offered = [&](const std::optional<int64_t> &index) {
        return index && offer &&
               std::any_of(offer->tracks.begin(), offer->tracks.end(),
                           [&](const SourceTrackChoice &c) { return c.index == index; });
    };
    for (const SourceSettings &kept : setup.source_settings) {
        if (kept.source != source) continue;
        if (source == "Source 1") {
            if (offered(kept.correlation_ref_track)) out.correlation_ref_track = kept.correlation_ref_track;
        } else {
            if (offered(kept.correlation_source_track)) out.correlation_source_track = kept.correlation_source_track;
            out.use_source_separation = kept.use_source_separation;
        }
    }
    return out;
}

Result<void> set_source_settings(Setup &setup, SourceSettings settings) {
    const auto offer = source_settings_offer(setup, settings.source);
    if (!offer)
        return fail(Msg::SetupStepUnknown, std::format("source-settings: the job has no source {}", settings.source));
    const auto refused = [&](std::string_view why) {
        return fail(Msg::SourceSettingRefused, std::format("{}: {}", settings.source, why));
    };
    if (offer->is_source1 && (settings.correlation_source_track || settings.use_source_separation))
        return refused(
            "Source 1 has a reference track to choose; a track to measure and source separation are another source's");
    if (!offer->is_source1 && settings.correlation_ref_track)
        return refused("the reference track is Source 1's to choose");
    const std::optional<int64_t> &track =
        offer->is_source1 ? settings.correlation_ref_track : settings.correlation_source_track;
    if (track && std::none_of(offer->tracks.begin(), offer->tracks.end(),
                              [&](const SourceTrackChoice &c) { return c.index == track; }))
        return refused(std::format("it has no audio track {} (it has {})", *track, offer->tracks.size() - 1));

    const auto it = std::find_if(setup.source_settings.begin(), setup.source_settings.end(),
                                 [&](const SourceSettings &s) { return s.source == settings.source; });
    if (settings.is_default()) {
        if (it != setup.source_settings.end()) setup.source_settings.erase(it);
    } else if (it != setup.source_settings.end()) {
        *it = std::move(settings);
    } else {
        setup.source_settings.push_back(std::move(settings));
    }
    return {};
}

bool clear_source_settings(Setup &setup, std::string_view source) {
    // (an entry that sets nothing, as a file may hold one, is nothing to clear: the menu does not offer it)
    bool had = false;
    for (const SourceSettings &s : setup.source_settings) had = had || (s.source == source && !s.is_default());
    if (had) std::erase_if(setup.source_settings, [&](const SourceSettings &s) { return s.source == source; });
    return had;
}

Result<LayoutData> finish(const Setup &setup, const Job &job) {
    std::vector<LayoutItem> rows = final_rows(setup.rows);
    if (rows.empty()) return fail(Msg::SetupEmpty, "no track is in the output: a set-up without one is not saved");
    return make_layout(job, std::move(rows), setup.attachment_sources, setup.tracks, setup.source_settings,
                       setup.chapter_source);
}

// ---- the steps as a file ----

namespace {

using Json = nlohmann::json;

Result<void> bad_step(std::string_view what) {
    return fail(Msg::SetupStepUnknown, std::string(what));
}

Result<size_t> row_of(const Json &value) {
    if (!value.is_number_integer() || value.get<int64_t>() < 0)
        return fail(Msg::SetupStepUnknown, "a row is a whole number, counted from 0");
    return static_cast<size_t>(value.get<int64_t>());
}

} // namespace

Result<void> apply_step(Setup &setup, std::string_view step_json, const StepTools &tools) {
    const Json step = Json::parse(step_json, nullptr, false);
    if (step.is_discarded() || !step.is_object() || step.size() != 1)
        return bad_step("a step is an object with one name: what is done, and to what");
    const std::string &what = step.begin().key();
    const Json &to = step.begin().value();

    if (what == "add") {
        if (!to.is_array() || to.size() != 2 || !to[0].is_string() || !to[1].is_number_integer())
            return bad_step("add takes a source's name and a track's id: [\"Source 2\", 1]");
        return add_track(setup, to[0].get<std::string>(), to[1].get<int64_t>());
    }
    if (what == "default" || what == "forced" || what == "name" || what == "remove") {
        const auto row = row_of(to);
        if (!row) return std::unexpected(row.error());
        return what == "default"  ? click_default(setup, *row)
               : what == "forced" ? click_forced(setup, *row)
               : what == "name"   ? click_name(setup, *row)
                                  : remove_row(setup, *row);
    }
    if (what == "move") {
        if (!to.is_array() || to.size() != 2 || !to[1].is_number_integer())
            return bad_step("move takes a row and -1 (up) or 1 (down): [2, -1]");
        const auto row = row_of(to[0]);
        if (!row) return std::unexpected(row.error());
        const int64_t by = to[1].get<int64_t>();
        return move_row(setup, *row, by == -1 ? -1 : by == 1 ? 1 : 0);
    }
    if (what == "options") {
        if (!to.is_array() || to.size() != 2 || !to[1].is_object())
            return bad_step("options takes a row and what is set: [1, {\"convert_to_flac\": true}]");
        const auto row = row_of(to[0]);
        if (!row) return std::unexpected(row.error());
        if (*row >= setup.rows.size()) return no_row(setup, *row);
        // as in the window: it opens with the row's settings, these are changed, OK. What the window greys out or
        // does not show for the row's kind of track cannot be named at all, whatever the value.
        const LayoutItem &item = setup.rows[*row];
        const TrackSettingsOffer offer = track_settings_offer(item.type, item.codec_id);
        TrackSettings values = track_settings_of(item);
        for (const auto &[name, value] : to[1].items()) {
            const bool offered = name == "perform_ocr"                            ? offer.ocr
                                 : name == "convert_to_ass"                       ? offer.to_ass
                                 : name == "convert_to_flac"                      ? offer.to_flac
                                 : name == "rescale" || name == "size_multiplier" ? offer.subtitle_options
                                                                                  : true;
            if (!offered)
                return fail(Msg::TrackSettingRefused,
                            std::format("row {} ({}, {}): {} is not a setting this kind of track can have", *row,
                                        item.type, item.codec_id, name));
            bool *truth = name == "perform_ocr"       ? &values.perform_ocr
                          : name == "convert_to_ass"  ? &values.convert_to_ass
                          : name == "convert_to_flac" ? &values.convert_to_flac
                          : name == "rescale"         ? &values.rescale
                                                      : nullptr;
            std::string *text = name == "custom_lang"   ? &values.custom_lang
                                : name == "custom_name" ? &values.custom_name
                                                        : nullptr;
            if (truth && value.is_boolean())
                *truth = value.get<bool>();
            else if (text && value.is_string())
                *text = value.get<std::string>();
            else if (name == "size_multiplier" && value.is_number())
                values.size_multiplier = value.get<double>();
            else
                return bad_step(
                    std::format("options: {} is not an option of a row, or its value is not of its kind", name));
        }
        return set_track_settings(setup, *row, values);
    }
    if (what == "attachments") {
        bool fine = to.is_array();
        if (fine)
            for (const Json &one : to) fine = fine && one.is_string();
        if (!fine) return bad_step("attachments takes a list of sources' names");
        set_attachments(setup, to.get<std::vector<std::string>>());
        return {};
    }
    if (what == "chapters") {
        if (!to.is_string()) return bad_step("chapters takes a source's name, or \"None\"");
        return set_chapter_source(setup, to.get<std::string>());
    }
    if (what == "source-settings") {
        if (!to.is_object() || !to.contains("source") || !to["source"].is_string())
            return bad_step("source-settings takes an object with the source's name");
        // as in the window: it opens with the source's settings, these are changed, OK
        const std::string source = to["source"].get<std::string>();
        if (!source_settings_offer(setup, source))
            return bad_step(std::format("source-settings: the job has no source {}", source));
        SourceSettings settings = source_settings_of(setup, source);
        if (to.contains("reset") && to["reset"].is_boolean() && to["reset"].get<bool>()) {
            settings = SourceSettings{};
            settings.source = source;
        }
        for (const auto &[name, value] : to.items()) {
            if (name == "source" || name == "reset")
                continue;
            else if (name == "correlation_ref_track" && (value.is_null() || value.is_number_integer()))
                settings.correlation_ref_track =
                    value.is_null() ? std::nullopt : std::optional<int64_t>(value.get<int64_t>());
            else if (name == "correlation_source_track" && (value.is_null() || value.is_number_integer()))
                settings.correlation_source_track =
                    value.is_null() ? std::nullopt : std::optional<int64_t>(value.get<int64_t>());
            else if (name == "use_source_separation" && value.is_boolean())
                settings.use_source_separation = value.get<bool>();
            else
                return bad_step(std::format(
                    "source-settings: {} is not a setting of a source, or its value is not of its kind", name));
        }
        // (a setting named for the other kind of source is refused even when it is given as nothing: the window has no
        // control for it)
        if (source == "Source 1" && (to.contains("correlation_source_track") || to.contains("use_source_separation")))
            return fail(Msg::SourceSettingRefused,
                        "Source 1: a track to measure and source separation are another source's");
        if (source != "Source 1" && to.contains("correlation_ref_track"))
            return fail(Msg::SourceSettingRefused,
                        std::format("{}: the reference track is Source 1's to choose", source));
        return set_source_settings(setup, std::move(settings));
    }
    if (what == "external") {
        if (!to.is_string()) return bad_step("external takes a subtitle file's path");
        if (!tools.external)
            return bad_step("external: a file can only be looked at where the tools are (the engine's set-up)");
        auto track = tools.external(to.get<std::string>());
        if (!track) return std::unexpected(track.error());
        add_external(setup, std::move(*track));
        return {};
    }
    if (what == "sync-to") {
        if (!to.is_array() || to.size() != 2 || !to[1].is_string())
            return bad_step("sync-to takes a row and a source: [5, \"Source 2\"]");
        const auto row = row_of(to[0]);
        if (!row) return std::unexpected(row.error());
        return set_sync_to(setup, *row, to[1].get<std::string>());
    }
    if (what == "style-edits") {
        if (!to.is_array() || to.size() != 2 || !to[1].is_object())
            return bad_step("style-edits takes a row and the editor's records: [2, {\"style_patch\": {...}}]");
        const auto row = row_of(to[0]);
        if (!row) return std::unexpected(row.error());
        const auto text_at = [&](const char *key) {
            return to[1].contains(key) && !to[1][key].is_null() ? to[1][key].dump() : JsonText();
        };
        StyleEdits edits{text_at("style_patch"), text_at("font_replacements"), text_at("filter_config"), {}, {}};
        edits.script_edits = text_at("script_edits");
        // (a signs track: the styles of the track it is made of, read where the tools are)
        if (*row < setup.rows.size() && setup.rows[*row].is_generated && tools.styles) {
            const LayoutItem &item = setup.rows[*row];
            edits.styles_in_use =
                tools
                    .styles(item.original_path,
                            item.source == "External" ? std::nullopt : std::optional<int64_t>(item.id))
                    .used;
        }
        return set_style_edits(setup, *row, edits);
    }
    if (what == "copy-style-edits" || what == "paste-style-edits") {
        const auto row = row_of(to);
        if (!row) return std::unexpected(row.error());
        if (what == "copy-style-edits") {
            const auto copied = copy_style_edits(setup, *row);
            if (!copied) return std::unexpected(copied.error());
            return {};
        }
        if (*row >= setup.rows.size()) return no_row(setup, *row);
        if (!tools.styles)
            return bad_step(
                "paste-style-edits: a track's styles can only be read where the tools are (the engine's set-up)");
        const LayoutItem &item = setup.rows[*row];
        const TrackStyles styles = tools.styles(
            item.original_path, item.source == "External" ? std::nullopt : std::optional<int64_t>(item.id));
        if (!styles.taken_out || !styles.error.empty())
            return fail(Msg::StyleEditsRefused, "Could not prepare subtitle file for pasting.");
        const auto pasted = paste_style_edits(setup, *row, styles.defined);
        if (!pasted) return std::unexpected(pasted.error());
        return {};
    }
    if (what == "signs") {
        if (!to.is_array() || to.size() != 2 || !to[0].is_string() || !to[1].is_number_integer())
            return bad_step("signs takes a source's name and a text subtitle track's id: [\"Source 1\", 3]");
        return add_generated_track(setup, to[0].get<std::string>(), to[1].get<int64_t>());
    }
    if (what == "clear-source-settings") {
        if (!to.is_string()) return bad_step("clear-source-settings takes a source's name");
        if (!source_settings_offer(setup, to.get<std::string>()))
            return bad_step(std::format("clear-source-settings: the job has no source {}", to.get<std::string>()));
        // (the menu entry is there only for a source that has settings)
        if (!clear_source_settings(setup, to.get<std::string>()))
            return fail(Msg::SourceSettingRefused, std::format("{} has no settings to clear", to.get<std::string>()));
        return {};
    }
    return bad_step(std::format("{} is not a step there is", what));
}

Result<void> apply_steps(Setup &setup, std::string_view steps_json, const StepTools &tools) {
    const Json root = Json::parse(steps_json, nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("steps") || !root["steps"].is_array())
        return bad_step("the steps file is not a JSON object with a list named steps");
    size_t number = 0;
    for (const Json &step : root["steps"]) {
        ++number;
        if (auto done = apply_step(setup, step.dump(), tools); !done)
            return fail(done.error().code, std::format("step {}: {}", number, done.error().text));
    }
    return {};
}

} // namespace vsg::jobs
