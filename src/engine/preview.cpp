// The style editor's preview, kept open: a video's frames with a script
// drawn on them (media/frames.h, media/subtitle_draw.h). The window asks for
// one frame after another; the video and libass stay as they are between
// two of them.
//
// A frame that is played to (the next one, or a few on when the pictures
// come slower than the video runs) is laid out after the frames before it,
// so a line keeps the place it was given while it stays on screen, as in a
// player. A frame that is gone to (a click on a line, the slider, a step
// back, a change of the script) is laid out afresh, as a player lays it out
// after a seek: the script is read anew, which is what makes libass forget
// where it had put things.

#include <algorithm>
#include <filesystem>
#include <format>

#include "base/pytext.h"
#include "engine/engine.h"
#include "media/frame_index.h"
#include "media/frames.h"
#include "media/subtitle_draw.h"
#include "subtitles/editor.h"
#include "subtitles/font_file.h"

namespace vsg {

namespace fs = std::filesystem;

struct Engine::Preview {
    media::FrameReader reader;
    media::SubtitleDrawer drawer;
    std::vector<int64_t> times;
    int64_t frames = 0;
    std::string script;
    bool has_script = false;
    int64_t last = -1; // the frame laid out last with the script as it is; -1: none
    int width = 0, height = 0;
    std::string fonts_folder;
};

Status Engine::preview_open(const PreviewOpen &work) {
    begin();
    preview_.reset();
    const auto failed = [&](const Error &error) {
        if (cancel_.load()) return finish("preview-open", Status::Cancelled);
        log_error(error);
        return finish("preview-open", Status::Failed);
    };
    std::error_code ec;
    fs::create_directories(index_folder(), ec);
    const auto index_file = media::frame_index_path(work.video, index_folder());
    if (!index_file) return failed(index_file.error());
    auto reader = media::FrameReader::open(work.video, *index_file, &cancel_);
    if (!reader) return failed(reader.error());
    std::vector<int64_t> times = media::frame_times_whole_ms(reader->index());
    const int64_t frames = std::min<int64_t>(reader->frames(), static_cast<int64_t>(times.size()));
    if (frames <= 0)
        return failed({Msg::FrameReadFailed, std::format("{} has no frame to show", py::path_name(work.video))});
    times.resize(static_cast<size_t>(frames));
    auto drawer = media::SubtitleDrawer::make(reader->width(), reader->height(), work.fonts_folder);
    if (!drawer) return failed(drawer.error());

    EventPreview opened{work.video, *index_file,     reader->index().built || reader->index().rebuilt,
                        frames,     reader->width(), reader->height(),
                        times};
    preview_ = std::make_shared<Preview>(Preview{std::move(*reader),
                                                 std::move(*drawer),
                                                 std::move(times),
                                                 frames,
                                                 {},
                                                 false,
                                                 -1,
                                                 opened.width,
                                                 opened.height,
                                                 work.fonts_folder});
    send(std::move(opened));
    return finish("preview-open", Status::Ok);
}

Status Engine::preview_show(const PreviewShow &work) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("preview-show", Status::Failed);
    };
    if (!preview_) return failed({Msg::FrameReadFailed, "no preview is open"});
    Preview &p = *preview_;
    if (work.frame < 0 || work.frame >= p.frames)
        return failed(
            {Msg::FrameReadFailed, std::format("the video has {} frames: there is no frame {}", p.frames, work.frame)});
    if (work.font_files) {
        // other fonts: libass is started anew with them (it takes its fonts when it starts)
        auto drawer = media::SubtitleDrawer::make(p.width, p.height, p.fonts_folder, *work.font_files);
        if (!drawer) return failed(drawer.error());
        p.drawer = std::move(*drawer);
        p.last = -1;
    }
    if (work.script) {
        p.script = *work.script;
        p.has_script = true;
        p.last = -1;
    }
    if (!p.has_script) return failed({Msg::SubtitleDrawFailed, "the preview was given no script to draw"});

    // played to: the frames between laid out in turn (when a great many were skipped, it is a jump after all)
    const bool played = work.played && p.last >= 0 && work.frame > p.last && work.frame - p.last <= 600;
    if (played) {
        for (int64_t between = p.last + 1; between < work.frame; ++between)
            p.drawer.pass(p.times[static_cast<size_t>(between)]);
    } else if (auto set = p.drawer.set_script(p.script); !set) {
        return failed(set.error());
    }

    media::RgbFrame picture;
    if (const auto read = p.reader.read_rgb(work.frame, picture); !read) return failed(read.error());
    const auto pieces = p.drawer.draw(p.times[static_cast<size_t>(work.frame)], picture);
    if (!pieces) return failed(pieces.error());
    p.last = work.frame;

    EventPreviewFrame shown;
    shown.frame = work.frame;
    shown.time_ms = p.times[static_cast<size_t>(work.frame)];
    shown.width = picture.width, shown.height = picture.height;
    shown.pieces = *pieces;
    const size_t size = static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height);
    shown.rgb.resize(size * 3);
    const uint8_t *red = picture.planes.data(), *green = red + size, *blue = green + size;
    for (size_t i = 0; i < size; ++i) {
        shown.rgb[i * 3] = red[i];
        shown.rgb[i * 3 + 1] = green[i];
        shown.rgb[i * 3 + 2] = blue[i];
    }
    send(std::move(shown));
    return finish_quiet("preview-show", Status::Ok);
}

Status Engine::fonts(const std::string &folder) {
    begin();
    EventFonts found;
    found.folder = folder.empty() ? where().fonts : folder;
    std::error_code ec;
    found.there = fs::is_directory(found.folder, ec);
    if (found.there) found.fonts = subtitles::scan_fonts(found.folder, true);
    found.choices = subtitles::font_choices(found.fonts);
    send(std::move(found));
    return finish("fonts", Status::Ok);
}

Status Engine::preview_close() {
    begin();
    preview_.reset();
    return finish_quiet("preview-close", Status::Ok);
}

std::string Engine::edit_session_folder(const std::string &name) const {
    return py::path_join(edit_folder(), name);
}

Status Engine::edit_close(const std::string &name) {
    begin();
    // (a name, not a path: what is removed is a folder of ours under the editor's own)
    if (name.empty() || name.find('/') != std::string::npos || name.find("..") != std::string::npos) {
        log_msg(Msg::EditTrackFailed, LogLevel::Error, "{} is no name of a style editor's folder", name);
        return finish("edit-close", Status::Failed);
    }
    std::error_code ec;
    fs::remove_all(edit_session_folder(name), ec);
    return finish_quiet("edit-close", Status::Ok);
}

} // namespace vsg
