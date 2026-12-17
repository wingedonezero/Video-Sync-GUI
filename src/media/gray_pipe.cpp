#include "media/gray_pipe.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>
#include <span>

#include "media/stream_tool.h"

namespace vsg::media {

namespace {

// The fields of one line of ffprobe's csv output (empty ones kept), without the line's end.
std::vector<std::string_view> fields_of(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
    std::vector<std::string_view> out;
    size_t at = 0;
    while (true) {
        const size_t comma = line.find(',', at);
        out.push_back(line.substr(at, comma == std::string_view::npos ? comma : comma - at));
        if (comma == std::string_view::npos) break;
        at = comma + 1;
    }
    return out;
}

template <class F> void each_line(std::string_view text, F &&f) {
    size_t at = 0;
    while (at < text.size()) {
        const size_t end = text.find('\n', at);
        const std::string_view line = text.substr(at, end == std::string_view::npos ? end : end - at);
        if (!line.empty()) f(line);
        if (end == std::string_view::npos) break;
        at = end + 1;
    }
}

bool number(std::string_view text, double &out) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc() && end == text.data() + text.size();
}

} // namespace

std::vector<std::string> pipe_video_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe, "-v",      "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,field_order",
            "-of",   "csv=p=0", video};
}

Result<PipeVideo> pipe_video(std::string_view ffprobe_output, const std::string &video) {
    PipeVideo out;
    bool found = false;
    each_line(ffprobe_output, [&](std::string_view line) {
        if (found) return;
        const auto fields = fields_of(line);
        double width = 0, height = 0;
        if (fields.size() < 2 || !number(fields[0], width) || !number(fields[1], height)) return;
        out.width = static_cast<int>(width);
        out.height = static_cast<int>(height);
        const std::string_view order = fields.size() > 2 ? fields[2] : std::string_view();
        out.fields = order == "tt" || order == "bb" || order == "tb" || order == "bt";
        found = true;
    });
    if (!found || out.width <= 0 || out.height <= 0)
        return fail(Msg::FileUnreadable, std::format("{} has no video stream ffprobe can describe", video));
    return out;
}

std::vector<std::string> gray_size_filter(const PipeVideo &video, int width, int height) {
    if (video.width == width && video.height == height) return {};
    const std::string scale = std::format("scale={}:{}:flags=lanczos", width, height);
    return {"-vf", video.fields ? "il=l=d:c=d," + scale + ",il=l=i:c=i" : scale};
}

std::vector<std::string> gray_pipe_command(const std::string &ffmpeg, const std::string &video, const PipeVideo &is,
                                           int width, int height) {
    std::vector<std::string> out{ffmpeg, "-nostdin", "-v",   "fatal", "-threads",  "8",
                                 "-i",   video,      "-map", "0:v:0", "-fps_mode", "passthrough"};
    for (std::string &part : gray_size_filter(is, width, height)) out.push_back(std::move(part));
    for (const char *part : {"-pix_fmt", "gray", "-f", "rawvideo", "-"}) out.emplace_back(part);
    return out;
}

std::vector<std::string> gray_still_command(const std::string &ffmpeg, const std::string &video, const PipeVideo &is,
                                            int width, int height, double time_s) {
    std::vector<std::string> out{
        ffmpeg, "-nostdin", "-v",   "fatal", "-ss",       std::format("{:.4f}", std::max(time_s - 0.004, 0.0)),
        "-i",   video,      "-map", "0:v:0", "-frames:v", "1"};
    for (std::string &part : gray_size_filter(is, width, height)) out.push_back(std::move(part));
    for (const char *part : {"-pix_fmt", "gray", "-f", "rawvideo", "-"}) out.emplace_back(part);
    return out;
}

std::vector<std::string> picture_times_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe, "-v",      "error", "-select_streams", "v:0", "-show_entries", "packet=pts_time",
            "-of",   "csv=p=0", video};
}

std::vector<double> picture_times(std::string_view ffprobe_output) {
    std::vector<double> out;
    each_line(ffprobe_output, [&](std::string_view line) {
        double time = 0;
        if (number(fields_of(line)[0], time)) out.push_back(time); // (a packet without a time says "N/A")
    });
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> stored_frames_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe,
            "-v",
            "error",
            "-threads",
            "6",
            "-select_streams",
            "v:0",
            "-show_entries",
            "frame=best_effort_timestamp_time,interlaced_frame,top_field_first,repeat_pict",
            "-of",
            "csv=p=0",
            video};
}

StoredFrames stored_frames(std::string_view ffprobe_output) {
    StoredFrames out;
    each_line(ffprobe_output, [&](std::string_view line) {
        const auto fields = fields_of(line);
        double time = 0, top = 0, repeat = 0;
        if (fields.size() < 4 || !number(fields[0], time) || !number(fields[2], top) || !number(fields[3], repeat))
            return;
        out.times.push_back(time);
        out.top_first.push_back(top != 0);
        out.repeats.push_back(static_cast<uint8_t>(std::clamp(repeat, 0.0, 4.0)));
    });
    return out;
}

GrayPipe::GrayPipe(std::vector<std::string> command, size_t picture_bytes, const std::atomic<bool> *cancel,
                   size_t ahead)
    : picture_bytes_(picture_bytes), ahead_(ahead), cancel_(cancel) {
    thread_ = std::thread([this, command = std::move(command)]() mutable { run(std::move(command)); });
}

GrayPipe::~GrayPipe() {
    stop_ = true;
    changed_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void GrayPipe::run(std::vector<std::string> command) {
    Result<void> ran = stream_tool(
        command, "ffmpeg",
        [this](std::span<const uint8_t> bytes) {
            std::unique_lock lock(mutex_);
            // (not further ahead than asked: a whole video does not fit in memory)
            changed_.wait(lock, [this] {
                if (cancel_ && cancel_->load()) stop_ = true;
                return stop_.load() || held_.size() - taken_ < ahead_ * picture_bytes_;
            });
            if (stop_) return;
            held_.insert(held_.end(), bytes.begin(), bytes.end());
            changed_.notify_all();
        },
        &stop_, {}, LogLevel::Detail);
    const std::lock_guard lock(mutex_);
    ended_ = true;
    // (a pipe stopped by its reader, who had enough, did not fail)
    outcome_ = stop_ && !(cancel_ && cancel_->load()) ? Result<void>() : std::move(ran);
    changed_.notify_all();
}

int64_t GrayPipe::take(int64_t count, uint8_t *into) {
    int64_t taken = 0;
    std::unique_lock lock(mutex_);
    while (taken < count) {
        changed_.wait(lock, [this] { return ended_ || held_.size() - taken_ >= picture_bytes_; });
        if (held_.size() - taken_ < picture_bytes_) break; // the video has ended (what is left is no whole picture)
        std::memcpy(into + static_cast<size_t>(taken) * picture_bytes_, held_.data() + taken_, picture_bytes_);
        taken_ += picture_bytes_;
        taken++;
        if (taken_ >= 64 * picture_bytes_) { // what was taken is let go of in large pieces
            held_.erase(held_.begin(), held_.begin() + static_cast<std::ptrdiff_t>(taken_));
            taken_ = 0;
        }
        changed_.notify_all();
    }
    return taken;
}

void GrayPipe::stop() {
    const std::lock_guard lock(mutex_);
    stop_ = true;
    changed_.notify_all();
}

Result<void> GrayPipe::finish() {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [this] { return ended_; });
    return outcome_;
}

} // namespace vsg::media
