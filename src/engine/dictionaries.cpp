// The OCR dictionary editor as a command: the steps asked are done on the
// OCR folder of the settings in effect, and what the editor's tabs show is
// sent. The rules are ocr/dict_edit.h's; nothing is held here.

#include <filesystem>
#include <format>

#include "engine/engine.h"
#include "net/fetch.h"
#include "ocr/dict_edit.h"
#include "ocr/romaji.h"

namespace vsg {

Status Engine::ocr_dictionaries(const std::string &request_text) {
    begin();
    EventOcrDictionaries out;
    out.folder = where().ocr;
    ocr::DictRequest request;
    if (!request_text.empty()) {
        auto parsed = ocr::dict_request(request_text);
        if (!parsed) {
            log_error(parsed.error());
            return finish("ocr-dict", Status::Failed);
        }
        request = std::move(*parsed);
    }
    // (a step is done in the window, and the window is opened first)
    ocr::open_dict_folder(out.folder);
    Status status = Status::Ok;
    for (size_t i = 0; i < request.steps.size(); ++i) {
        auto said = ocr::apply_dict_step(out.folder, request.steps[i]);
        if (!said) {
            // (the steps before it stay done; what the folder holds now is still shown)
            log_error(Error{said.error().code, std::format("step {}: {}", i + 1, said.error().text)});
            status = Status::Failed;
            break;
        }
        out.answers.push_back(std::move(*said));
    }
    out.show = request.show;
    out.view = ocr::dict_view(out.folder, request.show);
    send(std::move(out));
    return finish("ocr-dict", status);
}

Status Engine::romaji_build(const std::string &action, const std::vector<std::string> &addresses, EventRomaji &out) {
    Status status = Status::Ok;
    {
        out.built = true;
        const std::string cache = ocr::jmdict_path(out.folder);
        // The Python window's "Rebuild" deletes the list and the JMdict file
        // and then fetches; here the new file is fetched first, so a fetch
        // that fails leaves both as they were.
        // And a file that was there is kept beside its place until the new
        // one has made a list: a fetch that brings something unreadable
        // leaves the folder as it was too.
        const std::string kept = cache + ".before";
        std::error_code error;
        const bool had_cache = std::filesystem::exists(cache);
        bool fetched = false;
        const auto put_back = [&] {
            if (fetched) std::filesystem::remove(cache, error);
            if (had_cache && std::filesystem::exists(kept)) std::filesystem::rename(kept, cache, error);
        };
        if (action == "rebuild" || !had_cache) {
            std::filesystem::create_directories(out.folder, error);
            if (had_cache) std::filesystem::rename(cache, kept, error);
            for (const std::string &address : addresses.empty() ? ocr::jmdict_addresses() : addresses) {
                const auto got = fetch_to(address, cache, "Downloading JMdict...");
                if (got) {
                    fetched = true;
                    break;
                }
                if (got.error().code == Msg::FetchCancelled) {
                    put_back();
                    log_error(got.error());
                    out.message = "Stopped";
                    return Status::Cancelled;
                }
                // (the next address is tried)
                log_line({LogLevel::Warning, got.error().code, {}, got.error().text, false});
            }
            if (!fetched) {
                put_back();
                out.message = "Failed to download JMdict";
                log_msg(Msg::OcrJmdictMissing, LogLevel::Error, "{}", out.message);
                status = Status::Failed;
            }
        }
        if (status == Status::Ok) {
            const ocr::RomajiBuilt built = ocr::build_romaji_list(
                out.folder, [&](const std::string &doing, int64_t, int64_t) { log_text(LogLevel::Info, "{}", doing); });
            out.ok = built.ok;
            out.message = built.message;
            if (!built.ok) {
                put_back();
                log_msg(Msg::OcrRomajiNotBuilt, LogLevel::Error, "{}", built.message);
                status = Status::Failed;
            } else {
                std::filesystem::remove(kept, error);
            }
        }
    }
    return status;
}

Status Engine::romaji(const std::string &action, const std::vector<std::string> &addresses) {
    begin();
    EventRomaji out;
    out.folder = where().ocr;
    if (action != "status" && action != "build" && action != "rebuild") {
        log_msg(Msg::UsageError, LogLevel::Error, "romaji takes nothing, build or rebuild; not {}", action);
        return finish("romaji", Status::Failed);
    }
    Status status = Status::Ok;
    if (action != "status") status = romaji_build(action, addresses, out);
    out.status = ocr::romaji_status(out.folder);
    send(std::move(out));
    return finish("romaji", status);
}

} // namespace vsg
