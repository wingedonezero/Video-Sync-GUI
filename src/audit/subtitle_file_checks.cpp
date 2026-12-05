// The two checks that look into the subtitle files the job wrote.
//
// Subtitle formats: every subtitle row is in the output; a track read by OCR
// is text and one written as ASS is ASS; a rescaled script has the video's
// size; a size multiplier shows in the styles' sizes; and what OCR's pixel
// check counted.
//
// Rescaled subtitles against black bars, only for a track whose rescale put
// black bars beside the subtitle source's picture (the two videos differ in
// shape): are Source 1's pixels really black where the bars were put (its
// keyframes decoded, the brightest value of every column and row kept, so a
// dark scene cannot pass for a bar), and once that holds, does any subtitle
// land in the bars (the written track drawn on a black picture of Source 1's
// size, and only the bars read).
//
// Ports of the Python app's postprocess/auditors/subtitle_formats.py and
// subtitle_bars.py. The two patterns of subtitle_formats.py are followed by
// hand (find_play_res, style_lines): what they match is said at each.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include "audit/check.h"
#include "base/pytext.h"

namespace vsg::audit {

namespace {

namespace fs = std::filesystem;

std::string suffix_of(const std::string &path) {
    return py::lower_ascii(fs::path(path).extension().string());
}

bool is_script(const std::string &path) {
    const std::string suffix = suffix_of(path);
    return suffix == ".ass" || suffix == ".ssa";
}

std::optional<std::string> read_file(const std::string &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    return std::string((std::istreambuf_iterator<char>(file)), {});
}

// ---------------------------------------------------------------- subtitle formats

// The number after the first "PlayResX:" (or Y) that stands at the start of
// a line, white space before it allowed (the pattern `^\s*PlayResX:\s*(\d+)`
// with "^" at every line start; its white space may run over line ends).
std::optional<int64_t> find_play_res(const std::u32string &text, std::u32string_view key) {
    for (size_t at = text.find(key); at != std::u32string::npos; at = text.find(key, at + 1)) {
        // back to a line start over white space alone
        size_t before = at;
        bool at_line_start = false;
        while (true) {
            if (before == 0 || text[before - 1] == U'\n') {
                at_line_start = true;
                break;
            }
            if (!py::is_space(text[before - 1])) break;
            --before;
        }
        if (!at_line_start) continue;
        size_t digits = at + key.size();
        while (digits < text.size() && py::is_space(text[digits])) ++digits;
        size_t end = digits;
        while (end < text.size() && text[end] >= U'0' && text[end] <= U'9') ++end;
        if (end == digits) continue;
        int64_t value = 0;
        for (size_t i = digits; i < end && value < (INT64_MAX - 9) / 10; ++i) value = value * 10 + (text[i] - U'0');
        return value;
    }
    return std::nullopt;
}

// What follows "Style:" on every line that starts with it (the pattern
// `^Style:\s*(.+?)$` at every line start: white space after the colon is
// passed over, also over line ends, and the rest of that line is taken; when
// only white space is left on a line, the pattern gives back as much of it
// as it must to take one character).
std::vector<std::u32string> style_lines(const std::u32string &text) {
    static constexpr std::u32string_view kKey = U"Style:";
    std::vector<std::u32string> found;
    size_t line = 0;
    while (line <= text.size()) {
        const size_t line_end = std::min(text.find(U'\n', line), text.size());
        size_t next = line_end + 1;
        if (text.compare(line, kKey.size(), kKey) == 0) {
            const size_t after = line + kKey.size();
            size_t space_end = after;
            while (space_end < text.size() && py::is_space(text[space_end])) ++space_end;
            // the latest place at or before the end of the white space where a character of a line stands
            for (size_t start = space_end + 1; start-- > after;) {
                if (start >= text.size() || text[start] == U'\n') continue;
                const size_t end = std::min(text.find(U'\n', start), text.size());
                found.push_back(text.substr(start, end - start));
                next = end + 1;
                break;
            }
        }
        line = next;
    }
    return found;
}

void rescaled(Check &c, const mux::PlanItem &item, const std::string &label) {
    std::error_code ignored;
    if (!fs::exists(*item.extracted_path, ignored)) {
        c.report(std::format("Cannot verify rescaling for '{}' - file not found", label));
        return;
    }
    if (!is_script(*item.extracted_path)) return;
    const std::string *source1 = c.source_file("Source 1");
    if (!source1) return;
    const json *probed = c.metadata.ffprobe(*source1);
    if (!truthy(probed)) return;
    const json *video = nullptr;
    for (const json &stream : list_at(probed, "streams"))
        if (text_or(&stream, "codec_type", "") == "video") {
            video = &stream;
            break;
        }
    if (!video) return;
    const json *width = get(video, "width"), *height = get(video, "height");
    if (!truthy(width) || !truthy(height)) return;
    const auto content = read_file(*item.extracted_path);
    if (!content) {
        c.report(std::format("Could not verify rescaling for '{}': the file could not be read", label));
        return;
    }
    const std::u32string text = py::code_points(*content);
    const auto play_x = find_play_res(text, U"PlayResX:"), play_y = find_play_res(text, U"PlayResY:");
    if (!play_x || !play_y) return; // (a script without them needed no rescale)
    const bool same = width->is_number() && height->is_number() &&
                      width->get<double>() == static_cast<double>(*play_x) &&
                      height->get<double>() == static_cast<double>(*play_y);
    if (!same)
        c.report(std::format("Rescaling verification failed for '{}': expected {}x{}, actual {}x{} - rescaling was "
                             "enabled but not applied",
                             label, py_str(width), py_str(height), *play_x, *play_y));
    else
        c.log(std::format("  ✓ Subtitle '{}' correctly rescaled to {}x{}", label, *play_x, *play_y));
}

void font_sizes(Check &c, const mux::PlanItem &item, const std::string &label) {
    std::error_code ignored;
    if (!fs::exists(*item.extracted_path, ignored)) {
        c.report(std::format("Cannot verify font size for '{}' - file not found", label));
        return;
    }
    if (!is_script(*item.extracted_path)) return;
    auto content = read_file(*item.extracted_path);
    if (!content) {
        c.report(std::format("Could not verify font size for '{}': the file could not be read", label));
        return;
    }
    if (content->starts_with("\xEF\xBB\xBF")) content->erase(0, 3);
    // the styles' sizes: the third field of every style line that is a number
    std::vector<double> sizes;
    for (const std::u32string &style : style_lines(py::code_points(*content))) {
        std::vector<std::u32string> parts(1);
        for (const char32_t ch : style) {
            if (ch == U',')
                parts.emplace_back();
            else
                parts.back() += ch;
        }
        if (parts.size() < 3) continue;
        if (const auto size = py::to_float(py::strip(py::utf8(parts[2])))) sizes.push_back(*size);
    }
    if (sizes.empty()) return;
    const double average = py::sum(sizes) / static_cast<double>(sizes.size());
    const double times = item.size_multiplier;
    // (a script's sizes are usually 20 to 50: a large multiplier should take them above, a small one below)
    if (times > 1.5) {
        if (average < 45)
            c.report(std::format("Font size multiplier {:.2f}x may not have been applied to '{}' (average font size "
                                 "{:.1f}, expected >45)",
                                 times, label, average));
        else
            c.log(std::format("  ✓ Font size multiplier {:.2f}x applied to '{}' (avg: {:.1f})", times, label, average));
    } else if (times < 0.8) {
        if (average > 25)
            c.report(std::format("Font size multiplier {:.2f}x may not have been applied to '{}' (average font size "
                                 "{:.1f}, expected <25)",
                                 times, label, average));
        else
            c.log(std::format("  ✓ Font size multiplier {:.2f}x applied to '{}' (avg: {:.1f})", times, label, average));
    } else {
        c.log(std::format("  ✓ Font sizes appear normal for '{}' (multiplier {:.2f}x)", label, times));
    }
}

// What OCR's pixel check counted for a track: subtitles the model gave
// nothing for, and subtitles with pixels outside every box it gave.
void pixel_counts(Check &c, const mux::PlanItem &item, const std::string &label) {
    if (item.pixel_verification.empty()) return;
    const auto count = [&item](std::string_view name) {
        int64_t found = 0;
        for (const auto &[key, value] : item.pixel_verification)
            if (key == name) found = value;
        return found;
    };
    const int64_t recovered = count("paddle_empty_recovered"), outside = count("outside");
    const int64_t lost = count("paddle_empty") - recovered;
    if (lost > 0) {
        c.remark(std::format("[WARNING] OCR '{}': {} subtitle(s) had content but OCR engine returned nothing "
                             "(paddle_empty, not recovered)",
                             label, lost));
        c.log("          Check debug/pixel_verification/ for images");
        c.track(std::format("OCR '{}': {} subtitle(s) had content but OCR engine returned nothing (paddle_empty, not "
                            "recovered)",
                            label, lost));
    }
    if (recovered > 0)
        c.log(std::format("  ✓ OCR '{}': {} paddle_empty sub(s) recovered via OCR fallback", label, recovered));
    if (outside > 0) {
        c.remark(std::format("[WARNING] OCR '{}': {} subtitle(s) had content outside OCR detection boxes (possible "
                             "missed text)",
                             label, outside));
        c.log("          Check debug/pixel_verification/ for images");
        c.track(std::format("OCR '{}': {} subtitle(s) had content outside OCR detection boxes (possible missed text)",
                            label, outside));
    }
}

} // namespace

void check_subtitle_formats(Check &c) {
    std::vector<const mux::PlanItem *> items;
    for (const mux::PlanItem &item : c.job.items)
        if (item.track.type == mux::TrackType::Subtitles) items.push_back(&item);
    if (items.empty()) {
        c.log("✅ No subtitle tracks to audit.");
        return;
    }
    std::vector<const json *> tracks;
    for (const json &track : list_at(&c.output_mkvmerge, "tracks"))
        if (text_or(&track, "type", "") == "subtitles") tracks.push_back(&track);

    const auto generated = std::ranges::count_if(items, [](const mux::PlanItem *item) { return item->is_generated; });
    const std::string with_generated = generated > 0 ? std::format(" (including {} generated)", generated) : "";
    if (items.size() != tracks.size())
        c.report(std::format("Subtitle track count mismatch! Expected {} tracks{}, actual {} tracks in final output "
                             "(missing {} track(s))",
                             items.size(), with_generated, tracks.size(),
                             static_cast<int64_t>(items.size()) - static_cast<int64_t>(tracks.size())),
                 true);
    else
        c.log(std::format("✓ Subtitle track count verified: {}{}", tracks.size(), with_generated));

    size_t place = 0; // among the output's subtitle tracks
    for (const mux::PlanItem *row : items) {
        const mux::PlanItem &item = *row;
        const std::string name = !item.custom_name.empty()  ? item.custom_name
                                 : !item.track.name.empty() ? item.track.name
                                                            : std::format("Track {}", place);
        if (place >= tracks.size()) {
            // a row with no track left for it
            c.remark(std::format("[WARNING] {} '{}' missing from final file!",
                                 item.is_generated ? "Generated track" : "Subtitle track", name));
            if (item.is_generated) {
                const json filter =
                    item.filter_config.empty() ? json::object() : json::parse(item.filter_config, nullptr, false);
                const std::string source_track = item.source_track_id ? std::to_string(*item.source_track_id) : "None";
                c.log(std::format("          Source: {} Track {}", item.track.source, source_track));
                c.log(std::format(
                    "          Filter: {} {}", text_or(&filter, "filter_mode", "exclude"),
                    filter.is_object() && filter.contains("filter_styles") ? py_str(&filter["filter_styles"]) : "[]"));
                c.track(std::format("Generated track '{}' missing from final file (source: {} Track {})", name,
                                    item.track.source, source_track));
            } else {
                c.log(std::format("          Source: {} Track {}", item.track.source, item.track.id));
                c.track(std::format("Subtitle track '{}' missing from final file (source: {} Track {})", name,
                                    item.track.source, item.track.id));
            }
            continue;
        }
        const json &track = *tracks[place];
        const std::string label = item.is_generated ? name + " [Generated]" : name;
        const std::string codec = text_or(get(track, "properties"), "codec_id", "");
        const std::string codec_upper = py::upper_ascii(codec);

        // (a kept original is the image track itself: nothing was to be made of it)
        if (!item.is_preserved) {
            if (item.perform_ocr) {
                if (codec_upper.find("TEXT") == std::string::npos)
                    c.report(std::format("OCR track '{}' is not in text format (codec: {}) - OCR conversion was "
                                         "enabled but not applied",
                                         label, codec));
                else
                    c.log(std::format("  ✓ OCR track '{}' successfully converted to text", label));
                pixel_counts(c, item, label);
            }
            if (item.convert_to_ass) {
                if (codec_upper.find("ASS") == std::string::npos && codec_upper.find("SSA") == std::string::npos)
                    c.report(std::format("Track '{}' was not converted to ASS/SSA (codec: {}) - ASS conversion was "
                                         "enabled but not applied",
                                         label, codec));
                else
                    c.log(std::format("  ✓ Track '{}' successfully converted to ASS", label));
            }
        }
        if (item.rescale && item.extracted_path) rescaled(c, item, label);
        if (std::fabs(item.size_multiplier - 1.0) > 0.01 && item.extracted_path) font_sizes(c, item, label);
        ++place;
    }
    if (c.issues.empty()) c.log("✅ All subtitle processing verified correctly.");
}

// ---------------------------------------------------------------- rescaled subtitles against black bars

namespace {

// At or below this a pixel counts as black: video black is 16, and a disc's
// bars sit there with a little noise; a column of picture goes far above it
// in at least one keyframe.
inline constexpr uint8_t kBlack = 40;
// A measured edge this close to the expected one counts as the same: the edge
// between bar and picture is often a soft pixel or two.
inline constexpr int64_t kEdgeSlack = 2;

// Whole frames of `size` bytes out of a stream of pieces.
struct FrameCutter {
    size_t size;
    std::function<void(std::span<const uint8_t>)> on_frame;
    std::vector<uint8_t> held;
    void add(std::span<const uint8_t> bytes) {
        held.insert(held.end(), bytes.begin(), bytes.end());
        size_t at = 0;
        for (; held.size() - at >= size; at += size) on_frame(std::span<const uint8_t>(held).subspan(at, size));
        held.erase(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(at));
    }
};

// "m:ss.ss" of a time in seconds (Python's divmod, then two decimals).
std::string moment(double seconds) {
    const double rest = std::fmod(seconds, 60.0);
    const double div = (seconds - rest) / 60.0;
    double minutes = std::floor(div);
    if (div - minutes > 0.5) minutes += 1.0;
    return std::format("{}:{:05.2f}", static_cast<int64_t>(minutes), rest);
}

// A frame rate as "n/d" from ffprobe's stream, when it names a usable one.
std::optional<std::pair<int64_t, int64_t>> rate_of(const json &video) {
    for (const char *key : {"r_frame_rate", "avg_frame_rate"}) {
        const json *at = get(video, key);
        const std::string value = truthy(at) ? py_str(at) : "";
        const size_t slash = value.find('/');
        if (slash == std::string::npos) continue;
        const std::string num = value.substr(0, slash), den = value.substr(slash + 1);
        const auto digits = [](const std::string &text) {
            return !text.empty() && std::ranges::all_of(text, [](char ch) { return ch >= '0' && ch <= '9'; });
        };
        if (!digits(num) || !digits(den)) continue;
        const auto n = py::to_int(num), d = py::to_int(den);
        if (n && d && *n > 0 && *d > 0) return std::pair(*n, *d);
    }
    return std::nullopt;
}

struct BarsCheck {
    Check &c;
    const json &video; // the output's video stream
    int64_t width, height;
    std::string work; // <work folder>/bars_check
    bool fonts_asked = false;
    bool fonts = false; // the output's attached fonts were taken out into work/fonts

    // Is Source 1's picture where the rescale put it, with black around it?
    bool bars_there(const std::string &label, const std::string &source1, const std::array<int64_t, 4> &picture) {
        const auto [x0, y0, x1, y1] = picture;
        std::vector<uint8_t> brightest_in_column(static_cast<size_t>(width), 0);
        std::vector<uint8_t> brightest_in_row(static_cast<size_t>(height), 0);
        int64_t frames = 0;
        FrameCutter cutter{static_cast<size_t>(width * height),
                           [&](std::span<const uint8_t> frame) {
                               for (int64_t y = 0; y < height; ++y) {
                                   const uint8_t *row = frame.data() + y * width;
                                   uint8_t &of_row = brightest_in_row[static_cast<size_t>(y)];
                                   for (int64_t x = 0; x < width; ++x) {
                                       uint8_t &of_column = brightest_in_column[static_cast<size_t>(x)];
                                       of_column = std::max(of_column, row[x]);
                                       of_row = std::max(of_row, row[x]);
                                   }
                               }
                               ++frames;
                           },
                           {}};
        const auto failed = c.metadata.tools().stream("ffmpeg",
                                                      {"-nostdin", "-v", "error", "-skip_frame", "nokey", "-i", source1,
                                                       "-map", "0:v:0", "-fps_mode", "passthrough", "-vf",
                                                       "format=gray", "-f", "rawvideo", "-"},
                                                      {}, [&](std::span<const uint8_t> bytes) { cutter.add(bytes); });
        if (failed) {
            c.report(std::format("{}: could not read Source 1 to check its black bars: {}", label, *failed));
            return false;
        }
        if (frames == 0) {
            c.report(label + ": no Source 1 frames decoded; black bars not checked");
            return false;
        }
        const auto bright = [](const std::vector<uint8_t> &line) -> std::optional<std::pair<int64_t, int64_t>> {
            std::optional<std::pair<int64_t, int64_t>> range;
            for (size_t i = 0; i < line.size(); ++i) {
                if (line[i] <= kBlack) continue;
                if (!range) range = {static_cast<int64_t>(i), 0};
                range->second = static_cast<int64_t>(i) + 1;
            }
            return range;
        };
        const auto columns = bright(brightest_in_column), rows = bright(brightest_in_row);
        if (!columns || !rows) {
            c.report(std::format("{}: Source 1 looked black in all {} keyframes; bars not checked", label, frames));
            return false;
        }
        const auto [mx0, mx1] = *columns;
        const auto [my0, my1] = *rows;
        const std::string measured = std::format("x {}-{}, y {}-{}", mx0, mx1, my0, my1);
        const std::string expected = std::format("x {}-{}, y {}-{}", x0, x1, y0, y1);
        c.log(std::format("  {}: Source 1 picture measured {} over {} keyframes; the rescale placed it at {}", label,
                          measured, frames, expected));
        const auto near = [](int64_t a, int64_t b) { return std::llabs(a - b) <= kEdgeSlack; };
        if (near(mx0, x0) && near(my0, y0) && near(mx1, x1) && near(my1, y1)) {
            c.log(std::format("  ✓ {}: Source 1 has black bars where the rescale put them", label));
            return true;
        }
        if (mx0 < x0 - kEdgeSlack || mx1 > x1 + kEdgeSlack || my0 < y0 - kEdgeSlack || my1 > y1 + kEdgeSlack)
            c.report(std::format("{}: Source 1 has picture where the rescale put black bars (picture {}, rescale "
                                 "assumed {}). The two releases frame the picture differently (crop / pan-and-scan), "
                                 "so sign positions will be off - check this track.",
                                 label, measured, expected));
        else
            c.report(std::format("{}: Source 1's picture is smaller than the rescale assumed (picture {}, rescale "
                                 "assumed {}); its bars are wider, so sign positions will be off - check this track.",
                                 label, measured, expected));
        return false;
    }

    // The output's attached fonts, for the drawing (a player gets the same).
    void take_fonts_out() {
        if (fonts_asked) return;
        const json &attached = list_at(&c.output_mkvmerge, "attachments");
        if (attached.empty()) return; // (asked again for the next track, and again there are none)
        fonts_asked = true;
        const std::string out = py::path_join(work, "fonts");
        std::error_code ignored;
        fs::create_directories(out, ignored);
        std::vector<std::string> args{c.output, "attachments"};
        for (const json &one : attached) {
            const std::string id = py_str(get(one, "id"));
            const json *name = get(one, "file_name");
            args.push_back(id + ":" + py::path_join(out, py::path_name(truthy(name) ? py_str(name) : id)));
        }
        c.metadata.run("mkvextract", args);
        fonts = true;
    }

    // What the frames found come to: none, or how many and when.
    void said(const std::string &label, const std::vector<int64_t> &hits, const std::pair<int64_t, int64_t> &rate) {
        if (hits.empty()) {
            c.log(std::format("  ✓ {}: no subtitle pixels land in the black bars", label));
            return;
        }
        // the frames as stretches of time
        std::vector<std::pair<int64_t, int64_t>> runs;
        for (const int64_t hit : hits) {
            if (!runs.empty() && hit == runs.back().second + 1)
                runs.back().second = hit;
            else
                runs.emplace_back(hit, hit);
        }
        const double fps = py::int_true_divide(rate.first, rate.second);
        std::string listed;
        for (size_t i = 0; i < runs.size() && i < 10; ++i)
            listed += std::format("{}{}-{}", i ? ", " : "", moment(static_cast<double>(runs[i].first) / fps),
                                  moment(static_cast<double>(runs[i].second + 1) / fps));
        c.report(std::format("{}: subtitles land in Source 1's black bars in {} frame(s), {} moment(s): {}{}. These "
                             "are signs that ran past the subtitle source's frame edge, which hid them; on Source 1 "
                             "the bars show them.",
                             label, hits.size(), runs.size(), listed,
                             runs.size() > 10 ? std::format(" (+{} more)", runs.size() - 10) : ""));
    }

    // Does any subtitle land in the bars?
    void overflow(const std::string &label, const mux::PlanItem &item, const std::array<int64_t, 4> &picture) {
        if (!item.extracted_path || !is_script(*item.extracted_path)) return;
        std::error_code ignored;
        fs::create_directories(work, ignored);
        fs::copy_file(*item.extracted_path, py::path_join(work, "subs.ass"), fs::copy_options::overwrite_existing,
                      ignored);

        const auto [x0, y0, x1, y1] = picture;
        // the bars: at the sides, or else above and below
        std::vector<std::pair<int64_t, int64_t>> columns, rows;
        if (x0 > 0) columns.emplace_back(0, x0);
        if (width > x1) columns.emplace_back(x1, width);
        if (y0 > 0) rows.emplace_back(0, y0);
        if (height > y1) rows.emplace_back(y1, height);

        const auto rate = rate_of(video);
        double duration = 0;
        if (const json *own = get(video, "duration"); truthy(own)) {
            if (own->is_number())
                duration = own->get<double>();
            else if (own->is_string())
                duration = py::to_float(own->get_ref<const std::string &>()).value_or(0.0);
        }
        if (duration == 0) {
            // (a Matroska stream has no length of its own: Source 1's file has)
            const std::string *source1 = c.source_file("Source 1");
            const json *length = get(get(c.metadata.ffprobe(source1 ? *source1 : std::string()), "format"), "duration");
            if (truthy(length)) {
                if (length->is_number())
                    duration = length->get<double>();
                else if (length->is_string())
                    duration = py::to_float(length->get_ref<const std::string &>()).value_or(0.0);
            }
        }
        if (!rate || duration == 0 || std::isnan(duration)) {
            c.report(label + ": frame rate / duration unknown; bar overflow not checked");
            return;
        }

        std::vector<std::string> crops;
        std::string stack;
        int64_t strip_pixels = 0;
        if (!columns.empty()) {
            stack = "hstack";
            for (const auto &[a, b] : columns) {
                crops.push_back(std::format("crop={}:{}:{}:0", b - a, height, a));
                strip_pixels += (b - a) * height;
            }
        } else {
            stack = "vstack";
            for (const auto &[a, b] : rows) {
                crops.push_back(std::format("crop={}:{}:0:{}", width, b - a, a));
                strip_pixels += (b - a) * width;
            }
        }
        if (crops.empty() || strip_pixels <= 0) return;
        const std::string head = std::format("[0]ass=subs.ass{},format=gray", fonts ? ":fontsdir=fonts" : "");
        const std::string graph = crops.size() == 1
                                      ? std::format("{},{}[out]", head, crops[0])
                                      : std::format("{},split=2[a][b];[a]{}[p];[b]{}[q];[p][q]{}=inputs=2[out]", head,
                                                    crops[0], crops[1], stack);
        std::vector<int64_t> hits; // the frames with a pixel in a bar
        if (const auto &drawn_in = c.metadata.tools().drawn_in) {
            // the app's own way (not the Python app's): the renderer asked line by line, no frame drawn
            std::vector<std::array<int64_t, 4>> regions;
            for (const auto &[a, b] : columns) regions.push_back({a, 0, b, height});
            for (const auto &[a, b] : rows) regions.push_back({0, a, width, b});
            const Tools::Drawn drawn =
                drawn_in(py::path_join(work, "subs.ass"), fonts ? py::path_join(work, "fonts") : std::string(), width,
                         height, regions, rate->first, rate->second, duration);
            if (!drawn.error.empty()) {
                c.report(std::format("{}: could not render subtitles to check the bars: {}", label, drawn.error));
                return;
            }
            hits = drawn.frames;
            said(label, hits, *rate);
            return;
        }
        int64_t frame_number = 0;
        FrameCutter cutter{static_cast<size_t>(strip_pixels),
                           [&](std::span<const uint8_t> frame) {
                               if (std::ranges::any_of(frame, [](uint8_t value) { return value != 0; }))
                                   hits.push_back(frame_number);
                               ++frame_number;
                           },
                           {}};
        const auto failed = c.metadata.tools().stream(
            "ffmpeg",
            {"-nostdin", "-v", "error", "-f", "lavfi", "-i",
             std::format("color=black:s={}x{}:r={}/{}:d={:.3f}", width, height, rate->first, rate->second, duration),
             "-filter_complex", graph, "-map", "[out]", "-f", "rawvideo", "-pix_fmt", "gray", "-"},
            work, [&](std::span<const uint8_t> bytes) { cutter.add(bytes); });
        if (failed) {
            c.report(std::format("{}: could not render subtitles to check the bars: {}", label, *failed));
            return;
        }
        said(label, hits, *rate);
    }
};

} // namespace

void check_subtitle_bars(Check &c) {
    std::vector<const mux::PlanItem *> items;
    for (const mux::PlanItem &item : c.job.items)
        if (item.track.type == mux::TrackType::Subtitles && item.rescale_picture) items.push_back(&item);
    if (items.empty()) {
        c.log("✅ No rescale added black bars; nothing to check.");
        return;
    }
    const std::string *source1 = c.source_file("Source 1");
    const json *video = nullptr;
    for (const json &stream : list_at(c.output_ffprobe, "streams"))
        if (text_or(&stream, "codec_type", "") == "video" && truthy(get(stream, "width")) &&
            truthy(get(stream, "height"))) {
            video = &stream;
            break;
        }
    const auto whole = [](const json *value) -> std::optional<int64_t> {
        if (value && value->is_number()) return static_cast<int64_t>(value->get<double>());
        if (value && value->is_string()) return py::to_int(value->get_ref<const std::string &>());
        return std::nullopt;
    };
    const auto width = video ? whole(get(*video, "width")) : std::nullopt;
    const auto height = video ? whole(get(*video, "height")) : std::nullopt;
    if (!source1 || !width || !height || *width <= 0 || *height <= 0) {
        c.report("Black-bar checks skipped: Source 1 video not readable");
        return;
    }
    BarsCheck bars{c, *video, *width, *height, py::path_join(c.job.temp, "bars_check")};
    for (const mux::PlanItem *row : items) {
        const mux::PlanItem &item = *row;
        const std::string name = !item.custom_name.empty()  ? item.custom_name
                                 : !item.track.name.empty() ? item.track.name
                                                            : std::format("track {}", item.track.id);
        const std::string label = std::format("'{}' ({})", name, item.track.source);
        std::array<int64_t, 4> picture{};
        for (size_t i = 0; i < 4; ++i) picture[i] = py::round_half_even((*item.rescale_picture)[i]);
        if (!bars.bars_there(label, *source1, picture)) continue;
        bars.take_fonts_out();
        bars.overflow(label, item, picture);
    }
}

} // namespace vsg::audit
