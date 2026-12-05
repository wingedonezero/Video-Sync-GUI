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
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include <unistd.h>

#include "base/pytext.h"
#include "engine/engine.h"
#include "media/frame_index.h"
#include "media/frames.h"
#include "media/hash.h"
#include "media/subtitle_draw.h"
#include "mux/extract.h"
#include "ocr/png.h"
#include "ocr/track.h"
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
    if (work.ocr) {
        // an image track: read by OCR, once for this folder (the text is kept there, with the track taken out;
        // never beside a file of the user's)
        const std::string read = py::path_join(place, py::path_name(out.edit_file) + ".ocr.ass");
        if (!fs::exists(read, ec)) {
            Ocr reading;
            reading.input = out.edit_file;
            reading.language = work.ocr_language;
            reading.answers_in = work.ocr_answers;
            OcrRun run;
            const auto began = std::chrono::steady_clock::now();
            auto outcome = ocr_track(reading, true, run);
            if (!outcome) {
                // (a stopped reading comes here too: who asked for the track sees that it was stopped)
                return fail(
                    Msg::EditTrackFailed,
                    std::format("Preview OCR failed to process the subtitle.\n\nDetails: {}", outcome.error().text));
            }
            const std::string part = py::path_join(place, py::path_name(out.edit_file) + ".ocr.part.ass");
            if (const auto written = subtitles::write_file(outcome->track, part); !written)
                return fail(Msg::EditTrackFailed,
                            std::format("the text OCR read could not be kept: {}", written.error().text));
            fs::rename(part, read, ec);
            if (ec)
                return fail(Msg::EditTrackFailed, std::format("the text OCR read could not be kept: {}", ec.message()));
            log_text(LogLevel::Info, "[OCR] Successfully processed {} subtitles in {:.1f}s", outcome->subtitle_count,
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
        } else {
            log_text(LogLevel::Info, "[Style Editor] Using existing OCR preview");
        }
        out.edit_file = read;
        out.ocr = true;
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

    // the editor's document: the row's records of an earlier visit put on it, then the steps
    const auto patch = subtitles::style_patch_of(work.style_patch);
    const auto fonts = subtitles::font_replacements_of(work.font_replacements);
    const auto filter = subtitles::filter_config_of(work.filter_config);
    if (!patch) return std::unexpected(patch.error());
    if (!fonts) return std::unexpected(fonts.error());
    if (!filter) return std::unexpected(filter.error());
    const auto edits = subtitles::script_edits_of(work.script_edits);
    if (!edits) return std::unexpected(edits.error());
    out.doc = subtitles::open_editor(std::move(*data), *patch, *filter, *fonts, *edits);
    if (edits->resample && !out.doc.edits.resample)
        log_msg(Msg::EditStepRefused, LogLevel::Warning,
                "the script cannot be resampled to {}x{} (its resolution is no whole number): it is left as it is",
                edits->resample->first, edits->resample->second);
    if (!work.steps.empty())
        if (auto done = subtitles::apply_editor_steps(out.doc, work.steps); !done) return std::unexpected(done.error());

    out.view = subtitles::editor_view(out.doc.data);
    auto script = subtitles::ass_bytes(out.doc.data);
    if (!script)
        return fail(Msg::EditTrackFailed, std::format("{} cannot be written as ASS for the preview: {}",
                                                      py::path_name(out.edit_file), script.error().text));
    out.script = std::move(*script);
    out.style_patch = subtitles::style_patch_json(subtitles::style_changes(out.doc));
    out.font_replacements = subtitles::font_replacements_json(out.doc.fonts);
    out.preview_fonts = subtitles::replacement_font_files(out.doc);
    out.filter_config = subtitles::filter_config_json(out.doc.filter);
    out.script_edits = subtitles::script_edits_json(out.doc.edits);
    out.kept_lines = subtitles::kept_lines(out.doc);
    out.flagged_lines = subtitles::flagged_lines(out.doc);
    out.filter_said = subtitles::filter_said(out.doc);
    return out;
}

Result<EventEditTrack> Engine::edit_made(EditTrack work) {
    // without a folder named: one of its own under the work folder, gone again when the track is read
    const bool own = work.folder.empty();
    if (own) {
        static std::atomic<int64_t> counter{0};
        work.folder = py::path_join(edit_folder(), std::format("once_{}_{}", ::getpid(), counter.fetch_add(1)));
    }
    auto ready = ready_track(work);
    std::error_code ec;
    if (own) fs::remove_all(work.folder, ec);
    if (ready) ready->kept = !own;
    return ready;
}

Status Engine::edit_ready(EditTrack work) {
    auto ready = edit_made(std::move(work));
    if (!ready) {
        if (cancel_.load()) return finish("edit-track", Status::Cancelled);
        log_error(ready.error());
        return finish("edit-track", Status::Failed);
    }
    send(std::move(*ready));
    return finish("edit-track", Status::Ok);
}

Status Engine::edit_track(const EditTrack &work) {
    begin();
    return edit_ready(work);
}

Result<Engine::EditTrack> Engine::edit_work_of(const jobs::Setup &setup, size_t row, const std::string &folder) {
    const auto request = jobs::edit_request(setup, row);
    if (!request) return std::unexpected(request.error());
    const jobs::LayoutItem &item = setup.rows[row];
    EditTrack work;
    work.file = request->file;
    work.track = request->track;
    work.video = request->video;
    work.folder = folder;
    work.style_patch = item.style_patch;
    work.font_replacements = item.font_replacements;
    work.filter_config = item.filter_config;
    work.script_edits = item.script_edits;
    // an image track with OCR ticked: read as the job reads it, in the track's own language
    work.ocr = request->ocr_first;
    if (!item.lang.empty()) work.ocr_language = item.lang;
    return work;
}

Status Engine::edit_row(const jobs::Setup &setup, size_t row, const std::string &folder,
                        const std::string &ocr_answers) {
    begin();
    auto work = edit_work_of(setup, row, folder);
    if (!work) {
        log_error(work.error());
        return finish("edit-track", Status::Failed);
    }
    work->ocr_answers = ocr_answers;
    return edit_ready(std::move(*work));
}

Status Engine::edit_row_sources(const std::vector<std::string> &paths, int64_t number, size_t row,
                                const std::string &folder, const std::string &steps_path,
                                const std::string &ocr_answers) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("edit-track", Status::Failed);
    };
    const auto job = job_of(paths, number);
    if (!job) return failed(job.error());
    auto setup = open_setup(*job);
    if (!setup) return failed(setup.error());
    auto work = edit_work_of(*setup, row, folder);
    if (!work) return failed(work.error());
    work->ocr_answers = ocr_answers;
    if (steps_path.empty()) return edit_ready(std::move(*work));

    std::ifstream in(steps_path, std::ios::binary);
    work->steps.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (!in || work->steps.empty())
        return failed({Msg::EditStepRefused, "the steps file cannot be read: " + steps_path});
    auto ready = edit_made(std::move(*work));
    if (!ready) {
        if (cancel_.load()) return finish("edit-track", Status::Cancelled);
        return failed(ready.error());
    }
    // OK: the editor's result onto the row, and the layout saved
    // (with the styles the track's lines use: a signs track keeps them, for the queue's check)
    // (the styles as the file's lines use them: a line given another style in the editor is no change of the file)
    jobs::StyleEdits edits{ready->style_patch, ready->font_replacements, ready->filter_config, {}, ready->script_edits};
    for (const auto &[name, count] : ready->doc.file.style_counts()) edits.styles_in_use.push_back(name);
    if (auto put = jobs::set_style_edits(*setup, row, edits); !put) return failed(put.error());
    const bool saved = save_setup(*job, *setup);
    ready->saved = saved;
    send(std::move(*ready));
    return finish("edit-track", saved ? Status::Ok : Status::Failed);
}

// A track's styles for the queue's checks and for a paste of style edits:
// the track is taken out into a folder of its own, read, and the folder
// removed. (The Python queue does the same, into the system's temp folder.)
jobs::TrackStyles Engine::track_styles(const std::string &file, std::optional<int64_t> track) {
    jobs::TrackStyles out;
    std::string read_from = file;
    std::string folder;
    std::error_code ec;
    if (track) {
        static std::atomic<int64_t> counter{0};
        folder = py::path_join(edit_folder(), std::format("check_{}_{}", ::getpid(), counter.fetch_add(1)));
        fs::create_directories(folder, ec);
        auto extracted = mux::extract_tracks(file, folder, extract_tools(), "validate", std::vector<int64_t>{*track},
                                             tool_log_options(), &cancel_);
        if (!extracted) {
            out.error = first_line(extracted.error().text);
        } else if (extracted->empty()) {
            out.taken_out = false;
        } else {
            read_from = extracted->front().path;
        }
    }
    if (out.taken_out && out.error.empty()) {
        if (auto data = subtitles::read_file(read_from); !data) {
            out.error = data.error().text;
        } else {
            for (const subtitles::Style &style : data->styles) out.defined.push_back(style.name);
            for (const auto &[name, count] : data->style_counts()) out.used.push_back(name);
        }
    }
    if (!folder.empty()) fs::remove_all(folder, ec);
    return out;
}

std::string Engine::index_folder() const {
    return py::path_join(where().temp, "vs_indexes");
}

Status Engine::sub_frame(const SubFrame &work) {
    begin();
    const auto failed = [&](const Error &error) {
        if (cancel_.load()) return finish("sub-frame", Status::Cancelled);
        log_error(error);
        return finish("sub-frame", Status::Failed);
    };
    // the subtitles, as the editor holds them (SubRip as ASS), as a script
    auto data = subtitles::read_file(work.subtitles);
    if (data) data = subtitles::editor_data(std::move(*data), work.subtitles);
    if (!data) return failed(data.error());
    const auto script = subtitles::ass_bytes(*data);
    if (!script) return failed(script.error());

    std::error_code ec;
    fs::create_directories(index_folder(), ec);
    const auto index_file = media::frame_index_path(work.video, index_folder());
    if (!index_file) return failed(index_file.error());
    auto reader = media::FrameReader::open(work.video, *index_file, &cancel_);
    if (!reader) return failed(reader.error());
    const std::vector<int64_t> times = media::frame_times_whole_ms(reader->index());
    const int64_t frames = std::min<int64_t>(reader->frames(), static_cast<int64_t>(times.size()));
    if (frames <= 0)
        return failed({Msg::FrameReadFailed, std::format("{} has no frame to show", py::path_name(work.video))});
    const std::span<const int64_t> shown(times.data(), static_cast<size_t>(frames));
    const int64_t frame = work.frame      ? *work.frame
                          : work.time_ms  ? media::frame_shown_at(shown, *work.time_ms)
                          : work.start_ms ? media::first_frame_from(shown, *work.start_ms)
                                          : 0;
    if (frame >= frames)
        return failed({Msg::FrameReadFailed, std::format("{} has {} frames: there is no frame {}",
                                                         py::path_name(work.video), frames, frame)});

    media::RgbFrame picture;
    if (const auto read = reader->read_rgb(frame, picture); !read) return failed(read.error());
    auto drawer = media::SubtitleDrawer::make(picture.width, picture.height, work.fonts_folder, work.font_files);
    if (!drawer) return failed(drawer.error());
    if (auto set = drawer->set_script(*script); !set) return failed(set.error());
    if (work.play_from)
        for (int64_t played = std::max<int64_t>(*work.play_from, 0); played < frame; ++played)
            drawer->pass(times[static_cast<size_t>(played)]);
    const auto pieces = drawer->draw(times[static_cast<size_t>(frame)], picture);
    if (!pieces) return failed(pieces.error());

    // the planes as rows of red, green, blue, and into a PNG
    const size_t size = static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height);
    std::vector<uint8_t> rows(size * 3);
    for (size_t i = 0; i < size; ++i)
        for (size_t plane = 0; plane < 3; ++plane) rows[i * 3 + plane] = picture.planes[plane * size + i];
    if (auto written = ocr::write_png(work.out, picture.width, picture.height, 3, rows); !written)
        return failed(written.error());
    send(EventSubtitleFrame{work.video, work.subtitles, work.out, *index_file, frame, frames,
                            times[static_cast<size_t>(frame)], picture.width, picture.height, *pieces});
    return finish("sub-frame", Status::Ok);
}

std::vector<std::string> Engine::layout_issues(jobs::LayoutData &layout, const jobs::Job &job) {
    jobs::LayoutCheck check =
        jobs::check_layout(layout, job, [this](const std::string &file, std::optional<int64_t> track) {
            return track_styles(file, track);
        });
    if (check.changed)
        if (auto saved = jobs::save_layout(layouts_folder(), layout); !saved) log_error(saved.error());
    return std::move(check.issues);
}

} // namespace vsg
