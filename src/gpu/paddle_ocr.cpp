#include "gpu/paddle_ocr.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/input.h"

namespace vsg::gpu {

namespace {

using nlohmann::json;
using torch::Tensor;

double seconds_since(std::chrono::steady_clock::time_point began) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

// ---- model.safetensors ----
//
// The file: 8 bytes giving the length of a JSON header, the header (every
// tensor's name, type, shape and where its numbers are), then the numbers.
// This model's are all bfloat16. They are turned into float16 on the CPU and
// then moved, as the Python backend loads them (bfloat16 hangs the copy to
// an AMD card for this model; every value converts exactly).
class Weights {
  public:
    Weights(const std::string &path, const torch::Device &device) {
        const Input file(path);
        const auto *base = static_cast<const char *>(file.data());
        uint64_t header_bytes = 0;
        if (file.size() < 8) throw std::runtime_error(path + " is not a safetensors file");
        std::memcpy(&header_bytes, base, 8);
        if (header_bytes > file.size() - 8) throw std::runtime_error(path + " is not a safetensors file");
        const json header = json::parse(std::string_view(base + 8, static_cast<size_t>(header_bytes)));
        const char *numbers = base + 8 + header_bytes;
        const uint64_t numbers_bytes = file.size() - 8 - header_bytes;
        for (const auto &[name, info] : header.items()) {
            if (name == "__metadata__") continue;
            const std::string type = info.at("dtype").get<std::string>();
            if (type != "BF16")
                throw std::runtime_error(path + ": " + name + " is saved as " + type +
                                         ", not as the 16-bit floats of this model");
            const std::vector<int64_t> shape = info.at("shape").get<std::vector<int64_t>>();
            const uint64_t begin = info.at("data_offsets").at(0).get<uint64_t>();
            const uint64_t end = info.at("data_offsets").at(1).get<uint64_t>();
            uint64_t count = 1;
            for (const int64_t side : shape) count *= static_cast<uint64_t>(side);
            if (end < begin || end > numbers_bytes || end - begin != count * 2)
                throw std::runtime_error(path + ": " + name + " does not lie inside the file");
            // (from_blob wants a pointer it may write through; the numbers are only read, and the cast copies them)
            const Tensor saved = torch::from_blob(const_cast<char *>(numbers + begin), shape, torch::kBFloat16);
            tensors_.emplace(name, saved.to(torch::kFloat16).to(device));
        }
    }

    const Tensor &operator[](const std::string &name) const {
        const auto found = tensors_.find(name);
        if (found == tensors_.end()) throw std::runtime_error("the model file has no " + name);
        return found->second;
    }

  private:
    std::unordered_map<std::string, Tensor> tensors_;
};

// ---- tokenizer.json ----
//
// The model's words: a table of text pieces by number, and the rule that
// builds a text out of them (byte-pair encoding: start from single
// characters, then join the pair the merge list names first, again and
// again). The file's own set-up is followed:
//   normalizer   every space becomes the mark U+2581
//   model        BPE; a character the table lacks goes in as its bytes ("<0xE2>")
//   decoder      the mark back to a space; runs of byte pieces read as UTF-8
//                (a run that is no UTF-8 gives one U+FFFD per byte); all
//                joined with nothing between
// The pieces named in the file's "added_tokens" (the picture's place, the
// position tokens, the end token) are never built from characters: the
// prompt puts them in by number.
class Tokenizer {
  public:
    explicit Tokenizer(const std::string &path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::runtime_error("cannot read " + path);
        const json file = json::parse(in);
        const json &model = file.at("model");
        if (model.value("type", std::string()) != "BPE")
            throw std::runtime_error(path + " is not a byte-pair tokenizer");
        for (const auto &[piece, id] : model.at("vocab").items()) name(id.get<int64_t>(), piece);
        for (const json &added : file.at("added_tokens"))
            name(added.at("id").get<int64_t>(), added.at("content").get<std::string>());
        int32_t rank = 0;
        for (const json &merge : model.at("merges")) {
            std::string left, right;
            if (merge.is_array()) {
                left = merge.at(0).get<std::string>();
                right = merge.at(1).get<std::string>();
            } else {
                const std::string both = merge.get<std::string>();
                const size_t space = both.find(' ');
                left = both.substr(0, space);
                right = space == std::string::npos ? std::string() : both.substr(space + 1);
            }
            const auto l = ids_.find(left), r = ids_.find(right), joined = ids_.find(left + right);
            if (l != ids_.end() && r != ids_.end() && joined != ids_.end())
                merges_.emplace(pair_key(l->second, r->second), Merge{rank, joined->second});
            rank++;
        }
    }

    int64_t id_of(const std::string &piece) const {
        const auto found = ids_.find(piece);
        if (found == ids_.end()) throw std::runtime_error("the tokenizer file has no " + piece);
        return found->second;
    }

    // A text with none of the added tokens in it, as token numbers.
    std::vector<int64_t> encode(std::string_view text) const {
        std::string marked;
        for (const char c : text) {
            if (c == ' ')
                marked += "\xE2\x96\x81";
            else
                marked += c;
        }
        std::vector<int64_t> word;
        for (size_t i = 0; i < marked.size();) {
            const auto lead = static_cast<uint8_t>(marked[i]);
            const size_t length = std::min<size_t>(lead < 0x80   ? 1
                                                   : lead < 0xE0 ? 2
                                                   : lead < 0xF0 ? 3
                                                                 : 4,
                                                   marked.size() - i);
            const std::string character = marked.substr(i, length);
            if (const auto found = ids_.find(character); found != ids_.end()) {
                word.push_back(found->second);
            } else {
                for (const char byte : character) {
                    char piece[8];
                    std::snprintf(piece, sizeof piece, "<0x%02X>", static_cast<unsigned>(static_cast<uint8_t>(byte)));
                    word.push_back(id_of(piece));
                }
            }
            i += length;
        }
        for (;;) {
            // the pair the merge list names first, leftmost
            const Merge *best = nullptr;
            int64_t left = 0, right = 0;
            for (size_t i = 0; i + 1 < word.size(); i++)
                if (const auto found = merges_.find(pair_key(word[i], word[i + 1]));
                    found != merges_.end() && (!best || found->second.rank < best->rank)) {
                    best = &found->second;
                    left = word[i];
                    right = word[i + 1];
                }
            if (!best) break;
            std::vector<int64_t> joined;
            for (size_t i = 0; i < word.size(); i++) {
                if (i + 1 < word.size() && word[i] == left && word[i + 1] == right) {
                    joined.push_back(best->joined);
                    i++;
                } else {
                    joined.push_back(word[i]);
                }
            }
            word = std::move(joined);
        }
        return word;
    }

    // Token numbers as text; nothing is left out (the end token and the
    // position tokens come out as they are written in the file). A number
    // the file gives no piece for is passed over.
    std::string decode(std::span<const int64_t> ids) const {
        std::string out;
        std::vector<uint8_t> bytes;
        const auto flush = [&] {
            if (bytes.empty()) return;
            if (valid_utf8(bytes)) {
                out.append(bytes.begin(), bytes.end());
            } else {
                for (size_t i = 0; i < bytes.size(); i++) out += "\xEF\xBF\xBD";
            }
            bytes.clear();
        };
        for (const int64_t id : ids) {
            if (id < 0 || static_cast<size_t>(id) >= pieces_.size() || !named_[static_cast<size_t>(id)]) continue;
            const std::string &piece = pieces_[static_cast<size_t>(id)];
            if (piece.size() == 6 && piece.compare(0, 3, "<0x") == 0 && piece[5] == '>' && hex(piece[3]) >= 0 &&
                hex(piece[4]) >= 0) {
                bytes.push_back(static_cast<uint8_t>(hex(piece[3]) * 16 + hex(piece[4])));
                continue;
            }
            flush();
            for (size_t i = 0; i < piece.size();) {
                if (piece.compare(i, 3, "\xE2\x96\x81") == 0) {
                    out += ' ';
                    i += 3;
                } else {
                    out += piece[i++];
                }
            }
        }
        flush();
        return out;
    }

  private:
    struct Merge {
        int32_t rank;
        int64_t joined;
    };

    static uint64_t pair_key(int64_t left, int64_t right) {
        return static_cast<uint64_t>(left) << 32 | static_cast<uint64_t>(right);
    }

    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    // UTF-8 as Rust's String::from_utf8 takes it: no overlong forms, no surrogates, nothing above U+10FFFF.
    static bool valid_utf8(std::span<const uint8_t> b) {
        for (size_t i = 0; i < b.size();) {
            const uint8_t lead = b[i];
            if (lead < 0x80) {
                i++;
                continue;
            }
            size_t more = 0;
            uint32_t value = 0, least = 0;
            if ((lead & 0xE0) == 0xC0) {
                more = 1, value = lead & 0x1F, least = 0x80;
            } else if ((lead & 0xF0) == 0xE0) {
                more = 2, value = lead & 0x0F, least = 0x800;
            } else if ((lead & 0xF8) == 0xF0) {
                more = 3, value = lead & 0x07, least = 0x10000;
            } else {
                return false;
            }
            if (i + more >= b.size()) return false;
            for (size_t k = 1; k <= more; k++) {
                if ((b[i + k] & 0xC0) != 0x80) return false;
                value = value << 6 | (b[i + k] & 0x3F);
            }
            if (value < least || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return false;
            i += more + 1;
        }
        return true;
    }

    void name(int64_t id, const std::string &piece) {
        if (id < 0 || id > 10'000'000) throw std::runtime_error("the tokenizer file names a token number out of range");
        if (static_cast<size_t>(id) >= pieces_.size()) {
            pieces_.resize(static_cast<size_t>(id) + 1);
            named_.resize(static_cast<size_t>(id) + 1, false);
        }
        pieces_[static_cast<size_t>(id)] = piece;
        named_[static_cast<size_t>(id)] = true;
        ids_[piece] = id;
    }

    std::vector<std::string> pieces_;
    std::vector<bool> named_;
    std::unordered_map<std::string, int64_t> ids_;
    std::unordered_map<uint64_t, Merge> merges_;
};

// ---- the picture's way in (PaddleOCRVLImageProcessor, the torchvision kind) ----

constexpr int64_t kPatch = 14;
constexpr int64_t kMerge = 2;
constexpr int64_t kMinPixels = 112'896;        // 384 * 294, the model's own lower limit
constexpr int64_t kMaxPixels = 1280 * 28 * 28; // 1,003,520: the limit the backend sets for a frame fed as it is

// Python's round(): a half goes to the even neighbour (what nearbyint does in the default rounding mode).
int64_t round_half_even(double x) {
    return static_cast<int64_t>(std::nearbyint(x));
}

struct Size {
    int64_t height;
    int64_t width;
};

// smart_resize: both sides to multiples of `factor`, the area between the two limits.
Size smart_resize(int64_t height, int64_t width, int64_t factor, int64_t min_pixels, int64_t max_pixels) {
    if (height < factor) {
        width = round_half_even(static_cast<double>(width * factor) / static_cast<double>(height));
        height = factor;
    }
    if (width < factor) {
        height = round_half_even(static_cast<double>(height * factor) / static_cast<double>(width));
        width = factor;
    }
    const auto longer = static_cast<double>(std::max(height, width)),
               shorter = static_cast<double>(std::min(height, width));
    if (longer / shorter > 200)
        throw std::runtime_error("absolute aspect ratio must be smaller than 200, got " +
                                 std::to_string(longer / shorter));
    int64_t h_bar = round_half_even(static_cast<double>(height) / static_cast<double>(factor)) * factor;
    int64_t w_bar = round_half_even(static_cast<double>(width) / static_cast<double>(factor)) * factor;
    const auto h = static_cast<double>(height), w = static_cast<double>(width), f = static_cast<double>(factor);
    if (h_bar * w_bar > max_pixels) {
        const double beta = std::sqrt((h * w) / static_cast<double>(max_pixels));
        h_bar = std::max(factor, static_cast<int64_t>(std::floor(h / beta / f)) * factor);
        w_bar = std::max(factor, static_cast<int64_t>(std::floor(w / beta / f)) * factor);
    } else if (h_bar * w_bar < min_pixels) {
        const double beta = std::sqrt(static_cast<double>(min_pixels) / (h * w));
        h_bar = static_cast<int64_t>(std::ceil(h * beta / f)) * factor;
        w_bar = static_cast<int64_t>(std::ceil(w * beta / f)) * factor;
    }
    return {h_bar, w_bar};
}

// rgba_to_rgb_on_black: each colour value times (alpha / 255), in 32-bit floats, cut to a whole number.
std::vector<uint8_t> on_black(const uint8_t *rgba, int64_t width, int64_t height) {
    std::vector<uint8_t> rgb(static_cast<size_t>(width * height * 3));
    for (size_t pixel = 0, count = static_cast<size_t>(width * height); pixel < count; pixel++) {
        const float alpha = static_cast<float>(rgba[pixel * 4 + 3]) / 255.0F;
        for (size_t c = 0; c < 3; c++)
            rgb[pixel * 3 + c] = static_cast<uint8_t>(static_cast<float>(rgba[pixel * 4 + c]) * alpha);
    }
    return rgb;
}

struct Prepared {
    Tensor resized; // 8-bit [1, 3, H, W]
    Tensor pixels;  // 32-bit floats [patches, 3, 14, 14]
    int64_t grid_h = 0;
    int64_t grid_w = 0;
};

Prepared prepare(std::vector<uint8_t> &rgb, int64_t width, int64_t height) {
    // the picture as torchvision hands it on: its rows of R, G, B seen as [3, H, W], a batch axis in front
    const Tensor image =
        torch::from_blob(rgb.data(), {height, width, 3}, torch::kUInt8).permute({2, 0, 1}).unsqueeze(0);
    const Size size = smart_resize(height, width, kPatch * kMerge, kMinPixels, kMaxPixels);
    Tensor resized = image;
    if (size.height != height || size.width != width) {
        // (torchvision gives a single picture in this memory order a batch stride that marks it as
        // "channels last", and torch's resize then keeps that order: the 8-bit resize it runs depends on it)
        std::vector<int64_t> strides(image.strides().begin(), image.strides().end());
        strides[0] = image.numel();
        const Tensor restrided = image.as_strided({1, 3, height, width}, strides);
        resized = torch::_upsample_bicubic2d_aa(restrided, {size.height, size.width}, /*align_corners=*/false);
    }
    // 0..255 to -1..1 in one step, as the processor fuses it: (x - 0.5 / s) / (0.5 / s) with s = 1/255 as the file
    // writes it
    const double rescale = 0.00392156862745098;
    const Tensor mean = torch::tensor(std::vector<float>{0.5F, 0.5F, 0.5F}) * (1.0 / rescale);
    const Tensor spread = torch::tensor(std::vector<float>{0.5F, 0.5F, 0.5F}) * (1.0 / rescale);
    const Tensor normal = resized.to(torch::kFloat32).sub(mean.view({-1, 1, 1})).div_(spread.view({-1, 1, 1}));
    const int64_t grid_h = size.height / kPatch, grid_w = size.width / kPatch;
    const Tensor patches = normal.reshape({1, 3, grid_h, kPatch, grid_w, kPatch}).permute({0, 2, 4, 1, 3, 5});
    const Tensor flat =
        patches.unsqueeze(4).expand({-1, -1, -1, -1, 1, -1, -1}).reshape({1, grid_h * grid_w, 3, kPatch, kPatch});
    return {resized, flat[0], grid_h, grid_w};
}

// ---- the network (PaddleOCRVLForConditionalGeneration) ----

Tensor rotate_half(const Tensor &x) {
    const int64_t half = x.size(-1) / 2;
    return torch::cat({-x.narrow(-1, half, half), x.narrow(-1, 0, half)}, -1);
}

// eager_attention_forward: scores from a matrix product, softmax worked in
// 32-bit floats and cut back to the model's 16, a second matrix product.
// `mask`, when given, is added to the scores (0 where a token may look, the
// lowest 16-bit float where it may not).
//
// The scores are made 32-bit first and the softmax taken of that. Asking
// torch for "the softmax of these 16-bit numbers as 32-bit ones" in one call
// is the same thing from torch 2.14 on, but torch 2.12 has a path of its own
// for it that gives other last digits on long rows (the vision encoder's
// 1,768); the reference script takes the softmax this way too.
Tensor attend(const Tensor &query, const Tensor &key, const Tensor &value, double scaling, const Tensor &mask) {
    Tensor scores = torch::matmul(query, key.transpose(2, 3)) * scaling;
    if (mask.defined()) scores = scores + mask;
    const Tensor weights = torch::softmax(scores.to(torch::kFloat32), -1).to(query.scalar_type());
    return torch::matmul(weights, value);
}

// repeat_kv: each key (or value) head stands for `times` query heads.
Tensor repeat_heads(const Tensor &x, int64_t times) {
    if (times == 1) return x;
    return x.unsqueeze(2)
        .expand({x.size(0), x.size(1), times, x.size(2), x.size(3)})
        .reshape({x.size(0), x.size(1) * times, x.size(2), x.size(3)});
}

// What a picture is at the stages the reference script records.
struct Stages {
    Tensor projector;
    Tensor logits0;
    // with `every` set: each layer's value by name as well ("vis_layer03", "txt_layer11", ...)
    bool every = false;
    std::vector<std::pair<std::string, Tensor>> taps;

    void tap(const char *name, int layer, const Tensor &value) {
        char full[32];
        std::snprintf(full, sizeof full, layer < 0 ? "%s" : "%s%02d", name, layer);
        taps.emplace_back(full, value);
    }
};

class PaddleOcrVl {
  public:
    PaddleOcrVl(const Weights &weights, const torch::Device &device) : w_(weights), device_(device) {
        // (made on the CPU and moved, as the Python modules make their tables)
        vision_inv_freq_ =
            torch::pow(torch::Scalar(10000.0), torch::arange(0, 36, 2, torch::kFloat32) / 36).reciprocal().to(device_);
        text_inv_freq_ = torch::pow(torch::Scalar(500000.0), torch::arange(0, 128, 2, torch::kFloat32) / 128)
                             .reciprocal()
                             .to(device_);
    }

    // pixels: [patches, 3, 14, 14] on the device. Returns the answer's token
    // numbers, the end token included when the model wrote it.
    std::vector<int64_t> generate(const Tensor &pixels, int64_t grid_h, int64_t grid_w,
                                  const std::vector<int64_t> &prompt, int64_t image_token, int64_t end_token,
                                  int64_t max_new_tokens, Stages *stages) const {
        Stages *const taps = stages && stages->every ? stages : nullptr;
        const Tensor image = image_features(pixels, grid_h, grid_w, taps);
        if (stages) stages->projector = image;

        const auto length = static_cast<int64_t>(prompt.size());
        const Tensor ids = torch::tensor(prompt, torch::kInt64).to(device_).unsqueeze(0);
        Tensor embeds = torch::embedding(w_["model.embed_tokens.weight"], ids);
        embeds = embeds.masked_scatter((ids == image_token).unsqueeze(-1), image.to(embeds.scalar_type()));

        // Positions on three axes: a text token counts up on all three; the
        // picture's tokens share one position in time and take their row and
        // column; the text after it goes on past the picture's longer side.
        std::vector<int64_t> pt, ph, pw;
        int64_t current = 0;
        const int64_t rows = grid_h / kMerge, columns = grid_w / kMerge;
        for (int64_t i = 0; i < length;) {
            if (prompt[static_cast<size_t>(i)] != image_token) {
                pt.push_back(current), ph.push_back(current), pw.push_back(current);
                current++, i++;
                continue;
            }
            for (int64_t r = 0; r < rows; r++)
                for (int64_t c = 0; c < columns; c++)
                    pt.push_back(current), ph.push_back(current + r), pw.push_back(current + c);
            current += std::max(grid_h, grid_w) / kMerge;
            i += rows * columns;
        }
        if (static_cast<int64_t>(pt.size()) != length)
            throw std::runtime_error("the prompt's picture tokens are not the picture's grid");
        int64_t next = 0;
        for (size_t i = 0; i < pt.size(); i++) next = std::max({next, pt[i] + 1, ph[i] + 1, pw[i] + 1});
        std::vector<int64_t> all(pt);
        all.insert(all.end(), ph.begin(), ph.end());
        all.insert(all.end(), pw.begin(), pw.end());
        const Tensor positions = torch::tensor(all, torch::kInt64).view({3, 1, length}).to(device_);

        std::vector<std::pair<Tensor, Tensor>> cache(kTextLayers);
        std::vector<int64_t> answer;
        Tensor hidden = decoder(embeds, positions, cache, taps);
        for (int64_t step = 0; step < max_new_tokens; step++) {
            // only the last position's scores are worked out
            const Tensor logits = torch::linear(hidden.narrow(1, hidden.size(1) - 1, 1), w_["lm_head.weight"]);
            if (step == 0 && stages) stages->logits0 = logits;
            const int64_t token = logits.select(1, 0).to(torch::kFloat32).argmax(-1).item<int64_t>();
            answer.push_back(token);
            if (token == end_token) break;
            const Tensor one = torch::full({1, 1}, token, torch::TensorOptions().dtype(torch::kInt64).device(device_));
            const Tensor position =
                torch::full({3, 1, 1}, next++, torch::TensorOptions().dtype(torch::kInt64).device(device_));
            hidden = decoder(torch::embedding(w_["model.embed_tokens.weight"], one), position, cache, nullptr);
        }
        return answer;
    }

  private:
    static constexpr int kVisionLayers = 27;
    static constexpr int kTextLayers = 18;
    static constexpr int64_t kVisionWidth = 1152;
    static constexpr int64_t kVisionHeads = 16;
    static constexpr int64_t kVisionHeadWidth = 72;
    static constexpr int64_t kTextHeadWidth = 128;
    static constexpr int64_t kTextHeads = 16;

    const Weights &w_;
    torch::Device device_;
    Tensor vision_inv_freq_;
    Tensor text_inv_freq_;

    // The vision encoder and the projector: one vector per 2 x 2 block of patches.
    Tensor image_features(const Tensor &pixels, int64_t grid_h, int64_t grid_w, Stages *record) const {
        const std::string v = "visual.vision_model.";
        const int64_t n = pixels.size(0);

        const Tensor patches = torch::conv2d(pixels.to(torch::kFloat16), w_[v + "embeddings.patch_embedding.weight"],
                                             w_[v + "embeddings.patch_embedding.bias"], {kPatch, kPatch}, "valid");
        Tensor embeds = patches.flatten(-2).squeeze(-1).reshape({n, -1});

        // The learned table of positions (27 x 27) read at this grid's places:
        // between its four nearest entries, the corners of table and grid aligned.
        const int64_t side = 27;
        const Tensor within = torch::arange(n, torch::TensorOptions().dtype(torch::kInt64).device(device_));
        const Tensor heights = torch::full({n}, grid_h, within.options()),
                     widths = torch::full({n}, grid_w, within.options());
        const Tensor row = within.floor_divide(widths), column = within.remainder(widths);
        const auto axis = [&](const Tensor &index, const Tensor &size) {
            const Tensor at = index.to(torch::kFloat32) * (side - 1) / torch::clamp(size - 1, 1);
            const Tensor below = torch::floor(at);
            const Tensor offsets = torch::arange(0, 2, torch::TensorOptions().dtype(torch::kInt64).device(device_));
            const Tensor taps = (below.to(torch::kInt64).unsqueeze(1) + offsets).clamp(0, side - 1);
            const Tensor weights = (1 - (at.unsqueeze(1) - below.unsqueeze(1) - offsets).abs()).clamp_min(0);
            return std::make_pair(taps, weights);
        };
        const auto [h_taps, h_weights] = axis(row, heights);
        const auto [w_taps, w_weights] = axis(column, widths);
        const Tensor indices = (h_taps.unsqueeze(2) * side + w_taps.unsqueeze(1)).reshape({-1, 4});
        const Tensor weights = (h_weights.unsqueeze(2) * w_weights.unsqueeze(1)).reshape({-1, 4});
        const Tensor position =
            (torch::embedding(w_[v + "embeddings.position_embedding.weight"], indices) * weights.unsqueeze(2)).sum(1);
        embeds = embeds + position.to(embeds.scalar_type());
        if (record) record->tap("vis_embed", -1, embeds);

        // Each patch's row and column as rotation angles for the attention.
        const Tensor freqs = torch::stack({row, column}, -1).unsqueeze(-1).to(torch::kFloat32) * vision_inv_freq_;
        const auto both_axes = [](const Tensor &f) {
            const Tensor hw = torch::cat({f.select(1, 0), f.select(1, 1)}, -1);
            return torch::cat({hw, hw}, -1);
        };
        const Tensor cos = both_axes(freqs.cos() * 1.0).unsqueeze(-2), sin = both_axes(freqs.sin() * 1.0).unsqueeze(-2);

        const double scaling = std::pow(static_cast<double>(kVisionHeadWidth), -0.5);
        Tensor h = embeds;
        for (int layer = 0; layer < kVisionLayers; layer++) {
            const std::string p = v + "encoder.layers." + std::to_string(layer) + ".";
            Tensor residual = h;
            h = torch::layer_norm(h, {kVisionWidth}, w_[p + "layer_norm1.weight"], w_[p + "layer_norm1.bias"], 1e-6);
            Tensor q = torch::linear(h, w_[p + "self_attn.q_proj.weight"], w_[p + "self_attn.q_proj.bias"])
                           .view({n, kVisionHeads, kVisionHeadWidth});
            Tensor k = torch::linear(h, w_[p + "self_attn.k_proj.weight"], w_[p + "self_attn.k_proj.bias"])
                           .view({n, kVisionHeads, kVisionHeadWidth});
            Tensor value = torch::linear(h, w_[p + "self_attn.v_proj.weight"], w_[p + "self_attn.v_proj.bias"])
                               .view({n, kVisionHeads, kVisionHeadWidth});
            // the rotation is worked in 32-bit floats and cut back
            const Tensor q32 = q.to(torch::kFloat32), k32 = k.to(torch::kFloat32);
            q = ((q32 * cos) + (rotate_half(q32) * sin)).to(torch::kFloat16);
            k = ((k32 * cos) + (rotate_half(k32) * sin)).to(torch::kFloat16);
            q = q.transpose(0, 1).unsqueeze(0), k = k.transpose(0, 1).unsqueeze(0),
            value = value.transpose(0, 1).unsqueeze(0);
            Tensor attended = attend(q, k, value, scaling, Tensor()).transpose(1, 2).contiguous();
            attended = attended.reshape({n, -1}).contiguous();
            attended = torch::linear(attended, w_[p + "self_attn.out_proj.weight"], w_[p + "self_attn.out_proj.bias"]);
            if (record) record->tap("vis_attn", layer, attended);
            h = residual + attended;
            residual = h;
            h = torch::layer_norm(h, {kVisionWidth}, w_[p + "layer_norm2.weight"], w_[p + "layer_norm2.bias"], 1e-6);
            h = torch::linear(h, w_[p + "mlp.fc1.weight"], w_[p + "mlp.fc1.bias"]);
            h = torch::gelu(h, "tanh");
            h = torch::linear(h, w_[p + "mlp.fc2.weight"], w_[p + "mlp.fc2.bias"]);
            h = residual + h;
            if (record) record->tap("vis_layer", layer, h);
        }
        h = torch::layer_norm(h, {kVisionWidth}, w_[v + "post_layernorm.weight"], w_[v + "post_layernorm.bias"], 1e-6);
        if (record) record->tap("vis_out", -1, h);

        // The projector: each 2 x 2 block of patches side by side, two linear layers.
        h = torch::layer_norm(h, {kVisionWidth}, w_["mlp_AR.pre_norm.weight"], w_["mlp_AR.pre_norm.bias"], 1e-5);
        const int64_t rows = grid_h / kMerge, columns = grid_w / kMerge;
        h = h.reshape({1, rows, kMerge, columns, kMerge, kVisionWidth})
                .transpose(2, 3)
                .reshape({rows * columns, kMerge * kMerge * kVisionWidth});
        h = torch::linear(h, w_["mlp_AR.linear_1.weight"], w_["mlp_AR.linear_1.bias"]);
        h = torch::gelu(h);
        return torch::linear(h, w_["mlp_AR.linear_2.weight"], w_["mlp_AR.linear_2.bias"]);
    }

    static Tensor rms_norm(const Tensor &x, const Tensor &weight) {
        Tensor f = x.to(torch::kFloat32);
        f = f * torch::rsqrt(f.pow(2).mean(-1, /*keepdim=*/true) + 1e-5);
        return weight * f.to(x.scalar_type());
    }

    // The language model's 18 layers over the new tokens. Each layer's keys
    // and values of the tokens before are kept in `cache`, which grows.
    Tensor decoder(const Tensor &embeds, const Tensor &positions, std::vector<std::pair<Tensor, Tensor>> &cache,
                   Stages *record) const {
        const int64_t length = embeds.size(1);
        // rotation angles for each of the three axes; a head's 128 numbers are split 16 / 24 / 24 (twice) between them
        const Tensor inv = text_inv_freq_.view({1, 1, -1, 1}).to(torch::kFloat32).expand({3, positions.size(1), -1, 1});
        const Tensor freqs = torch::matmul(inv, positions.unsqueeze(2).to(torch::kFloat32)).transpose(2, 3);
        const auto three_axes = [](const Tensor &f) {
            const std::vector<Tensor> parts = f.split_with_sizes({16, 24, 24}, -1);
            const Tensor one = torch::cat({parts[0][0], parts[1][1], parts[2][2]}, -1);
            return torch::cat({one, one}, -1);
        };
        const Tensor cos = three_axes(freqs.cos() * 1.0).to(embeds.scalar_type()).unsqueeze(1);
        const Tensor sin = three_axes(freqs.sin() * 1.0).to(embeds.scalar_type()).unsqueeze(1);

        const double scaling = std::pow(static_cast<double>(kTextHeadWidth), -0.5);
        Tensor h = embeds;
        for (int layer = 0; layer < kTextLayers; layer++) {
            const std::string p = "model.layers." + std::to_string(layer) + ".";
            Tensor residual = h;
            h = rms_norm(h, w_[p + "input_layernorm.weight"]);
            Tensor q = torch::linear(h, w_[p + "self_attn.q_proj.weight"])
                           .view({1, length, -1, kTextHeadWidth})
                           .transpose(1, 2);
            Tensor k = torch::linear(h, w_[p + "self_attn.k_proj.weight"])
                           .view({1, length, -1, kTextHeadWidth})
                           .transpose(1, 2);
            Tensor value = torch::linear(h, w_[p + "self_attn.v_proj.weight"])
                               .view({1, length, -1, kTextHeadWidth})
                               .transpose(1, 2);
            q = (q * cos) + (rotate_half(q) * sin);
            k = (k * cos) + (rotate_half(k) * sin);
            auto &[past_keys, past_values] = cache[static_cast<size_t>(layer)];
            if (past_keys.defined()) {
                k = torch::cat({past_keys, k}, -2);
                value = torch::cat({past_values, value}, -2);
            }
            past_keys = k, past_values = value;
            // A token looks only at itself and what came before it. (For one
            // new token the mask is all zeros and changes nothing.)
            Tensor mask;
            if (length > 1) {
                const Tensor allowed =
                    torch::ones({length, k.size(2)}, torch::TensorOptions().dtype(torch::kBool).device(device_))
                        .tril(k.size(2) - length);
                const auto options = torch::TensorOptions().dtype(q.scalar_type()).device(device_);
                mask = torch::where(allowed, torch::zeros({}, options),
                                    torch::full({}, -65504.0, options)); // the lowest 16-bit float
            }
            const int64_t groups = kTextHeads / k.size(1);
            Tensor attended = attend(q, repeat_heads(k, groups), repeat_heads(value, groups), scaling, mask)
                                  .transpose(1, 2)
                                  .contiguous();
            attended = attended.reshape({1, length, -1}).contiguous();
            h = residual + torch::linear(attended, w_[p + "self_attn.o_proj.weight"]);
            residual = h;
            h = rms_norm(h, w_[p + "post_attention_layernorm.weight"]);
            const Tensor gate = torch::silu(torch::linear(h, w_[p + "mlp.gate_proj.weight"]));
            h = residual +
                torch::linear(gate * torch::linear(h, w_[p + "mlp.up_proj.weight"]), w_[p + "mlp.down_proj.weight"]);
            if (record) record->tap("txt_layer", layer, h);
        }
        return rms_norm(h, w_["model.norm.weight"]);
    }
};

// ---- the task ----

void write_bytes(const std::string &path, const Tensor &value) {
    const Tensor flat = value.to(torch::kCPU).contiguous();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char *>(flat.data_ptr()), static_cast<std::streamsize>(flat.nbytes()));
    if (!out) throw std::runtime_error("cannot write " + path);
}

} // namespace

namespace {

json read_request_file(const char *request_path) {
    std::ifstream in(request_path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot read the request ") + request_path);
    json request = json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
    // torch reads its memory limit once, when it first touches the card. An explicit setting in the environment wins.
    if (request.contains("memory_share")) {
        const double share = request.at("memory_share").get<double>();
        if (!(share > 0.0 && share <= 1.0)) throw std::runtime_error("memory_share must be above 0 and at most 1");
        ::setenv("PYTORCH_ALLOC_CONF", ("per_process_memory_fraction:" + std::to_string(share)).c_str(),
                 /*overwrite=*/0);
    }
    return request;
}

// The model made ready, and one picture put to it.
class Reader {
  public:
    Reader(const json &request, const torch::Device &device)
        : device_(device), tokenizer_(request.at("tokenizer").get<std::string>()),
          weights_(request.at("model").get<std::string>(), device), model_(weights_, device),
          max_new_tokens_(request.value("max_new_tokens", int64_t{512})),
          image_token_(tokenizer_.id_of("<|IMAGE_PLACEHOLDER|>")), end_token_(tokenizer_.id_of("</s>")) {
        // "<|begin_of_sentence|>User: <|IMAGE_START|>" + the picture + "<|IMAGE_END|>" + the task + "\nAssistant:\n"
        prefix_ = {tokenizer_.id_of("<|begin_of_sentence|>")};
        const std::vector<int64_t> user = tokenizer_.encode("User: ");
        prefix_.insert(prefix_.end(), user.begin(), user.end());
        prefix_.push_back(tokenizer_.id_of("<|IMAGE_START|>"));
    }

    struct Answer {
        std::vector<int64_t> suffix, ids;
        int64_t image_tokens = 0;
        std::vector<uint8_t> rgb;
        Prepared prepared;
        std::string text;
    };

    // `rgba`: width * height * 4 bytes. `task`: "spotting" or "ocr".
    Answer read(const uint8_t *rgba, int64_t width, int64_t height, const std::string &task, Stages *stages) const {
        if (width <= 0 || height <= 0) throw std::runtime_error("a picture's size is not valid");
        if (task != "spotting" && task != "ocr") throw std::runtime_error("unknown task " + task);
        Answer answer;
        answer.rgb = on_black(rgba, width, height);
        answer.prepared = prepare(answer.rgb, width, height);
        answer.suffix = {tokenizer_.id_of("<|IMAGE_END|>")};
        const std::vector<int64_t> text =
            tokenizer_.encode((task == "ocr" ? "OCR:" : "Spotting:") + std::string("\nAssistant:\n"));
        answer.suffix.insert(answer.suffix.end(), text.begin(), text.end());
        answer.image_tokens = (answer.prepared.grid_h / kMerge) * (answer.prepared.grid_w / kMerge);
        std::vector<int64_t> prompt(prefix_);
        prompt.insert(prompt.end(), static_cast<size_t>(answer.image_tokens), image_token_);
        prompt.insert(prompt.end(), answer.suffix.begin(), answer.suffix.end());
        answer.ids = model_.generate(answer.prepared.pixels.to(device_), answer.prepared.grid_h, answer.prepared.grid_w,
                                     prompt, image_token_, end_token_, max_new_tokens_, stages);
        answer.text = tokenizer_.decode(answer.ids);
        return answer;
    }

    const std::vector<int64_t> &prefix() const { return prefix_; }
    const Tokenizer &tokenizer() const { return tokenizer_; }

  private:
    torch::Device device_;
    Tokenizer tokenizer_;
    Weights weights_;
    PaddleOcrVl model_;
    int64_t max_new_tokens_, image_token_, end_token_;
    std::vector<int64_t> prefix_;
};

// The Python backend moves the model to the card and has no other way.
torch::Device the_card() {
    if (!torch::cuda::is_available()) throw std::runtime_error("torch reports no usable GPU: the OCR model needs one");
    return torch::Device(torch::kCUDA, 0);
}

} // namespace

int task_ocr(const char *request_path) {
    const json request = read_request_file(request_path);
    const json items = request.contains("frames") ? request.at("frames").at("items") : json::array();
    size_t frame_bytes = 0;
    for (const json &item : items) {
        const int64_t width = item.at("width").get<int64_t>(), height = item.at("height").get<int64_t>();
        if (width <= 0 || height <= 0) throw std::runtime_error("a picture's size is not valid");
        frame_bytes += static_cast<size_t>(width * height * 4);
    }

    const torch::Device device = the_card();
    const c10::InferenceMode inference;
    const auto load_began = std::chrono::steady_clock::now();
    const Reader reader(request, device);
    const double load_seconds = seconds_since(load_began);

    json results = json::array();
    if (!items.empty()) {
        const Input frames(request.at("frames").at("path").get<std::string>(), frame_bytes);
        const auto *bytes = static_cast<const uint8_t *>(frames.data());
        const std::string stages_folder = request.value("stages", std::string());
        size_t index = 0;
        for (const json &item : items) {
            const int64_t width = item.at("width").get<int64_t>(), height = item.at("height").get<int64_t>();
            const auto began = std::chrono::steady_clock::now();
            Stages stages;
            stages.every = request.value("taps", false);
            const Reader::Answer answer = reader.read(bytes, width, height, item.value("task", std::string("spotting")),
                                                      stages_folder.empty() ? nullptr : &stages);
            bytes += static_cast<size_t>(width * height * 4);
            if (!stages_folder.empty()) {
                char stem[16];
                std::snprintf(stem, sizeof stem, "%04zu", index);
                const std::string to = stages_folder + "/" + stem;
                std::vector<uint8_t> rgb = answer.rgb;
                write_bytes(to + "_rgb.bin",
                            torch::from_blob(rgb.data(), {static_cast<int64_t>(rgb.size())}, torch::kUInt8));
                write_bytes(to + "_resized.bin", answer.prepared.resized);
                write_bytes(to + "_pixels.bin", answer.prepared.pixels);
                write_bytes(to + "_projector.bin", stages.projector);
                write_bytes(to + "_logits0.bin", stages.logits0);
                for (const auto &[name, value] : stages.taps) write_bytes(to + "_tap_" + name + ".bin", value);
            }
            results.push_back({{"prefix", reader.prefix()},
                               {"image_tokens", answer.image_tokens},
                               {"suffix", answer.suffix},
                               {"resized", {answer.prepared.resized.size(2), answer.prepared.resized.size(3)}},
                               {"grid", {answer.prepared.grid_h, answer.prepared.grid_w}},
                               {"ids", answer.ids},
                               {"text", answer.text},
                               {"seconds", seconds_since(began)}});
            index++;
            worker::send_progress(static_cast<double>(index) / static_cast<double>(items.size()));
        }
    }
    json decoded = json::array();
    if (request.contains("decode"))
        for (const json &list : request.at("decode"))
            decoded.push_back(reader.tokenizer().decode(list.get<std::vector<int64_t>>()));
    worker::send_result({{"device", "cuda"}, {"load_seconds", load_seconds}, {"items", results}, {"decoded", decoded}});
    return 0;
}

int task_ocr_session(const char *request_path) {
    const json request = read_request_file(request_path);
    const std::string frames_path = request.at("frames").get<std::string>();
    const size_t frames_size = request.at("frames_bytes").get<size_t>();
    const Input frames(frames_path, frames_size);

    const torch::Device device = the_card();
    const c10::InferenceMode inference;
    const auto load_began = std::chrono::steady_clock::now();
    const Reader reader(request, device);
    worker::send_reply({{"ready", true}, {"device", "cuda"}, {"load_seconds", seconds_since(load_began)}});

    int64_t pictures = 0;
    double seconds = 0;
    std::string line;
    for (int c; (c = std::getchar()) != EOF;) {
        if (c != '\n') {
            line += static_cast<char>(c);
            continue;
        }
        const json one = json::parse(line);
        line.clear();
        const int64_t width = one.at("width").get<int64_t>(), height = one.at("height").get<int64_t>();
        if (width <= 0 || height <= 0) throw std::runtime_error("a picture's size is not valid");
        if (static_cast<size_t>(width * height * 4) > frames.size())
            throw std::runtime_error("the picture is larger than the block of pictures");
        const auto began = std::chrono::steady_clock::now();
        const Reader::Answer answer = reader.read(static_cast<const uint8_t *>(frames.data()), width, height,
                                                  one.value("task", std::string("spotting")), nullptr);
        const double took = seconds_since(began);
        pictures++;
        seconds += took;
        worker::send_reply({{"text", answer.text}, {"tokens", answer.ids.size()}, {"seconds", took}});
    }
    worker::send_result({{"device", "cuda"}, {"count", pictures}, {"seconds", seconds}});
    return 0;
}

} // namespace vsg::gpu
