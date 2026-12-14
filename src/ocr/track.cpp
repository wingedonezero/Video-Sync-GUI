#include "ocr/track.h"

#include <chrono>
#include <format>
#include <fstream>
#include <iterator>

#include <json.hpp>

#include "base/pytext.h"
#include "ocr/debug.h"
#include "ocr/output.h"
#include "ocr/record.h"
#include "ocr/report.h"
#include "subtitles/font_file.h"

namespace vsg::ocr {
namespace {

double seconds_since(std::chrono::steady_clock::time_point began) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

int64_t count_of(const std::vector<std::pair<std::string, int64_t>> &counts, const char *name) {
    for (const auto &[known, count] : counts)
        if (known == name) return count;
    return 0;
}

// A Blu-ray object as a picture: each pixel's colour by its number.
subtitles::RgbaImage object_picture(const subtitles::ImagePart &part) {
    subtitles::RgbaImage image{
        part.width, part.height,
        std::vector<uint8_t>(static_cast<size_t>(part.width) * static_cast<size_t>(part.height) * 4, 0)};
    for (size_t i = 0; i < part.indices.size() && i * 4 + 3 < image.pixels.size(); ++i) {
        if (part.indices[i] >= part.colours.size()) continue;
        const subtitles::Rgba &colour = part.colours[part.indices[i]]; // R, G, B, A
        for (size_t c = 0; c < 4; ++c) image.pixels[i * 4 + c] = colour[c];
    }
    return image;
}

} // namespace

std::string ocr_language(const std::string &code) {
    return code == "chi" ? "chi_sim" : code;
}

int64_t font_size_for(int64_t picture_height, double ratio_percent) {
    return py::round_half_even(static_cast<double>(picture_height) * ratio_percent / 100);
}

const std::string &font_for_source1(int64_t width, int64_t height, const std::string &font,
                                    const std::string &sd_font) {
    const bool small = width < 1920 && height < 1080;
    return small && !py::strip(sd_font).empty() ? sd_font : font;
}

Result<TrackOutcome> run_track(const subtitles::ImageParse &parsed, const TrackJob &job, const Recogniser &recogniser,
                               const TrackCallbacks &callbacks) {
    const auto began = std::chrono::steady_clock::now();
    const auto progress = [&](const std::string &message, double done) {
        if (callbacks.progress) callbacks.progress(message, done);
    };
    const std::vector<subtitles::ImageSubtitle> &subtitles = parsed.subtitles;
    const int64_t total = static_cast<int64_t>(subtitles.size());
    if (total == 0) return fail(Msg::OcrTrackFailed, "No subtitles found in file");
    progress("Found " + std::to_string(total) + " subtitles", 0.10);
    if (parsed.normalized_to_full_frame) {
        const std::string extra =
            parsed.normalize_clamped ? " (clamped " + std::to_string(parsed.normalize_clamped) + ", errors 0)" : "";
        progress("Laid " + std::to_string(parsed.normalized_to_full_frame) + "/" +
                     std::to_string(parsed.normalize_total) + " positioned VobSub bitmap(s) onto full frame" + extra,
                 0.10);
    }

    const std::string stem = py::path_stem(job.input_path);
    const std::string language = ocr_language(job.language);
    OcrReport report(job.input_path, job.output_path, job.started, language, job.fixups.use_spell_checker);
    OcrDebugger debugger(job.debug_dir, stem, job.timestamp, job.debug_output, job.fixups.low_confidence_threshold);

    Notes notes;
    PostProcessor fixups(job.config_dir, job.fixups, &notes);
    if (callbacks.note)
        for (const Note &note : notes) callbacks.note(note);
    const TextProcessor process = fixups.as_text_processor();

    TrackOutcome outcome;
    outcome.subtitle_count = total;
    std::vector<OcrResult> results;
    const auto loop_began = std::chrono::steady_clock::now();
    for (int64_t i = 0; i < total; ++i) {
        if (callbacks.cancelled && callbacks.cancelled()) return fail(Msg::OcrCancelled, "the OCR run was stopped");
        if (i % 25 == 0 || i == total - 1) {
            const double elapsed = seconds_since(loop_began);
            const double average_ms = elapsed / static_cast<double>(std::max<int64_t>(i, 1)) * 1000;
            const double eta = static_cast<double>(total - i) * average_ms / 1000;
            progress(std::format("OCR {}/{} ({:.0f}ms/sub, ETA {:.0f}s)", i + 1, total, average_ms, eta),
                     0.18 + 0.72 * static_cast<double>(i) / static_cast<double>(total));
        }
        const subtitles::ImageSubtitle &subtitle = subtitles[static_cast<size_t>(i)];
        const subtitles::RgbaImage image = subtitle.image();
        // a Blu-ray subtitle without objects is read as a DVD one, as in the Python app
        const std::vector<subtitles::PgsObject> *objects =
            subtitle.pgs_objects.empty() ? nullptr : &subtitle.pgs_objects;

        // the model, or the answers given in its place; either way what was said is kept
        TrackAnswer &said = outcome.answers[subtitle.index];
        const TrackAnswer *given = nullptr;
        if (job.replay) {
            const auto found = job.replay->find(subtitle.index);
            if (found == job.replay->end())
                return fail(Msg::OcrTrackFailed,
                            "the answers hold nothing for subtitle " + std::to_string(subtitle.index));
            given = &found->second;
        }
        const Recogniser asked{
            [&](const subtitles::RgbaImage &picture) -> Result<std::string> {
                Result<std::string> answer =
                    given ? (given->spotting ? Result<std::string>(*given->spotting)
                                             : Result<std::string>(fail(Msg::OcrTrackFailed,
                                                                        "the answers hold no reading for subtitle " +
                                                                            std::to_string(subtitle.index))))
                          : recogniser.spotting(picture);
                if (answer) said.spotting = *answer;
                return answer;
            },
            [&](const subtitles::RgbaImage &picture) -> Result<std::string> {
                Result<std::string> answer =
                    given
                        ? (given->text_only
                               ? Result<std::string>(*given->text_only)
                               : Result<std::string>(fail(Msg::OcrTrackFailed, "the second question was not answered")))
                        : recogniser.text_only(picture);
                if (answer) said.text_only = *answer;
                return answer;
            }};
        const Result<Reading> reading = read_picture(image, objects, asked);
        if (!reading) return std::unexpected(reading.error());
        const std::vector<OcrResult> made =
            results_of(*reading, subtitle, image, objects != nullptr, job.keep, process);
        record_subtitle(report, debugger, subtitle, image, objects, *reading, made);
        if (job.debug_output && job.save_object_crops && objects && !reading->lines.empty()) {
            std::vector<subtitles::RgbaImage> pictures;
            for (const subtitles::ImagePart &part : subtitle.parts) pictures.push_back(object_picture(part));
            if (const auto saved = debugger.add_pgs_object_crops(subtitle.index, pictures); !saved && callbacks.note)
                callbacks.note({LogLevel::Warning, saved.error().code, saved.error().text});
        }
        results.insert(results.end(), made.begin(), made.end());
    }
    outcome.result_count = static_cast<int64_t>(results.size());
    const double loop_seconds = seconds_since(loop_began);
    progress(std::format("OCR complete: {} events from {} subs in {:.1f}s ({:.0f}ms/sub avg)", results.size(), total,
                         loop_seconds, loop_seconds / static_cast<double>(total) * 1000),
             0.90);
    outcome.verification_counts = debugger.verification_counts();
    outcome.grouping_counts = debugger.grouping_counts();
    int64_t checked = 0, grouped = 0;
    for (const auto &[name, count] : outcome.verification_counts) checked += count;
    for (const auto &[name, count] : outcome.grouping_counts) grouped += count;
    if (checked > 0)
        progress(std::format(
                     "Verification: {} clean, {} empty, {} paddle_empty, {} outside, {} bleed",
                     count_of(outcome.verification_counts, "clean"), count_of(outcome.verification_counts, "empty"),
                     count_of(outcome.verification_counts, "paddle_empty"),
                     count_of(outcome.verification_counts, "outside"), count_of(outcome.verification_counts, "bleed")),
                 0.91);
    if (grouped > 0)
        progress(std::format("Grouping: {} bot, {} top, {} pos ({} regions \xE2\x86\x92 {} events)",
                             count_of(outcome.grouping_counts, "bot"), count_of(outcome.grouping_counts, "top"),
                             count_of(outcome.grouping_counts, "pos"), grouped, results.size()),
                 0.92);

    report.pixel_verification = debugger.verification_counts();
    report.finalize();
    report.duration_seconds = seconds_since(began);

    // ---- the track ----
    progress("Creating output", 0.92);
    const std::pair<int64_t, int64_t> picture_size = {subtitles.front().frame_width, subtitles.front().frame_height};
    OutputConfig config;
    config.font_size = font_size_for(picture_size.second, job.font_size_ratio);
    progress("Font size: " + std::to_string(config.font_size) + "pt (" + py::repr_float(job.font_size_ratio) + "% of " +
                 std::to_string(picture_size.second) + "p)",
             0.93);
    std::optional<FontWidths> widths;
    if (!job.font_name.empty()) {
        config.font_name = job.font_name;
        // the font's file is only needed to measure positioned lines
        const bool positioned =
            std::ranges::any_of(results, [](const OcrResult &r) { return r.pos_x > 0 || r.pos_y > 0; });
        if (positioned) {
            const std::optional<std::string> file = subtitles::find_font_file(job.font_name, job.fonts_dir);
            if (file)
                widths = subtitles::read_font_widths(*file);
            else if (callbacks.note)
                callbacks.note(
                    {LogLevel::Warning, Msg::OcrFontNotFound,
                     "OCR font '" + job.font_name + "' not in the fonts folder; positioned lines keep their size"});
        }
    }
    TrackSource source;
    source.source_file = job.input_path;
    source.engine = job.engine_name;
    source.language = language;
    source.source_format = py::lower_ascii(parsed.format.empty() ? "vobsub" : parsed.format);
    source.source_resolution = picture_size;
    source.output_resolution = picture_size;
    outcome.track =
        track_from_results(results, source, config, widths ? &*widths : nullptr, debugger.verification_counts());
    for (const subtitles::Event &event : outcome.track.events)
        outcome.sized_lines += event.text.find("\\fscx") != std::string::npos;
    if (outcome.sized_lines)
        progress("Sized " + std::to_string(outcome.sized_lines) + " positioned line(s) to their disc boxes", 0.95);

    if (job.generate_report) {
        progress("Saving report", 0.96);
        outcome.report_path = py::path_join(job.logs_dir, stem + "_ocr_report_" + job.timestamp + ".json");
        if (const auto saved = report.save(outcome.report_path); !saved) return std::unexpected(saved.error());
        outcome.summary_json = report.summary_json();
    }
    if (job.debug_output) {
        progress("Saving debug output", 0.98);
        if (const auto saved = debugger.save(); !saved) return std::unexpected(saved.error());
        outcome.debug_dir = debugger.debug_dir();
    }
    outcome.average_confidence = report.average_confidence();
    outcome.total_fixes = report.total_fixes_applied();
    outcome.unknown_words = static_cast<int64_t>(report.unknown_words().size());
    outcome.seconds = seconds_since(began);
    progress("OCR complete", 1.0);
    return outcome;
}

Result<void> save_answers(const std::map<int64_t, TrackAnswer> &answers, const std::string &path) {
    nlohmann::json list = nlohmann::json::array();
    for (const auto &[index, answer] : answers)
        list.push_back({{"index", index},
                        {"spotting", answer.spotting ? nlohmann::json(*answer.spotting) : nlohmann::json(nullptr)},
                        {"text_only", answer.text_only ? nlohmann::json(*answer.text_only) : nlohmann::json(nullptr)}});
    std::ofstream out(path, std::ios::binary);
    out << nlohmann::json{{"answers", list}}.dump(1) << "\n";
    out.close();
    if (!out) return fail(Msg::OcrTrackFailed, "the model's answers could not be written: " + path);
    return {};
}

Result<std::map<int64_t, TrackAnswer>> load_answers(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail(Msg::OcrTrackFailed, "the answers file cannot be read: " + path);
    const nlohmann::json data =
        nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), {}), nullptr, /*allow_exceptions=*/false);
    if (data.is_discarded() || !data.is_object() || !data.contains("answers") || !data["answers"].is_array())
        return fail(Msg::OcrTrackFailed, "the answers file is not one this program wrote: " + path);
    std::map<int64_t, TrackAnswer> answers;
    for (const nlohmann::json &entry : data["answers"]) {
        if (!entry.is_object() || !entry.contains("index") || !entry["index"].is_number_integer())
            return fail(Msg::OcrTrackFailed, "an answer without a subtitle number in: " + path);
        TrackAnswer answer;
        if (entry.contains("spotting") && entry["spotting"].is_string())
            answer.spotting = entry["spotting"].get<std::string>();
        if (entry.contains("text_only") && entry["text_only"].is_string())
            answer.text_only = entry["text_only"].get<std::string>();
        answers[entry["index"].get<int64_t>()] = std::move(answer);
    }
    return answers;
}

} // namespace vsg::ocr
