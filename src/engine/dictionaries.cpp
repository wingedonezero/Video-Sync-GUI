// The OCR dictionary editor as a command: the steps asked are done on the
// OCR folder of the settings in effect, and what the editor's tabs show is
// sent. The rules are ocr/dict_edit.h's; nothing is held here.

#include <filesystem>
#include <format>

#include "engine/engine.h"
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

Status Engine::romaji(const std::string &action) {
    begin();
    EventRomaji out;
    out.folder = where().ocr;
    if (action != "status" && action != "build") {
        log_msg(Msg::UsageError, LogLevel::Error, "romaji takes nothing or build; not {}", action);
        return finish("romaji", Status::Failed);
    }
    Status status = Status::Ok;
    if (action == "build") {
        out.built = true;
        if (!std::filesystem::exists(ocr::jmdict_path(out.folder))) {
            out.message =
                std::format("{} is not there, and fetching it is not built yet", ocr::jmdict_path(out.folder));
            log_msg(Msg::OcrJmdictMissing, LogLevel::Error, "{}", out.message);
            status = Status::Failed;
        } else {
            const ocr::RomajiBuilt built = ocr::build_romaji_list(
                out.folder, [&](const std::string &doing, int64_t, int64_t) { log_text(LogLevel::Info, "{}", doing); });
            out.ok = built.ok;
            out.message = built.message;
            if (!built.ok) {
                log_msg(Msg::OcrRomajiNotBuilt, LogLevel::Error, "{}", built.message);
                status = Status::Failed;
            }
        }
    }
    out.status = ocr::romaji_status(out.folder);
    send(std::move(out));
    return finish("romaji", status);
}

} // namespace vsg
