#include "stepping/sequence.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>

#include "media/frames.h"

namespace vsg::stepping {
namespace {

constexpr double kCap = 8.0;   // a pair of unlike pictures costs no more than this
constexpr double kOpen = 40.0; // to begin leaving frames without a partner
constexpr double kNext = 2.0;  // for each such frame
constexpr double kNever = std::numeric_limits<double>::infinity();

double brightness(const SmallPicture &p) {
    int64_t sum = 0;
    for (const uint8_t v : p) sum += v;
    return static_cast<double>(sum) / static_cast<double>(p.size());
}

// The runs of one picture that frames a..b of a row lie in (the runs at the ends taken whole, inside the row).
std::vector<PictureRun> runs_round(std::span<const SmallPicture> row, int64_t first_frame, int64_t a, int64_t b,
                                   double same_limit) {
    const int64_t n = static_cast<int64_t>(row.size());
    if (n == 0) return {};
    a = std::clamp<int64_t>(a, 0, n - 1);
    b = std::clamp<int64_t>(b, a, n - 1);
    const auto step = [&](int64_t g) {
        return picture_distance(row[static_cast<size_t>(g)], row[static_cast<size_t>(g - 1)]);
    };
    while (a > 0 && step(a) <= same_limit) a--;
    while (b < n - 1 && step(b + 1) <= same_limit) b++;
    std::vector<PictureRun> out;
    int64_t from = a;
    for (int64_t g = a + 1; g <= b + 1; g++)
        if (g == b + 1 || step(g) > same_limit) {
            out.push_back({first_frame + from, g - from, brightness(row[static_cast<size_t>(from)])});
            from = g;
        }
    return out;
}

} // namespace

SmallPicture small_picture(std::span<const uint8_t> plane, int width, int height, int bytes, int depth) {
    SmallPicture out{};
    if (width <= 0 || height <= 0 || (bytes != 1 && bytes != 2)) return out;
    if (plane.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * static_cast<size_t>(bytes))
        return out;
    const int down = std::max(0, depth - 8);
    for (int cy = 0; cy < kSmallHeight; cy++) {
        const int y0 = cy * height / kSmallHeight, y1 = std::max(y0 + 1, (cy + 1) * height / kSmallHeight);
        for (int cx = 0; cx < kSmallWidth; cx++) {
            const int x0 = cx * width / kSmallWidth, x1 = std::max(x0 + 1, (cx + 1) * width / kSmallWidth);
            uint64_t sum = 0;
            for (int y = y0; y < y1 && y < height; y++) {
                const size_t line = static_cast<size_t>(y) * static_cast<size_t>(width) * static_cast<size_t>(bytes);
                for (int x = x0; x < x1 && x < width; x++) {
                    const size_t at = line + static_cast<size_t>(x) * static_cast<size_t>(bytes);
                    // (two bytes to a sample: in this machine's order, as the frame reader gives them)
                    sum += bytes == 1 ? plane[at] : static_cast<uint64_t>(plane[at] | (plane[at + 1] << 8)) >> down;
                }
            }
            const uint64_t count =
                static_cast<uint64_t>(std::min(y1, height) - y0) * static_cast<uint64_t>(std::min(x1, width) - x0);
            out[static_cast<size_t>(cy * kSmallWidth + cx)] =
                static_cast<uint8_t>(std::min<uint64_t>(255, (sum + count / 2) / std::max<uint64_t>(1, count)));
        }
    }
    return out;
}

double picture_distance(const SmallPicture &a, const SmallPicture &b) {
    int64_t sum = 0;
    for (size_t i = 0; i < a.size(); i++) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
    return static_cast<double>(sum) / static_cast<double>(a.size());
}

struct PictureSource::Impl {
    std::optional<media::FrameReader> reader;
    std::string error;
    media::PlaneFrame plane;
    int depth = 8;
};

PictureSource::PictureSource(const std::string &video, const std::string &index_path, const std::atomic<bool> *cancel)
    : impl_(std::make_unique<Impl>()) {
    auto reader = media::FrameReader::open(video, index_path, cancel);
    if (!reader) {
        impl_->error = reader.error().text;
        return;
    }
    impl_->reader.emplace(std::move(*reader));
    // the samples' bits, from the pixel format's name ("yuv420p10le": 10)
    const std::string &format = impl_->reader->pixel_format();
    if (const size_t p = format.rfind('p'); p != std::string::npos && p + 1 < format.size()) {
        int depth = 0;
        for (size_t k = p + 1; k < format.size() && format[k] >= '0' && format[k] <= '9'; k++)
            depth = depth * 10 + (format[k] - '0');
        if (depth >= 8 && depth <= 16) impl_->depth = depth;
    }
}
PictureSource::~PictureSource() = default;
PictureSource::PictureSource(PictureSource &&) noexcept = default;
bool PictureSource::ok() const {
    return impl_->reader.has_value();
}
const std::string &PictureSource::error() const {
    return impl_->error;
}
double PictureSource::fps() const {
    if (!impl_->reader) return 0;
    const Rational rate = impl_->reader->fps();
    return static_cast<double>(rate.num()) / static_cast<double>(rate.den());
}

PictureSource::Block PictureSource::block(double start_s, double end_s) {
    Block out;
    if (!impl_->reader) return out;
    media::FrameReader &reader = *impl_->reader;
    // the first frame at or after start_s (the frames' times rise)
    int64_t low = 0, high = reader.frames();
    while (low < high) {
        const int64_t mid = low + (high - low) / 2;
        if (reader.time_s(mid) < start_s)
            low = mid + 1;
        else
            high = mid;
    }
    out.first = low;
    for (int64_t n = low; n < reader.frames() && reader.time_s(n) < end_s; n++) {
        if (!reader.read_first_plane(n, impl_->plane)) break;
        out.pictures.push_back(small_picture(impl_->plane.data, impl_->plane.width, impl_->plane.height,
                                             impl_->plane.bytes, impl_->plane.bytes == 1 ? 8 : impl_->depth));
    }
    return out;
}

SideOffset side_offset(std::span<const SmallPicture> ref, std::span<const SmallPicture> src, int64_t src_from,
                       int64_t src_to, int64_t reach) {
    SideOffset out;
    const int64_t n = static_cast<int64_t>(ref.size());
    src_from = std::max<int64_t>(0, src_from);
    src_to = std::min<int64_t>(static_cast<int64_t>(src.size()), src_to);
    double best = kNever, second = kNever;
    for (int64_t offset = -reach; offset <= reach; offset++) {
        double sum = 0;
        int64_t count = 0;
        for (int64_t j = src_from; j < src_to; j++) {
            const int64_t i = j - offset;
            if (i < 0 || i >= n) continue;
            sum += picture_distance(ref[static_cast<size_t>(i)], src[static_cast<size_t>(j)]);
            count++;
        }
        // (an offset most of the side's frames have no partner at is not one to judge by)
        if (count * 2 < src_to - src_from || count == 0) continue;
        const double mean = sum / static_cast<double>(count);
        if (mean < best) {
            second = best;
            best = mean;
            out.offset = offset;
        } else if (mean < second) {
            second = mean;
        }
    }
    out.distance = best;
    out.next_best = second;
    // the same picture at the best offset (two encodes of one frame are within about 1 of each other), and
    // clearly not at any other
    out.clear = best < 1.0 && second >= 2 * best + 0.2;
    return out;
}

SequenceComparison compare_sequences(std::span<const SmallPicture> ref, int64_t ref_first,
                                     std::span<const SmallPicture> src, int64_t src_first, int64_t start_offset,
                                     int64_t end_offset) {
    SequenceComparison out;
    const size_t n = ref.size(), m = src.size();
    if (n == 0 || m == 0) return out;
    const size_t width = m + 1;
    const auto at = [&](size_t i, size_t j) { return i * width + j; };
    // i frames of Source 1 and j of the source are done, and the last step was: P a pair, R Source 1's frame
    // alone, S the source's frame alone. `from`: which of the three the step came from.
    std::vector<double> P((n + 1) * width, kNever), R((n + 1) * width, kNever), S((n + 1) * width, kNever);
    std::vector<uint8_t> fromP((n + 1) * width, 0), fromR((n + 1) * width, 0), fromS((n + 1) * width, 0);
    std::vector<double> dist(n * m);
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < m; j++) dist[i * m + j] = picture_distance(ref[i], src[j]);
    // it begins on the diagonal of start_offset (what lies before that in either row is not looked at)
    const size_t i0 = start_offset < 0 ? static_cast<size_t>(-start_offset) : 0;
    const size_t j0 = start_offset > 0 ? static_cast<size_t>(start_offset) : 0;
    if (i0 >= n || j0 >= m) return out;
    P[at(i0, j0)] = 0;
    const auto least = [](double p, double r, double s, uint8_t &which) {
        which = p <= r && p <= s ? 0 : r <= s ? 1 : 2;
        return which == 0 ? p : which == 1 ? r : s;
    };
    for (size_t i = i0 + 1; i <= n; i++)
        for (size_t j = j0 + 1; j <= m; j++) {
            const size_t here = at(i, j), diag = at(i - 1, j - 1), up = at(i - 1, j), left = at(i, j - 1);
            uint8_t which = 0;
            P[here] = least(P[diag], R[diag], S[diag], which) + std::min(dist[(i - 1) * m + (j - 1)], kCap);
            fromP[here] = which;
            R[here] = least(P[up] + kOpen + kNext, R[up] + kNext, S[up] + kOpen + kNext, which);
            fromR[here] = which;
            S[here] = least(P[left] + kOpen + kNext, R[left] + kOpen + kNext, S[left] + kNext, which);
            fromS[here] = which;
        }
    // and ends on the diagonal of end_offset, at the last pair both rows still have
    const int64_t reach_j = static_cast<int64_t>(n) + end_offset;
    const size_t ei =
        reach_j <= static_cast<int64_t>(m) ? n : static_cast<size_t>(static_cast<int64_t>(m) - end_offset);
    const size_t ej = reach_j <= static_cast<int64_t>(m) ? static_cast<size_t>(std::max<int64_t>(0, reach_j)) : m;
    if (ei <= i0 || ej <= j0 || ei > n || ej > m || P[at(ei, ej)] == kNever) return out;
    // back along it
    struct Step {
        uint8_t kind; // 0 a pair, 1 Source 1's frame alone, 2 the source's
        size_t i, j;  // the frames' places in their rows (of a pair: both)
    };
    std::vector<Step> steps;
    uint8_t state = 0;
    size_t i = ei, j = ej;
    while (i > i0 && j > j0) {
        const size_t here = at(i, j);
        if (state == 0) {
            steps.push_back({0, i - 1, j - 1});
            state = fromP[here];
            i--, j--;
        } else if (state == 1) {
            steps.push_back({1, i - 1, 0});
            state = fromR[here];
            i--;
        } else {
            steps.push_back({2, 0, j - 1});
            state = fromS[here];
            j--;
        }
    }
    std::reverse(steps.begin(), steps.end());

    std::vector<double> fits;
    for (const Step &s : steps)
        if (s.kind == 0) fits.push_back(dist[s.i * m + s.j]);
    if (fits.empty()) return out;
    std::vector<double> sorted = fits;
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
    out.noise = sorted[sorted.size() / 2];
    // (two encodes of one picture never differ by nothing; a floor keeps a clean pair of files from calling
    // every repeated frame a new picture)
    out.same_limit = std::max(0.25, 4 * out.noise);
    out.paired = static_cast<int64_t>(fits.size());
    out.same = std::count_if(fits.begin(), fits.end(), [&](double f) { return f <= out.same_limit; });

    const Step *first_pair = nullptr, *last_pair = nullptr;
    for (const Step &s : steps)
        if (s.kind == 0) {
            if (!first_pair) first_pair = &s;
            last_pair = &s;
        }
    const auto offset = [&](const Step &s) {
        return (src_first + static_cast<int64_t>(s.j)) - (ref_first + static_cast<int64_t>(s.i));
    };
    out.offset_before = offset(*first_pair);
    out.offset_after = offset(*last_pair);
    // the differences: frames alone between two pairs
    for (size_t k = 0; k < steps.size();) {
        if (steps[k].kind == 0) {
            k++;
            continue;
        }
        size_t end = k;
        SequenceDifference d;
        while (end < steps.size() && steps[end].kind != 0) {
            (steps[end].kind == 1 ? d.ref_alone : d.src_alone)++;
            end++;
        }
        if (k > 0 && end < steps.size()) { // (between two pairs: the steps begin and end with one)
            const Step &before = steps[k - 1], &after = steps[end];
            d.ref_resumes = ref_first + static_cast<int64_t>(after.i);
            d.src_resumes = src_first + static_cast<int64_t>(after.j);
            d.ref_runs = runs_round(ref, ref_first, static_cast<int64_t>(before.i), static_cast<int64_t>(after.i),
                                    out.same_limit);
            d.src_runs = runs_round(src, src_first, static_cast<int64_t>(before.j), static_cast<int64_t>(after.j),
                                    out.same_limit);
            out.differences.push_back(std::move(d));
        }
        k = end;
    }
    return out;
}

} // namespace vsg::stepping
