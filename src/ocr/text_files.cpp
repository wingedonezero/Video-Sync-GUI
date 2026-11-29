#include "ocr/text_files.h"

#include <filesystem>
#include <fstream>
#include <iterator>

namespace vsg::ocr {

namespace {

constexpr size_t kChunk = 8192; // what Python's text files read at a time

// Where bytes stop being UTF-8, as a decoder that is fed them piece by piece
// finds out: the place of the first byte that cannot follow what came before
// it. `cut_short` instead when the bytes are fine but end inside a
// character.
struct Utf8Fault {
    bool any = false;
    bool cut_short = false;
    size_t at = 0;
};

Utf8Fault first_fault(std::string_view bytes) {
    for (size_t i = 0; i < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[i]);
        if (lead < 0x80) {
            i++;
            continue;
        }
        // how many bytes follow, and what the first of them may be (Unicode's table of well-formed UTF-8)
        size_t more = 0;
        unsigned char low = 0x80, high = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            more = 1;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            more = 2;
            if (lead == 0xE0) low = 0xA0;
            if (lead == 0xED) high = 0x9F;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            more = 3;
            if (lead == 0xF0) low = 0x90;
            if (lead == 0xF4) high = 0x8F;
        } else {
            return {true, false, i};
        }
        for (size_t k = 1; k <= more; k++) {
            if (i + k >= bytes.size()) return {true, true, i};
            const auto next = static_cast<unsigned char>(bytes[i + k]);
            if (next < (k == 1 ? low : 0x80) || next > (k == 1 ? high : 0xBF)) return {true, false, i + k};
        }
        i += more + 1;
    }
    return {};
}

// The lines of text that all ended (at "\n", "\r\n" or "\r"); what stands
// after the last line end is given back apart.
std::vector<std::string> ended_lines(std::string_view text, std::string *rest) {
    std::vector<std::string> lines;
    size_t from = 0;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] != '\n' && text[i] != '\r') continue;
        // (a "\r" that is the very last byte may be half of "\r\n": it does not end its line yet)
        if (text[i] == '\r' && i + 1 == text.size()) break;
        lines.emplace_back(text.substr(from, i - from));
        if (text[i] == '\r' && text[i + 1] == '\n') i++;
        from = i + 1;
    }
    if (rest) *rest = std::string(text.substr(from));
    return lines;
}

} // namespace

std::optional<std::string> read_bytes(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) return std::nullopt;
    return bytes;
}

bool file_exists(const std::string &path) {
    std::error_code error;
    return std::filesystem::exists(path, error);
}

std::optional<std::string> read_text(const std::string &path) {
    const std::optional<std::string> bytes = read_bytes(path);
    if (!bytes || first_fault(*bytes).any) return std::nullopt;
    std::string text;
    for (size_t i = 0; i < bytes->size(); i++) {
        if ((*bytes)[i] == '\r') {
            text += '\n';
            if (i + 1 < bytes->size() && (*bytes)[i + 1] == '\n') i++;
        } else {
            text += (*bytes)[i];
        }
    }
    return text;
}

std::vector<std::string> text_lines_of(std::string_view bytes, bool *failed) {
    const Utf8Fault fault = first_fault(bytes);
    if (failed) *failed = fault.any;
    std::string rest;
    if (!fault.any) {
        // a whole file: its last line counts though nothing ends it
        std::vector<std::string> lines = ended_lines(bytes, &rest);
        if (!rest.empty()) {
            if (rest.back() == '\r') rest.pop_back();
            lines.push_back(rest);
        }
        return lines;
    }
    // Only what was decoded before the piece with the bad place, and of that only the lines that had ended.
    // (Bytes cut short at the very end: every piece was decoded, and the fault is met when the file ends.)
    const size_t decoded = fault.cut_short ? fault.at : fault.at / kChunk * kChunk;
    return ended_lines(bytes.substr(0, decoded), nullptr);
}

std::vector<std::string> text_lines(const std::string &path, bool *failed) {
    const std::optional<std::string> bytes = read_bytes(path);
    if (!bytes) {
        if (failed) *failed = true;
        return {};
    }
    return text_lines_of(*bytes, failed);
}

} // namespace vsg::ocr
