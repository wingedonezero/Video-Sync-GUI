// The OCR dictionary editor as a command: the steps asked are done on the
// OCR folder of the settings in effect, and what the editor's tabs show is
// sent. The rules are ocr/dict_edit.h's; nothing is held here.

#include <format>

#include "engine/engine.h"
#include "ocr/dict_edit.h"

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

} // namespace vsg
