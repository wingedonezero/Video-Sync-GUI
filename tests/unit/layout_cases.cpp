// `vsg-unit layouts <cases.json> <folder>`: runs src/jobs/layout.h, setup.h
// and src/mux/chapter_source.h on the cases of tests/data/layouts.json and
// prints what each gave, as one JSON object. tests/test_layouts.py compares
// that with what the Python app gave. Layout files are written under the
// folder.

#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>

#include <json.hpp>

#include "jobs/layout.h"
#include "jobs/setup.h"
#include "jobs/track_names.h"
#include "mux/chapter_source.h"

namespace {

using nlohmann::json;
using namespace vsg;

std::string read_file(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

jobs::Job job_of(const json &sources) {
    jobs::Job job;
    for (const json &pair : sources) job.sources.push_back({pair[0].get<std::string>(), pair[1].get<std::string>()});
    return job;
}

jobs::TrackInfo tracks_of(const json &listed) {
    jobs::TrackInfo out;
    for (const json &pair : listed) {
        std::vector<media::ListedTrack> list;
        for (const json &t : pair[1]) {
            media::ListedTrack track;
            track.source = t["source"];
            track.original_path = t["original_path"];
            track.id = t["id"];
            track.type = t["type"];
            track.codec_id = t["codec_id"];
            track.lang = t["lang"];
            track.name = t["name"];
            if (t["audio_channels"].is_number_integer()) track.audio_channels = t["audio_channels"].get<int64_t>();
            track.description = t["description"];
            list.push_back(std::move(track));
        }
        out.emplace_back(pair[0].get<std::string>(), std::move(list));
    }
    return out;
}

mux::ChapterProbe probe_of(const json &p) {
    mux::ChapterProbe out;
    out.codec_name = p["codec_name"];
    out.fps_num = p["fps_num"];
    out.fps_den = p["fps_den"];
    out.field_order = p["field_order"];
    out.width = p["width"];
    out.height = p["height"];
    out.ok = p["ok"];
    return out;
}

json probe_json(const mux::ChapterProbe &p) {
    return {{"codec_name", p.codec_name},
            {"fps_num", p.fps_num},
            {"fps_den", p.fps_den},
            {"field_order", p.field_order},
            {"width", p.width},
            {"height", p.height},
            {"ok", p.ok}};
}

json signatures_json(const jobs::TrackSignature &t, const jobs::StructureSignature &s) {
    json counts = json::object();
    for (const auto &[name, count] : t.counts) counts[name] = count;
    json structure = json::object();
    for (const auto &of : s.structure) {
        const auto list = [](const std::vector<jobs::StructureSignature::Track> &tracks) {
            json out = json::array();
            for (const auto &one : tracks)
                out.push_back({{"id", one.id}, {"codec_id", one.codec_id}, {"lang", one.lang}});
            return out;
        };
        structure[of.source] = {
            {"video", list(of.video)}, {"audio", list(of.audio)}, {"subtitles", list(of.subtitles)}};
    }
    return {{"track_signature", {{"signature", counts}, {"strict", t.strict}, {"total_tracks", t.total_tracks}}},
            {"structure_signature", {{"structure", structure}, {"hash", s.hash}}}};
}

// the rows as a window shows them: which track, and the three boxes
json shown(const std::vector<jobs::LayoutItem> &rows) {
    json out = json::array();
    for (const jobs::LayoutItem &r : rows)
        // (and, for an external subtitle, the source its "Sync to" list stands on; whether the row is a generated
        // track)
        out.push_back({r.source, r.type, r.id, r.is_default, r.type == "subtitles" && r.is_forced_display,
                       r.apply_track_name,
                       r.type == "subtitles" && r.source == "External" ? json(r.sync_to.value_or("Source 1")) : json(),
                       r.is_generated});
    return out;
}

// A layout saved under the folder with a fixed time, and what the file then
// holds: its text, and whether reading it and writing it again gives the
// same text.
json saved_file(jobs::LayoutData layout, const std::string &folder) {
    const auto saved = jobs::save_layout(folder, layout, "2026-12-02T10:00:00.123456");
    if (!saved) return {{"error", saved.error().text}};
    const std::string text = read_file(jobs::layout_file(folder, layout.job_id));
    json out = {{"text", text}, {"exists", jobs::layout_exists(folder, layout.job_id)}};
    auto again = jobs::load_layout(folder, layout.job_id);
    out["read_again"] = again && *again && jobs::layout_text(**again) == text;
    return out;
}

jobs::Setup opened(const json &c, const jobs::Job &job) {
    (void)job;
    jobs::TrackInfo tracks = tracks_of(c["tracks"]);
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string &source : jobs::available_sources(tracks)) {
        std::string file;
        for (const auto &[name, list] : tracks)
            if (name == source && !list.empty()) file = list.front().original_path;
        files.emplace_back(source, std::move(file));
    }
    const json &probes = c["probes"];
    std::vector<jobs::ChapterChoice> choices;
    for (mux::ChapterChoice &choice : mux::chapter_choices(files, [&](const std::string &file) {
             return probes.contains(file) ? probe_of(probes[file])
                                          : mux::ChapterProbe{}; // a file ffprobe gives nothing for
         }))
        choices.push_back({choice.source, choice.usable, choice.why_not, choice.probed});
    std::optional<jobs::LayoutData> saved;
    if (!c["saved"].is_null()) {
        auto parsed = jobs::parse_layout(c["saved"].dump());
        if (parsed)
            saved = std::move(*parsed);
        else
            std::fprintf(stderr, "saved layout refused: %s\n", parsed.error().text.c_str());
    }
    return jobs::open_setup(std::move(tracks), saved ? &*saved : nullptr, std::move(choices));
}

// A subtitle file looked at: ffprobe's own answer for it is in the reference (the test runs no tool).
const json *g_externals = nullptr;
Result<media::ListedTrack> looked_at(const std::string &file) {
    for (const json &e : *g_externals)
        if (e["file"].get<std::string>() == file) return jobs::external_track(file, e["ffprobe"].get<std::string>());
    return jobs::external_track(file, "");
}

json run_setup(const json &c, const std::string &folder) {
    const jobs::Job job = job_of(c["sources"]);
    jobs::Setup setup = opened(c, job);
    json choices = json::array();
    for (const jobs::ChapterChoice &choice : setup.chapter_choices)
        choices.push_back({choice.source, choice.usable, choice.why_not, choice.probed});
    json out;
    out["opened"] = {{"listed", jobs::available_sources(setup.tracks)},
                     {"rows", shown(setup.rows)},
                     {"attachments", setup.attachment_sources},
                     {"chapter_source", setup.chapter_source},
                     {"chapter_choices", choices},
                     {"from_saved", setup.from_saved}};
    json refused = json::array(), codes = json::array();
    size_t index = 0;
    for (const json &step : c["steps"]) {
        if (const auto done = jobs::apply_step(setup, step.dump(), jobs::StepTools{looked_at, {}}); !done) {
            refused.push_back(index);
            codes.push_back(static_cast<int>(done.error().code));
        }
        ++index;
    }
    out["refused"] = refused;
    out["refused_codes"] = codes;
    out["before_ok"] = shown(setup.rows);
    auto layout = jobs::finish(setup, job);
    if (!layout) {
        out["file"] = nullptr;
        out["not_saved"] = static_cast<int>(layout.error().code);
        return out;
    }
    out["file"] = saved_file(std::move(*layout), folder);
    return out;
}

json run_paste(const json &c, const std::string &folder) {
    auto copied = jobs::parse_layout(c["copied"].dump());
    if (!copied) return {{"error", copied.error().text}};
    const jobs::Job target = job_of(c["target_sources"]);
    auto pasted = jobs::paste_layout(*copied, target, tracks_of(c["target_tracks"]));
    if (!pasted)
        return {{"compatible", false},
                {"code", static_cast<int>(pasted.error().code)},
                {"why", pasted.error().text},
                {"file", nullptr}};
    return {{"compatible", true}, {"file", saved_file(std::move(*pasted), folder)}};
}

} // namespace

int run_layout_cases(const char *path, const char *folder) {
    const json data = json::parse(read_file(path));
    json out;
    g_externals = &data["externals"];

    // a subtitle file that is in no source, as a track to take: from ffprobe's answer for it
    out["externals"] = json::array();
    for (const json &c : data["externals"]) {
        const auto track = jobs::external_track(c["file"].get<std::string>(), c["ffprobe"].get<std::string>());
        if (track)
            out["externals"].push_back({{"track",
                                         {{"source", track->source},
                                          {"original_path", track->original_path},
                                          {"id", track->id},
                                          {"type", track->type},
                                          {"codec_id", track->codec_id},
                                          {"lang", track->lang},
                                          {"name", track->name}}}});
        else
            out["externals"].push_back({{"said", track.error().text}, {"code", static_cast<int>(track.error().code)}});
    }

    out["job_ids"] = json::array();
    for (const json &c : data["job_ids"]) out["job_ids"].push_back(jobs::job_id(job_of(c["sources"])));

    out["signatures"] = json::array();
    for (const json &c : data["signatures"]) {
        const jobs::TrackInfo tracks = tracks_of(c["tracks"]);
        out["signatures"].push_back(signatures_json(jobs::track_signature(tracks), jobs::structure_signature(tracks)));
    }

    out["setups"] = json::array();
    size_t n = 0;
    for (const json &c : data["setups"])
        out["setups"].push_back(run_setup(c, std::string(folder) + "/setup_" + std::to_string(n++)));

    // the steps the Python window does otherwise: what they give here
    out["python_defects"] = json::array();
    for (const json &c : data["python_defects"]) {
        json as_setup = c;
        as_setup["saved"] = nullptr;
        as_setup["probes"] = json::object();
        jobs::Setup setup = opened(as_setup, job_of(c["sources"]));
        bool every_step_done = true;
        for (const json &step : c["steps"])
            every_step_done = jobs::apply_step(setup, step.dump()).has_value() && every_step_done;
        json rows = json::array();
        for (const jobs::LayoutItem &r : setup.rows) rows.push_back({r.id, r.is_default, r.is_forced_display});
        out["python_defects"].push_back({{"rows", rows},
                                         {"every_step_done", every_step_done},
                                         {"ok", jobs::finish(setup, job_of(c["sources"])).has_value()}});
    }

    out["pastes"] = json::array();
    n = 0;
    for (const json &c : data["pastes"])
        out["pastes"].push_back(run_paste(c, std::string(folder) + "/paste_" + std::to_string(n++)));

    out["refusals"] = json::array();
    for (const json &c : data["refusals"]) {
        const auto parsed = jobs::parse_layout(c["text"].get<std::string>());
        if (parsed)
            out["refusals"].push_back(
                {{"valid", true}, {"same_again", jobs::parse_layout(jobs::layout_text(*parsed)).has_value()}});
        else
            out["refusals"].push_back(
                {{"valid", false}, {"reason", parsed.error().text}, {"code", static_cast<int>(parsed.error().code)}});
    }

    json probes = json::array(), checks = json::array();
    for (const json &c : data["chapters"]["probes"])
        // a run that ends with an error gives no probe (probe_chapter_video); what was printed is not read then
        probes.push_back(probe_json(c["exit"].get<int>() == 0 ? mux::parse_chapter_probe(c["output"].get<std::string>())
                                                              : mux::ChapterProbe{}));
    for (const json &c : data["chapters"]["checks"]) {
        const auto refusal = mux::chapter_donor_refusal(probe_of(c["source1"]), probe_of(c["donor"]));
        checks.push_back(refusal ? json(*refusal) : json());
    }
    out["chapters"] = {{"probes", probes}, {"checks", checks}};

    // the track settings: the languages offered, and what the window shows for a kind of track
    json languages = json::array(), offers = json::array();
    for (const jobs::LanguageChoice &choice : jobs::language_choices())
        languages.push_back({choice.label, choice.code, choice.line_before});
    for (const json &c : data["track_settings"]["offers"]) {
        // (a codec the Python app has none for is no text there)
        const jobs::TrackSettingsOffer offer =
            jobs::track_settings_offer(c["type"].get<std::string>(), c["codec_id"].get<std::string>());
        offers.push_back({{"saved_names", offer.saved_names},
                          {"audio_options", offer.audio_options},
                          {"to_flac", offer.to_flac},
                          {"subtitle_options", offer.subtitle_options},
                          {"ocr", offer.ocr},
                          {"to_ass", offer.to_ass},
                          {"sync_exclusions", offer.sync_exclusions}});
    }
    out["track_settings"] = {{"languages", languages}, {"offers", offers}};

    // a source's settings: the audio tracks its window offers, and what it opens with
    json source_settings = json::array();
    for (const json &c : data["source_settings"]) {
        jobs::Setup setup;
        setup.tracks = tracks_of(c["tracks"]);
        const std::string source = c["source"];
        if (c["current"].is_object()) {
            jobs::SourceSettings kept;
            kept.source = source;
            const json &current = c["current"];
            if (current.contains("correlation_ref_track") && current["correlation_ref_track"].is_number_integer())
                kept.correlation_ref_track = current["correlation_ref_track"].get<int64_t>();
            if (current.contains("correlation_source_track") && current["correlation_source_track"].is_number_integer())
                kept.correlation_source_track = current["correlation_source_track"].get<int64_t>();
            if (current.contains("use_source_separation"))
                kept.use_source_separation = current["use_source_separation"].get<bool>();
            setup.source_settings.push_back(kept);
        }
        const auto offer = jobs::source_settings_offer(setup, source);
        const jobs::SourceSettings opened_with = jobs::source_settings_of(setup, source);
        json choices = json::array();
        if (offer)
            for (const jobs::SourceTrackChoice &choice : offer->tracks)
                choices.push_back({choice.label, choice.index ? json(*choice.index) : json()});
        const std::optional<int64_t> &track =
            source == "Source 1" ? opened_with.correlation_ref_track : opened_with.correlation_source_track;
        source_settings.push_back(
            {{"choices", choices},
             {"separation", offer && offer->separation},
             {"opened",
              {{"track", track ? json(*track) : json()}, {"separation", opened_with.use_source_separation}}}});
    }
    out["source_settings"] = source_settings;
    // the rule itself, asked as a window's OK asks it: what a source cannot have is refused whoever asks
    {
        jobs::Setup setup;
        setup.tracks = tracks_of(data["source_settings"][0]["tracks"]);
        const auto code = [&](jobs::SourceSettings settings) {
            const auto done = jobs::set_source_settings(setup, std::move(settings));
            return done ? 0 : static_cast<int>(done.error().code);
        };
        const auto of = [](const char *source, std::optional<int64_t> ref, std::optional<int64_t> track,
                           bool separation) {
            jobs::SourceSettings settings;
            settings.source = source;
            settings.correlation_ref_track = ref;
            settings.correlation_source_track = track;
            settings.use_source_separation = separation;
            return settings;
        };
        out["source_settings_direct"] = {
            code(of("Source 1", 1, std::nullopt, false)),  code(of("Source 1", std::nullopt, std::nullopt, true)),
            code(of("Source 1", std::nullopt, 0, false)),  code(of("Source 1", 2, std::nullopt, false)),
            code(of("Source 2", 0, std::nullopt, false)),  code(of("Source 2", std::nullopt, 0, true)),
            code(of("Source 2", std::nullopt, 1, false)),  code(of("Source 9", std::nullopt, std::nullopt, true)),
            static_cast<int>(setup.source_settings.size())};
    }

    // the saved track names: the list built up and changed, the file after each step; the search; files as found
    const std::string names_file = jobs::track_names_file(std::string(folder) + "/names");
    std::vector<std::string> names;
    json steps = json::array(), searches = json::array(), files = json::array();
    for (const json &c : data["track_names"]["start"]) {
        const json &op = c["op"];
        const std::string what = op[0];
        // as the engine does it: the file read, the change made, the file written when the list changed
        auto loaded = jobs::load_track_names(names_file);
        names = loaded ? *loaded : std::vector<std::string>();
        const bool done = what == "add" ? jobs::add_track_name(names, op[1].get<std::string>())
                          : what == "remove"
                              ? jobs::remove_track_name(names, op[1].get<std::string>())
                              : jobs::rename_track_name(names, op[1].get<std::string>(), op[2].get<std::string>());
        if (done) (void)jobs::save_track_names(names_file, names);
        const std::string text = read_file(names_file);
        steps.push_back(
            {{"done", done}, {"shown", jobs::sorted_track_names(names)}, {"file", text.empty() ? json() : json(text)}});
    }
    for (const json &c : data["track_names"]["searches"])
        searches.push_back(jobs::find_track_names(jobs::sorted_track_names(names), c["query"].get<std::string>()));
    for (const json &c : data["track_names"]["files"]) {
        {
            std::ofstream file(names_file, std::ios::binary | std::ios::trunc);
            file << c["text"].get<std::string>();
        }
        const auto loaded = jobs::load_track_names(names_file);
        files.push_back(loaded ? json{{"names", *loaded}}
                               : json{{"names", json::array()}, {"code", static_cast<int>(loaded.error().code)}});
    }
    out["track_names"] = {{"start", steps}, {"searches", searches}, {"files", files}};

    std::cout << out.dump() << '\n';
    return 0;
}
