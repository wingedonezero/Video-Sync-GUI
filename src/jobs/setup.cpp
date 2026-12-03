#include "jobs/setup.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>
#include <tuple>

#include <json.hpp>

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
    // Qt's QDoubleSpinBox with two decimals: the value written with two
    // decimals and read back, then kept in its range. Qt writes the nearest
    // two-decimal number and sends an exact half away from zero (0.125 is
    // 0.13), where the C library sends it to the even digit: so the halves,
    // which are the odd eighths, are done here.
    if (!(value > 0.095)) return 0.1; // (also what is not a number)
    if (value >= 10.0) return 10.0;
    double rounded = 1.0;
    const double eighths = value * 8.0; // exact
    if (eighths == std::floor(eighths) && std::fmod(eighths, 2.0) == 1.0) {
        rounded = (eighths * 25.0 + 1.0) / 2.0 /
                  100.0; // value * 100 is a whole number and a half: the next whole number, as hundredths
    } else {
        const std::string printed = std::format("{:.2f}", value);
        std::from_chars(printed.data(), printed.data() + printed.size(), rounded);
    }
    return std::clamp(rounded, 0.1, 10.0);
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

Result<void> apply_step(Setup &setup, std::string_view step_json, const ExternalProbe &probe) {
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
        if (!probe) return bad_step("external: a file can only be looked at where the tools are (the engine's set-up)");
        auto track = probe(to.get<std::string>());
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

Result<void> apply_steps(Setup &setup, std::string_view steps_json, const ExternalProbe &probe) {
    const Json root = Json::parse(steps_json, nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("steps") || !root["steps"].is_array())
        return bad_step("the steps file is not a JSON object with a list named steps");
    size_t number = 0;
    for (const Json &step : root["steps"]) {
        ++number;
        if (auto done = apply_step(setup, step.dump(), probe); !done)
            return fail(done.error().code, std::format("step {}: {}", number, done.error().text));
    }
    return {};
}

} // namespace vsg::jobs
