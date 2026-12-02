#include "gpu/correlate.h"

#include <algorithm>
#include <bit>
#include <chrono>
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

#include "base/crmath.h"
#include "base/worker_protocol.h"
#include "gpu/input.h"

// Every step below is the Python app's, in its order and with its operations:
// the same torch calls give the same numbers. Where Python takes a value off
// the GPU (.item()) and goes on in its own 64-bit floats, so does this.

namespace vsg::gpu {

namespace {

using torch::Tensor;

// Python's .item() on a 32-bit value: the same value as a 64-bit float.
double item(const Tensor &value) {
    return value.item<double>();
}

// ---------------------------------------------------------------- shared

// Python's min(100.0, max(0.0, value)), which turns "not a number" into 0.
double percent(double value) {
    const double at_least_zero = value > 0.0 ? value : 0.0;
    return at_least_zero < 100.0 ? at_least_zero : 100.0;
}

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
    return percent(peak_value / (std::sqrt(energy_ref * energy_tgt) + 1e-9) * 100.0);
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

// gpu_correlation.py, extract_peak_feature: the peak of a correlation of two
// feature curves (one value per 512 samples), searched over half their
// length to each side. The confidence is how far the peak stands above the
// middle value (prominence) and above the next best away from it
// (uniqueness).
struct Found {
    double delay_ms = 0.0;
    double confidence = 0.0;
};

Found extract_peak_feature(const Tensor &corr, int64_t n_fft, int64_t max_delay_frames, double frame_rate);

// The transform size the methods use: the first power of two that holds
// every lag of the two windows. Python: 1 << (n - 1).bit_length().
int64_t transform_size(const Tensor &ref, const Tensor &tgt) {
    const int64_t n = ref.size(0) + tgt.size(0) - 1;
    return int64_t{1} << std::bit_width(static_cast<uint64_t>(n - 1));
}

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

// methods/gcc_scot.py: as GCC-PHAT, but each bin is weighed by how strong
// both signals are there (the geometric mean of their powers), which trusts
// a bin less when one signal is mostly noise in it.
Found find_gcc_scot(const Tensor &ref, const Tensor &tgt, int64_t rate) {
    const int64_t n_fft = transform_size(ref, tgt);
    Tensor r = torch::fft::rfft(ref, n_fft);
    Tensor t = torch::fft::rfft(tgt, n_fft);
    Tensor g = r * torch::conj(t);
    Tensor outside = torch::bitwise_not(bandpass_mask(n_fft, rate, ref.device()));
    const Tensor zero = torch::zeros({}, g.options());
    g.index_put_({outside}, zero);
    Tensor r_power = torch::pow(torch::abs(r), 2);
    Tensor t_power = torch::pow(torch::abs(t), 2);
    Tensor weight = torch::sqrt(r_power * t_power) + 1e-9;
    Tensor g_scot = g / weight;
    g_scot.index_put_({outside}, zero);
    Tensor corr = torch::fft::irfft(g_scot, n_fft);
    const Peak peak = extract_peak(corr, n_fft, rate, /*peak_fit=*/false);
    return {peak.delay_ms, psr_confidence(corr, peak.index)};
}

// methods/gcc_whiten.py: each signal's own bins are brought to length one
// before the two are multiplied, so differences in tone between the two
// tracks do not count.
Found find_gcc_whiten(const Tensor &ref, const Tensor &tgt, int64_t rate) {
    const int64_t n_fft = transform_size(ref, tgt);
    Tensor r = torch::fft::rfft(ref, n_fft);
    Tensor t = torch::fft::rfft(tgt, n_fft);
    Tensor outside = torch::bitwise_not(bandpass_mask(n_fft, rate, ref.device()));
    const Tensor zero = torch::zeros({}, r.options());
    r.index_put_({outside}, zero);
    t.index_put_({outside}, zero);
    Tensor r_white = r / (torch::abs(r) + 1e-9);
    Tensor t_white = t / (torch::abs(t) + 1e-9);
    r_white.index_put_({outside}, zero);
    t_white.index_put_({outside}, zero);
    Tensor g_white = r_white * torch::conj(t_white);
    Tensor corr = torch::fft::irfft(g_white, n_fft);
    const Peak peak = extract_peak(corr, n_fft, rate, /*peak_fit=*/false);
    return {peak.delay_ms, psr_confidence(corr, peak.index)};
}

// ---------------------------------------------------------------- features
//
// The last two methods do not correlate the sound itself but a curve made
// from it: one value for every 512 samples. The Python app makes these with
// torchaudio's Spectrogram and MelSpectrogram; torchaudio is Python, so its
// steps are written out here (torchaudio 2.11, functional/functional.py:
// spectrogram, melscale_fbanks).

constexpr int64_t kFrame = 2048; // samples per slice of the spectrogram
constexpr int64_t kHop = 512;    // samples from one slice to the next
constexpr int64_t kMels = 64;

// What torchaudio prepares once per transform, on the CPU, and then moves
// to the card.
struct FeatureTables {
    Tensor window; // the Hann window of a slice
    Tensor mel;    // (kFrame / 2 + 1, kMels): the mel filter bank, for the spectrogram method
};

// torchaudio.functional.melscale_fbanks with the "htk" scale and no norm:
// triangles evenly spaced in mel from 0 Hz to half the sample rate.
Tensor mel_filter_bank(int64_t rate) {
    const int64_t n_freqs = kFrame / 2 + 1;
    Tensor all_freqs = torch::linspace(0, rate / 2, n_freqs);
    // _hz_to_mel on plain numbers. Python takes the system's log10; the
    // correctly rounded one gives the same value on every machine (and the
    // same as Python's here for every usual sample rate).
    auto hz_to_mel = [](double hz) { return 2595.0 * cr::log10(1.0 + (hz / 700.0)); };
    const double m_min = hz_to_mel(0.0);
    const double m_max = hz_to_mel(static_cast<double>(rate / 2));
    Tensor m_pts = torch::linspace(m_min, m_max, kMels + 2);
    // _mel_to_hz
    Tensor f_pts = torch::mul(torch::pow(torch::Scalar(10.0), torch::div(m_pts, 2595.0)) - 1.0, 700.0);
    // _create_triangular_filterbank
    Tensor f_diff = f_pts.slice(0, 1) - f_pts.slice(0, 0, -1);
    Tensor slopes = f_pts.unsqueeze(0) - all_freqs.unsqueeze(1);
    Tensor zero = torch::zeros({1});
    Tensor down_slopes = torch::mul(slopes.slice(1, 0, -2), -1.0) / f_diff.slice(0, 0, -1);
    Tensor up_slopes = slopes.slice(1, 2) / f_diff.slice(0, 1);
    return torch::max(zero, torch::min(down_slopes, up_slopes));
}

// real: the float type of the run. The tables are always worked out in 32
// bits, as torchaudio does; a 64-bit run gets those same values widened
// (what torchaudio's own .double() gives).
FeatureTables make_feature_tables(int64_t rate, const torch::Device &device, bool with_mel, torch::Dtype real) {
    FeatureTables tables;
    tables.window = torch::hann_window(kFrame).to(device).to(real);
    if (with_mel) tables.mel = mel_filter_bank(rate).to(device).to(real);
    return tables;
}

// torchaudio.functional.spectrogram for one signal: slices of 2,048 samples
// every 512, each under a Hann window, the signal mirrored at both ends so
// the first slice is centred on the first sample; the strength of every
// frequency in every slice (power 1), or its square (power 2).
Tensor spectrogram(const Tensor &wave, const Tensor &window, double power) {
    namespace F = torch::nn::functional;
    const int64_t length = wave.size(0);
    Tensor input = wave.reshape({-1, length});
    // torch.stft pads here, in Python, before the transform itself
    input = F::pad(input.view({1, 1, length}), F::PadFuncOptions({kFrame / 2, kFrame / 2}).mode(torch::kReflect));
    input = input.view({1, input.size(-1)});
    Tensor spec = torch::stft(input, kFrame, kHop, kFrame, window, /*normalized=*/false, /*onesided=*/true,
                              /*return_complex=*/true);
    spec = spec.reshape({spec.size(-2), spec.size(-1)});
    if (power == 1.0) return spec.abs();
    return spec.abs().pow(power);
}

// A curve brought to zero mean and unit spread.
Tensor normalised(const Tensor &curve) {
    return (curve - torch::mean(curve)) / (torch::std(curve) + 1e-9);
}

// The end both feature methods share: GCC-PHAT on the two curves.
Found correlate_curves(const Tensor &ref_curve, const Tensor &tgt_curve, int64_t rate) {
    const double frame_rate = static_cast<double>(rate) / static_cast<double>(kHop); // curve values per second
    const int64_t max_delay_frames = std::min(ref_curve.size(0), tgt_curve.size(0)) / 2;
    const int64_t n_fft = transform_size(ref_curve, tgt_curve);
    Tensor r = torch::fft::rfft(ref_curve, n_fft);
    Tensor t = torch::fft::rfft(tgt_curve, n_fft);
    Tensor g = r * torch::conj(t);
    Tensor g_phat = g / (torch::abs(g) + 1e-9);
    Tensor corr = torch::fft::irfft(g_phat, n_fft);
    return extract_peak_feature(corr, n_fft, max_delay_frames, frame_rate);
}

// methods/onset.py: the curve is how much louder each slice is than the one
// before, summed over the frequencies that rose (where things start:
// a word, a hit, a note).
Found find_onset(const Tensor &ref, const Tensor &tgt, int64_t rate, const FeatureTables &tables) {
    auto flux = [&](const Tensor &wave) {
        Tensor spec = spectrogram(wave, tables.window, 1.0);
        return torch::clamp(torch::diff(spec, 1, -1), torch::Scalar(0), std::nullopt).mean(std::vector<int64_t>{0});
    };
    return correlate_curves(normalised(flux(ref)), normalised(flux(tgt)), rate);
}

// methods/spectrogram.py: the curve is the mean loudness in dB over 64 mel
// bands of each slice, against the loudest value of the window.
Found find_spectrogram(const Tensor &ref, const Tensor &tgt, int64_t rate, const FeatureTables &tables) {
    auto loudness = [&](const Tensor &wave) {
        Tensor spec = spectrogram(wave, tables.window, 2.0);
        Tensor mel = torch::matmul(spec.transpose(-1, -2), tables.mel).transpose(-1, -2);
        Tensor db = torch::mul(torch::log10(mel.clamp(torch::Scalar(1e-10), std::nullopt)), 10.0);
        db = db - db.max();
        return db.mean(std::vector<int64_t>{0});
    };
    return correlate_curves(normalised(loudness(ref)), normalised(loudness(tgt)), rate);
}

Found extract_peak_feature(const Tensor &corr, int64_t n_fft, int64_t max_delay_frames, double frame_rate) {
    // the lags from -max to +max, in order
    Tensor search = torch::cat({corr.slice(0, n_fft - max_delay_frames), corr.slice(0, 0, max_delay_frames + 1)});
    Tensor abs_search = torch::abs(search);
    const int64_t k = torch::argmax(abs_search).item<int64_t>();
    const double lag = static_cast<double>(k - max_delay_frames);
    const double delay_ms = lag / frame_rate * 1000.0;

    const double peak_value = item(abs_search[k]);
    const double median = item(torch::median(abs_search));
    const int64_t length = abs_search.size(0);
    const int64_t neighbor = std::max<int64_t>(1, length / 100);
    Tensor mask = torch::ones_like(abs_search, torch::TensorOptions().dtype(torch::kBool));
    mask.slice(0, std::max<int64_t>(0, k - neighbor), std::min(length, k + neighbor + 1)).fill_(false);
    const double second_best = mask.any().item<bool>() ? item(abs_search.index({mask}).max()) : median;
    const double prominence = peak_value / (median + 1e-9);
    const double uniqueness = peak_value / (second_best + 1e-9);
    return {delay_ms, percent((prominence * 5.0 + uniqueness * 8.0) / 2.0)};
}

// ---------------------------------------------------------------- the task

enum class Method { Scc, GccPhat, GccScot, GccWhiten, Onset, Spectrogram };

Method method_from_name(const std::string &name) {
    if (name == "scc") return Method::Scc;
    if (name == "gcc_phat") return Method::GccPhat;
    if (name == "gcc_scot") return Method::GccScot;
    if (name == "gcc_whiten") return Method::GccWhiten;
    if (name == "onset") return Method::Onset;
    if (name == "spectrogram") return Method::Spectrogram;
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
nlohmann::json number(double value) {
    return std::isfinite(value) ? nlohmann::json(value) : nlohmann::json(nullptr);
}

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
    const torch::Dtype real = request.value("float64", false) ? torch::kFloat64 : torch::kFloat32;
    if (rate <= 0 || window <= 0 || ref_samples < 0 || tgt_samples < 0)
        throw std::runtime_error("the request's sizes are not valid");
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
        ::setenv("PYTORCH_ALLOC_CONF", ("per_process_memory_fraction:" + std::to_string(share)).c_str(),
                 /*overwrite=*/0);
    }

    const Input ref_input(request.at("ref").at("path").get<std::string>(),
                          static_cast<size_t>(ref_samples) * sizeof(float));
    const Input tgt_input(request.at("tgt").at("path").get<std::string>(),
                          static_cast<size_t>(tgt_samples) * sizeof(float));
    // torch wants a pointer it could write through; the windows are only read
    float *ref_pcm = const_cast<float *>(static_cast<const float *>(ref_input.data()));
    float *tgt_pcm = const_cast<float *>(static_cast<const float *>(tgt_input.data()));

    torch::NoGradGuard no_grad;
    // As the Python app: the GPU when there is one, the CPU when not.
    const bool on_gpu = torch::cuda::is_available();
    const torch::Device device(on_gpu ? torch::kCUDA : torch::kCPU);
    if (!on_gpu) worker::send_log("warning", "torch reports no usable GPU: correlating on the CPU");

    // the tables of the feature methods, made once
    const bool onset = std::ranges::find(methods, Method::Onset) != methods.end();
    const bool mel = std::ranges::find(methods, Method::Spectrogram) != methods.end();
    const FeatureTables tables = onset || mel ? make_feature_tables(rate, device, mel, real) : FeatureTables();

    auto find = [&](Method method, const Tensor &ref, const Tensor &tgt) {
        switch (method) {
        case Method::Scc: return find_scc(ref, tgt, rate, scc_peak_fit);
        case Method::GccPhat: return find_gcc_phat(ref, tgt, rate);
        case Method::GccScot: return find_gcc_scot(ref, tgt, rate);
        case Method::GccWhiten: return find_gcc_whiten(ref, tgt, rate);
        case Method::Onset: return find_onset(ref, tgt, rate, tables);
        case Method::Spectrogram: return find_spectrogram(ref, tgt, rate, tables);
        }
        throw std::logic_error("a method without its code");
    };

    std::vector<std::vector<double>> delays(methods.size()), confidences(methods.size());
    std::vector<double> seconds(methods.size(), 0.0);
    const size_t report_every = std::max<size_t>(1, starts.size() / 100);
    for (size_t i = 0; i < starts.size(); i++) {
        // (the samples are 32-bit; a 64-bit run widens them, which changes no value)
        const Tensor ref = torch::from_blob(ref_pcm + starts[i], {window}, torch::kFloat32).to(device).to(real);
        const Tensor tgt = torch::from_blob(tgt_pcm + starts[i], {window}, torch::kFloat32).to(device).to(real);
        for (size_t m = 0; m < methods.size(); m++) {
            const auto began = std::chrono::steady_clock::now();
            const Found found =
                find(methods[m], ref, tgt); // (ends by reading values off the card, so the time is whole)
            seconds[m] += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
            delays[m].push_back(found.delay_ms);
            confidences[m].push_back(found.confidence);
        }
        if ((i + 1) % report_every == 0)
            worker::send_progress(static_cast<double>(i + 1) / static_cast<double>(starts.size()));
    }

    nlohmann::json runs = nlohmann::json::array();
    for (size_t m = 0; m < methods.size(); m++) {
        nlohmann::json delay_ms = nlohmann::json::array(), confidence = nlohmann::json::array();
        for (const double value : delays[m]) delay_ms.push_back(number(value));
        for (const double value : confidences[m]) confidence.push_back(number(value));
        runs.push_back(
            {{"method", names[m]}, {"delay_ms", delay_ms}, {"confidence", confidence}, {"seconds", seconds[m]}});
    }
    worker::send_result({{"device", on_gpu ? "cuda" : "cpu"}, {"runs", runs}});
    return 0;
}

} // namespace vsg::gpu
