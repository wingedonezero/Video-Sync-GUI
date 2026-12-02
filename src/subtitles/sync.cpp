#include "subtitles/sync.h"

#include <chrono>
#include <format>

namespace vsg::subtitles {

namespace {

// datetime.now().isoformat(): local time to the microsecond.
std::string now_text() {
    const auto now = std::chrono::system_clock::now();
    const auto local = std::chrono::current_zone()->to_local(std::chrono::floor<std::chrono::microseconds>(now));
    return std::format("{:%Y-%m-%dT%H:%M:%S}", local);
}

// The shift of before real frame times were read: Source 1's formula on both
// sides, for files that start at the same time.
std::optional<FrameShift> formula_frame_shift(const FrameClock *clock, const MatchDetails &details,
                                              const std::string &why, std::vector<std::string> &log,
                                              std::vector<std::string> &warnings) {
    if (!clock || !details.frame_offset) {
        log.push_back(std::format("[Sync]   No exact frame snap: {}", why));
        return std::nullopt;
    }
    if (details.pts_delta_frames != 0) {
        log.push_back(std::format("[Sync]   No exact frame snap: {}; files start at different times", why));
        return std::nullopt;
    }
    warnings.push_back(
        std::format("Exact frame snap fell back to the {} ({}) - check frame-locked subtitles", clock->label(), why));
    return FrameShift{clock, clock, *details.frame_offset, std::nullopt, false};
}

} // namespace

int64_t apply_delay_to_events(Data &data, double delay_ms, bool snapped_to_frame, const FrameShift *frame_shift) {
    int64_t moved = 0;
    const bool snapped = snapped_to_frame || frame_shift != nullptr;
    for (Event &event : data.events) {
        if (event.is_comment) continue;
        const double start = event.start_ms, end = event.end_ms;
        if (frame_shift) {
            event.start_ms = frame_shift->shifted_ms(start, delay_ms);
            event.end_ms = frame_shift->shifted_ms(end, delay_ms);
        } else {
            event.start_ms = start + delay_ms;
            event.end_ms = end + delay_ms;
        }
        event.sync =
            SyncRecord{start, end, event.start_ms - start, event.end_ms - end, snapped, std::nullopt, std::nullopt};
        moved++;
    }
    return moved;
}

std::optional<FrameShift> build_frame_shift(const std::function<const FrameTable *()> &load_source,
                                            const FrameGrid *target, const FrameClock *target_clock,
                                            const MatchDetails &details, double global_shift_ms, bool fallback,
                                            std::vector<std::string> &log, std::vector<std::string> &warnings) {
    if (fallback || details.reason != "sliding-matched") return std::nullopt;
    if (global_shift_ms != 0.0) return std::nullopt;
    const FrameTable *target_table = dynamic_cast<const FrameTable *>(target);
    if (!target_table)
        return formula_frame_shift(target_clock, details, "Source 1's real frame times unreadable", log, warnings);
    const FrameTable *source = load_source();
    if (!source)
        return formula_frame_shift(target_clock, details, "the source's real frame times unreadable", log, warnings);
    const std::optional<MatchedFrames> match = matched_frame_range(*source, *target_table, details, true, true, log);
    if (!match) return std::nullopt;
    if (match->creep_ms != 0)
        warnings.push_back(std::format("frame times creep {:.1f} ms against Source 1 at {:+d} frames (the same "
                                       "pictures in the same order, both declared at the "
                                       "same rate, but one file's timestamps follow a slightly different clock) - "
                                       "subtitles were mapped frame by frame; "
                                       "check them",
                                       match->creep_ms, match->frames));
    return FrameShift{source, target_table, match->frames, match->source_end, match->creep_ms > 0};
}

OperationResult time_based_sync(Data &data, double total_delay_ms, bool use_raw_values, std::vector<std::string> &log) {
    OperationResult result;
    result.success = true;
    result.operation = "sync";
    if (!use_raw_values) {
        log.push_back("[TimeBased] Using mkvmerge --sync mode (no subtitle modification)");
        data.operations.push_back({"sync",
                                   now_text(),
                                   {{"mode", std::string("time-based-mkvmerge")}, {"total_delay_ms", total_delay_ms}},
                                   0,
                                   0,
                                   "Sync handled by mkvmerge --sync"});
        result.summary = "mkvmerge --sync mode (no subtitle modification)";
        result.details = {{"method", std::string("mkvmerge_sync")}, {"delay_ms", total_delay_ms}};
        return result;
    }
    log.push_back("[TimeBased] === Time-Based Sync (Raw Values) ===");
    log.push_back(std::format("[TimeBased] Events: {}", data.events.size()));
    log.push_back(std::format("[TimeBased] Delay: {:+.3f}ms", total_delay_ms));
    const int64_t moved = apply_delay_to_events(data, total_delay_ms);
    result.summary = std::format("Applied {:+.1f}ms delay to {} events", total_delay_ms, moved);
    data.operations.push_back({"sync",
                               now_text(),
                               {{"mode", std::string("time-based-raw")}, {"total_delay_ms", total_delay_ms}},
                               moved,
                               0,
                               result.summary});
    log.push_back(std::format("[TimeBased] Applied delay to {} events", moved));
    result.events_affected = moved;
    result.details = {{"delay_ms", total_delay_ms}, {"events_synced", moved}};
    return result;
}

} // namespace vsg::subtitles
