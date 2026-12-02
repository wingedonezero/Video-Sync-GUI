#include "ocr/spotting.h"

#include <algorithm>

#include "base/pytext.h"

namespace vsg::ocr {

namespace {

// _generate's last step: raw.replace("</s>", "").strip()
std::string without_end_token(std::string_view answer) {
    std::string out;
    for (size_t i = 0; i < answer.size();) {
        if (answer.compare(i, 4, "</s>") == 0) {
            i += 4;
        } else {
            out += answer[i++];
        }
    }
    return py::strip(out);
}

// <\|LOC_(\d+)\|> at `at`: the number and how many characters the token takes; nothing when it is not one.
std::optional<std::pair<int64_t, size_t>> position_token(std::u32string_view text, size_t at) {
    static constexpr std::u32string_view open = U"<|LOC_";
    if (text.compare(at, open.size(), open) != 0) return std::nullopt;
    size_t i = at + open.size();
    int64_t value = 0;
    const size_t digits_from = i;
    for (; i < text.size(); i++) {
        const int digit = py::decimal_digit(text[i]);
        if (digit < 0) break;
        value = std::min<int64_t>(value * 10 + digit, 1'000'000'000'000);
    }
    if (i == digits_from || text.compare(i, 2, U"|>") != 0) return std::nullopt;
    return std::pair{value, i + 2 - at};
}

// int(a * b / 1000): the division in floating point, the result cut to a whole number.
int64_t thousandths(int64_t a, int64_t b) {
    return static_cast<int64_t>(static_cast<double>(a * b) / 1000.0);
}

} // namespace

std::vector<SpottedLine> parse_spotting(std::string_view answer, int64_t frame_width, int64_t frame_height) {
    std::vector<SpottedLine> lines;
    // text.strip().split("\n")
    const std::string whole = py::strip(without_end_token(answer));
    for (size_t from = 0; from <= whole.size();) {
        const size_t end = std::min(whole.find('\n', from), whole.size());
        const std::string_view part = std::string_view(whole).substr(from, end - from);
        from = end + 1;
        if (py::is_blank(part)) continue;
        const std::u32string characters = py::code_points(part);
        std::vector<int64_t> numbers;
        std::u32string kept;
        for (size_t i = 0; i < characters.size();) {
            if (const auto token = position_token(characters, i)) {
                numbers.push_back(token->first);
                i += token->second;
            } else {
                kept += characters[i++];
            }
        }
        SpottedLine line;
        line.text = py::strip(py::utf8(kept));
        if (line.text.empty()) continue;
        if (numbers.size() >= 8) {
            // four corners (x, y each) to the upright box around the left and right pairs
            const auto &c = numbers;
            line.box =
                Box{thousandths(std::min(c[0], c[6]), frame_width), thousandths(std::min(c[1], c[3]), frame_height),
                    thousandths(std::max(c[2], c[4]), frame_width), thousandths(std::max(c[5], c[7]), frame_height)};
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::string text_only_answer(std::string_view answer) {
    // re.sub(r"<\|[^>]*\|>|</s>", "", raw).strip(), on the answer _generate already cleaned
    const std::string raw = without_end_token(answer);
    std::string out;
    for (size_t i = 0; i < raw.size();) {
        if (raw.compare(i, 2, "<|") == 0) {
            // "<|", anything but ">", then "|>": only the first ">" after it can close it
            const size_t close = raw.find('>', i + 2);
            if (close != std::string::npos && close >= i + 3 && raw[close - 1] == '|') {
                i = close + 1;
                continue;
            }
        }
        if (raw.compare(i, 4, "</s>") == 0) {
            i += 4;
            continue;
        }
        out += raw[i++];
    }
    return py::strip(out);
}

} // namespace vsg::ocr
