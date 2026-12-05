#include "media/subtitle_draw.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>

extern "C" {
#include <ass/ass.h>
}

#include "base/log.h"

namespace vsg::media {

namespace {

// What libass says: its errors and warnings go to the app log, the rest is dropped.
void said(int level, const char *format, va_list args, void *) {
    if (level > 2) return; // 0 fatal, 1 error, 2 warning; 4 and up: what it is doing
    char text[1024];
    std::vsnprintf(text, sizeof text, format, args);
    // (a line of the renderer starts with where in memory it is: "[0x55...]: ")
    const char *words = text;
    if (words[0] == '[' && words[1] == '0' && words[2] == 'x')
        if (const char *close = std::strstr(words, "]: ")) words = close + 3;
    log_line({level < 2 ? LogLevel::Error : LogLevel::Warning, Msg::None, "libass", words, false});
}

} // namespace

struct SubtitleDrawer::Impl {
    ASS_Library *library = nullptr;
    ASS_Renderer *renderer = nullptr;
    ASS_Track *track = nullptr;
    int width = 0, height = 0;

    ~Impl() {
        if (track) ass_free_track(track);
        if (renderer) ass_renderer_done(renderer);
        if (library) ass_library_done(library);
    }
};

SubtitleDrawer::SubtitleDrawer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
SubtitleDrawer::SubtitleDrawer(SubtitleDrawer &&) noexcept = default;
SubtitleDrawer &SubtitleDrawer::operator=(SubtitleDrawer &&) noexcept = default;
SubtitleDrawer::~SubtitleDrawer() = default;

Result<SubtitleDrawer> SubtitleDrawer::make(int width, int height, const std::string &fonts_folder,
                                            const std::vector<std::string> &font_files) {
    if (width <= 0 || height <= 0)
        return fail(Msg::SubtitleDrawFailed, std::format("a picture of {} by {} cannot be drawn on", width, height));
    auto impl = std::make_unique<Impl>();
    impl->width = width, impl->height = height;
    // set up as the filter sets it up (vf_subtitles.c: init, config_input, init_ass)
    impl->library = ass_library_init();
    if (!impl->library) return fail(Msg::SubtitleDrawFailed, "libass could not be started");
    ass_set_message_cb(impl->library, said, nullptr);
    if (!fonts_folder.empty()) ass_set_fonts_dir(impl->library, fonts_folder.c_str());
    ass_set_extract_fonts(impl->library, 1); // fonts a script carries in itself are used
    // single font files, from memory (libass keeps a copy of its own)
    for (const std::string &file : font_files) {
        std::ifstream in(file, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        if (!in || bytes.empty()) continue;
        const size_t slash = file.find_last_of('/');
        const std::string name = slash == std::string::npos ? file : file.substr(slash + 1);
        ass_add_font(impl->library, name.c_str(), bytes.data(), static_cast<int>(bytes.size()));
    }
    impl->renderer = ass_renderer_init(impl->library);
    if (!impl->renderer) return fail(Msg::SubtitleDrawFailed, "libass could not start its renderer");
    ass_set_frame_size(impl->renderer, width, height);
    ass_set_storage_size(impl->renderer, width, height);
    // the machine's fonts (fontconfig), no font of last resort named, the lists made now
    ass_set_fonts(impl->renderer, nullptr, nullptr, 1, nullptr, 1);
    return SubtitleDrawer(std::move(impl));
}

Result<void> SubtitleDrawer::set_script(std::string_view ass_text) {
    // (libass reads from a buffer it may write to)
    std::string text(ass_text);
    ASS_Track *track = ass_read_memory(impl_->library, text.data(), text.size(), nullptr);
    if (!track) return fail(Msg::SubtitleDrawFailed, "libass could not read the script");
    if (impl_->track) ass_free_track(impl_->track);
    impl_->track = track;
    return {};
}

Result<int> SubtitleDrawer::draw(int64_t time_ms, RgbFrame &picture) {
    if (!impl_->track) return fail(Msg::SubtitleDrawFailed, "no script was given to draw");
    if (picture.width != impl_->width || picture.height != impl_->height)
        return fail(Msg::SubtitleDrawFailed, std::format("the picture is {} by {}, not {} by {}", picture.width,
                                                         picture.height, impl_->width, impl_->height));
    const size_t size = static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height);
    int pieces = 0;
    for (const ASS_Image *image = ass_render_frame(impl_->renderer, impl_->track, time_ms, nullptr); image;
         image = image->next) {
        // the colour is 0xRRGGBBAA, AA being how see-through it is
        const uint32_t colour = image->color;
        const uint8_t parts[3] = {static_cast<uint8_t>(colour >> 24), static_cast<uint8_t>((colour >> 16) & 0xFF),
                                  static_cast<uint8_t>((colour >> 8) & 0xFF)};
        const auto opacity = static_cast<uint8_t>((0xFF - colour) & 0xFF);
        for (size_t plane = 0; plane < 3; ++plane)
            blend_mask(std::span<uint8_t>(picture.planes).subspan(plane * size, size), picture.width, picture.height,
                       parts[plane], opacity, image->bitmap, image->stride, image->w, image->h, image->dst_x,
                       image->dst_y);
        ++pieces;
    }
    return pieces;
}

namespace {

// Does the line change while it is shown? (Its place, its size, its colours or how much of it shows.)
bool changes_while_shown(const ASS_Event &event) {
    if (event.Effect && *event.Effect) return true; // Banner, Scroll up, Scroll down
    if (!event.Text) return false;
    for (const char *at = event.Text; (at = std::strchr(at, '\\')) != nullptr; ++at) {
        const std::string_view tag(at + 1);
        if (tag.starts_with("move") || tag.starts_with("fad") || tag.starts_with("k") || tag.starts_with("K"))
            return true;
        if (tag.starts_with("t")) { // \t( ... ), not \tsomething
            size_t open = 1;
            while (open < tag.size() && tag[open] == ' ') ++open;
            if (open < tag.size() && tag[open] == '(') return true;
        }
    }
    return false;
}

// Can a piece be seen in the region? As FFmpeg puts it on a black picture and reads the brightness: the
// colour's brightness, scaled by how solid the piece is and by its mask, must come to half a step or more.
bool seen_in(const ASS_Image &image, const SubtitleDrawer::Region &region) {
    const int opacity = static_cast<int>((0xFFu - image.color) & 0xFFu);
    if (!opacity || image.w <= 0 || image.h <= 0) return false;
    const int x0 = std::max(image.dst_x, region.x0), x1 = std::min(image.dst_x + image.w, region.x1);
    const int y0 = std::max(image.dst_y, region.y0), y1 = std::min(image.dst_y + image.h, region.y1);
    if (x1 <= x0 || y1 <= y0) return false;
    const double brightness = 0.299 * static_cast<double>(image.color >> 24) +
                              0.587 * static_cast<double>((image.color >> 16) & 0xFF) +
                              0.114 * static_cast<double>((image.color >> 8) & 0xFF);
    if (brightness <= 0) return false;
    int strongest = 0;
    for (int y = y0; y < y1; ++y) {
        const uint8_t *row = image.bitmap + static_cast<ptrdiff_t>(y - image.dst_y) * image.stride;
        for (int x = x0; x < x1; ++x) strongest = std::max(strongest, static_cast<int>(row[x - image.dst_x]));
    }
    return static_cast<double>(strongest) * opacity * brightness / (255.0 * 255.0) >= 0.5;
}

} // namespace

Result<std::vector<int64_t>> SubtitleDrawer::frames_showing_in(std::span<const Region> regions, int64_t rate_num,
                                                               int64_t rate_den, double duration_s) {
    if (!impl_->track) return fail(Msg::SubtitleDrawFailed, "no script was given to draw");
    if (rate_num <= 0 || rate_den <= 0 || !(duration_s > 0))
        return fail(Msg::SubtitleDrawFailed, "no frame rate or no length to go by");
    // frame n is shown at n * den / num seconds; FFmpeg's filter hands libass that time cut to whole ms
    const auto time_of = [&](int64_t n) { return n * rate_den * 1000 / rate_num; };
    const auto frames =
        static_cast<int64_t>(std::ceil(duration_s * static_cast<double>(rate_num) / static_cast<double>(rate_den)));
    // the first frame whose time is at or after `ms`
    const auto first_from = [&](int64_t ms) {
        int64_t n = std::max<int64_t>(0, ms * rate_num / (rate_den * 1000) - 1);
        while (time_of(n) < ms) ++n;
        return n;
    };
    // at each frame: how many lines are on screen, how many of them change while shown, and whether a line
    // comes or goes there
    std::vector<int32_t> shown(static_cast<size_t>(frames) + 1, 0), moving(static_cast<size_t>(frames) + 1, 0);
    std::vector<uint8_t> turn(static_cast<size_t>(frames) + 1, 0);
    for (int i = 0; i < impl_->track->n_events; ++i) {
        const ASS_Event &event = impl_->track->events[i];
        const int64_t from = std::min(frames, first_from(event.Start)),
                      to = std::min(frames, first_from(event.Start + event.Duration));
        if (to <= from) continue;
        const bool changes = changes_while_shown(event);
        shown[static_cast<size_t>(from)]++, shown[static_cast<size_t>(to)]--;
        if (changes) moving[static_cast<size_t>(from)]++, moving[static_cast<size_t>(to)]--;
        turn[static_cast<size_t>(from)] = turn[static_cast<size_t>(to)] = 1;
    }
    std::vector<int64_t> hits;
    int32_t on_screen = 0, of_them_moving = 0;
    bool have = false, last = false;
    for (int64_t n = 0; n < frames; ++n) {
        on_screen += shown[static_cast<size_t>(n)];
        of_them_moving += moving[static_cast<size_t>(n)];
        if (on_screen <= 0) {
            have = false;
            continue;
        }
        if (!have || turn[static_cast<size_t>(n)] || of_them_moving > 0) {
            last = false;
            for (const ASS_Image *image = ass_render_frame(impl_->renderer, impl_->track, time_of(n), nullptr);
                 image && !last; image = image->next)
                for (const Region &region : regions)
                    if (seen_in(*image, region)) {
                        last = true;
                        break;
                    }
            have = true;
        }
        if (last) hits.push_back(n);
    }
    return hits;
}

void SubtitleDrawer::pass(int64_t time_ms) {
    if (impl_->track) ass_render_frame(impl_->renderer, impl_->track, time_ms, nullptr);
}

void blend_mask(std::span<uint8_t> plane, int width, int height, uint8_t value, uint8_t opacity, const uint8_t *mask,
                int stride, int w, int h, int x, int y) {
    if (!opacity) return;
    // the piece cut to the plane (clip_interval)
    int mask_x = 0, mask_y = 0;
    if (x < 0) mask_x = -x, w += x, x = 0;
    if (y < 0) mask_y = -y, h += y, y = 0;
    w = std::min(w, width - x);
    h = std::min(h, height - y);
    if (w <= 0 || h <= 0) return;
    // alpha is in 0 .. 0x10203, alpha * mask in 0 .. 0x1010101 - 4
    const uint32_t alpha = (0x10307u * opacity + 0x3u) >> 8;
    for (int row = 0; row < h; ++row) {
        const uint8_t *m = mask + static_cast<ptrdiff_t>(mask_y + row) * stride + mask_x;
        uint8_t *p = plane.data() + static_cast<size_t>(y + row) * static_cast<size_t>(width) + static_cast<size_t>(x);
        for (int col = 0; col < w; ++col) {
            const uint32_t a = m[col] * alpha;
            p[col] = static_cast<uint8_t>(((0x1010101u - a) * p[col] + a * value) >> 24);
        }
    }
}

int64_t frame_shown_at(std::span<const int64_t> times_ms, int64_t time_ms) {
    const auto after = std::upper_bound(times_ms.begin(), times_ms.end(), time_ms);
    return after == times_ms.begin() ? 0 : (after - times_ms.begin()) - 1;
}

int64_t first_frame_from(std::span<const int64_t> times_ms, int64_t time_ms) {
    if (times_ms.empty()) return 0;
    const auto at = std::lower_bound(times_ms.begin(), times_ms.end(), time_ms);
    return at == times_ms.end() ? static_cast<int64_t>(times_ms.size()) - 1 : at - times_ms.begin();
}

std::vector<int64_t> frame_times_whole_ms(const FrameIndex &index) {
    std::vector<int64_t> times;
    times.reserve(index.pts.size());
    for (const int64_t pts : index.pts) {
        // pts * num / den milliseconds, cut to a whole one (a time before 0 towards 0, as a cast does it)
        const __int128 scaled = static_cast<__int128>(pts) * index.time_base_num;
        times.push_back(index.time_base_den ? static_cast<int64_t>(scaled / index.time_base_den) : 0);
    }
    return times;
}

} // namespace vsg::media
