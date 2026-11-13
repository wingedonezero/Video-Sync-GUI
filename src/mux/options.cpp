#include "mux/options.h"

#include <cmath>
#include <format>

namespace vsg::mux {

namespace {

// A measured delay to whole milliseconds the way the Python app does it:
// Python's round(), which sends an exact half to the even neighbour (2.5 -> 2,
// 3.5 -> 4, -1001.5 -> -1002). std::nearbyint does the same in the default
// rounding mode. Not "half up": the two differ on exact halves, and the
// output must match the Python app's.
Ms round_like_python(double ms) { return Ms(static_cast<int64_t>(std::nearbyint(ms))); }

// A fractional delay in a reason text, as Python prints round(x): the rounded whole number.
int64_t rounded(double ms) { return round_like_python(ms).value; }

// What Python's str.isspace() calls whitespace: the ASCII ones and the Unicode
// spaces (a track name of only U+3000, the ideographic space, is blank too).
bool python_whitespace(char32_t c) {
    return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Python's `not text.strip()`: nothing is left once whitespace is removed.
// text is UTF-8; a byte sequence that is not valid UTF-8 is not whitespace.
bool blank(const std::string &text) {
    for (size_t i = 0; i < text.size();) {
        const auto b = static_cast<unsigned char>(text[i]);
        const size_t length = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 0;
        if (length == 0 || i + length > text.size()) return false;
        char32_t code = length == 1 ? b : b & (0xFFu >> (length + 1));
        for (size_t k = 1; k < length; k++) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) return false;
            code = (code << 6) | (next & 0x3Fu);
        }
        if (!python_whitespace(code)) return false;
        i += length;
    }
    return true;
}

std::string upper_ascii(std::string text) {
    for (char &c : text)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return text;
}

// The source whose delay applies to a track: its own, or for an external
// subtitle the source it is synced to (which may be absent).
std::optional<std::string> sync_key_of(const PlanItem &item) {
    if (item.track.source == "External") return item.sync_to;
    return item.track.source;
}

// The order tracks are written in: the plan's own order, with each kept
// original moved to just after the last track of its type (or to the end
// when there is none).
std::vector<const PlanItem *> output_order(const MergePlan &plan) {
    std::vector<const PlanItem *> final_items, preserved_audio, preserved_subs;
    for (const PlanItem &item : plan.items) {
        if (!item.is_preserved)
            final_items.push_back(&item);
        else if (item.track.type == TrackType::Audio)
            preserved_audio.push_back(&item);
        else if (item.track.type == TrackType::Subtitles)
            preserved_subs.push_back(&item);
        // A preserved video track is in neither list: the Python app drops it too.
    }
    auto insert_after_last = [&](const std::vector<const PlanItem *> &kept, TrackType type) {
        if (kept.empty()) return;
        long last = -1;
        for (size_t i = 0; i < final_items.size(); i++)
            if (final_items[i]->track.type == type) last = static_cast<long>(i);
        auto at = last >= 0 ? final_items.begin() + last + 1 : final_items.end();
        final_items.insert(at, kept.begin(), kept.end());
    };
    insert_after_last(preserved_audio, TrackType::Audio);
    insert_after_last(preserved_subs, TrackType::Subtitles);
    return final_items;
}

template <class Predicate>
long first_index(const std::vector<const PlanItem *> &items, TrackType type, Predicate predicate) {
    for (size_t i = 0; i < items.size(); i++)
        if (items[i]->track.type == type && predicate(*items[i])) return static_cast<long>(i);
    return -1;
}

// The delay mkvmerge is told for one track. The rules, first match wins:
//   1. the delay is already in the samples (FLAC finisher): 0
//   2. the app cut the track in its own codec: the residual it left
//   3. Source 1 audio: its own container delay plus the global shift
//   4. Source 1 video: the global shift only (video defines the timeline;
//      its container delay is not real timing)
//   5. a subtitle whose timestamps already carry the delay: 0
//   6. a subtitle with a sync-mode delay for its source: that delay
//   7. otherwise: the analysis delay of its source (0 when there is none)
Ms effective_delay(const MergePlan &plan, const PlanItem &item) {
    const Track &track = item.track;
    if (item.delay_baked) return Ms(0);
    if (item.mux_sync) return *item.mux_sync;
    if (track.source == "Source 1" && track.type == TrackType::Audio)
        return round_like_python(item.container_delay_ms) + plan.delays.global_shift;
    if (track.source == "Source 1" && track.type == TrackType::Video) return plan.delays.global_shift;
    if (track.type == TrackType::Subtitles && (item.stepping_adjusted || item.frame_adjusted)) return Ms(0);

    std::optional<std::string> key = sync_key_of(item);
    if (!key) return Ms(0);
    if (track.type == TrackType::Subtitles) {
        auto sub = plan.subtitle_delays_ms.find(*key);
        if (sub != plan.subtitle_delays_ms.end()) return round_like_python(sub->second);
    }
    auto found = plan.delays.source_delays_ms.find(*key);
    return found == plan.delays.source_delays_ms.end() ? Ms(0) : round_like_python(found->second);
}

// Which rule that was, in the Python app's words (the audit trail's text).
// Its order of checks is not the same as effective_delay's: this is what the
// Python app records, kept as it is.
std::string delay_reason(const MergePlan &plan, const PlanItem &item, const std::optional<std::string> &key) {
    const Track &track = item.track;
    const bool subtitle = track.type == TrackType::Subtitles;
    if (item.delay_baked) return "delay_baked=True (delay embedded in the FLAC samples)";
    if (item.mux_sync) return std::format("passthrough cut by the app (residual {} ms)", item.mux_sync->value);
    if (track.source == "Source 1" && track.type == TrackType::Video)
        return "global_shift_only (video defines timeline)";
    if (track.source == "Source 1" && track.type == TrackType::Audio)
        return std::format("container_delay({}ms) + global_shift({}ms)", rounded(item.container_delay_ms),
                           plan.delays.global_shift.value);
    if (subtitle && item.stepping_adjusted) return "stepping_adjusted=True (delay embedded in subtitle file)";
    if (subtitle && item.frame_adjusted) return "frame_adjusted=True (delay embedded in subtitle file)";
    // Python prints a missing key as "None".
    const std::string shown = key ? *key : "None";
    if (subtitle && key && plan.subtitle_delays_ms.contains(*key))
        return std::format("subtitle_delays_ms[{}] (sync mode override)", shown);
    return std::format("source_delays_ms[{}]", shown);
}

} // namespace

std::string_view track_type_name(TrackType type) {
    switch (type) {
    case TrackType::Video: return "video";
    case TrackType::Audio: return "audio";
    case TrackType::Subtitles: return "subtitles";
    }
    return "video";
}

Result<MkvmergeOptions> build_mkvmerge_options(const MergePlan &plan, const MuxSettings &settings) {
    MkvmergeOptions out;
    std::vector<std::string> &tokens = out.tokens;
    auto add = [&](std::initializer_list<std::string> more) { tokens.insert(tokens.end(), more); };

    if (plan.chapters_xml) add({"--chapters", *plan.chapters_xml});
    if (settings.disable_track_statistics_tags) add({"--disable-track-statistics-tags"});

    const std::vector<const PlanItem *> items = output_order(plan);
    const long default_audio = first_index(items, TrackType::Audio, [](const PlanItem &i) { return i.is_default; });
    const long default_sub = first_index(items, TrackType::Subtitles, [](const PlanItem &i) { return i.is_default; });
    const long first_video = first_index(items, TrackType::Video, [](const PlanItem &) { return true; });
    const long forced_sub =
        first_index(items, TrackType::Subtitles, [](const PlanItem &i) { return i.is_forced_display; });

    std::string order;
    for (size_t n = 0; n < items.size(); n++) {
        const long i = static_cast<long>(n);
        const PlanItem &item = *items[n];
        const Track &track = item.track;
        const Ms delay = effective_delay(plan, item);
        const std::optional<std::string> key = sync_key_of(item);

        TrackDelay record;
        record.index = static_cast<int>(n);
        record.source = track.source;
        record.type = track.type;
        record.track_id = track.id;
        record.delay = delay;
        record.reason = delay_reason(plan, item, key);
        record.stepping_adjusted = item.stepping_adjusted;
        record.frame_adjusted = item.frame_adjusted;
        record.sync_key = key;
        if (key) {
            // A subtitle's own sync-mode delay first, else the analysis delay before rounding.
            auto sub = plan.subtitle_delays_ms.find(*key);
            auto raw = plan.delays.raw_source_delays_ms.find(*key);
            if (track.type == TrackType::Subtitles && sub != plan.subtitle_delays_ms.end())
                record.raw_delay_available_ms = sub->second;
            else if (raw != plan.delays.raw_source_delays_ms.end())
                record.raw_delay_available_ms = raw->second;
        }
        out.track_delays.push_back(std::move(record));

        // Exactly one default per type: the first video track, and the first
        // audio and subtitle track marked default.
        const bool is_default = i == first_video || i == default_audio || i == default_sub;
        const std::string &language = !item.custom_lang.empty() ? item.custom_lang
                                      : !track.lang.empty()     ? track.lang
                                                                : std::string("und");
        add({"--language", "0:" + language});

        if (!item.custom_name.empty())
            add({"--track-name", "0:" + item.custom_name});
        else if (item.apply_track_name && !blank(track.name))
            add({"--track-name", "0:" + track.name});

        add({"--sync", std::format("0:{:+d}", delay.value)});
        add({"--default-track-flag", is_default ? "0:yes" : "0:no"});
        if (i == forced_sub && track.type == TrackType::Subtitles) add({"--forced-display-flag", "0:yes"});
        if (settings.disable_header_compression) add({"--compression", "0:none"});

        if (settings.apply_dialog_norm_gain && track.type == TrackType::Audio && !item.dialnorm_removed &&
            !item.keep_dialnorm) {
            // "EAC3" contains "AC3": the one test covers both codec ids.
            if (upper_ascii(track.codec_id).find("AC3") != std::string::npos)
                add({"--remove-dialog-normalization-gain", "0"});
        }

        if (track.type == TrackType::Video && !item.aspect_ratio.empty())
            add({"--aspect-ratio", "0:" + item.aspect_ratio});

        if (!item.extracted_path || item.extracted_path->empty())
            return fail(Msg::MuxItemMissingPath,
                        std::format("Plan item at index {} ('{}') missing extracted_path", n, track.name));
        add({"(", *item.extracted_path, ")"});

        if (!order.empty()) order += ',';
        order += std::format("{}:0", n);
    }

    for (const std::string &attachment : plan.attachments) add({"--attach-file", attachment});
    if (!order.empty()) add({"--track-order", order});
    return out;
}

std::string options_file_text(const std::vector<std::string> &tokens) {
    // Python: json.dumps(tokens, ensure_ascii=False). Items are separated by
    // ", "; inside a string only '"', '\' and the control characters below
    // 0x20 are escaped (\n \r \t \b \f by name, the rest as \u00XX); every
    // other character, non-ASCII included, is written as it is.
    std::string out = "[";
    for (size_t i = 0; i < tokens.size(); i++) {
        if (i) out += ", ";
        out += '"';
        for (char c : tokens[i]) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20)
                    out += std::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(c)));
                else
                    out += c;
            }
        }
        out += '"';
    }
    return out + "]";
}

} // namespace vsg::mux
