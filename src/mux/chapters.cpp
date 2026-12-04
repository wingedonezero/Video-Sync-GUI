#include "mux/chapters.h"

#include <algorithm>
#include <format>
#include <memory>
#include <set>

#include <json.hpp>

#include "base/pytext.h"
#include "base/xml.h"

namespace vsg::mux {

namespace {

using nlohmann::json;

std::unexpected<Error> invalid(std::string text) {
    return fail(Msg::ChaptersInvalid, std::move(text));
}

// text.split(sep): the pieces between the separators, empty ones too.
std::vector<std::string> split_on(std::string_view text, char sep) {
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t at = text.find(sep, from);
        out.emplace_back(text.substr(from, at == std::string_view::npos ? at : at - from));
        if (at == std::string_view::npos) return out;
        from = at + 1;
    }
}

// Python's a // b for whole numbers (the quotient rounded down).
int64_t floor_div(int64_t a, int64_t b) {
    const int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

// The document as a tree whose elements keep their place in memory while
// others are added and taken out (the chapter file is changed in place: an
// end added to an atom, a doubled atom dropped, a display replaced).
struct Node {
    std::string tag;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::optional<std::string> text; // nothing: the element has no text (Python's None)
    std::vector<std::unique_ptr<Node>> children;
    Node *parent = nullptr;

    Node *find(std::string_view name) const {
        for (const auto &child : children)
            if (child->tag == name) return child.get();
        return nullptr;
    }
    // every element of that name below this one, in the document's order
    void below(std::string_view name, std::vector<Node *> &out) const {
        for (const auto &child : children) {
            if (child->tag == name) out.push_back(child.get());
            child->below(name, out);
        }
    }
    Node *add(std::string name) {
        children.push_back(std::make_unique<Node>());
        children.back()->tag = std::move(name);
        children.back()->parent = this;
        return children.back().get();
    }
    bool has_text() const { return text && !text->empty(); }
};

std::unique_ptr<Node> tree_of(const XmlElement &element, Node *parent) {
    auto node = std::make_unique<Node>();
    node->tag = element.tag;
    node->attributes = element.attributes;
    // (the Python reader drops text that is only white space between elements)
    const bool blank = element.text.find_first_not_of(" \t\r\n") == std::string::npos;
    if (!element.text.empty() && !(blank && !element.children.empty())) node->text = element.text;
    node->parent = parent;
    for (const XmlElement &child : element.children) node->children.push_back(tree_of(child, node.get()));
    return node;
}

XmlElement element_of(const Node &node) {
    XmlElement element;
    element.tag = node.tag;
    element.attributes = node.attributes;
    element.text = node.text.value_or("");
    for (const auto &child : node.children) element.children.push_back(element_of(*child));
    return element;
}

// Every element of that name in the document (the Python code's "//Name").
std::vector<Node *> all(Node &root, std::string_view name) {
    std::vector<Node *> out;
    if (root.tag == name) out.push_back(&root);
    root.below(name, out);
    return out;
}

// A chapter's name for the log: its first ChapterString's text ("None" for
// one without text), or "Chapter Atom N" when it has none.
std::string name_of(const Node &atom, size_t place) {
    std::vector<Node *> strings;
    atom.below("ChapterString", strings);
    if (strings.empty()) return std::format("Chapter Atom {}", place + 1);
    return strings.front()->text.value_or("None");
}

Result<void> move_all(Node &root, int64_t by_ns) {
    for (const char *tag : {"ChapterTimeStart", "ChapterTimeEnd"})
        for (Node *node : all(root, tag)) {
            if (!node->has_text()) continue;
            const auto time = parse_chapter_time(*node->text);
            if (!time) return std::unexpected(time.error());
            node->text = chapter_time(Ns(time->value + by_ns));
        }
    return {};
}

Result<void> snap(Node &root, const KeyframeTimes &keyframes, const ChapterSettings &settings,
                  const std::function<void(const std::string &)> &log) {
    const int64_t threshold_ns = settings.snap_threshold_ms * 1'000'000;
    std::vector<int64_t> times;
    for (const Ns time : keyframes.times) times.push_back(time.value);
    const std::set<int64_t> stored(times.begin(), times.end());
    int64_t moved = 0, on_keyframe = 0, too_far = 0;
    log(std::format("[Chapters] Snapping with mode={}, threshold={}ms...", settings.snap_mode,
                    settings.snap_threshold_ms));

    // The file stores this very time as a keyframe's. A chapter keeps whole
    // nanoseconds while the video's times are rounded (a half up) to the
    // file's unit, so a chapter on a keyframe's exact frame time is under
    // half a unit from the stored one: the same frame, and the chapter's
    // exact time is kept.
    const auto is_stored = [&](int64_t ns) {
        if (!keyframes.unit_ns) return stored.contains(ns);
        const int64_t unit = *keyframes.unit_ns;
        return stored.contains(floor_div(ns + floor_div(unit, 2), unit) * unit);
    };
    const auto candidate = [&](int64_t ns) {
        if (times.empty()) return ns;
        const size_t i = static_cast<size_t>(std::upper_bound(times.begin(), times.end(), ns) - times.begin());
        const int64_t before = i > 0 ? times[i - 1] : times.front();
        if (settings.snap_mode == "previous") return before;
        const int64_t after = i < times.size() ? times[i] : times.back();
        const int64_t to_before = ns > before ? ns - before : before - ns;
        const int64_t to_after = ns > after ? ns - after : after - ns;
        return to_before <= to_after ? before : after;
    };

    const std::vector<Node *> atoms = all(root, "ChapterAtom");
    for (size_t i = 0; i < atoms.size(); ++i) {
        const std::string name = name_of(*atoms[i], i);
        for (const char *tag : {"ChapterTimeStart", "ChapterTimeEnd"}) {
            const bool start = std::string_view(tag) == "ChapterTimeStart";
            if (!start && settings.snap_starts_only) continue;
            Node *node = atoms[i]->find(tag);
            if (!node || !node->has_text()) continue;
            const auto parsed = parse_chapter_time(*node->text);
            if (!parsed) return std::unexpected(parsed.error());
            const int64_t original = parsed->value;
            const int64_t target = is_stored(original) ? original : candidate(original);
            const int64_t delta = target - original;
            const int64_t apart = delta < 0 ? -delta : delta;
            if (apart == 0) {
                on_keyframe += start;
                log(std::format("  - Kept '{}' ({}) - already on keyframe.", name, chapter_time_for_log(Ns(original))));
            } else if (apart <= threshold_ns) {
                node->text = chapter_time(Ns(target));
                moved += start;
                log(std::format("  - Snapped '{}' ({}) -> {} (moved by {})", name, chapter_time_for_log(Ns(original)),
                                chapter_time_for_log(Ns(target)), chapter_delta_for_log(Ns(delta))));
            } else {
                too_far += start;
                log(std::format("  - Skipped '{}' ({}) - nearest keyframe is {} away (exceeds threshold).", name,
                                chapter_time_for_log(Ns(original)), chapter_delta_for_log(Ns(delta))));
            }
        }
    }
    log(std::format("[Chapters] Snap complete: {} moved, {} on keyframe, {} skipped.", moved, on_keyframe, too_far));
    return {};
}

// Sorted by start, one chapter to a start, each ending where the next begins
// and the last at the file's end.
Result<void> normalize(Node &root, std::optional<Ns> file_duration,
                       const std::function<void(const std::string &)> &log) {
    struct Chapter {
        Node *atom;
        int64_t start;
        std::string name;
    };
    std::vector<Chapter> chapters;
    const std::vector<Node *> atoms = all(root, "ChapterAtom");
    for (size_t i = 0; i < atoms.size(); ++i) {
        const Node *start = atoms[i]->find("ChapterTimeStart");
        if (!start || !start->has_text()) continue;
        const auto time = parse_chapter_time(*start->text);
        if (!time) return std::unexpected(time.error());
        chapters.push_back({atoms[i], time->value, name_of(*atoms[i], i)});
    }
    std::stable_sort(chapters.begin(), chapters.end(),
                     [](const Chapter &a, const Chapter &b) { return a.start < b.start; });

    std::vector<Chapter> unique;
    std::set<int64_t> seen;
    for (const Chapter &chapter : chapters) {
        if (seen.insert(chapter.start).second) {
            unique.push_back(chapter);
            continue;
        }
        log(std::format("  - Removed duplicate chapter '{}' found at timestamp {}", chapter.name,
                        chapter_time_for_log(Ns(chapter.start))));
        if (Node *parent = chapter.atom->parent)
            std::erase_if(parent->children,
                          [&](const std::unique_ptr<Node> &child) { return child.get() == chapter.atom; });
    }

    for (size_t i = 0; i < unique.size(); ++i) {
        Node *atom = unique[i].atom;
        const int64_t start = unique[i].start;
        Node *end = atom->find("ChapterTimeEnd");
        const std::optional<std::string> original = end && end->has_text() ? end->text : std::nullopt;
        int64_t wanted = 0;
        std::string reason;
        if (i + 1 < unique.size()) {
            wanted = unique[i + 1].start;
            reason = " (to create seamless chapters)";
        } else {
            // the last chapter: the file's end when that is known; else its own end, at least a second after its start
            int64_t own = start;
            if (original) {
                const auto time = parse_chapter_time(*original);
                if (!time) return std::unexpected(time.error());
                own = time->value;
            }
            if (file_duration && file_duration->value >= start) {
                wanted = file_duration->value;
                reason = " (clamped to file duration)";
            } else {
                wanted = std::max(start + 1'000'000'000, own);
                reason = " (start + 1s heuristic; file duration unavailable)";
            }
        }
        if (!end) end = atom->add("ChapterTimeEnd");
        const std::string text = chapter_time(Ns(wanted));
        if (end->text != text) {
            std::string shown = "None";
            if (original) {
                const auto time = parse_chapter_time(*original);
                if (!time) return std::unexpected(time.error());
                shown = chapter_time_for_log(*time);
            }
            log(std::format("  - Normalized '{}' end time: ({} -> {}){}", unique[i].name, shown,
                            chapter_time_for_log(Ns(wanted)), reason));
            end->text = text;
        }
    }
    return {};
}

void rename(Node &root, const std::function<void(const std::string &)> &log) {
    log("[Chapters] Renaming chapters to \"Chapter NN\"...");
    const std::vector<Node *> atoms = all(root, "ChapterAtom");
    for (size_t i = 0; i < atoms.size(); ++i) {
        Node *atom = atoms[i];
        // the languages of the chapter's first name are kept for the new one
        std::string language = "und", ietf = "und";
        if (Node *display = atom->find("ChapterDisplay")) {
            const Node *old = display->find("ChapterLanguage");
            language = old && old->has_text() ? py::strip(*old->text) : "und";
            const Node *tag = display->find("ChapLanguageIETF");
            if (tag && tag->has_text()) {
                ietf = py::strip(*tag->text);
            } else {
                static const std::pair<const char *, const char *> known[] = {
                    {"eng", "en"}, {"jpn", "ja"}, {"spa", "es"}, {"fra", "fr"}, {"deu", "de"},
                    {"ita", "it"}, {"por", "pt"}, {"rus", "ru"}, {"kor", "ko"}, {"zho", "zh"}};
                ietf = "und";
                for (const auto &[three, two] : known)
                    if (language == three) ietf = two;
            }
            std::erase_if(atom->children, [&](const std::unique_ptr<Node> &child) { return child.get() == display; });
        }
        Node *display = atom->add("ChapterDisplay");
        display->add("ChapterString")->text = std::format("Chapter {:02d}", i + 1);
        display->add("ChapterLanguage")->text = language;
        display->add("ChapLanguageIETF")->text = ietf;
        log(std::format("  - Renamed chapter {} (language: {}, IETF: {})", i + 1, language, ietf));
    }
}

} // namespace

Result<Ns> parse_chapter_time(std::string_view text) {
    const std::string whole = py::strip(text);
    const std::vector<std::string> parts = split_on(whole, ':');
    const auto bad = [&] { return invalid(std::format("'{}' is no chapter time", std::string(text))); };
    if (parts.size() != 3) return bad();
    const size_t dot = parts[2].find('.');
    const std::string seconds = parts[2].substr(0, dot);
    // (of more than one point, what stands between the first two is the fraction)
    std::string fraction = "0";
    if (dot != std::string::npos) {
        const size_t next = parts[2].find('.', dot + 1);
        fraction = parts[2].substr(dot + 1, next == std::string::npos ? std::string::npos : next - dot - 1);
    }
    fraction = (fraction + "000000000").substr(0, 9);
    const auto hh = py::to_int(parts[0]), mm = py::to_int(parts[1]), ss = py::to_int(seconds),
               ff = py::to_int(fraction);
    if (!hh || !mm || !ss || !ff) return bad();
    return Ns((*hh * 3600 + *mm * 60 + *ss) * 1'000'000'000 + *ff);
}

std::string chapter_time(Ns time) {
    const int64_t ns = std::max<int64_t>(0, time.value);
    const int64_t seconds = ns / 1'000'000'000;
    return std::format("{:02d}:{:02d}:{:02d}.{:09d}", seconds / 3600, seconds % 3600 / 60, seconds % 60,
                       ns % 1'000'000'000);
}

std::string chapter_time_for_log(Ns time) {
    const int64_t ns = std::max<int64_t>(0, time.value);
    const int64_t us = ns / 1000, ms = us / 1000, seconds = ms / 1000;
    return std::format("{:02d}:{:02d}:{:02d}.{:03d}.{:03d}.{:03d}", seconds / 3600, seconds % 3600 / 60, seconds % 60,
                       ms % 1000, us % 1000, ns % 1000);
}

std::string chapter_delta_for_log(Ns delta) {
    const int64_t apart = delta.value < 0 ? -delta.value : delta.value;
    const char *sign = delta.value > 0 ? "+" : "-";
    if (apart == 0) return "0ns";
    if (apart < 1'000) return std::format("{}{}ns", sign, apart);
    if (apart < 1'000'000) return std::format("{}{:.3f}µs", sign, static_cast<double>(apart) / 1'000.0);
    return std::format("{}{:.3f}ms", sign, static_cast<double>(apart) / 1'000'000.0);
}

std::optional<KeyframeTimes> parse_keyframes(std::string_view ffprobe_json, std::vector<std::string> &log) {
    const auto unreadable = [&](const std::string &why) {
        log.push_back("[WARN] Could not parse ffprobe keyframe JSON: " + why);
        return std::nullopt;
    };
    const json data = json::parse(ffprobe_json, nullptr, false);
    if (!data.is_object()) return unreadable("not JSON");
    const auto streams = data.find("streams");
    if (streams == data.end() || !streams->is_array() || streams->empty() || !(*streams)[0].is_object() ||
        !(*streams)[0].contains("time_base") || !(*streams)[0]["time_base"].is_string())
        return unreadable("no stream with a time base");
    const std::vector<std::string> base = split_on((*streams)[0]["time_base"].get<std::string>(), '/');
    const auto num = base.size() == 2 ? py::to_int(base[0]) : std::nullopt;
    const auto den = base.size() == 2 ? py::to_int(base[1]) : std::nullopt;
    if (!num || !den || *den == 0) return unreadable("a time base that is no fraction");
    KeyframeTimes found;
    if (const auto packets = data.find("packets"); packets != data.end() && packets->is_array())
        for (const json &packet : *packets) {
            if (!packet.is_object() || !packet.contains("pts") || packet["pts"].is_null()) continue;
            const auto flags = packet.find("flags");
            if (flags == packet.end() || !flags->is_string() ||
                flags->get_ref<const std::string &>().find('K') == std::string::npos)
                continue;
            if (!packet["pts"].is_number_integer()) return unreadable("a packet time that is no whole number");
            // the packet's time in nanoseconds, a half rounded up
            found.times.push_back(
                Ns(floor_div(packet["pts"].get<int64_t>() * *num * 1'000'000'000 + floor_div(*den, 2), *den)));
        }
    std::sort(found.times.begin(), found.times.end());
    if (*num * 1'000'000'000 % *den == 0) found.unit_ns = floor_div(*num * 1'000'000'000, *den);
    log.push_back(std::format("[Chapters] Found {} keyframes for snapping.", found.times.size()));
    if (found.times.empty()) return std::nullopt;
    return found;
}

std::optional<Ns> parse_format_duration(std::string_view ffprobe_json, std::vector<std::string> &log) {
    const json data = json::parse(ffprobe_json, nullptr, false);
    const auto unreadable = [&](const std::string &why) {
        log.push_back("[WARN] Could not parse ffprobe duration JSON: " + why);
        return std::nullopt;
    };
    if (!data.is_object()) return unreadable("not JSON");
    const auto format = data.find("format");
    if (format == data.end() || !format->is_object()) return std::nullopt;
    const auto duration = format->find("duration");
    if (duration == format->end() || duration->is_null()) return std::nullopt;
    std::optional<double> seconds;
    if (duration->is_string()) {
        if (duration->get_ref<const std::string &>().empty()) return std::nullopt;
        seconds = py::to_float(duration->get_ref<const std::string &>());
    } else if (duration->is_number()) {
        if (duration->get<double>() == 0) return std::nullopt;
        seconds = duration->get<double>();
    }
    if (!seconds) return unreadable("a duration that is no number");
    return Ns(py::round_half_even(*seconds * 1'000'000'000));
}

Result<ChaptersDone> process_chapters(std::string_view xml, const ChapterWork &work) {
    const auto log = [&work](const std::string &line) {
        if (work.log) work.log(line);
    };
    if (xml.starts_with("\xEF\xBB\xBF")) xml.remove_prefix(3);
    auto document = parse_xml_document(xml);
    if (!document) return invalid(document.error().text);
    std::unique_ptr<Node> root = tree_of(document->root, nullptr);
    ChaptersDone done;

    // Chapters of another source: its first chapter in time, when that stood
    // at 0, marks the start of the file and is to stay there. Looked for
    // before anything is moved.
    Node *first_at_zero = nullptr;
    if (work.pin_first_to_zero) {
        Node *first = nullptr;
        std::optional<int64_t> least;
        for (Node *atom : all(*root, "ChapterAtom")) {
            const Node *start = atom->find("ChapterTimeStart");
            if (!start || !start->has_text()) continue;
            const auto time = parse_chapter_time(*start->text);
            if (!time) return std::unexpected(time.error());
            if (!least || time->value < *least) {
                least = time->value;
                first = atom;
            }
        }
        if (first && least == 0) first_at_zero = first;
    }

    // The other source's times onto Source 1's (before the snap, which is to Source 1's keyframes).
    if (work.donor_offset.value != 0) {
        log(std::format("[Chapters] Donor offset: shifting timestamps by {} (donor → Source 1 video time).",
                        chapter_delta_for_log(work.donor_offset)));
        if (const auto moved = move_all(*root, work.donor_offset.value); !moved) return std::unexpected(moved.error());
    }
    if (first_at_zero) {
        Node *start = first_at_zero->find("ChapterTimeStart");
        if (start && start->has_text()) {
            const auto now = parse_chapter_time(*start->text);
            if (!now) return std::unexpected(now.error());
            if (now->value != 0) {
                log(std::format("[Chapters] Pinning first-in-order chapter from {} back to 00:00:00.000 (was "
                                "originally at 0 in donor; chapter 1 marks file start).",
                                chapter_time_for_log(*now)));
                start->text = chapter_time(Ns(0));
                done.pinned_from = *now;
            }
        }
    }

    // The snap first, on the video's own times; then the move onto the
    // output's timeline. The video gets the same delay from mkvmerge, so a
    // chapter on a keyframe is on it in the output too.
    if (work.settings.snap) {
        const std::optional<KeyframeTimes> keyframes = work.keyframes ? work.keyframes() : std::nullopt;
        if (keyframes) {
            if (const auto snapped = snap(*root, *keyframes, work.settings, log); !snapped)
                return std::unexpected(snapped.error());
        } else {
            log("[Chapters] Snap skipped: could not load keyframes.");
        }
    }
    if (work.shift.value != 0) {
        log(std::format("[Chapters] Shifting all timestamps by +{}ms.", work.shift.value));
        if (const auto moved = move_all(*root, work.shift.value * 1'000'000); !moved)
            return std::unexpected(moved.error());
    }

    // The video's length, so that the last chapter ends where the file does.
    const std::optional<Ns> duration = work.duration ? work.duration() : std::nullopt;
    if (duration) log("[Chapters] Probed file duration: " + chapter_time_for_log(*duration));
    log("[Chapters] Normalizing chapter data...");
    if (const auto tidied = normalize(*root, duration, log); !tidied) return std::unexpected(tidied.error());
    if (work.settings.rename) rename(*root, log);

    done.xml = write_xml({document->comments_before, element_of(*root)});
    return done;
}

} // namespace vsg::mux
