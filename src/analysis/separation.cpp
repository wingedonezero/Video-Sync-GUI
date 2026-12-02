#include "analysis/separation.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include "base/file_map.h"
#include "media/hash.h"

namespace vsg::analysis {

namespace {

// The signatures a Demucs model list names: what follows "models:" either
// on the same line in brackets, or as lines of "- name" under it. Quotes
// are taken off. Nothing else of YAML is understood, and nothing else is
// in these files.
std::vector<std::string> listed_models(const std::string &text, bool &has_key) {
    std::vector<std::string> names;
    has_key = false;
    const auto clean = [](std::string item) {
        const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\'' || c == '"'; };
        while (!item.empty() && blank(item.front())) item.erase(item.begin());
        while (!item.empty() && blank(item.back())) item.pop_back();
        return item;
    };
    size_t at = 0;
    bool under_key = false;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (const size_t comment = line.find('#'); comment != std::string::npos) line.erase(comment);
        if (line.starts_with("models:")) {
            has_key = true;
            under_key = true;
            const size_t open = line.find('['), close = line.rfind(']');
            if (open != std::string::npos && close != std::string::npos && close > open) {
                std::string inside = line.substr(open + 1, close - open - 1);
                size_t from = 0;
                while (from <= inside.size()) {
                    size_t comma = inside.find(',', from);
                    if (comma == std::string::npos) comma = inside.size();
                    if (std::string item = clean(inside.substr(from, comma - from)); !item.empty())
                        names.push_back(item);
                    from = comma + 1;
                }
                under_key = false;
            }
            continue;
        }
        if (!under_key) continue;
        const std::string item = clean(line);
        if (item.empty()) continue;
        if (item.starts_with("-"))
            names.push_back(clean(item.substr(1)));
        else
            under_key = false; // the next key
    }
    return names;
}

} // namespace

// run_separation in the Python app's worker script.
std::vector<SeparationWindow> plan_separation(int64_t samples, int64_t window, int64_t context) {
    if (window <= 0 || samples <= window + context) return {{0, samples, 0, samples}};
    std::vector<SeparationWindow> windows;
    for (int64_t start = 0; start < samples; start += window) {
        const int64_t end = std::min(samples, start + window);
        windows.push_back({start, end, std::max<int64_t>(0, start - context), std::min(samples, end + context)});
    }
    return windows;
}

std::string separation_target(const std::string &mode) {
    // SEPARATION_MODES in the Python app
    return mode == "instrumental" || mode == "vocals" ? mode : std::string();
}

// separate_audio in the Python app. The count of five-minute pieces here is
// not the count of windows the track is separated in (a track of five
// minutes and ten seconds is done in one pass and counts as two here).
SeparationTimeout separation_timeout(int64_t samples, int64_t rate, int64_t timeout_seconds) {
    constexpr int64_t most = 7200;
    SeparationTimeout out;
    const int64_t piece = kSeparationWindowSeconds * rate;
    const int64_t pieces = std::max<int64_t>(1, (samples + piece - 1) / piece);
    if (timeout_seconds <= 0) {
        out.seconds = most;
        out.log.push_back({LogLevel::Info, Msg::None, "[SOURCE SEPARATION] Using maximum timeout of 2 hours"});
    } else {
        out.seconds = std::min(timeout_seconds * pieces, most);
        if (pieces > 1)
            out.log.push_back(
                {LogLevel::Info, Msg::None,
                 std::format("[SOURCE SEPARATION] {} windows; timeout scaled to {}s", pieces, out.seconds)});
    }
    return out;
}

Result<SeparationModel> find_separation_model(const std::string &folder, const std::string &name) {
    namespace fs = std::filesystem;
    std::error_code ignored;
    const fs::path file = fs::path(folder) / name;
    if (name.empty() || !fs::is_regular_file(file, ignored))
        return fail(Msg::SeparationModelMissing, std::format("the separation model {} is not in {}", name, folder));
    if (file.extension() != ".yaml")
        return fail(
            Msg::SeparationModelUnsupported,
            std::format("the separation model {} is of a kind the app cannot run yet (only Demucs model lists, like "
                        "htdemucs.yaml)",
                        name));
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    bool has_key = false;
    const std::vector<std::string> models = listed_models(text, has_key);
    if (!has_key)
        return fail(
            Msg::SeparationModelUnsupported,
            std::format("the separation model {} is of a kind the app cannot run yet (it is not a Demucs model list)",
                        name));
    if (models.empty()) return fail(Msg::SeparationModelInvalid, std::format("{} lists no model", file.string()));
    if (models.size() > 1)
        return fail(
            Msg::SeparationModelUnsupported,
            std::format("{} lists {} models to be used together; the app runs a single one", name, models.size()));

    // "<signature>-<checksum>.th", or "<signature>.th" with no checksum to verify
    const std::string &signature = models[0];
    fs::path weights;
    std::string checksum;
    for (const fs::directory_entry &entry : fs::directory_iterator(folder, ignored)) {
        if (entry.path().extension() != ".th") continue;
        const std::string stem = entry.path().stem().string();
        const size_t dash = stem.find('-');
        if (stem.substr(0, dash) != signature) continue;
        if (!weights.empty())
            return fail(Msg::SeparationModelInvalid,
                        std::format("{} holds more than one weights file for the model {}", folder, signature));
        weights = entry.path();
        checksum = dash == std::string::npos ? std::string() : stem.substr(dash + 1);
    }
    if (weights.empty())
        return fail(Msg::SeparationModelMissing,
                    std::format("the weights of the separation model {} ({}-<checksum>.th) are not in {}", name,
                                signature, folder));
    if (!checksum.empty()) {
        auto mapped = MappedFile::open(weights.string());
        if (!mapped) return std::unexpected(mapped.error());
        media::Sha256 sum;
        sum.update(mapped->bytes());
        const std::string actual = sum.hex();
        if (!actual.starts_with(checksum))
            return fail(Msg::SeparationModelInvalid,
                        std::format("{} is damaged: its name says its SHA-256 starts with {}, and it starts with {}",
                                    weights.string(), checksum, actual.substr(0, checksum.size())));
    }
    return SeparationModel{weights.string()};
}

} // namespace vsg::analysis
