// `vsg-unit encoding <cases.json>`: runs src/base/encoding.h on the cases of
// tests/data/encoding.json and prints what each gave, one JSON value per
// line. tests/test_encoding.py compares that with what a web browser's own
// decoder gave (tests/reference/gen_encoding.js).

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "base/encoding.h"
#include "media/hash.h"

namespace {

using nlohmann::json;

// The byte strings of the "random" sweep: the generator of gen_encoding.js.
std::vector<std::string> random_inputs(size_t count) {
    static const uint8_t pool[] = {0x1B, 0x24, 0x28, 0x42, 0x4A, 0x49, 0x40, 0x0E, 0x0F, 0x30, 0x35, 0x39, 0x80, 0x81,
                                   0x8E, 0x8F, 0xA0, 0xA1, 0xDF, 0xFE, 0xFF, 0x7E, 0x7F, 0x5C, 0xD8, 0xDC, 0x00, 0x41};
    uint32_t x = 20261114;
    const auto next = [&] { return x = x * 1664525u + 1013904223u; };
    std::vector<std::string> out;
    for (size_t n = 0; n < count; n++) {
        const size_t length = 1 + ((next() >> 16) % 8);
        std::string bytes;
        for (size_t i = 0; i < length; i++) {
            const uint32_t v = next() >> 16;
            bytes += static_cast<char>((v & 3) == 0 ? pool[(v >> 2) % sizeof pool] : (v >> 2) & 0xFF);
        }
        out.push_back(bytes);
    }
    return out;
}

std::string unhex(const std::string &hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    return out;
}

json run(const json &c) {
    if (c["op"] == "text") {
        // one text: the answer in hex
        static const char digits[] = "0123456789abcdef";
        const auto decoded = vsg::enc::decode(unhex(c["in"]), c["encoding"].get<std::string>());
        std::string out;
        for (unsigned char b : decoded->text) {
            out += digits[b >> 4];
            out += digits[b & 15];
        }
        return out;
    }
    if (c["op"] == "label") return std::string(vsg::enc::name_for_label(c["label"].get<std::string>()));
    const std::string name = c["encoding"], kind = c["kind"];
    vsg::media::Sha256 sum;
    bool first = true;
    const auto one = [&](const std::string &bytes) {
        const auto decoded = vsg::enc::decode(bytes, name);
        const std::string line = (first ? "" : "\n") + (decoded ? decoded->text : std::string("<no such encoding>"));
        first = false;
        sum.update({reinterpret_cast<const uint8_t *>(line.data()), line.size()});
    };
    if (kind == "pairs") {
        for (int a = 0; a < 256; a++) one(std::string(1, static_cast<char>(a)));
        for (int a = 0; a < 256; a++)
            for (int b = 0; b < 256; b++) one(std::string{static_cast<char>(a), static_cast<char>(b)});
    } else if (kind == "random") {
        for (const std::string &bytes : random_inputs(20000)) one(bytes);
    } else if (kind == "random_without_8f") {
        // (EUC-JP: without the texts that hold the lead byte of a three-byte sequence)
        for (const std::string &bytes : random_inputs(20000))
            if (bytes.find('\x8F') == std::string::npos) one(bytes);
    } else if (kind == "random_without_broken_escape") {
        // (ISO-2022-JP: without the texts that hold an escape sequence cut short by a byte that does not end one)
        for (const std::string &bytes : random_inputs(20000)) {
            bool broken = false;
            for (size_t i = 0; i + 2 < bytes.size(); i++) {
                if (bytes[i] != 0x1B) continue;
                const char lead = bytes[i + 1], last = bytes[i + 2];
                if (lead == 0x28 && !(last == 0x42 || last == 0x4A || last == 0x49)) broken = true;
                if (lead == 0x24 && !(last == 0x40 || last == 0x42)) broken = true;
            }
            if (!broken) one(bytes);
        }
    } else if (kind == "three") {
        for (int a = 0xA1; a <= 0xFE; a++)
            for (int b = 0xA1; b <= 0xFE; b++) one(std::string{'\x8F', static_cast<char>(a), static_cast<char>(b)});
    } else if (kind == "escapes") {
        // every pair of bytes after each of the five escapes (but, in katakana and two-byte mode, an escape cut short
        // by the end)
        int mode = 0;
        for (const char *escape : {"\x1B\x28\x42", "\x1B\x28\x4A", "\x1B\x28\x49", "\x1B\x24\x40", "\x1B\x24\x42"}) {
            for (int a = 0; a < 256; a++)
                for (int b = 0; b < 256; b++) {
                    if (mode >= 2 && a == 0x1B && (b == 0x24 || b == 0x28)) continue;
                    one(std::string(escape) + static_cast<char>(a) + static_cast<char>(b));
                }
            mode++;
        }
    } else if (kind == "four") {
        for (int a = 0x81; a <= 0xFE; a++)
            for (int b = 0x30; b <= 0x39; b++)
                for (int d = 0x81; d <= 0xFE; d++)
                    for (int e = 0x30; e <= 0x39; e++)
                        one(std::string{static_cast<char>(a), static_cast<char>(b), static_cast<char>(d),
                                        static_cast<char>(e)});
    }
    return sum.hex();
}

} // namespace

int run_encoding_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["cases"]) std::printf("%s\n", run(c).dump().c_str());
    return 0;
}
