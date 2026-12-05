// The models the app uses, as a command: what of each is on the machine,
// every file hashed, and what is missing fetched. Which files a model is
// made of, where they come from and how they are told to be the right ones
// is net/models.h's; the romaji list (which is made, not fetched whole) is
// the fourth row, built as `vsg romaji build` builds it.

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include "engine/engine.h"
#include "net/fetch.h"
#include "net/models.h"
#include "ocr/romaji.h"

namespace vsg {

namespace {

EventModels::Row row_of(const net::ModelStatus &status) {
    EventModels::Row row;
    row.id = status.model.id;
    row.title = status.model.title;
    row.use = status.model.use;
    row.source = status.model.source;
    row.folder = status.folder;
    row.state = status.state;
    row.said = status.said;
    row.size = status.size;
    row.bytes = status.bytes;
    row.to_fetch = status.to_fetch;
    for (const net::FileStatus &file : status.files)
        row.files.push_back({file.file.name, std::string(net::file_state_name(file.state)), file.path, file.file.url,
                             file.file.bytes, file.have});
    return row;
}

// The romaji list as a row: there or not, by what the dictionary editor's Romaji tab says of it.
EventModels::Row romaji_row(const std::string &ocr_folder) {
    const ocr::RomajiStatus status = ocr::romaji_status(ocr_folder);
    EventModels::Row row;
    row.id = "romaji";
    row.title = "Romaji dictionary";
    row.use = "Japanese words in Latin letters, which OCR then does not report as unknown";
    row.source = "www.edrdg.org (JMdict)";
    row.folder = ocr_folder;
    row.state = status.state == "ready" ? "installed" : "missing";
    row.said = status.state == "ready"   ? std::format("Installed ({} words)", status.word_count)
               : status.state == "empty" ? "Empty (needs rebuild)"
                                         : "Not built";
    // (the list's own size when it is there; else what building it fetches)
    std::error_code error;
    const auto size = std::filesystem::file_size(status.list_path, error);
    row.size = status.list_exists && !error ? net::size_text(static_cast<int64_t>(size)) : "about 10 MB to fetch";
    return row;
}

} // namespace

Status Engine::models(const std::string &action, const std::vector<std::string> &ids, const std::string &list_file) {
    begin();
    if (action != "list" && action != "verify" && action != "fetch") {
        log_msg(Msg::UsageError, LogLevel::Error, "models takes nothing, verify or fetch; not {}", action);
        return finish("models", Status::Failed);
    }
    // the list: the app's own, or one given
    net::ModelList list;
    list.models = net::builtin_models();
    if (!list_file.empty()) {
        std::ifstream in(list_file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto read = in ? net::read_model_list(text)
                       : Result<net::ModelList>(
                             fail(Msg::ModelListInvalid, std::format("the model list {} cannot be read", list_file)));
        if (!read) {
            log_error(read.error());
            return finish("models", Status::Failed);
        }
        list = std::move(*read);
    }
    const Folders folders = where();
    const auto folder_of = [&](const net::Model &model) -> const std::string & {
        return model.folder == "ocr_model"      ? folders.ocr_model
               : model.folder == "frame_models" ? folders.frame_models
               : model.folder == "speech_model" ? folders.speech_model
                                                : folders.separation_models;
    };
    for (const std::string &id : ids) {
        const bool known = id == "romaji" || std::any_of(list.models.begin(), list.models.end(),
                                                         [&](const net::Model &m) { return m.id == id; });
        if (!known) {
            std::string all;
            for (const net::Model &model : list.models) all += model.id + ", ";
            log_msg(Msg::ModelUnknown, LogLevel::Error, "there is no model {} (there are: {}romaji)", id, all);
            return finish("models", Status::Failed);
        }
    }
    const auto wanted = [&](const std::string &id) {
        return ids.empty() || std::find(ids.begin(), ids.end(), id) != ids.end();
    };

    EventModels out;
    out.action = action;
    Status status = Status::Ok;
    bool stopped = false;
    for (const net::Model &model : list.models) {
        const std::string &folder = folder_of(model);
        const bool mine = wanted(model.id) && !stopped;
        if (action == "verify" && mine) {
            send(EventProgress{std::format("Checking {}", model.title), 0.0});
            const net::ModelStatus checked = net::model_status(model, folder, &Engine::sha256_of);
            if (checked.state == "damaged") {
                log_msg(Msg::ModelFileWrong, LogLevel::Error, "{}: {} (in {})", model.title, checked.said, folder);
                status = Status::Failed;
            }
            out.rows.push_back(row_of(checked));
            continue;
        }
        net::ModelStatus state = net::model_status(model, folder);
        if (action != "fetch" || !mine || state.state == "installed") {
            out.rows.push_back(row_of(state));
            continue;
        }
        // what is missing of it, file by file
        log_text(LogLevel::Info, "{}: {} to fetch, into {}", model.title, net::size_text(state.to_fetch), folder);
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        for (net::FileStatus &file : state.files) {
            if (file.state == net::FileState::Present || file.state == net::FileState::Verified) continue;
            if (file.file.url.empty()) {
                // a file the app writes itself
                std::ofstream written(file.path, std::ios::binary | std::ios::trunc);
                written << file.file.content;
                written.close();
                if (!written) {
                    log_msg(Msg::FetchFailed, LogLevel::Error, "{} cannot be written", file.path);
                    status = Status::Failed;
                    continue;
                }
            } else {
                // (a file of another size that stands in the way goes first: it is not this file)
                if (file.state == net::FileState::WrongSize) std::filesystem::remove(file.path, error);
                const auto fetched = fetch_to(file.file.url, file.path,
                                              std::format("Downloading {}: {}", model.title, file.file.name), true);
                if (!fetched) {
                    log_error(fetched.error());
                    if (fetched.error().code == Msg::FetchCancelled) {
                        stopped = true;
                        status = Status::Cancelled;
                        break;
                    }
                    status = Status::Failed;
                    continue;
                }
            }
            // the file that arrived must be the one the list names
            const auto size = std::filesystem::file_size(file.path, error);
            const std::string sum = !error && static_cast<int64_t>(size) == file.file.bytes ? sha256_of(file.path) : "";
            if (sum != file.file.sha256) {
                log_msg(Msg::ModelFileWrong, LogLevel::Error, "{} is not the file the list names ({}): it is not kept",
                        file.path,
                        sum.empty() ? std::format("{} bytes, not {}", error ? 0 : size, file.file.bytes)
                                    : "its SHA-256 is another");
                std::filesystem::remove(file.path, error);
                status = Status::Failed;
            } else {
                file.state = net::FileState::Verified;
                file.have = file.file.bytes;
            }
        }
        // (the states as they are now: what was fetched is verified, what failed is told by the folder)
        net::ModelStatus now = net::model_status(model, folder);
        for (size_t i = 0; i < now.files.size(); ++i)
            if (state.files[i].state == net::FileState::Verified && now.files[i].state == net::FileState::Present)
                now.files[i].state = net::FileState::Verified;
        net::sum_up(now);
        if (now.state == "installed") log_text(LogLevel::Info, "{}: installed", model.title);
        out.rows.push_back(row_of(now));
    }
    // the romaji list: made from the JMdict dictionary, which is fetched for it
    if (action == "fetch" && wanted("romaji") && !stopped && ocr::romaji_status(folders.ocr).state != "ready") {
        if (!list_file.empty() && list.jmdict.empty()) {
            // A list of one's own says where everything comes from: one that
            // names no address for the dictionary gets no romaji list (the
            // JMdict project's servers are the app's own list's, not this one's).
            const bool named = std::find(ids.begin(), ids.end(), "romaji") != ids.end();
            log_msg(Msg::OcrJmdictMissing, named ? LogLevel::Error : LogLevel::Warning,
                    "the romaji list is not built: the model list {} names no address for the JMdict dictionary "
                    "(\"jmdict\")",
                    list_file);
            if (named) status = Status::Failed;
        } else {
            EventRomaji built;
            built.folder = folders.ocr;
            const Status ended = romaji_build("build", list.jmdict, built);
            if (ended != Status::Ok) status = ended;
            if (ended == Status::Ok) log_text(LogLevel::Info, "{}", built.message);
        }
    }
    out.rows.push_back(romaji_row(folders.ocr));
    send(std::move(out));
    return finish("models", status);
}

} // namespace vsg
