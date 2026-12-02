#include "gpu/separate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/checkpoint.h"
#include "gpu/htdemucs.h"
#include "gpu/input.h"
#include "gpu/output.h"

namespace vsg::gpu {

namespace {

using torch::Tensor;

// The library's defaults for a Demucs model, which the Python app never changes.
constexpr int64_t kShifts = 2;    // runs of the model, each on the mix moved by a different amount
constexpr double kOverlap = 0.25; // how much of a segment the next one covers again
constexpr float kPeak = 0.9f;     // a stem louder than this is lowered to it
constexpr float kSilent = 1e-6f;  // a stem that peaks below this is not written by the library

// How far each run moves the mix, in samples, out of at most `most`. The
// Python library draws these at random (random.randint(0, most)), so its
// answer differs from run to run; here they are spread evenly, the same
// every time: 0 and a quarter second for the two runs.
int64_t shift_of(int64_t run, int64_t most) {
    return run * most / kShifts;
}

// apply.py, TensorChunk.padded: `length` samples of `whole` from `offset`,
// widened to `target` samples about their middle. The extra samples are the
// real ones on either side as far as `whole` has them, zeros beyond.
Tensor padded(const Tensor &whole, int64_t offset, int64_t length, int64_t target) {
    const int64_t total = whole.size(-1), delta = target - length;
    const int64_t start = offset - delta / 2, end = start + target;
    const int64_t from = std::max<int64_t>(0, start), to = std::min(total, end);
    return torch::constant_pad_nd(whole.slice(-1, from, to), {from - start, end - to});
}

struct Progress {
    int64_t done = 0, total = 1;
    void step() {
        done++;
        vsg::worker::send_progress(static_cast<double>(done) / static_cast<double>(total));
    }
};

int64_t stride_of(const HTDemucs &model) {
    return static_cast<int64_t>((1 - kOverlap) * static_cast<double>(model.segment_samples()));
}

// How many times the model runs for a window of that many samples.
int64_t runs_for(const HTDemucs &model, int64_t samples) {
    const int64_t most = model.samplerate() / 2, stride = stride_of(model);
    int64_t runs = 0;
    for (int64_t k = 0; k < kShifts; k++) runs += (samples + most - shift_of(k, most) + stride - 1) / stride;
    return runs;
}

// apply.py, apply_model with split: the model over `length` samples of
// `whole` from `offset`, a segment at a time, the segments' answers blended.
// whole is on the CPU and so is the answer; only a segment at a time is on
// the model's device.
Tensor apply_split(const HTDemucs &model, const Tensor &whole, int64_t offset, int64_t length, Progress &progress) {
    const torch::Device device = model.device();
    const int64_t segment = model.segment_samples(), stride = stride_of(model);
    const int64_t stems = static_cast<int64_t>(model.sources().size());
    Tensor out = torch::zeros({whole.size(0), stems, whole.size(1), length});
    Tensor sum_weight = torch::zeros({length});
    // A triangle: 1 at the ends of a segment, most in its middle.
    const torch::TensorOptions on = torch::TensorOptions().device(device);
    Tensor weight =
        torch::cat({torch::arange(1, segment / 2 + 1, on), torch::arange(segment - segment / 2, 0, -1, on)});
    weight = torch::pow(weight / weight.max(), 1.0);
    for (int64_t at = 0; at < length; at += stride) {
        const int64_t chunk = std::min(length - at, segment);
        Tensor answer = model.forward(padded(whole, offset + at, chunk, segment).to(device));
        // utils.py, center_trim: back to the chunk's own samples
        if (const int64_t delta = segment - chunk) answer = answer.slice(-1, delta / 2, segment - (delta - delta / 2));
        out.slice(-1, at, at + chunk) += (weight.slice(0, 0, chunk) * answer).to(torch::kCPU);
        sum_weight.slice(0, at, at + chunk) += weight.slice(0, 0, chunk).to(torch::kCPU);
        progress.step();
    }
    out /= sum_weight;
    return out;
}

// apply.py, apply_model with shifts, for a bag of one model: mix is
// (1, channels, samples) on the CPU; the answer (1, stems, channels, samples).
Tensor apply_model(const HTDemucs &model, const Tensor &mix, Progress &progress) {
    const int64_t length = mix.size(-1), most = model.samplerate() / 2;
    const Tensor padded_mix = padded(mix, 0, length, length + 2 * most);
    Tensor out;
    for (int64_t k = 0; k < kShifts; k++) {
        const int64_t offset = shift_of(k, most);
        const Tensor shifted = apply_split(model, padded_mix, offset, length + most - offset, progress);
        const Tensor piece = shifted.slice(-1, most - offset, length + most - offset);
        // (Python starts both sums from the number 0, which is an addition of its own)
        if (k == 0)
            out = torch::add(piece, 0);
        else
            out += piece;
    }
    out /= kShifts;
    return torch::add(out, 0);
}

struct Failure {
    std::string reason, stem;
};

// What the library and the app do with the stems of one window once the
// model has given them (demucs_separator.py separate, common_separator.py
// write_audio_pydub, and the app's worker script reading the files back).
// stems: one stem after another in the model's order, each its left channel
// then its right, `samples` each. They are changed in place. mono gets the
// answer. peaks: every stem's largest sample before it is lowered.
std::optional<Failure> finish_stems(float *stems, const std::vector<std::string> &sources, int64_t samples,
                                    bool vocals_wanted, std::vector<float> &mono, nlohmann::json &peaks) {
    // The library writes the stems in this order, and the app adds the ones
    // that are not vocals in the order they were written.
    static const std::array<const char *, 4> order = {"bass", "drums", "other", "vocals"};
    const size_t count = static_cast<size_t>(samples);
    mono.assign(count, 0.0f);
    bool first = true;
    for (const char *name : order) {
        const auto found = std::find(sources.begin(), sources.end(), name);
        float *wave = stems + (found - sources.begin()) * 2 * samples; // (found: checked when the model was loaded)
        // spec_utils.normalize: the largest sample, with numpy's rule that one
        // number that is not a number makes the largest not a number
        float peak = 0.0f;
        bool finite = true;
        for (size_t i = 0; i < 2 * count; i++) {
            const float size = std::fabs(wave[i]);
            if (std::isnan(size)) finite = false;
            if (size > peak) peak = size;
        }
        if (!finite || std::isinf(peak)) return Failure{"not_finite", name};
        peaks[name] = peak;
        if (peak > kPeak) {
            const float scale = kPeak / peak;
            for (size_t i = 0; i < 2 * count; i++) wave[i] *= scale;
            peak = 0.0f;
            for (size_t i = 0; i < 2 * count; i++) peak = std::max(peak, std::fabs(wave[i]));
        }
        const bool wanted = vocals_wanted == (std::string(name) == "vocals");
        if (!wanted) continue;
        // A stem this quiet is not written, and the app then finds no file.
        if (peak < kSilent) return Failure{"silent_stem", name};
        // Cut to 16 bits (towards zero), written as a 32-bit file with the
        // 16 bits on top, read back as that over 2^31, the two channels
        // averaged: (left + right) / 65536, exactly.
        const float *left = wave, *right = wave + count;
        for (size_t i = 0; i < count; i++) {
            const int32_t l = static_cast<int16_t>(left[i] * 32767.0f), r = static_cast<int16_t>(right[i] * 32767.0f);
            const float value = static_cast<float>(l + r) / 65536.0f;
            mono[i] = first ? value : mono[i] + value;
        }
        first = false;
    }
    return std::nullopt;
}

nlohmann::json read_request(const char *path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot read the request ") + path);
    return nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
}

} // namespace

int task_separate(const char *request_path) {
    const nlohmann::json request = read_request(request_path);
    const int64_t samples = request.at("input").at("samples").get<int64_t>();
    const std::string target = request.at("target").get<std::string>();
    if (target != "vocals" && target != "instrumental") throw std::runtime_error("unknown target " + target);
    const bool vocals_wanted = target == "vocals";
    if (request.contains("memory_share"))
        ::setenv("PYTORCH_ALLOC_CONF",
                 ("per_process_memory_fraction:" + std::to_string(request.at("memory_share").get<double>())).c_str(),
                 0);

    struct Window {
        int64_t start, end, from, to;
    };
    std::vector<Window> windows;
    for (const nlohmann::json &w : request.at("windows")) {
        const Window window{w.at("start").get<int64_t>(), w.at("end").get<int64_t>(), w.at("from").get<int64_t>(),
                            w.at("to").get<int64_t>()};
        if (window.from < 0 || window.from > window.start || window.start >= window.end || window.end > window.to ||
            window.to > samples)
            throw std::runtime_error("a window of the request does not lie in the signal");
        windows.push_back(window);
    }

    // The mean and the spread of a window are sums over millions of numbers
    // taken on the CPU, and torch splits such a sum between its threads:
    // with one thread, as the Python app's worker runs, the split is always
    // the same.
    torch::set_num_threads(1);
    torch::NoGradGuard no_grad;
    const Input input(request.at("input").at("path").get<std::string>(), static_cast<size_t>(samples) * sizeof(float));
    Output output(request.at("output").get<std::string>(), static_cast<size_t>(samples) * sizeof(float));
    const auto *signal = static_cast<const float *>(input.data());
    auto *answer = static_cast<float *>(output.data());

    // For checks: the stems of the one window as given, in place of running the model.
    const bool stems_given = request.contains("stems");
    std::optional<Checkpoint> file;
    std::optional<HTDemucs> model;
    std::vector<std::string> sources = {"drums", "bass", "other", "vocals"};
    const torch::Device device(torch::cuda::is_available() ? torch::kCUDA : torch::kCPU);
    Progress progress;
    if (!stems_given) {
        file.emplace(request.at("weights").get<std::string>());
        model.emplace(*file, device);
        if (model->sources() != sources)
            throw std::runtime_error(
                "this model's stems are not drums, bass, other and vocals: the app cannot name them");
        progress.total = 0;
        for (const Window &w : windows) progress.total += runs_for(*model, w.to - w.from);
    } else if (windows.size() != 1) {
        throw std::runtime_error("stems can be given for one window only");
    }

    nlohmann::json done = nlohmann::json::array(), failed = nullptr;
    std::vector<float> mono;
    for (size_t index = 0; index < windows.size() && failed.is_null(); index++) {
        const Window &w = windows[index];
        const int64_t length = w.to - w.from;
        const float *x = signal + w.from;
        Tensor stems; // (stems, 2, length), on the CPU, at the mix's own level
        if (stems_given) {
            const Input given(request.at("stems").get<std::string>(),
                              sources.size() * 2 * static_cast<size_t>(length) * sizeof(float));
            stems = torch::from_blob(const_cast<void *>(given.data()),
                                     {static_cast<int64_t>(sources.size()), 2, length}, torch::kFloat32)
                        .clone();
        } else {
            // The library refuses a file of nothing but zeros.
            if (std::all_of(x, x + length, [](float v) { return v == 0.0f; })) {
                failed = {{"window", index}, {"reason", "silent_input"}};
                break;
            }
            // demucs_separator.py, demix_demucs: the one channel twice, to mean 0 and spread 1
            const Tensor one = torch::from_blob(const_cast<float *>(x), {length}, torch::kFloat32);
            Tensor mix = torch::stack({one, one});
            const Tensor ref = mix.mean(0);
            const Tensor mean = ref.mean(), spread = ref.std();
            const float spread_value = spread.item<float>();
            // (Python divides by the spread of 0 all the same; a check inside the model then fails on
            // the numbers that are not numbers, and the separation with it)
            if (!(spread_value > 0) || !std::isfinite(spread_value) || !std::isfinite(mean.item<float>())) {
                failed = {{"window", index}, {"reason", "flat_input"}};
                break;
            }
            mix = (mix - mean) / spread;
            stems = apply_model(*model, mix.unsqueeze(0), progress)[0];
            stems = (stems * spread + mean).contiguous();
        }
        if (request.contains("stems_dir")) {
            const std::string path =
                request.at("stems_dir").get<std::string>() + "/window" + std::to_string(index) + ".f32";
            std::ofstream written(path, std::ios::binary | std::ios::trunc);
            written.write(static_cast<const char *>(stems.data_ptr()), static_cast<std::streamsize>(stems.nbytes()));
            if (!written) throw std::runtime_error("cannot write " + path);
        }
        nlohmann::json peaks = nlohmann::json::object();
        if (const auto failure = finish_stems(stems.data_ptr<float>(), sources, length, vocals_wanted, mono, peaks)) {
            failed = {{"window", index}, {"reason", failure->reason}, {"stem", failure->stem}};
            break;
        }
        std::copy_n(mono.begin() + (w.start - w.from), w.end - w.start, answer + w.start);
        done.push_back({{"peaks", peaks}});
    }
    vsg::worker::send_result({{"device", !stems_given && device.is_cuda() ? "cuda" : "cpu"},
                              {"sources", sources},
                              {"failed", failed},
                              {"windows", done}});
    return 0;
}

} // namespace vsg::gpu
