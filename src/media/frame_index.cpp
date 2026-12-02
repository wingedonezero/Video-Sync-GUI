#include "media/frame_index.h"

#include <sys/stat.h>

#include <charconv>
#include <cstdio>
#include <filesystem>
#include <format>
#include <mutex>
#include <span>

#include <ffms.h>

#include "base/pytext.h"
#include "media/ffms_source.h"
#include "media/hash.h"

namespace vsg::media {

namespace {

// ffms2 turns FFmpeg's log off for the whole program when it starts. The
// app's own FFmpeg messages (src/media/probe.cpp) must keep coming, so the
// level is put back.
void start_ffms2() {
    static std::once_flag once;
    std::call_once(once, [] {
        const int level = FFMS_GetLogLevel();
        FFMS_Init(0, 0);
        FFMS_SetLogLevel(level);
    });
}

using detail::ErrorText;
using detail::OpenedVideo;

int FFMS_CC stop_when_cancelled(int64_t, int64_t, void *cancel) {
    return static_cast<const std::atomic<bool> *>(cancel)->load() ? 1 : 0;
}

bool exists(const std::string &path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0;
}

struct IndexDeleter {
    void operator()(FFMS_Index *index) const { FFMS_DestroyIndex(index); }
};
using IndexPtr = std::unique_ptr<FFMS_Index, IndexDeleter>;

// One go at what the plugin's Source() does. `stale` is set when the index
// file was there and was not used.
Result<OpenedVideo> open_once(const std::string &video, const std::string &index_path, const std::atomic<bool> *cancel,
                              int threads, bool &stale) {
    ErrorText e;
    OpenedVideo opened;
    FrameIndex &out = opened.index;
    IndexPtr index;
    if (exists(index_path)) {
        index.reset(FFMS_ReadIndex(index_path.c_str(), &e.info));
        stale = !index;
    }
    if (!index) {
        FFMS_Indexer *indexer = FFMS_CreateIndexer(video.c_str(), &e.info);
        if (!indexer) return fail(Msg::FrameIndexFailed, std::format("{} cannot be indexed: {}", video, e.buffer));
        if (cancel) FFMS_SetProgressCallback(indexer, stop_when_cancelled, const_cast<std::atomic<bool> *>(cancel));
        // (the indexer is freed by this call, whatever comes of it)
        index.reset(FFMS_DoIndexing2(indexer, FFMS_IEH_CLEAR_TRACK, &e.info));
        if (!index) {
            if (cancel && cancel->load())
                return fail(Msg::FrameIndexCancelled, std::format("indexing {} was cancelled", video));
            return fail(Msg::FrameIndexFailed, std::format("{} cannot be indexed: {}", video, e.buffer));
        }
        // (the folder the index goes in is made when it is not there, as the
        // Python app makes its "ffindex" folder)
        std::error_code ignored;
        if (const auto folder = std::filesystem::path(index_path).parent_path(); !folder.empty())
            std::filesystem::create_directories(folder, ignored);
        if (FFMS_WriteIndex(index_path.c_str(), index.get(), &e.info) != FFMS_ERROR_SUCCESS)
            return fail(Msg::FrameIndexFailed,
                        std::format("the index of {} cannot be written to {}: {}", video, index_path, e.buffer));
        out.built = true;
    }
    out.track = FFMS_GetFirstIndexedTrackOfType(index.get(), FFMS_TYPE_VIDEO, &e.info);
    if (out.track < 0) return fail(Msg::FrameIndexFailed, std::format("{} has no video track", video));

    FFMS_Track *track = FFMS_GetTrackFromIndex(index.get(), out.track);
    const FFMS_TrackTimeBase *time_base = FFMS_GetTimeBase(track);
    out.time_base_num = time_base->Num;
    out.time_base_den = time_base->Den;
    const int frames = FFMS_GetNumFrames(track);
    out.pts.reserve(static_cast<size_t>(frames));
    for (int n = 0; n < frames; n++) out.pts.push_back(FFMS_GetFrameInfo(track, n)->PTS);

    // The video is opened as the plugin opens it: a video that cannot be
    // decoded gives no frame times in the Python app, and none here. This is
    // also where ffms2 refuses an index that belongs to another video.
    opened.source.reset(
        FFMS_CreateVideoSource(video.c_str(), out.track, index.get(), threads, FFMS_SEEK_NORMAL, &e.info));
    if (!opened.source) return fail(Msg::FrameIndexFailed, std::format("{} cannot be opened: {}", video, e.buffer));
    out.source_frames = FFMS_GetVideoProperties(opened.source.get())->NumFrames;
    return opened;
}

// pathlib: Path(path).parent.name
std::string parent_name(std::string_view path) {
    const std::string whole = py::path_str(path);
    const size_t slash = whole.rfind('/');
    if (slash == std::string::npos) return ""; // the parent is "."
    return py::path_name(slash == 0 ? "/" : std::string_view(whole).substr(0, slash));
}

} // namespace

Result<detail::OpenedVideo> detail::open_indexed_video(const std::string &video, const std::string &index_path,
                                                       const std::atomic<bool> *cancel, int threads) {
    start_ffms2();
    bool stale = false;
    Result<OpenedVideo> first = open_once(video, index_path, cancel, threads, stale);
    if (first || first.error().code == Msg::FrameIndexCancelled) {
        if (first) first->index.rebuilt = stale;
        return first;
    }
    // An index file that was read and then proved of no use (it is another
    // video's) is removed and the whole thing tried once more, as the Python
    // app does. (A file that is no index at all was replaced above already.)
    if (!exists(index_path)) return first;
    std::remove(index_path.c_str());
    bool unused = false;
    Result<OpenedVideo> second = open_once(video, index_path, cancel, threads, unused);
    if (second) second->index.rebuilt = true;
    return second;
}

Result<FrameIndex> read_frame_index(const std::string &video, const std::string &index_path,
                                    const std::atomic<bool> *cancel) {
    Result<detail::OpenedVideo> opened = detail::open_indexed_video(video, index_path, cancel, 1);
    if (!opened) return std::unexpected(opened.error());
    return std::move(opened->index);
}

std::vector<double> frame_times_ms(const FrameIndex &index) {
    std::vector<double> times;
    times.reserve(index.pts.size());
    for (const int64_t pts : index.pts) {
        // ffms2's own line of the timecodes file ("%.02f"), then Python's float() of it
        const std::string text = std::format("{:.2f}", static_cast<double>(pts * index.time_base_num) /
                                                           static_cast<double>(index.time_base_den));
        double value = 0;
        std::from_chars(text.data(), text.data() + text.size(), value);
        times.push_back(value);
    }
    return times;
}

std::string frame_index_name(std::string_view video_path, std::string_view full_path, int64_t size, int64_t mtime) {
    const std::string stem = py::path_stem(video_path);
    std::string folder = parent_name(video_path);
    if (folder.empty() || folder == ".") {
        Md5 md5;
        md5.update(std::span(reinterpret_cast<const uint8_t *>(full_path.data()), full_path.size()));
        std::string hex;
        for (const uint8_t byte : md5.digest()) hex += std::format("{:02x}", byte);
        return std::format("{}_{}_{}_{}.ffindex", stem, hex.substr(0, 8), size, mtime);
    }
    return std::format("{}_{}_{}_{}.ffindex", folder, stem, size, mtime);
}

Result<std::string> frame_index_path(const std::string &video, const std::string &folder) {
    struct stat st{};
    if (::stat(video.c_str(), &st) != 0) return fail(Msg::FileUnreadable, std::format("{} cannot be read", video));
    std::error_code ignored;
    const std::string full =
        std::filesystem::weakly_canonical(std::filesystem::absolute(video, ignored), ignored).string();
    return py::path_join(folder, frame_index_name(video, full, static_cast<int64_t>(st.st_size),
                                                  static_cast<int64_t>(st.st_mtim.tv_sec)));
}

} // namespace vsg::media
