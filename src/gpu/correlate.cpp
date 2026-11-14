#include "gpu/correlate.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/input.h"

// Every step below is the Python app's, in its order and with its operations:
// the same torch calls give the same numbers. Where Python takes a value off
// the GPU (.item()) and goes on in its own 64-bit floats, so does this.

namespace vsg::gpu {

namespace {

using torch::Tensor;

// Python's .item() on a 32-bit value: the same value as a 64-bit float.
double item(const Tensor &value) { return value.item<double>(); }

// ---------------------------------------------------------------- shared

// gpu_correlation.py, bandpass_mask: the bins of a real transform from
// 300 Hz to 6 kHz. Outside them phase says little and causes false peaks.
Tensor bandpass_mask(int64_t n_fft, int64_t rate, const torch::Device &device) {
    Tensor freqs = torch::fft::rfftfreq(n_fft, 1.0 / static_cast<double>(rate), torch::TensorOptions().device(device));
    return torch::bitwise_and(freqs.ge(300.0), freqs.le(6000.0));
}

struct Peak {
    double delay_ms = 0.0;
    int64_t index = 0;
};

// gpu_correlation.py, extract_peak: the strongest lag of the whole range.
Peak extract_peak(const Tensor &corr, int64_t n_fft, int64_t rate, bool peak_fit) {
    Tensor abs_corr = torch::abs(corr);
    const int64_t k = torch::argmax(abs_corr).item<int64_t>();
    // the second half of the result holds the negative lags
    double lag = static_cast<double>(k <= n_fft / 2 ? k : k - n_fft);
    if (peak_fit && k > 0 && k < abs_corr.size(0) - 1) {
        // a parabola through the peak and its two neighbours
        const double y1 = item(abs_corr[k - 1]);
        const double y2 = item(abs_corr[k]);
        const double y3 = item(abs_corr[k + 1]);
        const double denom = y1 - 2.0 * y2 + y3;
        if (std::fabs(denom) > 1e-12) {
            const double delta = 0.5 * (y1 - y3) / denom;
            if (-1.0 < delta && delta < 1.0) lag += delta;
        }
    }
    return {lag / static_cast<double>(rate) * 1000.0, k};
}

// gpu_correlation.py, scc_confidence: the peak against the two energies.
// Python writes the square root as `** 0.5`, which is the system's pow();
// sqrt is the exact one of the two (CLAUDE.md, crmath), so it is used here.
double scc_confidence(const Tensor &corr, int64_t peak, const Tensor &ref_n, const Tensor &tgt_n) {
    const double peak_value = item(torch::abs(corr[peak]));
    const double energy_ref = item(torch::sum(torch::pow(ref_n, 2)));
    const double energy_tgt = item(torch::sum(torch::pow(tgt_n, 2)));
    const double match = peak_value / (std::sqrt(energy_ref * energy_tgt) + 1e-9) * 100.0;
    // Python's min(100.0, max(0.0, match)), which turns "not a number" into 0
    const double at_least_zero = match > 0.0 ? match : 0.0;
    return at_least_zero < 100.0 ? at_least_zero : 100.0;
}

// gpu_correlation.py, psr_confidence: how far the peak stands above the rest
// (peak to sidelobe ratio), leaving out 100 samples each side of the peak.
// A ratio of 10 or less is noise (0), 20 or more is certain (100).
double psr_confidence(const Tensor &corr, int64_t peak) {
    constexpr int64_t exclude = 100;
    Tensor abs_corr = torch::abs(corr);
    const double peak_value = item(abs_corr[peak]);
    const int64_t n = abs_corr.size(0);
    Tensor mask = torch::ones({n}, torch::TensorOptions().dtype(torch::kBool).device(abs_corr.device()));
    mask.slice(0, std::max<int64_t>(0, peak - exclude), std::min(n, peak + exclude + 1)).fill_(false);
    Tensor sidelobes = abs_corr.index({mask});
    if (sidelobes.size(0) < 10) return 0.0;
    const double mean = item(sidelobes.mean());
    const double spread = item(sidelobes.std());
    if (spread < 1e-12) return 0.0;
    const double psr = (peak_value - mean) / spread;
    if (psr <= 10.0) return 0.0;
    if (psr >= 20.0) return 100.0;
    return (psr - 10.0) / 10.0 * 100.0;
}

// The transform size both methods use: the first power of two that holds
// every lag of the two windows. Python: 1 << (n - 1).bit_length().
int64_t transform_size(const Tensor &ref, const Tensor &tgt) {
    const int64_t n = ref.size(0) + tgt.size(0) - 1;
    return int64_t{1} << std::bit_width(static_cast<uint64_t>(n - 1));
}

struct Found {
    double delay_ms = 0.0;
    double confidence = 0.0;
};

// ---------------------------------------------------------------- methods

// methods/scc.py: plain cross-correlation of the two windows, each brought
// to zero mean and unit spread first.
Found find_scc(const Tensor &ref, const Tensor &tgt, int64_t rate, bool peak_fit) {
    Tensor ref_n = (ref - torch::mean(ref)) / (torch::std(ref) + 1e-9);
    Tensor tgt_n = (tgt - torch::mean(tgt)) / (torch::std(tgt) + 1e-9);
    const int64_t n_fft = transform_size(ref_n, tgt_n);
    Tensor r = torch::fft::rfft(ref_n, n_fft);
    Tensor t = torch::fft::rfft(tgt_n, n_fft);
    Tensor g = r * torch::conj(t);
    Tensor corr = torch::fft::irfft(g, n_fft);
    const Peak peak = extract_peak(corr, n_fft, rate, peak_fit);
    return {peak.delay_ms, scc_confidence(corr, peak.index, ref_n, tgt_n)};
}

// methods/gcc_phat.py: correlation by phase alone. Every kept bin is
// brought to length one, so loudness and tone no longer count.
Found find_gcc_phat(const Tensor &ref, const Tensor &tgt, int64_t rate) {
    const int64_t n_fft = transform_size(ref, tgt);
    Tensor r = torch::fft::rfft(ref, n_fft);
    Tensor t = torch::fft::rfft(tgt, n_fft);
    Tensor g = r * torch::conj(t);
    Tensor outside = torch::bitwise_not(bandpass_mask(n_fft, rate, ref.device()));
    const Tensor zero = torch::zeros({}, g.options());
    g.index_put_({outside}, zero);
    Tensor g_phat = g / (torch::abs(g) + 1e-9);
    g_phat.index_put_({outside}, zero); // 0 / 1e-9 is 0 already; Python sets it again
    Tensor corr = torch::fft::irfft(g_phat, n_fft);
    const Peak peak = extract_peak(corr, n_fft, rate, /*peak_fit=*/false);
    return {peak.delay_ms, psr_confidence(corr, peak.index)};
}

// ---------------------------------------------------------------- the task

enum class Method { Scc, GccPhat };

Method method_from_name(const std::string &name) {
    if (name == "scc") return Method::Scc;
    if (name == "gcc_phat") return Method::GccPhat;
    throw std::runtime_error("unknown correlation method " + name);
}

nlohmann::json read_request(const char *path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot read the request ") + path);
    std::stringstream text;
    text << in.rdbuf();
    return nlohmann::json::parse(text.str());
}

// null for a number JSON cannot hold
nlohmann::json number(double value) { return std::isfinite(value) ? nlohmann::json(value) : nlohmann::json(nullptr); }

} // namespace

int task_correlate(const char *request_path) {
    const nlohmann::json request = read_request(request_path);
    const int64_t rate = request.at("rate").get<int64_t>();
    const int64_t window = request.at("window").get<int64_t>();
    const int64_t ref_samples = request.at("ref").at("samples").get<int64_t>();
    const int64_t tgt_samples = request.at("tgt").at("samples").get<int64_t>();
    const std::vector<int64_t> starts = request.at("starts").get<std::vector<int64_t>>();
    const std::vector<std::string> names = request.at("methods").get<std::vector<std::string>>();
    const bool scc_peak_fit = request.value("scc_peak_fit", false);
    if (rate <= 0 || window <= 0 || ref_samples < 0 || tgt_samples < 0) throw std::runtime_error("the request's sizes are not valid");
    if (names.empty()) throw std::runtime_error("the request names no method");
    std::vector<Method> methods;
    for (const std::string &name : names) methods.push_back(method_from_name(name));
    for (const int64_t start : starts) {
        if (start < 0 || start > ref_samples - window || start > tgt_samples - window)
            throw std::runtime_error("a window at sample " + std::to_string(start) + " does not fit the audio");
    }

    // torch reads its memory limit once, when it first touches the card. An
    // explicit setting in the environment wins.
    if (request.contains("memory_share")) {
        const double share = request.at("memory_share").get<double>();
        if (!(share > 0.0 && share <= 1.0)) throw std::runtime_error("memory_share must be above 0 and at most 1");
        ::setenv("PYTORCH_ALLOC_CONF", ("per_process_memory_fraction:" + std::to_string(share)).c_str(), /*overwrite=*/0);
    }

    const Input ref_input(request.at("ref").at("path").get<std::string>(), static_cast<size_t>(ref_samples) * sizeof(float));
    const Input tgt_input(request.at("tgt").at("path").get<std::string>(), static_cast<size_t>(tgt_samples) * sizeof(float));
    // torch wants a pointer it could write through; the windows are only read
    float *ref_pcm = const_cast<float *>(static_cast<const float *>(ref_input.data()));
    float *tgt_pcm = const_cast<float *>(static_cast<const float *>(tgt_input.data()));

    torch::NoGradGuard no_grad;
    // As the Python app: the GPU when there is one, the CPU when not.
    const bool on_gpu = torch::cuda::is_available();
    const torch::Device device(on_gpu ? torch::kCUDA : torch::kCPU);
    if (!on_gpu) worker::send_log("warning", "torch reports no usable GPU: correlating on the CPU");

    std::vector<std::vector<double>> delays(methods.size()), confidences(methods.size());
    const size_t report_every = std::max<size_t>(1, starts.size() / 100);
    for (size_t i = 0; i < starts.size(); i++) {
        const Tensor ref = torch::from_blob(ref_pcm + starts[i], {window}, torch::kFloat32).to(device);
        const Tensor tgt = torch::from_blob(tgt_pcm + starts[i], {window}, torch::kFloat32).to(device);
        for (size_t m = 0; m < methods.size(); m++) {
            const Found found = methods[m] == Method::Scc ? find_scc(ref, tgt, rate, scc_peak_fit) : find_gcc_phat(ref, tgt, rate);
            delays[m].push_back(found.delay_ms);
            confidences[m].push_back(found.confidence);
        }
        if ((i + 1) % report_every == 0) worker::send_progress(static_cast<double>(i + 1) / static_cast<double>(starts.size()));
    }

    nlohmann::json runs = nlohmann::json::array();
    for (size_t m = 0; m < methods.size(); m++) {
        nlohmann::json delay_ms = nlohmann::json::array(), confidence = nlohmann::json::array();
        for (const double value : delays[m]) delay_ms.push_back(number(value));
        for (const double value : confidences[m]) confidence.push_back(number(value));
        runs.push_back({{"method", names[m]}, {"delay_ms", delay_ms}, {"confidence", confidence}});
    }
    worker::send_result({{"device", on_gpu ? "cuda" : "cpu"}, {"runs", runs}});
    return 0;
}

} // namespace vsg::gpu
