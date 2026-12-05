#include "gpu/htdemucs.h"

#include <cmath>
#include <stdexcept>

#include "base/crmath.h"

namespace vsg::gpu {

namespace {

using torch::Tensor;
namespace F = torch::nn::functional;

[[noreturn]] void unsupported(const std::string &what) {
    throw std::runtime_error("this HTDemucs model is not one the app can run: " + what);
}

// A setting of the model, from the weights file.
const Value &setting(const Value &kwargs, const char *name) {
    const Value *v = kwargs.find(name);
    if (!v) unsupported(std::string("its weights file does not give ") + name);
    return *v;
}
int64_t whole(const Value &kwargs, const char *name) {
    const Value &v = setting(kwargs, name);
    if (v.kind == Value::Kind::Bool) return v.boolean;
    if (v.kind != Value::Kind::Int) unsupported(std::string(name) + " is not a whole number");
    return v.integer;
}
double real(const Value &kwargs, const char *name) {
    const Value &v = setting(kwargs, name);
    if (v.kind == Value::Kind::Int) return static_cast<double>(v.integer);
    if (v.kind != Value::Kind::Float) unsupported(std::string(name) + " is not a number");
    return v.number;
}
bool truth(const Value &kwargs, const char *name) {
    // Python's truth of the value: nothing, false, 0 and an empty list are false
    const Value &v = setting(kwargs, name);
    switch (v.kind) {
    case Value::Kind::None: return false;
    case Value::Kind::Bool: return v.boolean;
    case Value::Kind::Int: return v.integer != 0;
    case Value::Kind::Float: return v.number != 0;
    case Value::Kind::Text: return !v.text.empty();
    case Value::Kind::List:
    case Value::Kind::Tuple: return !v.items.empty();
    default: return true;
    }
}

// einops' rearrange for the two shapes the model moves between: channels
// first with frequency and time apart, and one row of tokens with the
// channels last.
Tensor to_tokens(const Tensor &x) { // "b c fr t1 -> b (t1 fr) c"
    return x.permute({0, 3, 2, 1}).reshape({x.size(0), x.size(3) * x.size(2), x.size(1)});
}
Tensor from_tokens(const Tensor &x, int64_t t1) { // "b (t1 fr) c -> b c fr t1"
    return x.reshape({x.size(0), t1, x.size(1) / t1, x.size(2)}).permute({0, 3, 2, 1});
}

// transformer.py, create_2d_sin_embedding: where a token is in frequency and
// in time, as sines and cosines. Worked out on the CPU, as there.
Tensor sin_embedding_2d(int64_t d_model, int64_t height, int64_t width, double max_period) {
    if (d_model % 4 != 0) unsupported("the transformer's width is not a multiple of 4");
    Tensor pe = torch::zeros({d_model, height, width});
    const int64_t d = d_model / 2;
    Tensor div_term =
        torch::exp(torch::arange(0.0, static_cast<double>(d), 2) * -(cr::log(max_period) / static_cast<double>(d)));
    Tensor pos_w = torch::arange(0.0, static_cast<double>(width)).unsqueeze(1);
    Tensor pos_h = torch::arange(0.0, static_cast<double>(height)).unsqueeze(1);
    pe.slice(0, 0, d, 2).copy_(torch::sin(pos_w * div_term).transpose(0, 1).unsqueeze(1).repeat({1, height, 1}));
    pe.slice(0, 1, d, 2).copy_(torch::cos(pos_w * div_term).transpose(0, 1).unsqueeze(1).repeat({1, height, 1}));
    pe.slice(0, d, d_model, 2).copy_(torch::sin(pos_h * div_term).transpose(0, 1).unsqueeze(2).repeat({1, 1, width}));
    pe.slice(0, d + 1, d_model, 2)
        .copy_(torch::cos(pos_h * div_term).transpose(0, 1).unsqueeze(2).repeat({1, 1, width}));
    return pe.unsqueeze(0);
}

// transformer.py, create_sin_embedding (shift 0): the same for the waveform
// branch, where a token has only a time. Worked out on the model's device.
Tensor sin_embedding(int64_t length, int64_t dim, const torch::Device &device, double max_period) {
    const torch::TensorOptions on = torch::TensorOptions().device(device);
    Tensor pos = torch::add(torch::arange(length, on).view({-1, 1, 1}), 0);
    const int64_t half_dim = dim / 2;
    Tensor adim = torch::arange(dim / 2, on).view({1, 1, -1});
    Tensor phase = torch::div(pos, torch::pow(torch::Scalar(max_period), torch::div(adim, half_dim - 1)));
    return torch::cat({torch::cos(phase), torch::sin(phase)}, -1);
}

} // namespace

HTDemucs::HTDemucs(const Checkpoint &file, const torch::Device &device) : device_(device) {
    // Attention is worked out with plain matrix products, not with the GPU
    // library's own attention kernel. The kernel gives other last digits
    // from one torch release to the next (2.12 and 2.14 differ); the plain
    // products give the same bytes in both, and the same as the Python model
    // with its two switches for that kernel turned off.
    at::globalContext().setSDPUseFlash(false);
    at::globalContext().setSDPUseMemEfficient(false);

    const Value &root = file.root();
    const Value *klass = root.find("klass"), *kwargs = root.find("kwargs"), *state = root.find("state");
    if (!klass || !kwargs || !state || klass->kind != Value::Kind::Global || klass->text != "demucs.htdemucs HTDemucs")
        unsupported("the weights file does not hold one");
    const Value &k = *kwargs;
    // What this code does not do, and the installed model does not ask for.
    if (!truth(k, "cac")) unsupported("cac is off");
    if (truth(k, "multi_freqs")) unsupported("multi_freqs is set");
    if (truth(k, "channels_time")) unsupported("channels_time is set");
    if (whole(k, "wiener_iters") != 0 || whole(k, "end_iters") != 0) unsupported("wiener_iters is set");
    if (!truth(k, "rewrite")) unsupported("rewrite is off");
    if (setting(k, "t_emb").text != "sin") unsupported("t_emb is not sin");
    if (whole(k, "t_sin_random_shift") != 0) unsupported("t_sin_random_shift is set");
    if (truth(k, "t_cross_first")) unsupported("t_cross_first is on");
    if (!truth(k, "t_norm_in") || truth(k, "t_group_norm") || !truth(k, "t_norm_first") || !truth(k, "t_norm_out"))
        unsupported("the transformer's norms are not the usual ones");
    if (!truth(k, "t_layer_scale") || !truth(k, "t_gelu")) unsupported("t_layer_scale or t_gelu is off");
    if (truth(k, "t_sparse_self_attn") || truth(k, "t_sparse_cross_attn")) unsupported("sparse attention is on");
    if (whole(k, "t_layers") <= 0) unsupported("it has no transformer");

    audio_channels_ = whole(k, "audio_channels");
    channels_ = whole(k, "channels");
    growth_ = whole(k, "growth");
    nfft_ = whole(k, "nfft");
    depth_ = whole(k, "depth");
    kernel_size_ = whole(k, "kernel_size");
    stride_ = whole(k, "stride");
    context_ = whole(k, "context");
    context_enc_ = whole(k, "context_enc");
    norm_starts_ = whole(k, "norm_starts");
    norm_groups_ = whole(k, "norm_groups");
    dconv_mode_ = whole(k, "dconv_mode");
    dconv_depth_ = whole(k, "dconv_depth");
    bottom_channels_ = whole(k, "bottom_channels");
    t_layers_ = whole(k, "t_layers");
    t_heads_ = whole(k, "t_heads");
    freq_emb_ = real(k, "freq_emb");
    emb_scale_ = real(k, "emb_scale");
    t_max_period_ = real(k, "t_max_period");
    t_weight_pos_embed_ = real(k, "t_weight_pos_embed");
    samplerate_ = whole(k, "samplerate");
    if (dconv_depth_ <= 0) unsupported("dconv_depth is not above 0");
    // every layer must still have more than kernel_size frequencies to work on
    int64_t freqs = nfft_ / 2;
    for (int64_t i = 0; i < depth_; i++) {
        if (freqs <= kernel_size_) unsupported("its depth leaves a layer with too few frequencies");
        freqs /= stride_;
    }
    for (const ValuePtr &source : setting(k, "sources").items) sources_.push_back(source->text);

    // segment: a Fraction (pickled as its text "39/5", or by newer Pythons as its two numbers), or a plain number
    const Value &segment = setting(k, "segment");
    if (segment.is_call_of("fractions Fraction")) {
        const std::vector<ValuePtr> &args = segment.items[1]->items;
        if (args.size() == 1 && args[0]->kind == Value::Kind::Text) {
            const size_t slash = args[0]->text.find('/');
            segment_num_ = std::stoll(args[0]->text.substr(0, slash));
            segment_den_ = slash == std::string::npos ? 1 : std::stoll(args[0]->text.substr(slash + 1));
        } else if (args.size() == 2) {
            segment_num_ = args[0]->integer;
            segment_den_ = args[1]->integer;
        } else {
            unsupported("its segment is a fraction written in a way not known");
        }
    } else if (segment.kind == Value::Kind::Int) {
        segment_num_ = segment.integer;
    } else {
        unsupported("its segment is neither a fraction nor a whole number");
    }

    // The weights: stored in half precision, used in single, as the Python
    // model's load_state_dict makes them.
    for (const auto &[name, value] : state->pairs) {
        if (!Checkpoint::is_tensor(*value)) continue;
        weights_[name->text] = file.tensor(*value).to(torch::kFloat32).to(device_);
    }
}

const Tensor &HTDemucs::w(const std::string &name) const {
    const auto found = weights_.find(name);
    if (found == weights_.end()) unsupported("its weights file has no " + name);
    return found->second;
}

// A GroupNorm where the model has one (its weights say so); nothing otherwise.
Tensor HTDemucs::norm(const Tensor &x, const std::string &name, int64_t groups) const {
    if (!has(name + ".weight")) return x;
    return torch::group_norm(x, groups, w(name + ".weight"), w(name + ".bias"), 1e-5);
}

// demucs.py, DConv: a short stack of dilated convolutions, each added on
// top of its input (a residual branch).
Tensor HTDemucs::dconv(Tensor x, const std::string &name) const {
    for (int64_t d = 0; d < dconv_depth_; d++) {
        const std::string layer = name + ".layers." + std::to_string(d);
        const int64_t dilation = int64_t{1} << d;
        Tensor y = torch::conv1d(x, w(layer + ".0.weight"), w(layer + ".0.bias"), 1, dilation, dilation);
        y = torch::gelu(torch::group_norm(y, 1, w(layer + ".1.weight"), w(layer + ".1.bias"), 1e-5));
        y = torch::conv1d(y, w(layer + ".3.weight"), w(layer + ".3.bias"));
        y = F::glu(torch::group_norm(y, 1, w(layer + ".4.weight"), w(layer + ".4.bias"), 1e-5), F::GLUFuncOptions(1));
        x = x + w(layer + ".6.scale").unsqueeze(1) * y;
    }
    return x;
}

// hdemucs.py, HEncLayer.forward: one encoder layer. freq: on the
// spectrogram (frequency is squeezed by the stride, time is left alone);
// otherwise on the waveform.
Tensor HTDemucs::encode(Tensor x, const std::string &name, bool freq) const {
    Tensor y;
    if (freq) {
        y = torch::conv2d(x, w(name + ".conv.weight"), w(name + ".conv.bias"), {stride_, 1}, {kernel_size_ / 4, 0});
    } else {
        const int64_t length = x.size(-1);
        if (length % stride_ != 0) x = F::pad(x, F::PadFuncOptions({0, stride_ - (length % stride_)}));
        y = torch::conv1d(x, w(name + ".conv.weight"), w(name + ".conv.bias"), stride_, kernel_size_ / 4);
    }
    y = torch::gelu(norm(y, name + ".norm1", norm_groups_));
    if (dconv_mode_ & 1) {
        if (freq) {
            const int64_t b = y.size(0), c = y.size(1), fr = y.size(2), t = y.size(3);
            y = y.permute({0, 2, 1, 3}).reshape({-1, c, t});
            y = dconv(y, name + ".dconv");
            y = y.view({b, fr, c, t}).permute({0, 2, 1, 3});
        } else {
            y = dconv(y, name + ".dconv");
        }
    }
    Tensor z = freq ? torch::conv2d(y, w(name + ".rewrite.weight"), w(name + ".rewrite.bias"), 1, context_enc_)
                    : torch::conv1d(y, w(name + ".rewrite.weight"), w(name + ".rewrite.bias"), 1, context_enc_);
    return F::glu(norm(z, name + ".norm2", norm_groups_), F::GLUFuncOptions(1));
}

// hdemucs.py, HDecLayer.forward: one decoder layer. Returns its output and
// what it was before the last convolution.
std::pair<Tensor, Tensor> HTDemucs::decode(Tensor x, const Tensor &skip, int64_t length, const std::string &name,
                                           bool freq, bool last) const {
    x = x + skip;
    Tensor y = freq ? torch::conv2d(x, w(name + ".rewrite.weight"), w(name + ".rewrite.bias"), 1, context_)
                    : torch::conv1d(x, w(name + ".rewrite.weight"), w(name + ".rewrite.bias"), 1, context_);
    y = F::glu(norm(y, name + ".norm1", norm_groups_), F::GLUFuncOptions(1));
    if (dconv_mode_ & 2) {
        if (freq) {
            const int64_t b = y.size(0), c = y.size(1), fr = y.size(2), t = y.size(3);
            y = y.permute({0, 2, 1, 3}).reshape({-1, c, t});
            y = dconv(y, name + ".dconv");
            y = y.view({b, fr, c, t}).permute({0, 2, 1, 3});
        } else {
            y = dconv(y, name + ".dconv");
        }
    }
    const int64_t pad = kernel_size_ / 4;
    Tensor z;
    if (freq) {
        z = norm(torch::conv_transpose2d(y, w(name + ".conv_tr.weight"), w(name + ".conv_tr.bias"), {stride_, 1}),
                 name + ".norm2", norm_groups_);
        z = z.slice(-2, pad, z.size(-2) - pad);
    } else {
        z = norm(torch::conv_transpose1d(y, w(name + ".conv_tr.weight"), w(name + ".conv_tr.bias"), stride_),
                 name + ".norm2", norm_groups_);
        z = z.slice(-1, pad, pad + length);
    }
    if (!last) z = torch::gelu(z);
    return {z, y};
}

// htdemucs.py, _spec with spec.py, spectro: the spectrogram of the mix, one
// column for every hop of nfft / 4 samples.
Tensor HTDemucs::spec(const Tensor &mix) const {
    const int64_t hl = nfft_ / 4;
    const int64_t le = (mix.size(-1) + hl - 1) / hl; // ceil(length / hl)
    const int64_t pad = hl / 2 * 3;
    // hdemucs.py, pad1d with "reflect": the signal mirrored at both ends
    // (padded with zeros first when it is too short to mirror that far)
    Tensor x = mix;
    int64_t left = pad, right = pad + le * hl - mix.size(-1);
    if (const int64_t max_pad = std::max(left, right); x.size(-1) <= max_pad) {
        const int64_t extra = max_pad - x.size(-1) + 1;
        const int64_t extra_right = std::min(right, extra), extra_left = extra - extra_right;
        left -= extra_left;
        right -= extra_right;
        x = F::pad(x, F::PadFuncOptions({extra_left, extra_right}));
    }
    x = F::pad(x, F::PadFuncOptions({left, right}).mode(torch::kReflect));
    // spectro: every channel as a row; torch.stft's own centring mirrors half a window more each side
    const int64_t batch = x.size(0), channels = x.size(1), length = x.size(2);
    Tensor rows = x.reshape({-1, length});
    const Tensor window = torch::hann_window(nfft_).to(rows.device(), rows.scalar_type());
    rows =
        F::pad(rows.view({1, rows.size(0), length}), F::PadFuncOptions({nfft_ / 2, nfft_ / 2}).mode(torch::kReflect));
    rows = rows.view({rows.size(1), rows.size(2)});
    Tensor z = torch::stft(rows, nfft_, hl, nfft_, window, /*normalized=*/true, /*onesided=*/std::nullopt,
                           /*return_complex=*/true);
    z = z.view({batch, channels, z.size(-2), z.size(-1)});
    z = z.slice(-2, 0, z.size(-2) - 1); // the highest frequency is left out
    return z.slice(-1, 2, 2 + le);
}

// htdemucs.py, _ispec with spec.py, ispectro: back from a spectrogram to audio.
Tensor HTDemucs::ispec(Tensor z, int64_t length) const {
    const int64_t hl = nfft_ / 4;
    z = F::pad(z, F::PadFuncOptions({0, 0, 0, 1}));
    z = F::pad(z, F::PadFuncOptions({2, 2}));
    const int64_t pad = hl / 2 * 3;
    const int64_t le = hl * ((length + hl - 1) / hl) + 2 * pad;
    const std::vector<int64_t> shape(z.sizes().begin(), z.sizes().end());
    const int64_t freqs = shape[shape.size() - 2], frames = shape.back();
    const int64_t n_fft = 2 * freqs - 2;
    Tensor rows = z.view({-1, freqs, frames});
    const Tensor window = torch::hann_window(n_fft).to(rows.device(), torch::kFloat32);
    Tensor x = torch::istft(rows, n_fft, hl, n_fft, window, /*center=*/true, /*normalized=*/true,
                            /*onesided=*/std::nullopt, le);
    std::vector<int64_t> out_shape(shape.begin(), shape.end() - 2);
    out_shape.push_back(x.size(-1));
    x = x.view(out_shape);
    return x.slice(-1, pad, pad + length);
}

// transformer.py, MyTransformerEncoderLayer.forward (norm first): a layer
// in which the tokens of one branch look at one another. PyTorch runs the
// attention of such a layer through its one-call fast path, so that is
// what is called here.
Tensor HTDemucs::self_layer(Tensor x, const std::string &name) const {
    const int64_t dim = x.size(-1);
    Tensor n = torch::layer_norm(x, {dim}, w(name + ".norm1.weight"), w(name + ".norm1.bias"), 1e-5);
    Tensor attended = std::get<0>(
        at::_native_multi_head_attention(n, n, n, dim, t_heads_, w(name + ".self_attn.in_proj_weight"),
                                         w(name + ".self_attn.in_proj_bias"), w(name + ".self_attn.out_proj.weight"),
                                         w(name + ".self_attn.out_proj.bias"), std::nullopt, /*need_weights=*/false,
                                         /*average_attn_weights=*/true, std::nullopt));
    x = x + w(name + ".gamma_1.scale") * attended;
    n = torch::layer_norm(x, {dim}, w(name + ".norm2.weight"), w(name + ".norm2.bias"), 1e-5);
    Tensor fed = torch::linear(torch::gelu(torch::linear(n, w(name + ".linear1.weight"), w(name + ".linear1.bias"))),
                               w(name + ".linear2.weight"), w(name + ".linear2.bias"));
    x = x + w(name + ".gamma_2.scale") * fed;
    // norm_out: a GroupNorm of one group over the channels, which are last here
    return torch::group_norm(x.transpose(1, 2), 1, w(name + ".norm_out.weight"), w(name + ".norm_out.bias"), 1e-5)
        .transpose(1, 2);
}

// transformer.py, CrossTransformerEncoderLayer.forward (norm first): a
// layer in which the tokens of one branch (q) look at those of the other
// (k). Here PyTorch takes its general path (torch.nn.functional,
// multi_head_attention_forward and _in_projection_packed), written out.
//
// Every linear step here and in the other layers is torch::linear, the
// function Python's F.linear is. The C++ API's own F::linear looks like
// its twin and is not: it adds the bias in a step of its own, and the
// result differs in the last digits.
Tensor HTDemucs::cross_layer(const Tensor &q_in, const Tensor &k_in, const std::string &name, Taps *taps) const {
    auto tap = [&](const std::string &stage, const Tensor &value) {
        if (taps) taps->emplace_back(name + "." + stage, value);
    };
    const int64_t dim = q_in.size(-1), heads = t_heads_, head_dim = dim / heads;
    Tensor qn = torch::layer_norm(q_in, {dim}, w(name + ".norm1.weight"), w(name + ".norm1.bias"), 1e-5);
    Tensor kn = torch::layer_norm(k_in, {dim}, w(name + ".norm2.weight"), w(name + ".norm2.bias"), 1e-5);
    // (the attention module is batch-first: it turns its inputs to time-first and back)
    tap("norm1", qn);
    tap("norm2", kn);
    Tensor query = qn.transpose(1, 0), key = kn.transpose(1, 0);
    const int64_t tgt_len = query.size(0), bsz = query.size(1), src_len = key.size(0);
    const Tensor &in_w = w(name + ".cross_attn.in_proj_weight"), &in_b = w(name + ".cross_attn.in_proj_bias");
    const std::vector<Tensor> ws = in_w.split_with_sizes({dim, dim * 2}), bs = in_b.split_with_sizes({dim, dim * 2});
    Tensor q = torch::linear(query, ws[0], bs[0]);
    Tensor kv = torch::linear(key, ws[1], bs[1]);
    kv = kv.unflatten(-1, {2, dim}).unsqueeze(0).transpose(0, -2).squeeze(-2).contiguous();
    Tensor k = kv[0], v = kv[1];
    q = q.view({tgt_len, bsz * heads, head_dim}).transpose(0, 1);
    k = k.view({k.size(0), bsz * heads, head_dim}).transpose(0, 1);
    v = v.view({v.size(0), bsz * heads, head_dim}).transpose(0, 1);
    q = q.view({bsz, heads, tgt_len, head_dim});
    k = k.view({bsz, heads, src_len, head_dim});
    v = v.view({bsz, heads, src_len, head_dim});
    Tensor attended = at::scaled_dot_product_attention(q, k, v, std::nullopt, 0.0, false);
    attended = attended.permute({2, 0, 1, 3}).contiguous().view({bsz * tgt_len, dim});
    attended = torch::linear(attended, w(name + ".cross_attn.out_proj.weight"), w(name + ".cross_attn.out_proj.bias"));
    attended = attended.view({tgt_len, bsz, attended.size(1)}).transpose(1, 0);
    tap("attn", attended);

    Tensor x = q_in + w(name + ".gamma_1.scale") * attended;
    Tensor n = torch::layer_norm(x, {dim}, w(name + ".norm3.weight"), w(name + ".norm3.bias"), 1e-5);
    Tensor fed = torch::linear(torch::gelu(torch::linear(n, w(name + ".linear1.weight"), w(name + ".linear1.bias"))),
                               w(name + ".linear2.weight"), w(name + ".linear2.bias"));
    x = x + w(name + ".gamma_2.scale") * fed;
    return torch::group_norm(x.transpose(1, 2), 1, w(name + ".norm_out.weight"), w(name + ".norm_out.bias"), 1e-5)
        .transpose(1, 2);
}

// transformer.py, CrossTransformerEncoder.forward.
std::pair<Tensor, Tensor> HTDemucs::cross_transformer(Tensor x, Tensor xt, Taps *taps) const {
    auto tap = [&](const std::string &stage, const Tensor &value) {
        if (taps) taps->emplace_back(stage, value);
    };
    const std::string name = "crosstransformer";
    const int64_t c = x.size(1), fr = x.size(2), t1 = x.size(3);
    Tensor pos_2d = to_tokens(sin_embedding_2d(c, fr, t1, t_max_period_).to(x.device()));
    x = to_tokens(x);
    x = torch::layer_norm(x, {c}, w(name + ".norm_in.weight"), w(name + ".norm_in.bias"), 1e-5);
    tap("norm_in.x", x);
    x = x + torch::mul(pos_2d, t_weight_pos_embed_);

    const int64_t t2 = xt.size(2);
    xt = xt.permute({0, 2, 1});
    Tensor pos = sin_embedding(t2, c, x.device(), t_max_period_).permute({1, 0, 2});
    xt = torch::layer_norm(xt, {c}, w(name + ".norm_in_t.weight"), w(name + ".norm_in_t.bias"), 1e-5);
    tap("norm_in.xt", xt);
    xt = xt + torch::mul(pos, t_weight_pos_embed_);

    for (int64_t i = 0; i < t_layers_; i++) {
        const std::string layer = name + ".layers." + std::to_string(i),
                          layer_t = name + ".layers_t." + std::to_string(i);
        if (i % 2 == 0) {
            x = self_layer(x, layer);
            xt = self_layer(xt, layer_t);
        } else {
            const Tensor old_x = x;
            x = cross_layer(x, xt, layer, taps);
            xt = cross_layer(xt, old_x, layer_t);
        }
        tap("layer." + std::to_string(i) + ".x", x);
        tap("layer." + std::to_string(i) + ".xt", xt);
    }
    return {from_tokens(x, t1), xt.permute({0, 2, 1})};
}

// htdemucs.py, HTDemucs.forward (not training).
Tensor HTDemucs::forward(const Tensor &mix_in, std::vector<std::pair<std::string, Tensor>> *taps) const {
    auto tap = [&](const std::string &name, const Tensor &value) {
        if (taps) taps->emplace_back(name, value);
    };
    Tensor mix = mix_in;
    const int64_t training_length = segment_samples();
    if (mix.size(-1) > training_length) throw std::runtime_error("HTDemucs was given more audio than one segment");
    int64_t length_pre_pad = 0;
    if (mix.size(-1) < training_length) {
        length_pre_pad = mix.size(-1);
        mix = F::pad(mix, F::PadFuncOptions({0, training_length - length_pre_pad}));
    }
    const Tensor z = spec(mix);
    tap("spec", torch::view_as_real(z));
    // _magnitude: the complex spectrogram as channels (real and imaginary parts side by side)
    const int64_t batch = z.size(0), fq = z.size(2), frames = z.size(3);
    Tensor x = torch::view_as_real(z).permute({0, 1, 4, 2, 3}).reshape({batch, z.size(1) * 2, fq, frames});

    const Tensor mean = x.mean(std::vector<int64_t>{1, 2, 3}, true);
    const Tensor spread = x.std(std::vector<int64_t>{1, 2, 3}, true, true);
    x = (x - mean) / (spread + 1e-5);
    Tensor xt = mix;
    const Tensor mean_t = xt.mean(std::vector<int64_t>{1, 2}, true);
    const Tensor spread_t = xt.std(std::vector<int64_t>{1, 2}, true, true);
    xt = (xt - mean_t) / (spread_t + 1e-5);

    std::vector<Tensor> saved, saved_t;
    std::vector<int64_t> lengths, lengths_t;
    for (int64_t i = 0; i < depth_; i++) {
        const std::string n = std::to_string(i);
        lengths.push_back(x.size(-1));
        lengths_t.push_back(xt.size(-1));
        xt = encode(xt, "tencoder." + n, false);
        saved_t.push_back(xt);
        x = encode(x, "encoder." + n, true);
        if (i == 0 && freq_emb_ != 0) {
            // which frequency a row is, as a learnt vector added to every column
            const Tensor frs = torch::arange(x.size(-2), torch::TensorOptions().device(x.device()));
            Tensor emb = torch::mul(torch::embedding(w("freq_emb.embedding.weight"), frs), emb_scale_);
            emb = emb.t().unsqueeze(0).unsqueeze(-1).expand_as(x);
            x = x + torch::mul(emb, freq_emb_);
        }
        saved.push_back(x);
        tap("encoder." + n, x);
        tap("tencoder." + n, xt);
    }

    // the transformer, between a widening and a narrowing of the channels
    const int64_t f = x.size(2);
    if (bottom_channels_) {
        x = x.reshape({x.size(0), x.size(1), -1});
        x = torch::conv1d(x, w("channel_upsampler.weight"), w("channel_upsampler.bias"));
        x = x.reshape({x.size(0), x.size(1), f, -1});
        xt = torch::conv1d(xt, w("channel_upsampler_t.weight"), w("channel_upsampler_t.bias"));
    }
    tap("upsampled.x", x);
    tap("upsampled.xt", xt);
    std::tie(x, xt) = cross_transformer(x, xt, taps);
    tap("crosstransformer.x", x);
    tap("crosstransformer.xt", xt);
    if (bottom_channels_) {
        x = x.reshape({x.size(0), x.size(1), -1});
        x = torch::conv1d(x, w("channel_downsampler.weight"), w("channel_downsampler.bias"));
        x = x.reshape({x.size(0), x.size(1), f, -1});
        xt = torch::conv1d(xt, w("channel_downsampler_t.weight"), w("channel_downsampler_t.bias"));
    }

    for (int64_t i = 0; i < depth_; i++) {
        const std::string n = std::to_string(i);
        const bool last = i == depth_ - 1;
        x = decode(x, saved.back(), lengths.back(), "decoder." + n, true, last).first;
        saved.pop_back();
        lengths.pop_back();
        xt = decode(xt, saved_t.back(), lengths_t.back(), "tdecoder." + n, false, last).first;
        saved_t.pop_back();
        lengths_t.pop_back();
        tap("decoder." + n, x);
        tap("tdecoder." + n, xt);
    }

    const int64_t stems = static_cast<int64_t>(sources_.size());
    x = x.view({batch, stems, -1, fq, frames});
    x = x * spread.unsqueeze(1) + mean.unsqueeze(1);
    // _mask (cac): channels back to complex numbers, one spectrogram per stem and channel
    Tensor zout = x.view({batch, stems, -1, 2, fq, frames}).permute({0, 1, 2, 4, 5, 3});
    zout = torch::view_as_complex(zout.contiguous());
    x = ispec(zout, training_length);
    tap("from_spec", x);

    xt = xt.view({batch, stems, -1, training_length});
    xt = xt * spread_t.unsqueeze(1) + mean_t.unsqueeze(1);
    x = xt + x;
    if (length_pre_pad) x = x.slice(-1, 0, length_pre_pad);
    return x;
}

} // namespace vsg::gpu
