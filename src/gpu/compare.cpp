#include "gpu/compare.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/input.h"
#include "gpu/output.h"

namespace vsg::gpu {

namespace {

using torch::Tensor;
using torch::indexing::None;
using torch::indexing::Slice;
namespace F = torch::nn::functional;

// The edge left out of every comparison, and the sizes of a small picture.
constexpr int64_t kEdge = 16;
constexpr int64_t kBottom = 460; // rows 16 to 459: an even number of rows, the first a top-field row
constexpr int64_t kSmallSquare = 16;

double seconds_since(std::chrono::steady_clock::time_point began) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

nlohmann::json read_request(const char *path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot read the request ") + path);
    return nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
}

// `count` pictures at `bytes` as floats on the device, [count, height, width].
Tensor pictures(const uint8_t *bytes, int64_t count, int64_t width, int64_t height, const torch::Device &device) {
    // (from_blob does not own the bytes: the copy to the device is made before the block is filled again)
    const Tensor mapped = torch::from_blob(const_cast<uint8_t *>(bytes), {count, height, width}, torch::kUInt8);
    return mapped.to(device).to(torch::kFloat32);
}

// How the other picture lies on Source 1's (the "lay" op).
struct Lay {
    bool set = false;
    bool whole = false;
    int64_t shift_x = 0, shift_y = 0;
    double gain = 1.0, offset = 0.0;
    Tensor grid; // [1, height, width, 2], for grid_sample
};

// The other video's pictures as they lie on Source 1's, without the edge.
Tensor laid(const Tensor &others, const Lay &lay) {
    Tensor z = others;
    if (lay.whole) {
        z = torch::roll(z, {-lay.shift_y, -lay.shift_x}, {1, 2});
    } else {
        const auto options =
            F::GridSampleFuncOptions().mode(torch::kBilinear).padding_mode(torch::kBorder).align_corners(true);
        z = F::grid_sample(z.unsqueeze(1), lay.grid.expand({z.size(0), -1, -1, -1}), options).squeeze(1);
    }
    z = z * static_cast<float>(lay.gain) + static_cast<float>(lay.offset);
    return z.index({Slice(), Slice(kEdge, kBottom), Slice(kEdge, z.size(2) - kEdge)});
}

} // namespace

int task_compare_session(const char *request_path) {
    const nlohmann::json request = read_request(request_path);
    const int64_t width = request.at("width").get<int64_t>();
    const int64_t height = request.at("height").get<int64_t>();
    if (width <= 4 * kEdge || height < kBottom || width % kSmallSquare || height % kSmallSquare)
        throw std::runtime_error("the pictures' size is not one the compare task takes");
    if (request.contains("memory_share")) {
        const double share = request.at("memory_share").get<double>();
        if (!(share > 0.0 && share <= 1.0)) throw std::runtime_error("memory_share must be above 0 and at most 1");
        ::setenv("PYTORCH_ALLOC_CONF", ("per_process_memory_fraction:" + std::to_string(share)).c_str(),
                 /*overwrite=*/0);
    }
    const Input frames(request.at("frames").get<std::string>());
    const Input others(request.at("others").get<std::string>());
    const std::string output_path = request.at("output").get<std::string>();
    const Input output_size(output_path); // only to learn how large the block is
    Output output(output_path, output_size.size());

    torch::NoGradGuard no_grad;
    const bool on_gpu = torch::cuda::is_available();
    const torch::Device device(on_gpu ? torch::kCUDA : torch::kCPU);
    if (!on_gpu) worker::send_log("warning", "torch reports no usable GPU: comparing pictures on the CPU");
    worker::send_reply({{"ready", true}, {"device", on_gpu ? "cuda" : "cpu"}});

    const size_t picture_bytes = static_cast<size_t>(width * height);
    const int64_t small_numbers = (height / kSmallSquare) * (width / kSmallSquare);
    std::array<Tensor, 2> last;                // each stream's last picture, [1, height, width]
    std::array<std::vector<Tensor>, 2> smalls; // each stream's small pictures so far, [count, rows, columns] a piece
    Lay lay;
    int64_t pieces = 0;
    double seconds = 0;
    std::string line;
    for (int c; (c = std::getchar()) != EOF;) {
        if (c != '\n') {
            line += static_cast<char>(c);
            continue;
        }
        const nlohmann::json work = nlohmann::json::parse(line);
        line.clear();
        const std::string op = work.at("op").get<std::string>();
        const auto began = std::chrono::steady_clock::now();
        auto *numbers = static_cast<float *>(output.data());

        if (op == "stats") {
            const int64_t count = work.at("count").get<int64_t>();
            const int64_t stream = work.at("stream").get<int64_t>();
            if (count <= 0 || stream < 0 || stream > 1) throw std::runtime_error("the stats request is not valid");
            if (static_cast<size_t>(count) * picture_bytes > frames.size())
                throw std::runtime_error("more pictures than the block holds");
            if (static_cast<size_t>(count * (small_numbers + 1)) * sizeof(float) > output.size())
                throw std::runtime_error("the stats are larger than the output block");
            const Tensor f = pictures(static_cast<const uint8_t *>(frames.data()), count, width, height, device);
            const Tensor small = F::avg_pool2d(f.unsqueeze(1), F::AvgPool2dFuncOptions(kSmallSquare)).flatten(1);
            Tensor &before = last[static_cast<size_t>(stream)];
            const bool first = !before.defined();
            const Tensor g = first ? f : torch::cat({before, f});
            Tensor change = torch::zeros({count}, torch::TensorOptions().device(device));
            if (g.size(0) > 1) {
                const auto inner = [&](const Tensor &t) {
                    return t.index({Slice(), Slice(kEdge, height - kEdge), Slice(kEdge, width - kEdge)});
                };
                const Tensor d = (inner(g.slice(0, 1)) - inner(g.slice(0, 0, g.size(0) - 1))).abs().unsqueeze(1);
                const Tensor most =
                    std::get<0>(F::avg_pool2d(d, F::AvgPool2dFuncOptions(8).stride(4)).flatten(1).max(1));
                change.slice(0, first ? 1 : 0) = most;
            }
            before = f.slice(0, count - 1).clone();
            smalls[static_cast<size_t>(stream)].push_back(
                small.view({count, height / kSmallSquare, width / kSmallSquare}));
            const Tensor out = torch::cat({small, change.unsqueeze(1)}, 1).to(torch::kCPU).contiguous();
            std::memcpy(numbers, out.data_ptr<float>(), static_cast<size_t>(out.numel()) * sizeof(float));
            worker::send_reply({{"count", count}, {"seconds", seconds_since(began)}});

        } else if (op == "rough") {
            const int64_t count = work.at("count").get<int64_t>();
            const int64_t offsets = work.at("offsets").get<int64_t>();
            if (count <= 0 || offsets <= 0 || smalls[0].empty() || smalls[1].empty())
                throw std::runtime_error("the rough request is not valid, or comes before the stats");
            const size_t wanted =
                static_cast<size_t>(count) * sizeof(int64_t) + static_cast<size_t>(count * offsets) * sizeof(int32_t);
            if (wanted > frames.size()) throw std::runtime_error("the rough request is larger than the block");
            if (static_cast<size_t>(count * offsets) * sizeof(float) > output.size())
                throw std::runtime_error("the rough differences are larger than the output block");
            // each small picture less its mean, over its spread (of all its points but one, at least 5)
            const auto evened = [](const Tensor &x) {
                const std::vector<int64_t> over{1, 2};
                return (x - x.mean(over, /*keepdim=*/true)) /
                       x.std(over, /*unbiased=*/true, /*keepdim=*/true).clamp_min(5);
            };
            const Tensor ours = evened(torch::cat(smalls[0])), theirs = evened(torch::cat(smalls[1]));
            const auto *bytes = static_cast<const uint8_t *>(frames.data());
            const Tensor which = torch::from_blob(const_cast<uint8_t *>(bytes), {count}, torch::kInt64).to(device);
            const Tensor opposite =
                torch::from_blob(const_cast<uint8_t *>(bytes) + static_cast<size_t>(count) * sizeof(int64_t),
                                 {count, offsets}, torch::kInt32)
                    .to(device)
                    .to(torch::kInt64);
            if (which.min().item<int64_t>() < 0 || which.max().item<int64_t>() >= ours.size(0) ||
                opposite.max().item<int64_t>() >= theirs.size(0))
                throw std::runtime_error("the rough request names a picture there are no stats of");
            const Tensor mine = ours.index_select(0, which);
            Tensor out = torch::empty({count, offsets}, torch::TensorOptions().device(device));
            for (int64_t q = 0; q < offsets; q++) {
                const Tensor j = opposite.select(1, q);
                const Tensor d = (mine - theirs.index_select(0, j.clamp_min(0))).abs().mean(std::vector<int64_t>{1, 2});
                out.select(1, q) = torch::where(j >= 0, d, torch::full_like(d, 3.0));
            }
            const Tensor on_cpu = out.to(torch::kCPU).contiguous();
            std::memcpy(numbers, on_cpu.data_ptr<float>(), static_cast<size_t>(on_cpu.numel()) * sizeof(float));
            worker::send_reply({{"count", count}, {"seconds", seconds_since(began)}});

        } else if (op == "lay") {
            const std::vector<double> m = work.at("m").get<std::vector<double>>();
            if (m.size() != 6) throw std::runtime_error("lay: m is six numbers");
            lay.set = true;
            lay.whole = work.value("whole", false);
            lay.gain = work.value("gain", 1.0);
            lay.offset = work.value("offset", 0.0);
            lay.shift_x = static_cast<int64_t>(std::lround(m[2]));
            lay.shift_y = static_cast<int64_t>(std::lround(m[5]));
            // (worked out in 64-bit floats and cut to 32 at the end, as the research version made the grid: in 32
            // bits from the start a point lands a ten-thousandth of a point elsewhere, which a few frames feel)
            const Tensor xs = torch::arange(width, torch::kFloat64);
            const Tensor ys = torch::arange(height, torch::kFloat64);
            const Tensor gx = (2 * (xs * m[0] + m[2]) / static_cast<double>(width - 1) - 1).to(torch::kFloat32);
            const Tensor gy = (2 * (ys * m[4] + m[5]) / static_cast<double>(height - 1) - 1).to(torch::kFloat32);
            lay.grid =
                torch::stack({gx.unsqueeze(0).expand({height, width}), gy.unsqueeze(1).expand({height, width})}, -1)
                    .unsqueeze(0)
                    .to(device);
            worker::send_reply({{"lay", true}});

        } else if (op == "compare") {
            if (!lay.set) throw std::runtime_error("compare before lay");
            const int64_t count = work.at("count").get<int64_t>();
            const int64_t held = work.at("others").get<int64_t>();
            const int64_t reach = work.value("reach", int64_t{10});
            const std::vector<int64_t> base = work.at("base").get<std::vector<int64_t>>();
            const int64_t span = 2 * reach + 1;
            if (count <= 0 || held <= 0 || reach < 0 || static_cast<int64_t>(base.size()) != count)
                throw std::runtime_error("the compare request is not valid");
            if (static_cast<size_t>(count) * picture_bytes > frames.size() ||
                static_cast<size_t>(held) * picture_bytes > others.size())
                throw std::runtime_error("more pictures than a block holds");
            if (static_cast<size_t>(count * span * 2) * sizeof(float) > output.size())
                throw std::runtime_error("the differences are larger than the output block");
            const Tensor x = pictures(static_cast<const uint8_t *>(frames.data()), count, width, height, device)
                                 .index({Slice(), Slice(kEdge, kBottom), Slice(kEdge, width - kEdge)});
            const Tensor theirs =
                laid(pictures(static_cast<const uint8_t *>(others.data()), held, width, height, device), lay);
            const Tensor opposite = torch::tensor(base, torch::TensorOptions().dtype(torch::kInt64).device(device));
            Tensor out = torch::full({count, span, 2}, std::numeric_limits<float>::quiet_NaN(),
                                     torch::TensorOptions().device(device));
            for (int64_t q = -reach; q <= reach; q++) {
                const Tensor j = opposite + q;
                const Tensor ok = (j >= 0) & (j < held);
                const Tensor d = (x - theirs.index_select(0, j.clamp(0, held - 1))).abs();
                Tensor halves = torch::stack({d.index({Slice(), Slice(0, None, 2)}).mean(std::vector<int64_t>{1, 2}),
                                              d.index({Slice(), Slice(1, None, 2)}).mean(std::vector<int64_t>{1, 2})},
                                             1);
                halves.masked_fill_(ok.logical_not().unsqueeze(1), std::numeric_limits<float>::quiet_NaN());
                out.select(1, q + reach) = halves;
            }
            const Tensor on_cpu = out.to(torch::kCPU).contiguous();
            std::memcpy(numbers, on_cpu.data_ptr<float>(), static_cast<size_t>(on_cpu.numel()) * sizeof(float));
            worker::send_reply({{"count", count}, {"seconds", seconds_since(began)}});

        } else {
            throw std::runtime_error("unknown op " + op);
        }
        pieces++;
        seconds += seconds_since(began);
    }
    worker::send_result({{"device", on_gpu ? "cuda" : "cpu"}, {"pieces", pieces}, {"seconds", seconds}});
    return 0;
}

} // namespace vsg::gpu
