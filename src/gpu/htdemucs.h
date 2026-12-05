// HTDemucs: the Demucs v4 separation network (drums, bass, other, vocals),
// written on torch C++ from the Python model the app used through
// audio-separator (demucs/htdemucs.py, hdemucs.py, demucs.py, transformer.py,
// spec.py). Every step is the Python model's, with the same torch calls, so
// that the same weights and the same audio give the same numbers.
//
// The network has two branches that meet in the middle: one works on the
// spectrogram of the audio (which frequencies sound when), one on the
// waveform itself. Each branch squeezes its input through four encoder
// layers, a transformer lets the two exchange what they found, and four
// decoder layers on each side build the four stems back up; the two
// branches' stems are added.
//
// Built from the weights file alone: the file names the model's settings
// (checkpoint.h). Settings this code does not implement (the installed
// htdemucs uses none of them) stop with an error that names the setting.

#ifndef VSG_GPU_HTDEMUCS_H
#define VSG_GPU_HTDEMUCS_H

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <torch/torch.h>

#include "gpu/checkpoint.h"

namespace vsg::gpu {

class HTDemucs {
  public:
    // Throws std::runtime_error when the file is not an HTDemucs this code can run.
    HTDemucs(const Checkpoint &file, const torch::Device &device);

    // mix: (batch, 2 channels, samples), at most segment_samples() long.
    // Returns (batch, stems, 2, samples). When taps is given, the value after
    // each stage is added to it under the stage's name (for comparing with
    // the Python model stage by stage).
    torch::Tensor forward(const torch::Tensor &mix,
                          std::vector<std::pair<std::string, torch::Tensor>> *taps = nullptr) const;

    const std::vector<std::string> &sources() const { return sources_; }
    int64_t samplerate() const { return samplerate_; }
    // The length the model was trained on: segment (a fraction of seconds)
    // times the sample rate, cut to a whole number as Python's int() does.
    int64_t segment_samples() const { return segment_num_ * samplerate_ / segment_den_; }
    const torch::Device &device() const { return device_; }
    int64_t audio_channels() const { return audio_channels_; }

  private:
    torch::Device device_;
    std::map<std::string, torch::Tensor> weights_;
    std::vector<std::string> sources_;
    int64_t audio_channels_ = 2, channels_ = 48, growth_ = 2, nfft_ = 4096, depth_ = 4;
    int64_t kernel_size_ = 8, stride_ = 4, context_ = 1, context_enc_ = 0, norm_starts_ = 4, norm_groups_ = 4;
    int64_t dconv_mode_ = 1, dconv_depth_ = 2, bottom_channels_ = 0;
    int64_t t_layers_ = 5, t_heads_ = 8;
    double freq_emb_ = 0.2, emb_scale_ = 10, t_max_period_ = 10000.0, t_weight_pos_embed_ = 1.0;
    int64_t samplerate_ = 44100, segment_num_ = 10, segment_den_ = 1;

    const torch::Tensor &w(const std::string &name) const;
    bool has(const std::string &name) const { return weights_.contains(name); }
    torch::Tensor norm(const torch::Tensor &x, const std::string &name, int64_t groups) const;
    torch::Tensor dconv(torch::Tensor x, const std::string &name) const;
    torch::Tensor encode(torch::Tensor x, const std::string &name, bool freq) const;
    std::pair<torch::Tensor, torch::Tensor> decode(torch::Tensor x, const torch::Tensor &skip, int64_t length,
                                                   const std::string &name, bool freq, bool last) const;
    torch::Tensor spec(const torch::Tensor &x) const;
    torch::Tensor ispec(torch::Tensor z, int64_t length) const;
    torch::Tensor self_layer(torch::Tensor x, const std::string &name) const;
    torch::Tensor cross_layer(const torch::Tensor &q, const torch::Tensor &k, const std::string &name,
                              std::vector<std::pair<std::string, torch::Tensor>> *taps = nullptr) const;
    using Taps = std::vector<std::pair<std::string, torch::Tensor>>;
    std::pair<torch::Tensor, torch::Tensor> cross_transformer(torch::Tensor x, torch::Tensor xt, Taps *taps) const;
};

} // namespace vsg::gpu

#endif
