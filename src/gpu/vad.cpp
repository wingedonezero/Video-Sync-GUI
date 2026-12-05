#include "gpu/vad.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#include <torch/script.h>
#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/input.h"
#include "gpu/output.h"

namespace vsg::gpu {

namespace {

constexpr int64_t kChunk = 512; // 32 ms at 16 kHz: what the model takes at a time
constexpr int64_t kRate = 16000;

double seconds_since(std::chrono::steady_clock::time_point began) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

nlohmann::json read_request(const char *path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot read the request ") + path);
    return nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
}

// How many numbers a piece of audio gives: range(0, samples - 512, 512).
int64_t pieces_of(int64_t samples) {
    return samples > kChunk ? (samples - kChunk + kChunk - 1) / kChunk : 0;
}

class Vad {
  public:
    explicit Vad(const std::string &model_path) {
        // torch.jit.load(path), then .eval()
        model_ = torch::jit::load(model_path, torch::kCPU);
        model_.eval();
    }

    // One number a piece into out; how many.
    int64_t run(const float *audio, int64_t samples, float *out) {
        model_.get_method("reset_states")({});
        int64_t count = 0;
        for (int64_t i = 0; i < samples - kChunk; i += kChunk) {
            const torch::Tensor chunk =
                torch::from_blob(const_cast<float *>(audio + i), {kChunk}, torch::kFloat32).clone();
            out[count++] = model_.forward({chunk, kRate}).toTensor().item<float>();
        }
        return count;
    }

  private:
    torch::jit::Module model_;
};

} // namespace

int task_vad(const char *request_path) {
    const nlohmann::json request = read_request(request_path);
    const int64_t samples = request.at("samples").get<int64_t>();
    if (samples < 0) throw std::runtime_error("the request's sizes are not valid");
    const Input audio(request.at("audio").get<std::string>(), static_cast<size_t>(samples) * sizeof(float));
    Output output(request.at("output").get<std::string>(), static_cast<size_t>(pieces_of(samples)) * sizeof(float));

    torch::NoGradGuard no_grad;
    const auto load_began = std::chrono::steady_clock::now();
    Vad vad(request.at("model").get<std::string>());
    const double load_seconds = seconds_since(load_began);
    const auto began = std::chrono::steady_clock::now();
    const int64_t count =
        vad.run(static_cast<const float *>(audio.data()), samples, static_cast<float *>(output.data()));
    worker::send_result({{"count", count}, {"load_seconds", load_seconds}, {"seconds", seconds_since(began)}});
    return 0;
}

int task_vad_session(const char *request_path) {
    const nlohmann::json request = read_request(request_path);
    const Input audio(request.at("audio").get<std::string>());
    const std::string output_path = request.at("output").get<std::string>();
    const Input output_size(output_path); // only to learn how large the block is

    torch::NoGradGuard no_grad;
    const auto load_began = std::chrono::steady_clock::now();
    Vad vad(request.at("model").get<std::string>());
    Output output(output_path, output_size.size());
    worker::send_reply({{"ready", true}, {"load_seconds", seconds_since(load_began)}});

    int64_t asked = 0, numbers = 0;
    double seconds = 0;
    std::string line;
    for (int c; (c = std::getchar()) != EOF;) {
        if (c != '\n') {
            line += static_cast<char>(c);
            continue;
        }
        const nlohmann::json piece = nlohmann::json::parse(line);
        line.clear();
        const int64_t samples = piece.at("samples").get<int64_t>();
        if (samples < 0 || static_cast<size_t>(samples) * sizeof(float) > audio.size())
            throw std::runtime_error("the piece is larger than the block of audio");
        if (static_cast<size_t>(pieces_of(samples)) * sizeof(float) > output.size())
            throw std::runtime_error("the piece gives more numbers than the output block holds");
        const auto began = std::chrono::steady_clock::now();
        const int64_t count =
            vad.run(static_cast<const float *>(audio.data()), samples, static_cast<float *>(output.data()));
        const double took = seconds_since(began);
        asked++;
        numbers += count;
        seconds += took;
        worker::send_reply({{"count", count}, {"seconds", took}});
    }
    worker::send_result({{"pieces", asked}, {"count", numbers}, {"seconds", seconds}});
    return 0;
}

} // namespace vsg::gpu
