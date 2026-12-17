// A job's set-up and its layout as engine commands: which module calls are
// made, in which order (jobs/setup.h, jobs/layout.h, media/track_list.h,
// mux/chapter_source.h). Port of what the Python app's job queue does around
// its set-up window (vsg_qt/job_queue_dialog/logic.py: configure_job_at_row,
// copy_layout, paste_layout, remove_selected_jobs) and of how that window
// finds which sources can give the chapters (ui.py, _build_chapter_source_combo).

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include "base/pytext.h"
#include "engine/engine.h"
#include "jobs/favorite_colors.h"
#include "mux/chapter_source.h"

namespace vsg {

namespace {

std::string name_of(const jobs::Job &job) {
    return job.sources.empty() ? std::string() : py::path_name(job.sources.front().path);
}

} // namespace

std::string Engine::layouts_folder() const {
    return jobs::layouts_folder(where().temp);
}

jobs::TrackInfo Engine::job_tracks(const jobs::Job &job) {
    const media::TrackListTools tools{tool_path("mkvmerge", false), tool_path("ffprobe", true)};
    jobs::TrackInfo tracks;
    for (const jobs::Source &source : job.sources)
        tracks.emplace_back(source.name,
                            media::list_tracks(source.name, source.path, tools, tool_log_options(), &cancel_));
    return tracks;
}

std::vector<jobs::ChapterChoice> Engine::chapter_choices(const jobs::TrackInfo &tracks) {
    const std::string ffprobe = tool_path("ffprobe", true);
    // the file of a source: its first track's (a source with no track was not read)
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string &source : jobs::available_sources(tracks)) {
        std::string file;
        for (const auto &[name, list] : tracks)
            if (name == source && !list.empty()) file = list.front().original_path;
        files.emplace_back(source, std::move(file));
    }
    std::vector<jobs::ChapterChoice> choices;
    for (mux::ChapterChoice &c : mux::chapter_choices(files, [&](const std::string &file) {
             return mux::probe_chapter_video(file, ffprobe, tool_log_options(), &cancel_);
         }))
        choices.push_back({std::move(c.source), c.usable, std::move(c.why_not), c.probed});
    return choices;
}

Result<Engine::QueueEntry> Engine::entry_of(const std::vector<std::string> &paths) {
    Result<jobs::Found> found = jobs::discover_jobs(paths);
    if (!found) return std::unexpected(found.error());
    for (const Error &note : found->left_out) log_line({LogLevel::Warning, note.code, {}, note.text, false});
    jobs::sort_for_queue(found->jobs);
    if (found->jobs.empty()) return fail(Msg::JobFailed, "No valid jobs found.");
    return QueueEntry{found->batch, std::move(found->jobs)};
}

Result<jobs::Job> Engine::job_of(const std::vector<std::string> &paths, int64_t number) {
    auto entry = entry_of(paths);
    if (!entry) return std::unexpected(entry.error());
    const int64_t count = static_cast<int64_t>(entry->jobs.size());
    if (number == 0 && count == 1) return entry->jobs.front();
    if (number == 0)
        return fail(Msg::LayoutJobUnclear,
                    std::format("these sources give {} jobs: say which with --job (1 to {}, as jobs lists them)", count,
                                count));
    if (number < 1 || number > count)
        return fail(Msg::LayoutJobUnclear, std::format("there is no job {}: these sources give {}", number, count));
    return entry->jobs[static_cast<size_t>(number - 1)];
}

Result<jobs::Setup> Engine::open_setup(const jobs::Job &job) {
    jobs::TrackInfo tracks = job_tracks(job);
    std::vector<jobs::ChapterChoice> choices = chapter_choices(tracks);
    if (cancel_.load()) return fail(Msg::JobStopped, "stopped");
    // a layout file that cannot be used is said and the set-up opens empty, as in the Python app
    auto saved = jobs::load_layout(layouts_folder(), jobs::job_id(job));
    if (!saved) log_line({LogLevel::Warning, saved.error().code, {}, saved.error().text, false});
    const jobs::LayoutData *layout = saved && *saved ? &**saved : nullptr;
    return jobs::open_setup(std::move(tracks), layout, std::move(choices));
}

bool Engine::save_setup(const jobs::Job &job, const jobs::Setup &setup) {
    auto layout = jobs::finish(setup, job);
    if (!layout) {
        log_error(layout.error());
        return false;
    }
    const std::string folder = layouts_folder();
    if (auto saved = jobs::save_layout(folder, *layout); !saved) {
        log_error(saved.error());
        return false;
    }
    log_text(LogLevel::Info, "[LayoutManager] Saved layout for job {}", layout->job_id);
    std::vector<std::string> issues = layout_issues(*layout, job);
    send(EventLayout{"saved", job, jobs::layout_file(folder, layout->job_id), std::move(*layout), std::move(issues)});
    return true;
}

void Engine::send_states(const std::vector<jobs::Job> &jobs) {
    EventLayoutStates states;
    const std::string folder = layouts_folder();
    for (const jobs::Job &job : jobs) {
        const std::string id = jobs::job_id(job);
        EventLayoutStates::One one{id, name_of(job), jobs::layout_exists(folder, id), {}};
        // a configured job: does its layout still fit its files (the styles its style edits and signs tracks name)
        if (one.configured) {
            // (a layout that is there but cannot be read is no set-up: the merge passes the job over, and says why)
            if (auto layout = jobs::load_layout(folder, id); !layout)
                one.issues = {std::format("the saved layout cannot be read: {}", layout.error().text)};
            else if (*layout)
                one.issues = layout_issues(**layout, job);
        }
        states.jobs.push_back(std::move(one));
    }
    send(states);
}

Status Engine::setup(const jobs::Job &job) {
    begin();
    auto setup = open_setup(job);
    if (!setup) {
        log_error(setup.error());
        return finish("setup", Status::Failed);
    }
    send(EventSetup{job, jobs::job_id(job), std::move(*setup)});
    return finish("setup", Status::Ok);
}

Status Engine::setup_save(const jobs::Job &job, const jobs::Setup &setup) {
    begin();
    return finish("setup-save", save_setup(job, setup) ? Status::Ok : Status::Failed);
}

Status Engine::setup_sources(const std::vector<std::string> &paths, int64_t number, const std::string &steps_path) {
    begin();
    const auto job = job_of(paths, number);
    if (!job) {
        log_error(job.error());
        return finish("setup", Status::Failed);
    }
    auto setup = open_setup(*job);
    if (!setup) {
        log_error(setup.error());
        return finish("setup", Status::Failed);
    }
    if (steps_path.empty()) {
        send(EventSetup{*job, jobs::job_id(*job), std::move(*setup)});
        return finish("setup", Status::Ok);
    }
    std::ifstream in(steps_path, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (!in) {
        log_msg(Msg::SetupStepUnknown, LogLevel::Error, "the steps file cannot be read: {}", steps_path);
        return finish("setup", Status::Failed);
    }
    // (a step that adds a subtitle file has it looked at here, where the tools are)
    jobs::StepTools tools;
    tools.external = [this](const std::string &file) {
        return jobs::probe_external_subtitle(file, tool_path("ffprobe", true), tool_log_options(), &cancel_);
    };
    // (and a step that pastes style edits has the row's styles read: the track is taken out of its file)
    tools.styles = [this](const std::string &file, std::optional<int64_t> track) { return track_styles(file, track); };
    if (auto done = jobs::apply_steps(*setup, text, tools); !done) {
        log_error(done.error());
        return finish("setup", Status::Failed);
    }
    send(EventSetup{*job, jobs::job_id(*job), *setup});
    return finish("setup", save_setup(*job, *setup) ? Status::Ok : Status::Failed);
}

Status Engine::layout(const jobs::Job &job) {
    begin();
    const std::string folder = layouts_folder(), id = jobs::job_id(job);
    auto saved = jobs::load_layout(folder, id);
    if (!saved) {
        log_error(saved.error());
        return finish("layout", Status::Failed);
    }
    if (!*saved) {
        log_msg(Msg::LayoutNone, LogLevel::Error, "{} has no layout: it is not set up", name_of(job));
        return finish("layout", Status::Failed);
    }
    send(EventLayout{"shown", job, jobs::layout_file(folder, id), std::move(**saved), {}});
    return finish("layout", Status::Ok);
}

Status Engine::layout_sources(const std::vector<std::string> &paths, int64_t number) {
    const auto job = job_of(paths, number);
    if (!job) {
        begin();
        log_error(job.error());
        return finish("layout", Status::Failed);
    }
    return layout(*job);
}

Status Engine::layout_states(const std::vector<jobs::Job> &jobs) {
    begin();
    send_states(jobs);
    return finish("layout-states", Status::Ok);
}

Status Engine::layout_states_sources(const std::vector<std::string> &paths) {
    begin();
    const auto entry = entry_of(paths);
    if (!entry) {
        log_error(entry.error());
        return finish("layout-states", Status::Failed);
    }
    send_states(entry->jobs);
    return finish("layout-states", Status::Ok);
}

Status Engine::layout_remove(const std::vector<jobs::Job> &jobs) {
    begin();
    bool fine = true;
    for (const jobs::Job &job : jobs)
        if (auto gone = jobs::delete_layout(layouts_folder(), jobs::job_id(job)); !gone) {
            log_error(gone.error());
            fine = false;
        }
    send_states(jobs);
    return finish("layout-remove", fine ? Status::Ok : Status::Failed);
}

Status Engine::layout_remove_sources(const std::vector<std::string> &paths) {
    const auto entry = entry_of(paths);
    if (!entry) {
        begin();
        log_error(entry.error());
        return finish("layout-remove", Status::Failed);
    }
    return layout_remove(entry->jobs);
}

Status Engine::layout_clear() {
    begin();
    if (auto gone = jobs::cleanup_layouts(layouts_folder()); !gone) {
        log_error(gone.error());
        return finish("layout-clear", Status::Failed);
    }
    log_text(LogLevel::Info, "[LayoutPersistence] Cleaned up all temporary layout files.");
    return finish("layout-clear", Status::Ok);
}

Status Engine::layout_paste(const jobs::LayoutData &copied, const QueueEntry &entry, const std::vector<size_t> &onto) {
    begin();
    // only between jobs added together from folders: the same sources' folders, file by file
    const bool of_this_batch = std::any_of(entry.jobs.begin(), entry.jobs.end(),
                                           [&](const jobs::Job &job) { return jobs::job_id(job) == copied.job_id; });
    if (!entry.batch || !of_this_batch) {
        log_msg(Msg::LayoutNotInBatch, LogLevel::Error,
                "A layout is pasted only onto jobs of the batch it was copied in (the jobs added together from the "
                "same folders).");
        return finish("layout-paste", Status::Failed);
    }
    std::vector<size_t> targets = onto;
    std::sort(targets.begin(), targets.end());
    targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
    const std::string folder = layouts_folder();
    int64_t pasted = 0;
    for (const size_t index : targets) {
        if (index >= entry.jobs.size()) {
            log_msg(Msg::LayoutJobUnclear, LogLevel::Error, "there is no job {}: the batch has {}", index + 1,
                    entry.jobs.size());
            continue;
        }
        if (cancel_.load()) break;
        const jobs::Job &target = entry.jobs[index];
        auto layout = jobs::paste_layout(copied, target, job_tracks(target));
        if (!layout) {
            log_line({LogLevel::Warning, layout.error().code, {}, layout.error().text, false});
            continue;
        }
        if (auto saved = jobs::save_layout(folder, *layout); !saved) {
            log_error(saved.error());
            continue;
        }
        log_text(LogLevel::Info, "[LayoutManager] Saved layout for job {}", layout->job_id);
        std::vector<std::string> issues = layout_issues(*layout, target);
        send(EventLayout{"pasted", target, jobs::layout_file(folder, layout->job_id), std::move(*layout),
                         std::move(issues)});
        ++pasted;
    }
    if (pasted == 0) {
        log_msg(Msg::LayoutIncompatible, LogLevel::Error,
                "Could not paste layout to any selected jobs due to incompatible track structures.");
        return finish("layout-paste", Status::Failed);
    }
    log_text(LogLevel::Info, "Successfully pasted layout to {} job(s).", pasted);
    return finish("layout-paste", Status::Ok);
}

Status Engine::external_subtitles(const std::vector<std::string> &files) {
    begin();
    EventExternalSubtitles found;
    for (const std::string &file : files) {
        if (cancel_.load()) return finish("external-subtitles", Status::Cancelled);
        auto track = jobs::probe_external_subtitle(file, tool_path("ffprobe", true), tool_log_options(), &cancel_);
        if (track)
            found.tracks.push_back(std::move(*track));
        else
            log_line({LogLevel::Warning, track.error().code, {}, track.error().text, false});
    }
    send(found);
    return finish("external-subtitles", Status::Ok);
}

Status Engine::track_names(const std::string &action, const std::string &first, const std::string &second, bool audio) {
    const char *command = audio ? "audio-names" : "track-names";
    begin();
    // beside the settings file in use (.config/vsg.toml unless another is named), like the logs: a second settings
    // file (a test, another set-up) has its own list
    const std::string file = jobs::track_names_file(std::filesystem::path(where().logs).parent_path().string(), audio);
    auto loaded = jobs::load_track_names(file);
    // a file that cannot be used is said, and the list starts empty (the file stays until a name is saved)
    if (!loaded) log_line({LogLevel::Warning, loaded.error().code, {}, loaded.error().text, false});
    std::vector<std::string> names = loaded ? std::move(*loaded) : std::vector<std::string>();
    bool changed = false;
    if (action == "add") {
        changed = jobs::add_track_name(names, first);
        if (!changed)
            log_msg(Msg::TrackNameRefused, LogLevel::Warning,
                    "the name is not added: it is empty, or the list has it already: {}", first);
    } else if (action == "rename") {
        changed = jobs::rename_track_name(names, first, second);
        if (!changed)
            log_msg(Msg::TrackNameRefused, LogLevel::Warning,
                    "the name is not renamed: {} is not in the list, or the new name is empty or another name of the "
                    "list: {}",
                    first, second);
    } else if (action == "remove") {
        changed = jobs::remove_track_name(names, first);
        if (!changed)
            log_msg(Msg::TrackNameRefused, LogLevel::Warning, "the name is not removed: it is not in the list: {}",
                    first);
    } else if (action != "list" && action != "find") {
        log_msg(Msg::TrackNameRefused, LogLevel::Error, "{} takes add, rename, remove or find; not {}", command,
                action);
        return finish(command, Status::Failed);
    }
    if (changed) {
        if (auto saved = jobs::save_track_names(file, names); !saved) {
            log_error(saved.error());
            return finish(command, Status::Failed);
        }
    }
    names = jobs::sorted_track_names(std::move(names));
    if (action == "find") names = jobs::find_track_names(names, first);
    send(EventTrackNames{file, std::move(names), changed, audio});
    return finish(command, Status::Ok);
}

Status Engine::favorite_colors(const std::string &action, const std::string &first, const std::string &second,
                               const std::string &third) {
    begin();
    // beside the settings file in use, like the saved track names
    const std::string file = jobs::favorite_colors_file(std::filesystem::path(where().logs).parent_path().string());
    auto loaded = jobs::load_favorite_colors(file);
    // a file that cannot be used is said, and the list starts empty (the file stays until a colour is saved)
    if (!loaded) log_line({LogLevel::Warning, loaded.error().code, {}, loaded.error().text, false});
    std::vector<jobs::FavoriteColor> colors = loaded ? std::move(*loaded) : std::vector<jobs::FavoriteColor>();
    const auto refused = [&](const std::string &why) {
        log_msg(Msg::FavoriteColorRefused, LogLevel::Warning, "{}", why);
    };
    // a colour as it is kept, or nothing when it is no colour
    const auto colour = [](const std::string &given) -> std::optional<std::string> {
        const std::string hex = given.starts_with('#') ? given : "#" + given;
        return jobs::is_qt_color(hex) ? std::optional<std::string>(hex) : std::nullopt;
    };
    bool changed = false;
    std::string touched;
    if (action == "add") {
        const auto name = jobs::starred_favorite_name(first);
        const auto hex = colour(second);
        if (!name) {
            refused("the colour is not saved: no name was given");
        } else if (!hex) {
            refused(std::format("the colour is not saved: {} is no colour (#AARRGGBB or #RRGGBB)", second));
        } else {
            touched = jobs::new_favorite_id();
            jobs::add_favorite_color(colors, *name, *hex, touched, jobs::favorite_created_now());
            changed = true;
        }
    } else if (action == "update") {
        const auto found = std::find_if(colors.begin(), colors.end(),
                                        [&](const jobs::FavoriteColor &color) { return color.id == first; });
        const auto hex = third.empty() ? std::nullopt : colour(third);
        if (found == colors.end()) {
            refused(std::format("the colour is not changed: no favourite has the id {}", first));
        } else if (!third.empty() && !hex) {
            refused(std::format("the colour is not changed: {} is no colour (#AARRGGBB or #RRGGBB)", third));
        } else {
            // (the manage window's Save: the name as typed, and the colour it holds, which is the favourite's own
            // when no other was picked)
            const std::string kept = found->hex;
            changed = jobs::update_favorite_color(colors, first, jobs::saved_favorite_name(second), hex ? *hex : kept);
            touched = first;
        }
    } else if (action == "remove") {
        changed = jobs::remove_favorite_color(colors, first);
        if (!changed) refused(std::format("the colour is not removed: no favourite has the id {}", first));
    } else if (action != "list") {
        log_msg(Msg::FavoriteColorRefused, LogLevel::Error, "favorite-colors takes add, update or remove; not {}",
                action);
        return finish("favorite-colors", Status::Failed);
    }
    if (changed) {
        if (auto saved = jobs::save_favorite_colors(file, colors); !saved) {
            log_error(saved.error());
            return finish("favorite-colors", Status::Failed);
        }
    }
    EventFavoriteColors out;
    out.file = file;
    out.changed = changed;
    out.touched = touched;
    for (const jobs::FavoriteColor &color : colors)
        out.colors.push_back(
            {color.id, color.name, color.hex, jobs::favorite_menu_text(color), jobs::favorite_row_text(color)});
    send(std::move(out));
    return finish("favorite-colors", Status::Ok);
}

Status Engine::layout_paste_sources(const std::vector<std::string> &paths, int64_t from,
                                    const std::vector<int64_t> &onto) {
    const auto entry = entry_of(paths);
    const int64_t count = entry ? static_cast<int64_t>(entry->jobs.size()) : 0;
    Error error;
    if (!entry)
        error = entry.error();
    else if (from < 1 || from > count)
        error = {Msg::LayoutJobUnclear,
                 std::format("there is no job {} to copy from: these sources give {}", from, count)};
    std::optional<jobs::LayoutData> copied;
    if (error.code == Msg::None) {
        const jobs::Job &job = entry->jobs[static_cast<size_t>(from - 1)];
        auto saved = jobs::load_layout(layouts_folder(), jobs::job_id(job));
        if (!saved)
            error = saved.error();
        else if (!*saved)
            error = {Msg::LayoutNone, std::format("{} has no layout to copy: it is not set up", name_of(job))};
        else
            copied = std::move(**saved);
    }
    if (error.code != Msg::None) {
        begin();
        log_error(error);
        return finish("layout-paste", Status::Failed);
    }
    std::vector<size_t> targets;
    if (onto.empty()) {
        for (int64_t i = 1; i <= count; ++i)
            if (i != from) targets.push_back(static_cast<size_t>(i - 1));
    } else {
        // a number that is no job's is said by the paste itself
        for (const int64_t n : onto)
            targets.push_back(n >= 1 ? static_cast<size_t>(n - 1) : static_cast<size_t>(count));
    }
    return layout_paste(*copied, *entry, targets);
}

} // namespace vsg
