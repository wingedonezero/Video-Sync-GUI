#include "ocr/annotate.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>

#include <opencv2/imgproc.hpp>

namespace vsg::ocr {
namespace {

// The picture's bytes as OpenCV takes them (no copy).
cv::Mat view(RgbImage &picture) {
    return cv::Mat(picture.height, picture.width, CV_8UC3, picture.pixels.data());
}

cv::Scalar colour(const std::array<int, 3> &c) {
    return cv::Scalar(c[0], c[1], c[2]);
}

int whole(int64_t v) {
    return static_cast<int>(v);
}

} // namespace

RgbImage rgba_on_black(const subtitles::RgbaImage &image) {
    RgbImage out{image.width, image.height,
                 std::vector<uint8_t>(static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 3)};
    for (size_t i = 0, n = out.pixels.size() / 3; i < n; ++i) {
        // numpy: the colour and alpha / 255, both as 32-bit floats, multiplied and cut off
        const float alpha = static_cast<float>(image.pixels[i * 4 + 3]) / 255.0f;
        for (size_t c = 0; c < 3; ++c)
            out.pixels[i * 3 + c] = static_cast<uint8_t>(static_cast<float>(image.pixels[i * 4 + c]) * alpha);
    }
    return out;
}

RgbImage annotate_lines(const RgbImage &picture, const std::vector<Line> &lines) {
    static const std::array<std::array<int, 3>, 6> colours = {
        {{0, 255, 0}, {255, 0, 0}, {0, 0, 255}, {255, 255, 0}, {0, 255, 255}, {255, 0, 255}}};
    const int padding = 4;
    const double label_size = 0.6;
    RgbImage out = picture;
    cv::Mat image = view(out);
    for (const Line &line : lines) {
        const cv::Scalar box_colour = colour(colours[static_cast<size_t>(((line.line_id - 1) % 6 + 6) % 6)]);
        const int x1 = std::max(0, whole(line.x1) - padding), y1 = std::max(0, whole(line.y1) - padding);
        const int x2 = std::min(out.width, whole(line.x2) + padding),
                  y2 = std::min(out.height, whole(line.y2) + padding);
        cv::rectangle(image, cv::Point(x1, y1), cv::Point(x2, y2), box_colour, 2);

        const std::string label = std::to_string(line.line_id);
        int baseline = 0;
        const cv::Size text = cv::getTextSize(label, cv::FONT_HERSHEY_SIMPLEX, label_size, 2, &baseline);
        // above the box, or inside it when there is no room above
        const int label_y = y1 > text.height + 10 ? y1 - 5 : y1 + text.height + 5;
        cv::rectangle(image, cv::Point(x1, label_y - text.height - 4), cv::Point(x1 + text.width + 4, label_y + 4),
                      box_colour, cv::FILLED);
        cv::putText(image, label, cv::Point(x1 + 2, label_y), cv::FONT_HERSHEY_SIMPLEX, label_size, cv::Scalar(0, 0, 0),
                    2);
    }
    return out;
}

RgbImage draw_regions(const RgbImage &picture, const std::vector<Region> &regions, int64_t frame_width,
                      int64_t frame_height) {
    const int pad = 3, fw = whole(frame_width), fh = whole(frame_height);
    RgbImage out = picture;
    cv::Mat image = view(out);
    for (const Region &region : regions) {
        const cv::Scalar zone_colour = region.zone == "bot"   ? cv::Scalar(0, 200, 0)
                                       : region.zone == "top" ? cv::Scalar(200, 100, 0)
                                       : region.zone == "pos" ? cv::Scalar(0, 0, 200)
                                                              : cv::Scalar(128, 128, 128);
        const size_t line_count = region.lines.size();

        // the group's outline, around all its lines
        const int gx1 = std::max(0, whole(region.left_x()) - pad), gy1 = std::max(0, whole(region.top_y()) - pad);
        const int gx2 = std::min(fw, whole(region.right_x()) + pad), gy2 = std::min(fh, whole(region.bot_y()) + pad);
        cv::rectangle(image, cv::Point(gx1, gy1), cv::Point(gx2, gy2), zone_colour, line_count >= 2 ? 2 : 1);
        for (const Line &line : region.lines)
            cv::rectangle(image, cv::Point(std::max(0, whole(line.x1) - 1), std::max(0, whole(line.y1) - 1)),
                          cv::Point(std::min(fw, whole(line.x2) + 1), std::min(fh, whole(line.y2) + 1)), zone_colour,
                          1);

        std::string label = region.zone;
        if (line_count >= 2) label += " " + std::to_string(line_count) + "L";
        if (region.confidence < 1.0)
            label += " " + std::format("{:.0f}", region.confidence * 100) + "%"; // Python's "{:.0%}"
        int baseline = 0;
        const cv::Size text = cv::getTextSize(label, cv::FONT_HERSHEY_SIMPLEX, 0.4, 1, &baseline);
        const int label_y = gy1 > text.height + 8 ? gy1 - 4 : gy1 + text.height + 4;
        cv::rectangle(image, cv::Point(gx1, label_y - text.height - 2), cv::Point(gx1 + text.width + 4, label_y + 2),
                      zone_colour, cv::FILLED);
        cv::putText(image, label, cv::Point(gx1 + 2, label_y), cv::FONT_HERSHEY_SIMPLEX, 0.4, cv::Scalar(0, 0, 0), 1);

        // the gap between each two lines, to the right of the group (to its left when there is no room)
        for (size_t i = 0; i + 1 < line_count; ++i) {
            const Line &upper = region.lines[i], &lower = region.lines[i + 1];
            const std::string gap_label = std::to_string(lower.y1 - upper.y2) + "px";
            const cv::Size gap_text = cv::getTextSize(gap_label, cv::FONT_HERSHEY_SIMPLEX, 0.35, 1, &baseline);
            const int gap_x = gx2 + 4 + gap_text.width > fw ? gx1 - gap_text.width - 4 : gx2 + 4;
            const int middle = whole(Line::floor_half(upper.y2 + lower.y1));
            cv::putText(image, gap_label, cv::Point(gap_x, middle + gap_text.height / 2), cv::FONT_HERSHEY_SIMPLEX,
                        0.35, zone_colour, 1);
        }
    }
    return out;
}

} // namespace vsg::ocr
