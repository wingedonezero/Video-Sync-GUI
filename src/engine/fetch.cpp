// A file fetched from a web address, as a command and for the commands
// that need one (the romaji list's dictionary). The fetch itself is
// net/fetch.h's; here its progress is sent on and its result made an event.

#include <chrono>
#include <format>
#include <fstream>
#include <vector>

#include "engine/engine.h"
#include "media/hash.h"
#include "net/fetch.h"

namespace vsg {

Result<net::Fetched> Engine::fetch_to(const std::string &url, const std::string &to, const std::string &task) {
    log_text(LogLevel::Info, "Downloading {} ({})", url, net::fetch_library());
    net::FetchRequest request;
    request.url = url;
    request.to = to;
    request.cancel = &cancel_;
    // progress at most four times a second, and once more at the end
    auto last = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    request.on_progress = [&](int64_t done, int64_t total) {
        const auto now = std::chrono::steady_clock::now();
        if (now - last < std::chrono::milliseconds(250) && done != total) return;
        last = now;
        send(EventProgress{task, total > 0 ? static_cast<double>(done) / static_cast<double>(total) : 0.0});
    };
    send(EventProgress{task, 0.0});
    Result<net::Fetched> fetched = net::fetch_file(request);
    if (fetched) {
        send(EventProgress{task, 1.0});
        log_text(LogLevel::Info, "Downloaded {}: {} bytes", to, fetched->bytes);
    }
    return fetched;
}

Status Engine::fetch(const std::string &url, const std::string &to) {
    begin();
    const Result<net::Fetched> fetched = fetch_to(url, to, "Downloading...");
    if (!fetched) {
        log_error(fetched.error());
        return finish("fetch", fetched.error().code == Msg::FetchCancelled ? Status::Cancelled : Status::Failed);
    }
    EventFetched out;
    out.url = url;
    out.final_url = fetched->final_url;
    out.file = to;
    out.bytes = fetched->bytes;
    // the file's SHA-256, as a published checksum is given
    media::Sha256 sum;
    std::ifstream in(to, std::ios::binary);
    std::vector<char> piece(1 << 20);
    while (in.read(piece.data(), static_cast<std::streamsize>(piece.size())) || in.gcount() > 0)
        sum.update(std::span(reinterpret_cast<const uint8_t *>(piece.data()), static_cast<size_t>(in.gcount())));
    out.sha256 = sum.hex();
    send(std::move(out));
    return finish("fetch", Status::Ok);
}

} // namespace vsg
