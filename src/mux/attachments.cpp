#include "mux/attachments.h"

#include <algorithm>
#include <format>

#include "base/pytext.h"

namespace vsg::mux {

namespace {

// "Arial.ttf" with something put before its ending: "Arial (Source 2).ttf".
std::string with_note(const std::string &name, const std::string &note) {
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0) return std::format("{} ({})", name, note);
    return std::format("{} ({}){}", name.substr(0, dot), note, name.substr(dot));
}

} // namespace

AttachmentPlan plan_attachments(const std::vector<FontCandidate> &candidates) {
    AttachmentPlan plan;
    // names are held apart without regard to case: a folder they are taken out into may not tell them apart
    const auto taken = [&](const std::string &name) {
        const std::string lowered = py::lower(name);
        return std::any_of(plan.attached.begin(), plan.attached.end(),
                           [&](const Attached &one) { return py::lower(one.name) == lowered; });
    };
    for (size_t i = 0; i < candidates.size(); ++i) {
        const FontCandidate &font = candidates[i];
        // 2. the same file again
        const auto same_file = std::find_if(plan.attached.begin(), plan.attached.end(), [&](const Attached &one) {
            return !font.sha256.empty() && candidates[one.candidate].sha256 == font.sha256;
        });
        if (same_file != plan.attached.end()) {
            plan.log.push_back(std::format("[Attachments] '{}' of {} is the same file as '{}' of {}: attached once.",
                                           font.name, font.source, same_file->name,
                                           candidates[same_file->candidate].source));
            continue;
        }
        // 1. and 3. its own name; where that is taken by another file, with where it came from
        std::string name = font.name;
        if (taken(name)) {
            name = with_note(font.name, font.source);
            for (int n = 2; taken(name); ++n) name = with_note(font.name, std::format("{}, {}", font.source, n));
            plan.log.push_back(std::format("[Attachments] Another file is called '{}' too: the one of {} is attached "
                                           "as '{}'.",
                                           font.name, font.source, name));
        }
        // 4. the same font in another file
        for (const Attached &other : plan.attached) {
            const FontCandidate &earlier = candidates[other.candidate];
            const bool shared = std::any_of(font.faces.begin(), font.faces.end(), [&](const std::string &face) {
                return std::find(earlier.faces.begin(), earlier.faces.end(), face) != earlier.faces.end();
            });
            if (!shared) continue;
            plan.same_font.push_back(
                {earlier.font, other.name, earlier.source, name, font.source, earlier.bytes, font.bytes});
            plan.log.push_back(std::format("[Attachments] WARNING: '{}' of {} and '{}' of {} are both the font '{}', "
                                           "in files that differ ({} and {} bytes). Both are attached.",
                                           other.name, earlier.source, name, font.source, earlier.font, earlier.bytes,
                                           font.bytes));
        }
        plan.attached.push_back({i, std::move(name)});
    }
    return plan;
}

} // namespace vsg::mux
