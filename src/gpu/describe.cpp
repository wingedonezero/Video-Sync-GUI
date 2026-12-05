#include "gpu/describe.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

#include <torch/script.h>
#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/input.h"
#include "gpu/output.h"

namespace vsg::gpu {

namespace {

using torch::Tensor;
namespace F = torch::nn::functional;

double seconds_since(std::chrono::steady_clock::time_point began) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

// One picture as the backends first make it: numpy's
//   np.stack([r, g, b]).astype(np.float32) / 255.0
// on the CPU (a 32-bit division, so each of the 256 values has one answer),
// then on the device with a batch axis in front: [1, 3, height, width].
Tensor picture(const uint8_t *planes, int64_t width, int64_t height, const torch::Device &device) {
    static const std::array<float, 256> unit = [] {
        std::array<float, 256> table{};
        for (size_t v = 0; v < 256; v++) table[v] = static_cast<float>(v) / 255.0F;
        return table;
    }();
    Tensor out = torch::empty({1, 3, height, width}, torch::kFloat32);
    float *to = out.data_ptr<float>();
    const size_t count = static_cast<size_t>(3 * height * width);
    for (size_t i = 0; i < count; i++) to[i] = unit[planes[i]];
    return out.to(device);
}

// F.interpolate(x, size=(side, side), mode="bilinear", align_corners=False)
Tensor to_square(const Tensor &x, int64_t side) {
    return F::interpolate(
        x,
        F::InterpolateFuncOptions().size(std::vector<int64_t>{side, side}).mode(torch::kBilinear).align_corners(false));
}

// What turns pictures into descriptors: one of the two backends.
class Describer {
  public:
    virtual ~Describer() = default;
    virtual int64_t dim() const = 0;
    // One picture [1, 3, height, width] made ready for the batch: [3, side, side].
    virtual Tensor prepare(const Tensor &picture) const = 0;
    // A batch [B, 3, side, side] to its descriptors [B, dim], on the CPU.
    virtual Tensor describe(const Tensor &batch) = 0;
};

// ---- sscd_mixup.py ----

class SscdMixup : public Describer {
  public:
    SscdMixup(const std::string &model_path, const torch::Device &device) {
        // torch.jit.load(path, map_location="cpu"), then .to(device).eval()
        model_ = torch::jit::load(model_path, torch::kCPU);
        model_.to(device);
        model_.eval();
        mean_ = torch::tensor({0.485, 0.456, 0.406}, torch::TensorOptions().dtype(torch::kFloat32).device(device))
                    .view({1, 3, 1, 1});
        std_ = torch::tensor({0.229, 0.224, 0.225}, torch::TensorOptions().dtype(torch::kFloat32).device(device))
                   .view({1, 3, 1, 1});
    }
    int64_t dim() const override { return 512; }
    Tensor prepare(const Tensor &picture) const override {
        return ((to_square(picture, 320) - mean_) / std_).squeeze(0);
    }
    Tensor describe(const Tensor &batch) override { return model_.forward({batch}).toTensor().cpu(); }

  private:
    torch::jit::Module model_;
    Tensor mean_;
    Tensor std_;
};

// ---- phash.py ----

class PHash : public Describer {
  public:
    PHash(int64_t hash_size, const torch::Device &device) : hash_size_(hash_size) {
        if (hash_size < 4)
            throw std::runtime_error("video_verified_hash_size must be >= 4, got " + std::to_string(hash_size));
        // the transform needs a square at least four times the hash's side
        // (and at least 32) for its low terms to mean something
        side_ = std::max<int64_t>(32, hash_size * 4);
        matrix_ = dct_matrix(side_, device);
        luma_ = torch::tensor({0.299, 0.587, 0.114}, torch::TensorOptions().dtype(torch::kFloat32).device(device))
                    .view({1, 3, 1, 1});
    }
    int64_t dim() const override { return hash_size_ * hash_size_; }
    Tensor prepare(const Tensor &picture) const override { return to_square(picture, side_).squeeze(0); }
    Tensor describe(const Tensor &batch) override {
        const int64_t count = batch.size(0);
        // RGB to grey by the BT.601 weights
        const Tensor gray = (batch * luma_).sum(1);
        // the two-dimensional cosine transform: M @ X @ M.T
        const Tensor dct = torch::matmul(torch::matmul(matrix_, gray), matrix_.t());
        // the lowest terms, row after row
        const Tensor flat = dct.slice(1, 0, hash_size_).slice(2, 0, hash_size_).reshape({count, -1});
        // a bit per term: above the median of all the terms but the first
        const Tensor median = std::get<0>(flat.slice(1, 1).median(1, /*keepdim=*/true));
        const Tensor bits = (flat > median).to(torch::kFloat32);
        // 0 and 1 become -1 and +1, divided so that a row has length 1:
        // 1.0 / (descriptor_dim ** 0.5), which is 1 / hash_size
        const double scale = 1.0 / std::sqrt(static_cast<double>(dim()));
        return ((bits * 2.0 - 1.0) * scale).cpu();
    }

  private:
    // _dct_ii_matrix: the type-II cosine transform with rows of length 1
    static Tensor dct_matrix(int64_t n_side, const torch::Device &device) {
        const Tensor n = torch::arange(n_side, torch::TensorOptions().device(device)).to(torch::kFloat32);
        const Tensor k = torch::arange(n_side, torch::TensorOptions().device(device)).to(torch::kFloat32).unsqueeze(1);
        Tensor m = torch::cos((n + 0.5) * (std::numbers::pi / static_cast<double>(n_side)) * k);
        // (N ** 0.5 and (2.0 / N) ** 0.5 in Python: for the sides in use the same doubles as the square roots)
        m[0] *= 1.0 / std::sqrt(static_cast<double>(n_side));
        m.slice(0, 1) *= std::sqrt(2.0 / static_cast<double>(n_side));
        return m;
    }

    int64_t hash_size_;
    int64_t side_ = 0;
    Tensor matrix_;
    Tensor luma_;
};

nlohmann::json read_request(const char *path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot read the request ") + path);
    return nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
}

// The memory limit and the backend of a request, common to both tasks.
void apply_memory_share(const nlohmann::json &request) {
    // torch reads its memory limit once, when it first touches the card. An
    // explicit setting in the environment wins.
    if (request.contains("memory_share")) {
        const double share = request.at("memory_share").get<double>();
        if (!(share > 0.0 && share <= 1.0)) throw std::runtime_error("memory_share must be above 0 and at most 1");
        ::setenv("PYTORCH_ALLOC_CONF", ("per_process_memory_fraction:" + std::to_string(share)).c_str(),
                 /*overwrite=*/0);
    }
}

std::unique_ptr<Describer> make_describer(const nlohmann::json &request, const torch::Device &device) {
    const std::string backend = request.at("backend").get<std::string>();
    if (backend == "sscd_mixup") return std::make_unique<SscdMixup>(request.at("model").get<std::string>(), device);
    if (backend == "phash") return std::make_unique<PHash>(request.value("hash_size", int64_t{32}), device);
    throw std::runtime_error("unknown backend " + backend);
}

// One batch: `count` pictures at `bytes` to `count` rows of descriptors at `rows`.
void describe_batch(Describer &describer, const uint8_t *bytes, int64_t count, int64_t width, int64_t height,
                    const torch::Device &device, float *rows) {
    const size_t picture_bytes = static_cast<size_t>(3 * width * height);
    const int64_t dim = describer.dim();
    std::vector<Tensor> batch;
    for (int64_t i = 0; i < count; i++)
        batch.push_back(
            describer.prepare(picture(bytes + static_cast<size_t>(i) * picture_bytes, width, height, device)));
    const Tensor described = describer.describe(torch::stack(batch).to(device)).to(torch::kFloat32).contiguous();
    if (described.dim() != 2 || described.size(1) != dim || described.size(0) != count)
        throw std::runtime_error("the descriptors are not one row of " + std::to_string(dim) + " numbers per picture");
    std::memcpy(rows, described.data_ptr<float>(), static_cast<size_t>(count * dim) * sizeof(float));
}

} // namespace

int task_describe(const char *request_path) {
    const nlohmann::json request = read_request(request_path);
    const int64_t count = request.at("frames").at("count").get<int64_t>();
    const int64_t width = request.at("frames").at("width").get<int64_t>();
    const int64_t height = request.at("frames").at("height").get<int64_t>();
    const int64_t batch_size = request.value("batch", int64_t{32});
    if (count < 0 || width <= 0 || height <= 0 || batch_size <= 0)
        throw std::runtime_error("the request's sizes are not valid");
    apply_memory_share(request);

    const size_t picture_bytes = static_cast<size_t>(3 * width * height);
    const Input frames(request.at("frames").at("path").get<std::string>(), static_cast<size_t>(count) * picture_bytes);

    torch::NoGradGuard no_grad;
    // As the Python app: the GPU when there is one, the CPU when not.
    const bool on_gpu = torch::cuda::is_available();
    const torch::Device device(on_gpu ? torch::kCUDA : torch::kCPU);
    if (!on_gpu) worker::send_log("warning", "torch reports no usable GPU: describing frames on the CPU");

    const auto load_began = std::chrono::steady_clock::now();
    const std::unique_ptr<Describer> describer = make_describer(request, device);
    const double load_seconds = seconds_since(load_began);

    const int64_t dim = describer->dim();
    Output output(request.at("output").get<std::string>(), static_cast<size_t>(count * dim) * sizeof(float));
    const auto began = std::chrono::steady_clock::now();
    const auto *bytes = static_cast<const uint8_t *>(frames.data());
    // a batch goes through when it is full, and at the last picture
    for (int64_t done = 0; done < count;) {
        const int64_t now = std::min(batch_size, count - done);
        describe_batch(*describer, bytes + static_cast<size_t>(done) * picture_bytes, now, width, height, device,
                       static_cast<float *>(output.data()) + done * dim);
        done += now;
        worker::send_progress(static_cast<double>(done) / static_cast<double>(count));
    }
    worker::send_result({{"device", on_gpu ? "cuda" : "cpu"},
                         {"dim", dim},
                         {"count", count},
                         {"load_seconds", load_seconds},
                         {"seconds", seconds_since(began)}});
    return 0;
}

int task_describe_session(const char *request_path) {
    const nlohmann::json request = read_request(request_path);
    apply_memory_share(request);
    const Input frames(request.at("frames").get<std::string>());
    const std::string output_path = request.at("output").get<std::string>();
    const Input output_size(output_path); // only to learn how large the block is

    torch::NoGradGuard no_grad;
    const bool on_gpu = torch::cuda::is_available();
    const torch::Device device(on_gpu ? torch::kCUDA : torch::kCPU);
    if (!on_gpu) worker::send_log("warning", "torch reports no usable GPU: describing frames on the CPU");

    const auto load_began = std::chrono::steady_clock::now();
    const std::unique_ptr<Describer> describer = make_describer(request, device);
    const int64_t dim = describer->dim();
    Output output(output_path, output_size.size());
    worker::send_reply({{"ready", true},
                        {"device", on_gpu ? "cuda" : "cpu"},
                        {"dim", dim},
                        {"load_seconds", seconds_since(load_began)}});

    int64_t batches = 0;
    int64_t pictures = 0;
    double seconds = 0;
    std::string line;
    for (int c; (c = std::getchar()) != EOF;) {
        if (c != '\n') {
            line += static_cast<char>(c);
            continue;
        }
        const nlohmann::json batch = nlohmann::json::parse(line);
        line.clear();
        const int64_t count = batch.at("count").get<int64_t>();
        const int64_t width = batch.at("width").get<int64_t>();
        const int64_t height = batch.at("height").get<int64_t>();
        if (count <= 0 || width <= 0 || height <= 0) throw std::runtime_error("the batch's sizes are not valid");
        if (static_cast<size_t>(count * 3 * width * height) > frames.size())
            throw std::runtime_error("the batch is larger than the block of pictures");
        if (static_cast<size_t>(count * dim) * sizeof(float) > output.size())
            throw std::runtime_error("the batch is larger than the block of descriptors");
        const auto began = std::chrono::steady_clock::now();
        describe_batch(*describer, static_cast<const uint8_t *>(frames.data()), count, width, height, device,
                       static_cast<float *>(output.data()));
        const double took = seconds_since(began);
        batches++;
        pictures += count;
        seconds += took;
        worker::send_reply({{"count", count}, {"seconds", took}});
    }
    worker::send_result({{"device", on_gpu ? "cuda" : "cpu"},
                         {"dim", dim},
                         {"batches", batches},
                         {"count", pictures},
                         {"seconds", seconds}});
    return 0;
}

} // namespace vsg::gpu
