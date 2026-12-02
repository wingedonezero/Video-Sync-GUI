#include "ocr/reading.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <set>

namespace vsg::ocr {

namespace {

// ---- the pixel check's numbers ----
constexpr int kPixelThreshold = 10; // alpha above this is a pixel of the subtitle
constexpr int64_t kBoxMargin = 5;   // a box covers this much around itself
constexpr int64_t kMinOutsidePixels = 50;
constexpr int64_t kBleedDistance = 8; // this much further out still counts as the box's own bleed

// ---- the grouping's numbers, from 51,145 DVD subtitles of 8 shows ----
constexpr int64_t kMaxBotEdge = 120; // the bottom line's lower edge within this of the frame's bottom
constexpr int64_t kMaxTopEdge = 110; // the top line's upper edge within this of the frame's top
constexpr int64_t kMaxGap = 25;      // between one line and the next
constexpr int64_t kMaxHeightDiff = 8;
constexpr double kMaxCentreDiff = 50.0; // between two lines' centres
constexpr double kMaxCentreOff = 50.0;  // of a line's centre from the frame's
constexpr int64_t kMinOverlap = -2;     // lines overlapping by more than this are side by side, not stacked

constexpr const char *kArrow = "\xE2\x86\x92"; // U+2192

// A grid of yes and no over the picture, filled a rectangle at a time as numpy's
// slices fill it (a rectangle is cut to the picture; one that is inside out is nothing).
class Cover {
  public:
    Cover(int64_t width, int64_t height)
        : width_(width), height_(height), cells_(static_cast<size_t>(width * height), 0) {}
    void fill(int64_t x1, int64_t y1, int64_t x2, int64_t y2) {
        for (int64_t y = std::max<int64_t>(y1, 0); y < std::min(y2, height_); y++)
            for (int64_t x = std::max<int64_t>(x1, 0); x < std::min(x2, width_); x++)
                cells_[static_cast<size_t>(y * width_ + x)] = 1;
    }
    bool at(int64_t x, int64_t y) const { return cells_[static_cast<size_t>(y * width_ + x)] != 0; }

  private:
    int64_t width_;
    int64_t height_;
    std::vector<uint8_t> cells_;
};

struct CanGroup {
    bool ok = false;
    double confidence = 0.0;
    std::string reason;
};

// _can_group: whether two lines, one above the other, belong together.
CanGroup can_group(const Line &upper, const Line &lower) {
    const int64_t gap = lower.y1 - upper.y2;
    if (gap < kMinOverlap) return {false, 0.0, std::format("overlap={}px", gap)};
    if (gap > kMaxGap) return {false, 0.0, std::format("gap={}px>{}", gap, kMaxGap)};
    const int64_t height_diff = std::abs(upper.height() - lower.height());
    if (height_diff > kMaxHeightDiff) return {false, 0.0, std::format("h_diff={}px>{}", height_diff, kMaxHeightDiff)};
    const int64_t centre_diff = std::abs(upper.center_x() - lower.center_x());
    if (static_cast<double>(centre_diff) > kMaxCentreDiff)
        return {false, 0.0, std::format("cx_diff={:.0f}>{:.1f}", static_cast<double>(centre_diff), kMaxCentreDiff)};
    // 1 for a perfect fit, falling to 0 at each limit
    const double gap_c = std::max(0.0, 1.0 - static_cast<double>(gap) / static_cast<double>(kMaxGap));
    const double height_c = std::max(0.0, 1.0 - static_cast<double>(height_diff) / static_cast<double>(kMaxHeightDiff));
    const double centre_c = std::max(0.0, 1.0 - static_cast<double>(centre_diff) / kMaxCentreDiff);
    return {true, gap_c * height_c * centre_c,
            std::format("gap={} h={} cx={:.0f}", gap, height_diff, static_cast<double>(centre_diff))};
}

// top first, then positioned lines from the top down, then bottom
void sort_regions(std::vector<Region> &regions) {
    const auto order = [](const Region &r) { return r.zone == "top" ? 0 : r.zone == "bot" ? 2 : 1; };
    std::stable_sort(regions.begin(), regions.end(), [&](const Region &a, const Region &b) {
        return order(a) != order(b) ? order(a) < order(b) : a.top_y() < b.top_y();
    });
}

// numpy's median of whole numbers, cut to a whole number: the middle one, or the mean of the two middle ones.
int median_cut(std::vector<uint8_t> &values) {
    std::sort(values.begin(), values.end());
    const size_t n = values.size();
    if (n % 2 == 1) return values[n / 2];
    return static_cast<int>((static_cast<double>(values[n / 2 - 1]) + static_cast<double>(values[n / 2])) / 2.0);
}

} // namespace

int64_t Region::top_y() const {
    int64_t out = lines.front().y1;
    for (const Line &line : lines) out = std::min(out, line.y1);
    return out;
}
int64_t Region::bot_y() const {
    int64_t out = lines.front().y2;
    for (const Line &line : lines) out = std::max(out, line.y2);
    return out;
}
int64_t Region::left_x() const {
    int64_t out = lines.front().x1;
    for (const Line &line : lines) out = std::min(out, line.x1);
    return out;
}
int64_t Region::right_x() const {
    int64_t out = lines.front().x2;
    for (const Line &line : lines) out = std::max(out, line.x2);
    return out;
}

std::vector<Region> group_lines(const std::vector<Line> &lines, int64_t frame_width, int64_t frame_height) {
    std::vector<Region> regions;
    if (lines.empty()) return regions;
    const size_t n = lines.size();
    const double mid_y = static_cast<double>(frame_height) / 2.0;
    const double frame_centre = static_cast<double>(frame_width) / 2.0;
    const auto off_centre = [&](const Line &line) {
        return std::fabs(static_cast<double>(line.center_x()) - frame_centre);
    };
    const auto name = [](const Line &line) { return "L" + std::to_string(line.line_id); };

    if (n == 1) {
        const Line &line = lines[0];
        const bool centred = off_centre(line) <= kMaxCentreOff;
        const bool at_bottom = frame_height - line.y2 <= kMaxBotEdge && centred;
        const bool at_top = line.y1 <= kMaxTopEdge && centred;
        const std::string zone = at_bottom ? "bot" : at_top ? "top" : "pos";
        regions.push_back({zone, {line}, 1.0, {std::string("single") + kArrow + zone}});
        return regions;
    }

    std::set<size_t> grouped;

    // the bottom: from the last line upwards while the lines stay in the lower half, centred and close
    const Line &anchor = lines[n - 1];
    if (frame_height - anchor.y2 <= kMaxBotEdge && off_centre(anchor) <= kMaxCentreOff) {
        std::vector<size_t> members = {n - 1};
        double confidence = 1.0;
        std::vector<std::string> reasons = {
            std::format("bot-anchor: {} y2={} dist={}", name(anchor), anchor.y2, frame_height - anchor.y2)};
        for (size_t i = n - 1; i-- > 0;) {
            const Line &line = lines[i];
            if (static_cast<double>(line.y1) < mid_y) {
                reasons.push_back(std::format("stop: {} y1={}<mid", name(line), line.y1));
                break;
            }
            if (off_centre(line) > kMaxCentreOff) {
                reasons.push_back(std::format("stop: {} off-center", name(line)));
                break;
            }
            const CanGroup fit = can_group(line, lines[members.back()]);
            if (!fit.ok) {
                reasons.push_back(std::format("stop: {} {}", name(line), fit.reason));
                break;
            }
            members.push_back(i);
            confidence = std::min(confidence, fit.confidence);
            reasons.push_back(std::format("add: {} {} c={:.2f}", name(line), fit.reason, fit.confidence));
        }
        std::reverse(members.begin(), members.end());
        Region region{"bot", {}, confidence, std::move(reasons)};
        for (const size_t i : members) region.lines.push_back(lines[i]);
        regions.push_back(std::move(region));
        grouped.insert(members.begin(), members.end());
    }

    // the top: from the first line not taken downwards, the same way
    size_t first = n;
    for (size_t i = 0; i < n; i++)
        if (!grouped.contains(i)) {
            first = i;
            break;
        }
    if (first < n && lines[first].y1 <= kMaxTopEdge && off_centre(lines[first]) <= kMaxCentreOff) {
        std::vector<size_t> members = {first};
        double confidence = 1.0;
        std::vector<std::string> reasons = {std::format("top-anchor: {} y1={}", name(lines[first]), lines[first].y1)};
        for (size_t i = first + 1; i < n; i++) {
            if (grouped.contains(i)) break;
            const Line &line = lines[i];
            if (static_cast<double>(line.y2) > mid_y) {
                reasons.push_back(std::format("stop: {} y2={}>mid", name(line), line.y2));
                break;
            }
            if (off_centre(line) > kMaxCentreOff) {
                reasons.push_back(std::format("stop: {} off-center", name(line)));
                break;
            }
            const CanGroup fit = can_group(lines[members.back()], line);
            if (!fit.ok) {
                reasons.push_back(std::format("stop: {} {}", name(line), fit.reason));
                break;
            }
            members.push_back(i);
            confidence = std::min(confidence, fit.confidence);
            reasons.push_back(std::format("add: {} {} c={:.2f}", name(line), fit.reason, fit.confidence));
        }
        Region region{"top", {}, confidence, std::move(reasons)};
        for (const size_t i : members) region.lines.push_back(lines[i]);
        regions.push_back(std::move(region));
        grouped.insert(members.begin(), members.end());
    }

    // every other line stands alone at its own place
    for (size_t i = 0; i < n; i++)
        if (!grouped.contains(i))
            regions.push_back({"pos", {lines[i]}, 1.0, {std::string("ungrouped") + kArrow + "pos: " + name(lines[i])}});

    sort_regions(regions);
    return regions;
}

std::string pgs_object_zone(const subtitles::PgsObject &object, int64_t frame_width, int64_t frame_height) {
    // from 55,645 Blu-ray display sets: no object held lines of two zones
    const int64_t bottom = object.pgs_y + object.obj_h;
    const double off_centre = std::fabs(static_cast<double>(object.pgs_x + Line::floor_half(object.obj_w)) -
                                        static_cast<double>(frame_width) / 2.0);
    const bool is_bot = frame_height - bottom <= 260 && object.obj_h <= 300 && off_centre <= 200;
    const bool is_top = object.pgs_y <= 200 && bottom <= 350 && object.obj_h <= 250 && off_centre <= 200;
    return is_bot ? "bot" : is_top ? "top" : "pos";
}

std::vector<Region> group_lines_pgs(const std::vector<Line> &lines, const std::vector<subtitles::PgsObject> &objects,
                                    int64_t frame_width, int64_t frame_height) {
    std::vector<Region> regions;
    if (lines.empty()) return regions;
    std::vector<std::string> object_zones;
    for (const subtitles::PgsObject &object : objects)
        object_zones.push_back(pgs_object_zone(object, frame_width, frame_height));

    // a line has the zone of the first object its centre lies in; of none: positioned
    std::vector<const Line *> bot, top, pos;
    for (const Line &line : lines) {
        std::string zone = "pos";
        for (size_t i = 0; i < objects.size(); i++) {
            const subtitles::PgsObject &o = objects[i];
            if (o.pgs_y <= line.center_y() && line.center_y() <= o.pgs_y + o.obj_h && o.pgs_x <= line.center_x() &&
                line.center_x() <= o.pgs_x + o.obj_w) {
                zone = object_zones[i];
                break;
            }
        }
        (zone == "bot" ? bot : zone == "top" ? top : pos).push_back(&line);
    }
    const auto together = [&](const char *zone, const std::vector<const Line *> &members) {
        if (members.empty()) return;
        Region region{zone, {}, 1.0, {std::format("pgs-{}: {} lines from {} object(s)", zone, members.size(), zone)}};
        for (const Line *line : members) region.lines.push_back(*line);
        regions.push_back(std::move(region));
    };
    together("bot", bot);
    together("top", top);
    for (const Line *line : pos)
        regions.push_back({"pos", {*line}, 1.0, {"pgs-pos: L" + std::to_string(line->line_id)}});
    sort_regions(regions);
    return regions;
}

std::vector<int> line_colour(const subtitles::RgbaImage &image, int64_t x1, int64_t y1, int64_t x2, int64_t y2) {
    std::array<std::vector<uint8_t>, 3> channels;
    for (int64_t y = std::max<int64_t>(y1, 0); y < std::min<int64_t>(y2, image.height); y++)
        for (int64_t x = std::max<int64_t>(x1, 0); x < std::min<int64_t>(x2, image.width); x++) {
            const uint8_t *pixel = &image.pixels[static_cast<size_t>((y * image.width + x) * 4)];
            if (pixel[3] <= 30) continue;
            for (size_t c = 0; c < 3; c++) channels[c].push_back(pixel[c]);
        }
    if (channels[0].empty()) return {};
    return {median_cut(channels[0]), median_cut(channels[1]), median_cut(channels[2])};
}

Result<Reading> read_picture(const subtitles::RgbaImage &image, const std::vector<subtitles::PgsObject> *pgs_objects,
                             const Recogniser &recogniser) {
    Reading out;
    const int64_t frame_width = image.width, frame_height = image.height;
    const auto alpha = [&](int64_t x, int64_t y) {
        return image.pixels[static_cast<size_t>((y * frame_width + x) * 4 + 3)];
    };
    const auto is_pixel = [&](int64_t x, int64_t y) { return alpha(x, y) > kPixelThreshold; };

    // 1. the model's lines, in reading order (a line without a box last)
    const Result<std::string> answer = recogniser.spotting(image);
    if (!answer) return std::unexpected(answer.error());
    out.spotted = parse_spotting(*answer, frame_width, frame_height);
    std::stable_sort(out.spotted.begin(), out.spotted.end(), [](const SpottedLine &a, const SpottedLine &b) {
        const auto key = [](const SpottedLine &line) {
            return line.box ? std::pair{line.box->y1, line.box->x1} : std::pair<int64_t, int64_t>{9999, 9999};
        };
        return key(a) < key(b);
    });

    // 2. the pixel check
    int max_pixel = 0;
    int64_t total_pixels = 0;
    Box extent{frame_width, frame_height, 0, 0}; // of all pixels
    for (int64_t y = 0; y < frame_height; y++)
        for (int64_t x = 0; x < frame_width; x++) {
            max_pixel = std::max<int>(max_pixel, alpha(x, y));
            if (!is_pixel(x, y)) continue;
            total_pixels++;
            extent.x1 = std::min(extent.x1, x), extent.y1 = std::min(extent.y1, y);
            extent.x2 = std::max(extent.x2, x + 1), extent.y2 = std::max(extent.y2, y + 1);
        }
    const bool has_pixels = max_pixel > kPixelThreshold;
    const bool has_lines = !out.spotted.empty();
    if (!has_pixels && !has_lines) {
        out.checks.push_back({"empty", {{"max_pixel", max_pixel}}});
        return out;
    }
    if (has_pixels && !has_lines) {
        // The model saw nothing where there are pixels: it is asked for the
        // text alone, and that text gets the box of all the pixels.
        out.checks.push_back({"paddle_empty", {{"total_pixels", total_pixels}, {"max_pixel", max_pixel}}});
        std::string text;
        if (recogniser.text_only)
            if (const Result<std::string> again = recogniser.text_only(image)) text = text_only_answer(*again);
        if (text.empty()) return out;
        out.recovered = true;
        out.spotted = {{text, extent}};
    }

    Cover covered(frame_width, frame_height);
    for (const SpottedLine &line : out.spotted)
        if (line.box)
            covered.fill(
                std::max<int64_t>(0, line.box->x1 - kBoxMargin), std::max<int64_t>(0, line.box->y1 - kBoxMargin),
                std::min(frame_width, line.box->x2 + kBoxMargin), std::min(frame_height, line.box->y2 + kBoxMargin));
    int64_t outside = 0;
    for (int64_t y = 0; y < frame_height; y++)
        for (int64_t x = 0; x < frame_width; x++)
            if (is_pixel(x, y) && !covered.at(x, y)) outside++;
    if (outside >= kMinOutsidePixels) {
        // pixels just past a box's edge are its own bleed; further out they are something the model did not read
        Cover wider(frame_width, frame_height);
        const int64_t margin = kBoxMargin + kBleedDistance;
        for (const SpottedLine &line : out.spotted)
            if (line.box)
                wider.fill(std::max<int64_t>(0, line.box->x1 - margin), std::max<int64_t>(0, line.box->y1 - margin),
                           std::min(frame_width, line.box->x2 + margin), std::min(frame_height, line.box->y2 + margin));
        int64_t remaining = 0;
        for (int64_t y = 0; y < frame_height; y++)
            for (int64_t x = 0; x < frame_width; x++)
                if (is_pixel(x, y) && !wider.at(x, y)) remaining++;
        out.checks.push_back({remaining < kMinOutsidePixels ? "bleed" : "outside", {{"outside_pixels", outside}}});
    } else {
        out.checks.push_back({"clean", {}});
    }

    // 3. lines with the model's boxes, and with each box shrunk to the pixels inside it
    for (size_t i = 0; i < out.spotted.size(); i++) {
        const SpottedLine &spotted = out.spotted[i];
        const auto line_id = static_cast<int64_t>(i) + 1;
        if (!spotted.box) {
            // no box from the model: the whole frame stands in
            const Line whole{0, 0, frame_width, frame_height, line_id, spotted.text};
            out.model_lines.push_back(whole);
            out.lines.push_back(whole);
            continue;
        }
        const Box &box = *spotted.box;
        out.model_lines.push_back({box.x1, box.y1, box.x2, box.y2, line_id, spotted.text});
        Box real{frame_width, frame_height, -1, -1};
        for (int64_t y = std::max<int64_t>(box.y1, 0); y < std::min(box.y2, frame_height); y++)
            for (int64_t x = std::max<int64_t>(box.x1, 0); x < std::min(box.x2, frame_width); x++)
                if (is_pixel(x, y)) {
                    real.x1 = std::min(real.x1, x), real.y1 = std::min(real.y1, y);
                    real.x2 = std::max(real.x2, x + 1), real.y2 = std::max(real.y2, y + 1);
                }
        if (real.x2 < 0) real = box; // no pixel in the box: the model's box stays
        out.lines.push_back({real.x1, real.y1, real.x2, real.y2, line_id, spotted.text});
    }

    // 3.5. the groups
    out.regions = pgs_objects ? group_lines_pgs(out.lines, *pgs_objects, frame_width, frame_height)
                              : group_lines(out.lines, frame_width, frame_height);

    for (const SpottedLine &line : out.spotted) {
        if (!out.raw_text.empty()) out.raw_text += '\n';
        out.raw_text += line.text;
    }
    return out;
}

std::string timestamp_text(int64_t ms) {
    ms = std::max<int64_t>(ms, 0);
    return std::format("{:02d}:{:02d}:{:02d}.{:03d}", ms / 3600000, ms % 3600000 / 60000, ms % 60000 / 1000, ms % 1000);
}

std::vector<OcrResult> results_of(const Reading &reading, const subtitles::ImageSubtitle &subtitle,
                                  const subtitles::RgbaImage &image, bool is_pgs, const KeepColours &keep,
                                  const TextProcessor &process) {
    std::vector<OcrResult> results;
    const std::string timestamp = timestamp_text(subtitle.start_ms);
    for (const Region &region : reading.regions) {
        OcrResult result;
        // every line through the fix-ups on its own, then joined
        for (size_t i = 0; i < region.lines.size(); i++) {
            const Line &line = region.lines[i];
            ProcessedLine done;
            done.raw = line.text;
            std::string text = line.text;
            if (Result<TextFix> fixed = process(line.text, 90.0, timestamp)) {
                done.fix = std::move(*fixed);
                text = done.fix.text;
                for (const auto &[name, count] : done.fix.fixes_applied) {
                    const auto found = std::find_if(result.fixes_applied.begin(), result.fixes_applied.end(),
                                                    [&](const auto &entry) { return entry.first == name; });
                    if (found == result.fixes_applied.end())
                        result.fixes_applied.emplace_back(name, count);
                    else
                        found->second += count;
                }
                result.unknown_words.insert(result.unknown_words.end(), done.fix.unknown_words.begin(),
                                            done.fix.unknown_words.end());
            } else {
                done.error = fixed.error().text;
            }
            if (i > 0) {
                result.text += '\n';
                result.raw_ocr_text += '\n';
            }
            result.text += text;
            result.raw_ocr_text += line.text;
            result.lines.push_back(std::move(done));
        }

        // a Blu-ray line may keep the colour it has on the disc
        const bool keep_colours = is_pgs && ((region.zone == "bot" && keep.bot) || (region.zone == "top" && keep.top) ||
                                             (region.zone == "pos" && keep.pos));
        if (keep_colours) {
            for (const Line &line : region.lines)
                if (std::vector<int> colour = line_colour(image, line.x1, line.y1, line.x2, line.y2); !colour.empty())
                    result.subtitle_colors.push_back(std::move(colour));
            if (!result.subtitle_colors.empty()) result.dominant_color = result.subtitle_colors.front();
        }

        // only a positioned line gets a place of its own; bottom and top go by their style's margins
        const bool positioned = region.zone == "pos";
        result.index = subtitle.index;
        result.start_ms = static_cast<double>(subtitle.start_ms);
        result.end_ms = static_cast<double>(subtitle.end_ms);
        result.confidence = 90.0 * region.confidence;
        result.x = region.left_x();
        result.y = region.top_y();
        result.width = region.right_x() - region.left_x();
        result.height = region.bot_y() - region.top_y();
        result.frame_width = image.width;
        result.frame_height = image.height;
        result.is_forced = subtitle.is_forced;
        result.zone = region.zone;
        result.pos_x = positioned ? region.left_x() : 0;
        result.pos_y = positioned ? region.center_y() : 0;
        results.push_back(std::move(result));
    }
    return results;
}

} // namespace vsg::ocr
