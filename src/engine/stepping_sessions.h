// The GPU worker kept running for stepping correction's two askers: the
// speech model, asked for one piece of audio after another, and the pHash
// descriptors of a video's frames. The engine's own, used by the stepping
// commands (stepping.cpp) and by the job's correction step
// (correction_step.cpp).

#ifndef VSG_ENGINE_STEPPING_SESSIONS_H
#define VSG_ENGINE_STEPPING_SESSIONS_H

#include <atomic>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <json.hpp>

#include "analysis/frame_match.h"
#include "base/error.h"
#include "base/shared_block.h"
#include "engine/gpu_worker.h"
#include "media/frames.h"

namespace vsg {

// The speech model kept loaded in the worker for one piece of audio after
// another (gpu/vad.h), and the two functions the rules ask through.
class SpeechSession {
  public:
    // Three seconds of 16 kHz audio at most (the rules ask for two), and a number for every 512 samples of them.
    static constexpr size_t kMostSamples = 3 * 16000;

    static Result<std::unique_ptr<SpeechSession>> start(const std::string &model, int device,
                                                        const std::atomic<bool> &cancel) {
        auto made = std::unique_ptr<SpeechSession>(new SpeechSession());
        auto audio = SharedBlock::create(kMostSamples * sizeof(float), "vsg-vad-audio");
        if (!audio) return std::unexpected(audio.error());
        auto output = SharedBlock::create((kMostSamples / 512 + 1) * sizeof(float), "vsg-vad-output");
        if (!output) return std::unexpected(output.error());
        const std::string text =
            nlohmann::json{{"model", model}, {"audio", audio->path()}, {"output", output->path()}}.dump();
        auto request = SharedBlock::create(text.size(), "vsg-vad-request");
        if (!request) return std::unexpected(request.error());
        std::memcpy(request->bytes().data(), text.data(), text.size());
        made->audio_.emplace(std::move(*audio));
        made->output_.emplace(std::move(*output));
        made->request_.emplace(std::move(*request));
        auto started = GpuSession::start({"vad-session", made->request_->path()}, device, cancel);
        if (!started) return std::unexpected(started.error());
        made->session_ = std::move(*started);
        return made;
    }

    Result<std::vector<float>> probabilities(std::span<const float> pcm_16k) {
        if (pcm_16k.size() > kMostSamples)
            return fail(Msg::GpuWorkerFailed, "a piece of audio for the speech model is longer than three seconds");
        if (!pcm_16k.empty()) std::memcpy(audio_->bytes().data(), pcm_16k.data(), pcm_16k.size() * sizeof(float));
        const auto reply = session_->ask(nlohmann::json{{"samples", pcm_16k.size()}}.dump());
        if (!reply) return std::unexpected(reply.error());
        const nlohmann::json said = nlohmann::json::parse(*reply, nullptr, false);
        const size_t count = said.is_object() ? said.value("count", size_t{0}) : 0;
        const auto *numbers = reinterpret_cast<const float *>(output_->bytes().data());
        return std::vector<float>(numbers, numbers + std::min(count, output_->size() / sizeof(float)));
    }

    Result<void> finish() { return session_->finish(); }

  private:
    SpeechSession() = default;
    std::optional<SharedBlock> audio_, output_, request_;
    std::unique_ptr<GpuSession> session_;
};

// The pHash descriptors of a video's frames from the worker, the model made
// ready once (gpu/describe.h): the frame matcher's backend, with the 32 x 32
// bits and the batches of 32 that frame refinement uses.
class PictureSession {
  public:
    static constexpr int64_t kBatch = 32, kHash = 32, kDim = kHash * kHash;

    static Result<std::unique_ptr<PictureSession>> start(size_t largest_picture_bytes, double memory_share, int device,
                                                         const std::atomic<bool> &cancel) {
        auto made = std::unique_ptr<PictureSession>(new PictureSession(cancel));
        auto frames = SharedBlock::create(largest_picture_bytes * static_cast<size_t>(kBatch), "vsg-refine-frames");
        if (!frames) return std::unexpected(frames.error());
        auto output = SharedBlock::create(static_cast<size_t>(kBatch * kDim) * sizeof(float), "vsg-refine-output");
        if (!output) return std::unexpected(output.error());
        const std::string text = nlohmann::json{
            {"backend", "phash"},
            {"hash_size", kHash},
            {"memory_share", memory_share},
            {"frames", frames->path()},
            {"output",
             output->path()}}.dump();
        auto request = SharedBlock::create(text.size(), "vsg-refine-request");
        if (!request) return std::unexpected(request.error());
        std::memcpy(request->bytes().data(), text.data(), text.size());
        made->frames_.emplace(std::move(*frames));
        made->output_.emplace(std::move(*output));
        made->request_.emplace(std::move(*request));
        auto started = GpuSession::start({"describe-session", made->request_->path()}, device, cancel);
        if (!started) return std::unexpected(started.error());
        made->session_ = std::move(*started);
        return made;
    }

    // The frames' descriptors, the pictures put through 32 at a time in their order, the rest at the end.
    Result<analysis::FrameDescriptors> describe(media::FrameReader &reader, std::span<const int64_t> frames) {
        const size_t picture =
            static_cast<size_t>(3) * static_cast<size_t>(reader.width()) * static_cast<size_t>(reader.height());
        analysis::FrameDescriptors out;
        out.dim = kDim;
        out.values.reserve(frames.size() * static_cast<size_t>(kDim));
        media::RgbFrame rgb;
        int64_t held = 0;
        for (size_t i = 0; i < frames.size(); i++) {
            if (cancel_) return fail(Msg::GpuWorkerFailed, "cancelled");
            const auto read = reader.read_rgb(frames[i], rgb);
            if (!read) return std::unexpected(read.error());
            std::memcpy(frames_->bytes().data() + static_cast<size_t>(held) * picture, rgb.planes.data(), picture);
            held++;
            if (held == kBatch || i + 1 == frames.size()) {
                const auto reply = session_->ask(
                    nlohmann::json{{"count", held}, {"width", reader.width()}, {"height", reader.height()}}.dump());
                if (!reply) return std::unexpected(reply.error());
                const auto *rows = reinterpret_cast<const float *>(output_->bytes().data());
                out.values.insert(out.values.end(), rows, rows + held * kDim);
                held = 0;
            }
        }
        return out;
    }

    Result<void> finish() { return session_->finish(); }

  private:
    explicit PictureSession(const std::atomic<bool> &cancel) : cancel_(cancel) {}
    const std::atomic<bool> &cancel_;
    std::optional<SharedBlock> frames_, output_, request_;
    std::unique_ptr<GpuSession> session_;
};

} // namespace vsg

#endif
