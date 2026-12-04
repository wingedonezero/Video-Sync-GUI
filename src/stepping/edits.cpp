#include "stepping/edits.h"

#include <algorithm>
#include <format>
#include <optional>

#include "audio/samples.h"
#include "base/pytext.h"

namespace vsg::stepping {

Result<SteppingEdits> edl_to_edits(std::span<const Segment> edl, int64_t rate, double start_offset_ms,
                                   std::vector<std::string> &log) {
    if (edl.empty()) return fail(Msg::SteppingEditsRefused, "empty EDL");
    SteppingEdits out;
    const double rate_f = static_cast<double>(rate);

    out.start_delay_ms = edl[0].delay_raw + start_offset_ms;
    const int64_t start = audio::ns_to_samples(audio::ms_to_ns(out.start_delay_ms), rate).value;
    out.start_samples = Samples(start);
    if (start > 0) out.ops.push_back(audio::Silence{Samples(start)});
    log.push_back(std::format("    Start: delay {:+.6f} ms -> ", out.start_delay_ms) +
                  (start >= 0 ? std::format("{} samples of silence", start) : std::format("cut {} samples", -start)));

    for (size_t i = 0; i < edl.size(); ++i) {
        const Segment &seg = edl[i];
        int64_t cut = i == 0 ? std::max<int64_t>(-start, 0) : 0;
        if (i > 0) {
            const double step_ms = seg.delay_raw - edl[i - 1].delay_raw;
            if (step_ms > kSmallStepMs) {
                const int64_t n = py::round_half_even(step_ms / 1000.0 * rate_f);
                out.ops.push_back(audio::Silence{Samples(n)});
                log.push_back(
                    std::format("    At {:.3f}s: insert {:.3f}ms ({} samples) silence", seg.start_s, step_ms, n));
            } else if (step_ms < 0) {
                cut = py::round_half_even(-step_ms / 1000.0 * rate_f);
                log.push_back(
                    std::format("    At {:.3f}s: remove {:.3f}ms ({} samples) audio", seg.start_s, -step_ms, cut));
            } else if (step_ms > 0) {
                out.ignored_steps.push_back({seg.start_s, step_ms});
                log.push_back(std::format("    At {:.3f}s: +{:.3f}ms step ignored (<= 10 ms)", seg.start_s, step_ms));
            }
        }
        const int64_t begin = py::round_half_even(seg.start_s * rate_f) + cut;
        std::optional<Samples> end;
        if (i + 1 < edl.size()) end = Samples(py::round_half_even(edl[i + 1].start_s * rate_f));
        if (end && end->value <= begin)
            return fail(
                Msg::SteppingEditsRefused,
                std::format("segment at {:.3f}s is shorter than the {}-sample cut at its start", seg.start_s, cut));
        out.ops.push_back(audio::Take{Samples(begin), end});
    }
    return out;
}

std::vector<int32_t> render_edits(std::span<const int32_t> pcm, int64_t channels, std::span<const audio::EditOp> ops) {
    const int64_t frames = static_cast<int64_t>(pcm.size()) / channels;
    std::vector<int32_t> out;
    for (const audio::EditOp &op : ops) {
        if (const audio::Silence *silence = std::get_if<audio::Silence>(&op)) {
            if (silence->samples.value > 0)
                out.insert(out.end(), static_cast<size_t>(silence->samples.value * channels), 0);
            continue;
        }
        const audio::Take &take = std::get<audio::Take>(op);
        const int64_t a = std::clamp<int64_t>(take.start.value, 0, frames);
        const int64_t b = take.end ? std::min(take.end->value, frames) : frames;
        if (b > a) out.insert(out.end(), pcm.begin() + a * channels, pcm.begin() + b * channels);
    }
    return out;
}

} // namespace vsg::stepping
