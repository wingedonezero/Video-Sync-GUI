#include "jobs/discover.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <format>
#include <utility>

#include <dirent.h>
#include <sys/stat.h>

#include "base/pytext.h"

namespace vsg::jobs {
namespace {

enum class Kind { Missing, File, Folder, Other, Unreadable };

// Path.exists(), is_file() and is_dir() in one look (links are followed).
// Python calls a path that cannot be looked at for want of permission an
// error, not a missing one.
Kind kind_of(const std::string &path, int *error = nullptr) {
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0) {
        if (error) *error = errno;
        return errno == ENOENT || errno == ENOTDIR || errno == EBADF || errno == ELOOP ? Kind::Missing
                                                                                       : Kind::Unreadable;
    }
    if (S_ISREG(info.st_mode)) return Kind::File;
    if (S_ISDIR(info.st_mode)) return Kind::Folder;
    return Kind::Other;
}

// A file name as the characters Python has for it: a byte that is no UTF-8
// becomes the stand-in U+DC00 + the byte ("surrogateescape"), so names that
// are no text still compare the way they do there.
std::u32string name_characters(std::string_view name) {
    std::u32string out;
    const auto byte = [&](size_t i) { return static_cast<unsigned char>(name[i]); };
    for (size_t i = 0; i < name.size();) {
        const unsigned char lead = byte(i);
        size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
        char32_t c = length == 1 ? lead : length == 2 ? lead & 0x1Fu : length == 3 ? lead & 0x0Fu : lead & 0x07u;
        bool good = length != 0 && i + length <= name.size();
        for (size_t k = 1; good && k < length; ++k) {
            good = (byte(i + k) & 0xC0) == 0x80;
            c = (c << 6) | (byte(i + k) & 0x3Fu);
        }
        // the shortest form only, no surrogate, nothing past U+10FFFF
        static constexpr char32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
        if (good) good = c >= least[length] && !(c >= 0xD800 && c <= 0xDFFF) && c <= 0x10FFFF;
        if (good) {
            out.push_back(c);
            i += length;
        } else {
            out.push_back(0xDC00 + lead);
            ++i;
        }
    }
    return out;
}

bool is_stand_in(char32_t c) {
    return c >= 0xDC80 && c <= 0xDCFF;
}

// text.lower() of such characters: the stand-ins have no case and end a
// word, so the text between them is lowered piece by piece.
std::u32string lowered(std::u32string_view text) {
    std::u32string out;
    for (size_t i = 0; i < text.size();) {
        if (is_stand_in(text[i])) {
            out.push_back(text[i++]);
            continue;
        }
        size_t end = i;
        while (end < text.size() && !is_stand_in(text[end])) ++end;
        out += py::code_points(py::lower(py::utf8(text.substr(i, end - i))));
        i = end;
    }
    return out;
}

// One piece of natural_sort_key's list: text (lowered), or a number as its
// digits without leading zeros (Python's int has no upper limit).
struct Piece {
    bool number = false;
    std::u32string text;
};

std::vector<Piece> natural_key(std::string_view name) {
    // re.split(r"(\d+)", s): text, digits, text, ..., always starting and
    // ending with text (empty when the name starts or ends with a digit)
    std::vector<Piece> key;
    const std::u32string all = name_characters(name);
    for (size_t i = 0;;) {
        size_t end = i;
        while (end < all.size() && py::decimal_digit(all[end]) < 0) ++end;
        // (a piece of digits that are no decimal digits, a superscript two
        // alone between numbers, is text here; Python stops with an error)
        key.push_back({false, lowered(std::u32string_view(all).substr(i, end - i))});
        if (end == all.size()) break;
        Piece digits{true, {}};
        for (i = end; i < all.size() && py::decimal_digit(all[i]) >= 0; ++i) {
            const int value = py::decimal_digit(all[i]);
            if (value != 0 || !digits.text.empty()) digits.text.push_back(static_cast<char32_t>(U'0' + value));
        }
        key.push_back(std::move(digits));
    }
    return key;
}

int compare(const Piece &a, const Piece &b) {
    if (a.number && b.number && a.text.size() != b.text.size()) return a.text.size() < b.text.size() ? -1 : 1;
    return a.text < b.text ? -1 : b.text < a.text ? 1 : 0;
}

bool key_less(const std::vector<Piece> &a, const std::vector<Piece> &b) {
    for (size_t i = 0; i < a.size() && i < b.size(); ++i)
        if (const int order = compare(a[i], b[i]); order != 0) return order < 0;
    return a.size() < b.size();
}

// Path.suffix: from the name's last dot on, when that dot neither starts
// nor ends the name.
std::string_view suffix_of(std::string_view name) {
    const size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot == name.size() - 1) return {};
    return name.substr(dot);
}

bool is_video_name(std::string_view name) {
    const std::string suffix = py::lower_for_compare(suffix_of(name));
    return suffix == ".mkv" || suffix == ".mp4" || suffix == ".m4v";
}

std::string source_name(size_t position) {
    return std::format("Source {}", position + 1);
}

} // namespace

bool queue_name_less(const std::string &a, const std::string &b) {
    return key_less(natural_key(a), natural_key(b));
}

void sort_for_queue(std::vector<Job> &jobs) {
    std::vector<std::pair<std::vector<Piece>, Job>> keyed;
    keyed.reserve(jobs.size());
    for (Job &job : jobs) {
        std::vector<Piece> key =
            natural_key(job.sources.empty() ? std::string() : py::path_name(job.sources.front().path));
        keyed.emplace_back(std::move(key), std::move(job));
    }
    std::stable_sort(keyed.begin(), keyed.end(),
                     [](const auto &a, const auto &b) { return key_less(a.first, b.first); });
    for (size_t i = 0; i < jobs.size(); ++i) jobs[i] = std::move(keyed[i].second);
}

Result<Found> discover_jobs(const std::vector<std::string> &paths) {
    // the dialog: every field without the space around it, the empty ones not sources
    std::vector<Source> given;
    for (size_t i = 0; i < paths.size(); ++i)
        if (std::string path = py::strip(paths[i]); !path.empty())
            given.push_back({source_name(i), py::path_str(path)});
    if (given.empty() || given.front().name != "Source 1")
        return fail(Msg::JobsSource1Missing, "Source 1 (the reference) is not given");

    const std::string &first = given.front().path;
    int error = 0;
    const Kind first_kind = kind_of(first, &error);
    if (first_kind == Kind::Missing)
        return fail(Msg::JobsSource1NotFound, std::format("Source 1 does not exist: {}", first));
    if (first_kind == Kind::Unreadable)
        return fail(Msg::JobsSourceUnreadable,
                    std::format("Source 1 cannot be looked at: {}: {}", first, std::strerror(error)));
    if (first_kind == Kind::Other)
        return fail(Msg::JobsSource1NotFileOrFolder, std::format("Source 1 is neither a file nor a folder: {}", first));

    Found found;
    if (first_kind == Kind::File) {
        // one job: Source 1, and every other source that is a file
        Job job{{given.front()}};
        for (size_t i = 1; i < given.size(); ++i) {
            const Kind kind = kind_of(given[i].path, &error);
            if (kind == Kind::Unreadable)
                return fail(Msg::JobsSourceUnreadable, std::format("{} cannot be looked at: {}: {}", given[i].name,
                                                                   given[i].path, std::strerror(error)));
            if (kind == Kind::File) {
                job.sources.push_back(given[i]);
            } else {
                found.left_out.push_back(
                    {Msg::JobsSourceLeftOut,
                     std::format("{} is left out: Source 1 is a file and {} is {}", given[i].name, given[i].path,
                                 kind == Kind::Missing ? "not there" : "not a file")});
            }
        }
        found.jobs.push_back(std::move(job));
        return found;
    }

    // a folder: a job for every video file in it
    for (size_t i = 1; i < given.size(); ++i) {
        const Kind kind = kind_of(given[i].path, &error);
        if (kind == Kind::Unreadable)
            return fail(Msg::JobsSourceUnreadable, std::format("{} cannot be looked at: {}: {}", given[i].name,
                                                               given[i].path, std::strerror(error)));
        if (kind == Kind::File)
            return fail(
                Msg::JobsSourcesMixed,
                std::format("Source 1 is a folder, so every other source must be a folder too: {} is a file ({})",
                            given[i].name, given[i].path));
    }
    found.batch = true;
    found.folder = first;

    std::vector<std::string> names;
    DIR *dir = ::opendir(first.c_str());
    if (!dir)
        return fail(Msg::JobsSourceUnreadable,
                    std::format("Source 1's folder cannot be read: {}: {}", first, std::strerror(errno)));
    errno = 0;
    for (const dirent *entry; (entry = ::readdir(dir)) != nullptr; errno = 0) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        names.push_back(name);
    }
    const int read_error = errno;
    ::closedir(dir);
    if (read_error != 0)
        return fail(Msg::JobsSourceUnreadable,
                    std::format("Source 1's folder cannot be read: {}: {}", first, std::strerror(read_error)));

    // sorted(...) of paths in one folder: by name, character by character
    std::vector<std::pair<std::u32string, std::string>> videos;
    for (const std::string &name : names) {
        if (!is_video_name(name)) continue;
        const Kind kind = kind_of(py::path_join(first, name), &error);
        if (kind == Kind::Unreadable)
            return fail(Msg::JobsSourceUnreadable,
                        std::format("{} cannot be looked at: {}", py::path_join(first, name), std::strerror(error)));
        if (kind == Kind::File) videos.emplace_back(name_characters(name), name);
    }
    std::sort(videos.begin(), videos.end());

    for (const auto &[characters, name] : videos) {
        Job job{{{"Source 1", py::path_join(first, name)}}};
        for (size_t i = 1; i < given.size(); ++i) {
            const std::string match = py::path_join(given[i].path, name);
            const Kind kind = kind_of(match, &error);
            if (kind == Kind::Unreadable)
                return fail(Msg::JobsSourceUnreadable,
                            std::format("{} cannot be looked at: {}", match, std::strerror(error)));
            if (kind == Kind::File) job.sources.push_back({given[i].name, match});
        }
        found.jobs.push_back(std::move(job));
    }
    return found;
}

} // namespace vsg::jobs
