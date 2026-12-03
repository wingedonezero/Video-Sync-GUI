// The style editor's first step: a subtitle row's track made ready. What
// the Python app's set-up window does before the editor opens (vsg_qt/
// manual_selection_dialog/ui.py: _ensure_editable_subtitle_path and the
// start of _launch_style_editor), and what the editor then loads
// (vsg_qt/subtitle_editor/state/editor_state.py, load_subtitle).
//
// The track is taken out of its file once, with mkvextract as a job takes
// it out (a filter keeps lines by their number, so the editor must see them
// in the job's order), and the source's fonts once. From there on the track
// is in memory: SubRip is made into ASS without a file being written, and
// the file that was taken out is never written to. (The Python app writes
// the converted file, copies a subtitle file that is in no source, and
// saves the editor's result over what it took out.)

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <format>

#include <unistd.h>

#include "base/pytext.h"
#include "engine/engine.h"
#include "media/hash.h"
#include "mux/extract.h"
#include "subtitles/editor.h"
#include "subtitles/files.h"

namespace vsg {

namespace fs = std::filesystem;

namespace {

// A folder name for a source file: of its whole path, so two sources whose
// files have the same name (a batch: every source's episode 1) stay apart.
std::string path_key(const std::string &file) {
    std::error_code ec;
    const fs::path whole = fs::absolute(file, ec);
    const std::string text = ec ? file : whole.lexically_normal().string();
    media::Md5 md5;
    md5.update(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(text.data()), text.size()));
    const auto sum = md5.digest();
    std::string hex;
    for (size_t i = 0; i < 8; ++i) hex += std::format("{:02x}", sum[i]);
    return hex;
}

std::string first_line(const std::string &text) {
    return text.substr(0, text.find('\n'));
}

} // namespace

std::string Engine::edit_folder() const {
    return py::path_join(where().temp, "style_editor");
}

Result<EventEditTrack> Engine::ready_track(const EditTrack &work) {
    EventEditTrack out;
    out.file = work.file;
    out.track = work.track;
    out.video = work.video;
    out.folder = work.folder;
    const std::string place = py::path_join(work.folder, path_key(work.file));
    std::error_code ec;
    fs::create_directories(place, ec);
    if (ec) return fail(Msg::EditTrackFailed, std::format("the folder {} cannot be made: {}", place, ec.message()));

    // the track: taken out of its file, or the file itself when it is in no source
    out.edit_file = work.file;
    if (work.track) {
        auto extracted = mux::extract_tracks(work.file, place, extract_tools(), "edit",
                                             std::vector<int64_t>{*work.track}, tool_log_options(), &cancel_);
        if (!extracted)
            return fail(Msg::EditTrackFailed,
                        std::format("track {} of {} could not be taken out: {}", *work.track, py::path_name(work.file),
                                    first_line(extracted.error().text)));
        if (extracted->empty())
            return fail(Msg::EditTrackFailed,
                        std::format("{} has no track {} to take out", py::path_name(work.file), *work.track));
        out.edit_file = extracted->front().path;
    }
    auto data = subtitles::read_file(out.edit_file);
    if (!data)
        return fail(Msg::EditTrackFailed, std::format("Failed to load subtitle file {}: {}",
                                                      py::path_name(out.edit_file), data.error().text));
    // (SubRip is edited as ASS)
    data = subtitles::editor_data(std::move(*data), out.edit_file, &out.converted);
    if (!data)
        return fail(Msg::EditTrackFailed,
                    std::format("{} could not be made into ASS: {}", py::path_name(out.edit_file), data.error().text));

    // the source's fonts, for the preview: once for a source (a folder that is there is taken as it is)
    out.fonts_folder = py::path_join(place, "fonts");
    if (work.track && !fs::exists(out.fonts_folder, ec)) {
        const std::string part = out.fonts_folder + ".part";
        fs::remove_all(part, ec);
        fs::create_directories(part, ec);
        auto fonts = mux::extract_attachments(work.file, part, extract_tools(), "font", tool_log_options(), &cancel_);
        if (cancel_.load()) {
            fs::remove_all(part, ec);
            return fail(Msg::ToolCancelled, "stopped");
        }
        if (!fonts) {
            log_msg(Msg::EditFontsFailed, LogLevel::Warning, "Could not extract fonts: {}",
                    first_line(fonts.error().text));
            fs::remove_all(part, ec);
        } else {
            fs::rename(part, out.fonts_folder, ec);
            if (!fonts->empty()) log_text(LogLevel::Info, "Extracted {} font(s) for preview.", fonts->size());
        }
    }
    fs::create_directories(out.fonts_folder, ec);
    for (fs::directory_iterator it(out.fonts_folder, ec), end; !ec && it != end; it.increment(ec))
        out.fonts.push_back(it->path().filename().string());
    std::sort(out.fonts.begin(), out.fonts.end());

    out.view = subtitles::editor_view(*data);
    auto script = subtitles::ass_bytes(*data);
    if (!script)
        return fail(Msg::EditTrackFailed, std::format("{} cannot be written as ASS for the preview: {}",
                                                      py::path_name(out.edit_file), script.error().text));
    out.script = std::move(*script);
    out.data = std::move(*data);
    return out;
}

Status Engine::edit_ready(EditTrack work) {
    // without a folder named: one of its own under the work folder, gone again when the track is read
    const bool own = work.folder.empty();
    if (own) {
        static std::atomic<int64_t> counter{0};
        work.folder = py::path_join(edit_folder(), std::format("once_{}_{}", ::getpid(), counter.fetch_add(1)));
    }
    auto ready = ready_track(work);
    std::error_code ec;
    if (own) fs::remove_all(work.folder, ec);
    if (!ready) {
        if (cancel_.load()) return finish("edit-track", Status::Cancelled);
        log_error(ready.error());
        return finish("edit-track", Status::Failed);
    }
    ready->kept = !own;
    send(std::move(*ready));
    return finish("edit-track", Status::Ok);
}

Status Engine::edit_track(const EditTrack &work) {
    begin();
    return edit_ready(work);
}

Status Engine::edit_row(const jobs::Setup &setup, size_t row, const std::string &folder) {
    begin();
    return edit_ready_row(setup, row, folder);
}

Status Engine::edit_ready_row(const jobs::Setup &setup, size_t row, const std::string &folder) {
    const auto request = jobs::edit_request(setup, row);
    if (!request) {
        log_error(request.error());
        return finish("edit-track", Status::Failed);
    }
    if (request->ocr_first) {
        log_msg(Msg::EditTrackRefused, LogLevel::Error,
                "row {} is an image track with OCR ticked: the OCR run before the style editor is not built yet", row);
        return finish("edit-track", Status::Failed);
    }
    return edit_ready({request->file, request->track, request->video, folder});
}

Status Engine::edit_row_sources(const std::vector<std::string> &paths, int64_t number, size_t row,
                                const std::string &folder) {
    begin();
    const auto job = job_of(paths, number);
    if (!job) {
        log_error(job.error());
        return finish("edit-track", Status::Failed);
    }
    const auto setup = open_setup(*job);
    if (!setup) {
        log_error(setup.error());
        return finish("edit-track", Status::Failed);
    }
    return edit_ready_row(*setup, row, folder);
}

} // namespace vsg
