#include "engine/text.h"
#include "base/pytext.h"

#include <format>

namespace vsg {

namespace {

// Nanoseconds as h:mm:ss.mmm (whole-number arithmetic; the rest is cut off).
std::string clock_text(Ns duration) {
    int64_t ms = duration.value / 1'000'000;
    return std::format("{}:{:02}:{:02}.{:03}", ms / 3'600'000, ms / 60'000 % 60, ms / 1000 % 60, ms % 1000);
}

std::string text_of(const EventLog &e) {
    const LogLine &l = e.line;
    std::string out;
    if (l.heading) out += "=== ";
    if (l.level == LogLevel::Error) out += "ERROR: ";
    if (l.level == LogLevel::Warning) out += "WARNING: ";
    if (!l.source.empty()) out += "[" + l.source + "] ";
    out += l.text;
    if (l.code != Msg::None) out += std::format(" (#{})", number(l.code));
    if (l.heading) out += " ===";
    return out;
}

std::string text_of(const EventProgress &) {
    return {};
}

std::string text_of(const EventSetting &e) {
    return std::format("{} = {}{}", e.name, e.value.empty() ? "\"\"" : e.value, e.changed ? "   (changed)" : "");
}

std::string text_of(const EventTool &e) {
    const media::ToolInfo &t = e.tool;
    if (!t.found) return std::format("{:<12} not found", t.name);
    return std::format("{:<12} {}{}\n{:<12} {}", t.name, t.path, t.bundled ? "   (ours)" : "", "",
                       t.version.empty() ? "version not read" : t.version);
}

std::string text_of(const EventFile &e) {
    const media::FileInfo &f = e.file;
    std::string out = std::format("{}\n  container: {}", f.path, f.format);
    if (f.duration) out += std::format(", duration {}", clock_text(*f.duration));
    for (const media::StreamInfo &s : f.streams) {
        out += std::format("\n  #{} {:<10} {}", s.index, media::kind_name(s.kind), s.codec);
        if (s.kind == media::StreamKind::Video) {
            out += std::format(" {}x{}", s.width, s.height);
            if (s.frame_rate.num() != 0) out += std::format(" {} fps", s.frame_rate.to_string());
        }
        if (s.kind == media::StreamKind::Audio) out += std::format(" {} ch {} Hz", s.channels, s.sample_rate);
        if (!s.language.empty()) out += std::format(" [{}]", s.language);
        if (!s.title.empty()) out += std::format(" \"{}\"", s.title);
        if (s.is_default) out += " default";
        if (s.forced) out += " forced";
    }
    return out;
}

std::string text_of(const EventTrackContent &e) {
    std::string out = e.path;
    for (const media::TrackContent &t : e.tracks) {
        out += std::format("\n  #{} {:<9} {:<18} {}  {} bytes, {} {}", t.stream, t.kind, t.codec, t.digest, t.bytes,
                           t.units, t.form == "bytes" ? "packets" : t.form);
        if (t.odd) out += std::format("  NOT IN ITS FORM: {}", t.odd_why);
    }
    return out;
}

std::string text_of(const EventGpu &e) {
    return std::format("torch {}\n  GPU available: {}\n  devices: {} (HIP_VISIBLE_DEVICES={})\n"
                       "  self check (a transform there and back on the GPU): largest error {:.3g}",
                       e.torch_version, e.available ? "yes" : "no", e.device_count,
                       e.visible_devices.empty() ? "unset" : e.visible_devices, e.self_check_error);
}

std::string text_of(const EventMuxOptions &e) {
    std::string out = "track delays:";
    for (const mux::TrackDelay &d : e.options.track_delays)
        out += std::format("\n  #{} {} {} (id {}): {:+d} ms  <- {}", d.index, d.source, mux::track_type_name(d.type),
                           d.track_id, d.delay.value, d.reason);
    out += "\nmkvmerge options:";
    for (const std::string &token : e.options.tokens) out += "\n  " + token;
    return out;
}

std::string text_of(const EventTracks &e) {
    std::string out = std::format("{}\n  container: {}", e.path, e.info.container_type);
    for (const media::MkvTrack &t : e.info.tracks) {
        out +=
            std::format("\n  #{} {:<10} {} [{}]", t.id, t.type, t.codec_id.empty() ? t.codec : t.codec_id, t.language);
        if (!t.track_name.empty()) out += std::format(" \"{}\"", t.track_name);
        if (t.type == "audio" || t.type == "video") out += std::format(" delay {:+d} ms", t.container_delay.value);
        if (t.default_track) out += " default";
        if (t.forced_track) out += " forced";
    }
    for (const media::MkvAttachment &a : e.info.attachments)
        out += std::format("\n  attachment {} {} ({}, {} bytes)", a.id, a.file_name, a.content_type, a.size);
    return out;
}

std::string text_of(const EventTrackList &e) {
    std::string out = std::format("{} track(s):", e.tracks.size());
    for (const media::ListedTrack &t : e.tracks) out += std::format("\n  #{} {:<10} {}", t.id, t.type, t.description);
    return out;
}

std::string text_of(const EventFolders &e) {
    std::string out = std::format("settings file: {}\nfolders:", e.settings_file);
    for (const EventFolders::Row &row : e.folders)
        out += std::format("\n  {:<18} {}{}\n  {:<18}   {}", row.folder.name, row.folder.path,
                           row.exists ? "" : "   (not there)", "", row.folder.use);
    return out;
}

std::string text_of(const EventJobs &e) {
    std::string out = e.batch ? std::format("{} job(s), a batch from {}:", e.jobs.size(), e.folder)
                              : std::format("{} job(s):", e.jobs.size());
    for (size_t i = 0; i < e.jobs.size(); ++i) {
        out += std::format("\n  job {}", i + 1);
        for (const jobs::Source &s : e.jobs[i].sources) out += std::format("\n    {}: {}", s.name, s.path);
    }
    return out;
}

namespace {

std::string file_name_of(const jobs::Job &job) {
    return job.sources.empty() ? std::string() : py::path_name(job.sources.front().path);
}

// One row of a set-up or a layout: the track, then what is ticked and done.
std::string row_text(const jobs::LayoutItem &t) {
    std::string out = std::format("[{}] [{}-{}] {}", t.source,
                                  t.type.empty() ? std::string("?") : py::upper_ascii(t.type.substr(0, 1)), t.id,
                                  t.description.empty() ? t.codec_id : t.description);
    std::vector<std::string> marks;
    if (t.is_generated) marks.push_back("Generated");
    if (t.is_default) marks.push_back("Default");
    if (t.is_forced_display) marks.push_back("Forced");
    if (t.apply_track_name) marks.push_back("Set Name");
    if (t.perform_ocr) marks.push_back("OCR");
    if (t.convert_to_ass) marks.push_back("to ASS");
    if (t.convert_to_flac) marks.push_back("to FLAC");
    if (t.rescale) marks.push_back("Rescale");
    if (t.type == "subtitles" && t.size_multiplier != 1.0)
        marks.push_back(std::format("{:.2f}x Size", t.size_multiplier));
    if (t.sync_to) marks.push_back("Sync to " + *t.sync_to);
    if (!t.custom_lang.empty() && t.custom_lang != t.lang) marks.push_back("Lang: " + t.custom_lang);
    if (!t.custom_name.empty()) marks.push_back("Name: " + t.custom_name);
    if (!t.style_patch.empty()) marks.push_back("Styled");
    if (!t.font_replacements.empty()) marks.push_back("Fonts");
    for (const std::string &mark : jobs::script_edit_marks(t.script_edits)) marks.push_back(mark);
    if (!t.sync_exclusion_styles.empty()) marks.push_back("Sync Exclusions");
    for (size_t i = 0; i < marks.size(); ++i) out += (i ? ", " : "   | ") + marks[i];
    return out;
}

std::string source_settings_text(const std::vector<jobs::SourceSettings> &all) {
    std::string out;
    for (const jobs::SourceSettings &s : all) {
        out += std::format("\n  {}:", s.source);
        if (s.correlation_ref_track) out += std::format(" reference track {}", *s.correlation_ref_track);
        if (s.correlation_source_track) out += std::format(" correlation track {}", *s.correlation_source_track);
        if (s.use_source_separation) out += " source separation";
    }
    return out;
}

std::string joined(const std::vector<std::string> &all) {
    std::string out;
    for (size_t i = 0; i < all.size(); ++i) out += (i ? ", " : "") + all[i];
    return all.empty() ? "none" : out;
}

} // namespace

std::string text_of(const EventSetup &e) {
    const jobs::Setup &s = e.setup;
    std::string out = std::format("set-up of {} (job {}){}", file_name_of(e.job), e.job_id,
                                  s.from_saved ? ", from its saved layout" : "");
    for (const std::string &source : jobs::available_sources(s.tracks)) {
        for (const auto &[name, list] : s.tracks) {
            if (name != source) continue;
            out += std::format("\n  {}{}: {}", name, name == "Source 1" ? " (Reference)" : "",
                               list.empty() ? "N/A" : py::path_name(list.front().original_path));
            for (const media::ListedTrack &t : list)
                out += std::format(
                    "\n    [{}-{}] {}{}", t.type.empty() ? std::string("?") : py::upper_ascii(t.type.substr(0, 1)),
                    t.id, t.description,
                    jobs::is_blocked_video(t.type, t.source) ? "   (video is taken from Source 1 only)" : "");
        }
    }
    if (!s.external.empty()) out += "\n  External Subtitles:";
    for (size_t i = 0; i < s.external.size(); ++i)
        out += std::format("\n    {}. {} ({}) {}", i, s.external[i].codec_id, s.external[i].lang,
                           s.external[i].original_path);
    out += std::format("\n  output: {} track(s)", s.rows.size());
    for (size_t i = 0; i < s.rows.size(); ++i) out += std::format("\n    {}. {}", i, row_text(s.rows[i]));
    out += std::format("\n  attachments from: {}", joined(s.attachment_sources));
    out += std::format("\n  chapters from: {}", s.chapter_source);
    for (const jobs::ChapterChoice &c : s.chapter_choices)
        if (!c.usable)
            out += std::format("\n    not from {}: {}", c.source,
                               c.probed ? c.why_not : "its video could not be looked at");
    out += source_settings_text(s.source_settings);
    return out;
}

std::string text_of(const EventLayout &e) {
    const jobs::LayoutData &l = e.layout;
    std::string out = std::format("layout of {} {}: {} track(s)\n  file: {}", file_name_of(e.job), e.what,
                                  l.enhanced_layout.size(), e.file);
    for (const std::string &issue : e.issues) out += "\n  ⚠️ " + issue;
    if (e.what != "shown") return out;
    for (const jobs::LayoutItem &row : jobs::rows_in_order(l))
        out += std::format("\n    {}. {}", row.user_order_index, row_text(row));
    out += std::format("\n  attachments from: {}", joined(l.attachment_sources));
    out += std::format("\n  chapters from: {}", l.chapter_source);
    out += source_settings_text(l.source_settings);
    return out;
}

std::string text_of(const EventLayoutStates &e) {
    std::string out = std::format("{} job(s):", e.jobs.size());
    for (const EventLayoutStates::One &job : e.jobs) {
        out += std::format("\n  {}: {}", job.name,
                           !job.configured      ? "Needs Configuration"
                           : job.issues.empty() ? "Configured"
                                                : "Configured ⚠️");
        for (const std::string &issue : job.issues) out += "\n      " + issue;
    }
    return out;
}

std::string text_of(const EventExternalSubtitles &e) {
    std::string out = std::format("{} external subtitle file(s):", e.tracks.size());
    for (const media::ListedTrack &t : e.tracks)
        out += std::format("\n  {} ({}) {}", t.codec_id, t.lang, t.original_path);
    return out;
}

std::string text_of(const EventEditTrack &e) {
    std::string out = e.track ? std::format("track {} of {} made ready for the style editor:", *e.track, e.file)
                              : std::format("{} made ready for the style editor:", e.file);
    out += std::format("\n  read from: {}{}{}", e.edit_file, e.converted ? " (SubRip, made into ASS)" : "",
                       e.ocr ? " (an image track, read by OCR)" : "");
    if (!e.video.empty()) out += std::format("\n  the preview plays: {}", e.video);
    out += std::format("\n  fonts: {} in {}{}", e.fonts.size(), e.fonts_folder, e.kept ? "" : " (removed again)");
    for (const std::string &font : e.fonts) out += "\n    " + font;
    out += std::format("\n  {} style(s):", e.view.styles.size());
    for (const subtitles::EditorStyle &style : e.view.styles)
        out += std::format("\n    {} ({} lines): {} {}", style.style.name, style.lines, style.style.fontname,
                           subtitles::format_number(style.style.fontsize).value_or("?"));
    out += std::format("\n  {} line(s):", e.view.lines.size());
    for (const subtitles::EditorLine &line : e.view.lines)
        out += std::format("\n    {:>4} {} {} {} {:>3} {}{}{} {}", line.number, line.layer, line.start, line.end,
                           line.cps.text, line.style, line.actor.empty() ? "" : " [" + line.actor + "]",
                           line.comment ? " (comment)" : "", line.text);
    out += std::format("\n  style changes: {}", e.style_patch.empty() ? "none" : e.style_patch);
    out += std::format("\n  font replacements: {}", e.font_replacements.empty() ? "none" : e.font_replacements);
    for (const std::string &file : e.preview_fonts) out += std::format("\n    drawn with {}", file);
    out += std::format("\n  script edits: {}", e.script_edits.empty() ? "none" : e.script_edits);
    out +=
        std::format("\n  filter: {} ({} of {} lines kept)", e.filter_config, e.kept_lines.size(), e.view.lines.size());
    if (e.saved) out += "\n  put on the row, and the layout saved";
    return out;
}

std::string text_of(const EventJobPlan &e) {
    std::string out = std::format("{}: the plan after the step '{}' ({} track(s)):", e.name, e.step, e.items.size());
    for (const mux::PlanItem &item : e.items) {
        out += std::format("\n  {} {} #{} {} [{}]", mux::track_type_name(item.track.type), item.track.source,
                           item.track.id, item.track.codec_id, item.track.lang);
        if (!item.track.name.empty()) out += " \"" + item.track.name + "\"";
        if (item.is_generated) out += " (signs track)";
        out += std::format("\n      {}", item.extracted_path.value_or("(no file)"));
        if (item.delay_baked) out += "\n      the delay is in its samples";
        if (item.mux_sync) out += std::format("\n      cut by the app: mkvmerge gets {:+d} ms", item.mux_sync->value);
    }
    for (const audio::TrackOutcome &result : e.audio_results)
        out +=
            std::format("\n  {}: {}{} ({})", result.label, result.route, result.ok ? "" : ", not done", result.detail);
    for (const std::string &entry : e.flac_conversion_skips) out += "\n  not made a FLAC: " + entry;
    for (const std::string &entry : e.flac_conversion_failures) out += "\n  FLAC failed: " + entry;
    for (const std::string &entry : e.passthrough_cut_failures) out += "\n  not cut: " + entry;
    for (const EventJobPlan::SteppingEdl &edl : e.stepping_edls) {
        out += std::format("\n  {}: delays in steps, {}:", edl.source,
                           edl.audio ? "its audio put right" : "its subtitles alone moved");
        for (const stepping::Segment &s : edl.segments)
            out += std::format("\n      from {:.3f} s: {:+d} ms", s.start_s, s.delay.value);
    }
    for (const SteppingIssue &issue : e.stepping_issues)
        out += std::format("\n  stepping, {} ({}): {}", issue.source, issue.severity, issue.message);
    // (after a whole merge the work folder is gone)
    if (e.step != "merge") out += std::format("\n  work folder: {}", e.work_folder);
    return out;
}

std::string text_of(const EventTrackNames &e) {
    std::string out = std::format("{} saved {} name(s){}:", e.names.size(), e.audio ? "audio track" : "track",
                                  e.changed ? " (changed)" : "");
    for (const std::string &name : e.names) out += "\n  " + name;
    return out;
}

std::string text_of(const EventFavoriteColors &e) {
    std::string out = std::format("{} favorite color(s){}:", e.colors.size(), e.changed ? " (changed)" : "");
    for (const EventFavoriteColors::One &color : e.colors)
        out += std::format("\n  {}  {}  {}", color.hex, color.id, color.name);
    return out;
}

std::string text_of(const EventOcrDictionaries &e) {
    std::string out = std::format("the OCR dictionaries in {}", e.folder);
    for (size_t i = 0; i < e.answers.size(); ++i) {
        if (e.answers[i].empty()) out += std::format("\n  step {}: done", i + 1);
        for (const ocr::DictMessage &message : e.answers[i])
            out += std::format("\n  step {}: {} \"{}\": {}", i + 1, message.kind, message.title, message.text);
    }
    out += std::format("\n  replacement rules: {}", e.view.rules.count);
    for (const ocr::RuleRow &row : e.view.rules.rows)
        out += std::format("\n    {}  {}  {} -> {}{}{}", row.source, row.type, row.pattern, row.replacement,
                           row.gated == "Yes" ? "  (only when the reading is unsure)" : "",
                           row.description.empty() ? "" : "  # " + row.description);
    out += std::format("\n  user dictionary: {}", e.view.user.stats);
    out += std::format("\n  names: {}", e.view.names.stats);
    out += std::format("\n  Subtitle Edit's files ({}): {}", e.view.se.folder, e.view.se.stats);
    for (const ocr::SeFileRow &file : e.view.se.files)
        out += std::format("\n    {}  {}  {}", file.status, file.type, file.file);
    out += std::format("\n  romaji list: {}, {} words ({})", e.view.romaji.status, e.view.romaji.word_count,
                       e.view.romaji.validation);
    out += std::format("\n  word lists: {}", e.view.lists.status);
    for (const ocr::ListRow &row : e.view.lists.rows)
        out += std::format("\n    {:>4}  {}  ({}, {} words){}{}{}", row.order, row.name, row.source, row.words,
                           row.validates ? "  validates" : "", row.protects ? "  protects" : "",
                           row.accept ? "  accepted as a fix" : "");
    return out;
}

std::string text_of(const EventFetched &e) {
    return std::format("{}: {} bytes, sha256 {}{}", e.file, e.bytes, e.sha256,
                       e.final_url.empty() || e.final_url == e.url ? "" : std::format(" (from {})", e.final_url));
}

std::string text_of(const EventModels &e) {
    std::string out = e.action == "verify" ? "the models, every file checked:" : "the models:";
    for (const EventModels::Row &row : e.rows) {
        out += std::format("\n  {:<12} {}: {}  ({})\n               {}\n               from {}, in {}", row.id,
                           row.title, row.said, row.size, row.use, row.source, row.folder);
        for (const EventModels::File &file : row.files)
            out += std::format("\n               {:<10} {}  ({} bytes)", file.state, file.name, file.bytes);
    }
    return out;
}

std::string text_of(const EventRomaji &e) {
    std::string out;
    if (e.built) out = e.message + "\n";
    out += std::format("the romaji list: {}\n  words: {}\n  file: {}\n  JMdict: {}\n  used for: {}", e.status.status,
                       e.status.word_count, e.status.list_path, e.status.cache, e.status.validation);
    return out;
}

std::string text_of(const EventLogsArchived &e) {
    return std::format("{} log(s) of {} are in {}", e.files.size(), e.folder, e.zip);
}

std::string text_of(const EventJobStarted &e) {
    return std::format("job {} of {}: {}\n  folder: {}\n  log:    {}", e.number, e.total, e.name, e.folder, e.log_file);
}

std::string text_of(const EventJobFinished &e) {
    std::string out = std::format("{}: {}", e.name, e.status);
    if (!e.error.empty()) out += std::format("\n  {}", e.error.substr(0, e.error.find('\n')));
    if (!e.output.empty()) out += std::format("\n  output: {}", e.output);
    for (const EventJobFinished::SourceDelay &d : e.delays)
        out += std::format("\n  {}: {:+d} ms (raw {:+.6f})", d.source, d.delay.value, d.raw_ms);
    if (!e.delays.empty()) out += std::format("\n  global shift: +{} ms", e.global_shift.value);
    for (const std::string &note : e.notes) out += std::format("\n  note: {}", note);
    return out;
}

std::string text_of(const EventExtracted &e) {
    std::string out = std::format("extracted {} track(s):", e.tracks.size());
    for (const mux::ExtractedTrack &t : e.tracks) out += std::format("\n  #{} {} -> {}", t.id, t.type, t.path);
    return out;
}

std::string text_of(const EventAttachments &e) {
    std::string out = std::format("{} font attachment(s):", e.files.size());
    for (const std::string &f : e.files) out += "\n  " + f;
    return out;
}

std::string text_of(const EventAudioDelay &e) {
    const audio::DelayBake &b = e.bake;
    std::string out = std::format("delay {:.6f} ms = {} ns at {} Hz\n  ", e.delay_ms, b.delay.value, b.rate);
    if (b.samples.value > 0)
        out += std::format("{} samples of silence added at the start", b.samples.value);
    else if (b.samples.value < 0)
        out += std::format("{} samples cut from the start", -b.samples.value);
    else
        out += "nothing added or cut";
    out += std::format(" (the audio lands {:+.3f} ns from the delay)", b.residual_ns());
    if (e.max_output_samples)
        out += std::format("\n  output capped at {} samples (video end {} ns)", e.max_output_samples->value,
                           e.video_end->value);
    out += "\n  plan: " + e.plan;
    return out;
}

std::string text_of(const EventSteppingZones &e) {
    std::string out = std::format("{} (track {}): {} windows, {} groups, {} windows in no group", e.source_key,
                                  e.track_id, e.windows, e.clusters, e.noise_points);
    if (e.chapter_times) out += std::format("; {} chapter marks", e.chapter_times->size());
    if (e.zones.empty()) out += "\n  no place where the delay changes";
    for (size_t i = 0; i < e.zones.size(); ++i) {
        const stepping::TransitionZone &z = e.zones[i];
        out += std::format("\n  zone {}: between {:.3f} s and {:.3f} s of Source 1 the delay goes from {:+.3f} ms to "
                           "{:+.3f} ms ({:+.3f} ms)",
                           i + 1, z.ref_start_s, z.ref_end_s, z.delay_before_ms, z.delay_after_ms, z.correction_ms);
    }
    return out;
}

std::string text_of(const EventSteppingCuts &e) {
    std::string out = std::format("{} (audio {}): {} samples at {} Hz, {} audio tracks", e.media_file, e.track,
                                  e.samples.value, e.sample_rate, e.tracks.size());
    if (e.points.empty()) out += "\n  no place to cut";
    for (size_t i = 0; i < e.points.size(); ++i) {
        const stepping::SplicePoint &p = e.points[i];
        out += std::format("\n  cut {}: at {:.6f} s of the source ({:.6f} s of Source 1), {:+.3f} ms", i + 1,
                           p.src2_time_s, p.ref_time_s, p.correction_ms);
        if (p.silence_zone)
            out += std::format("\n    in a silence of {:.0f} ms ({:.3f} s to {:.3f} s, {:.0f} dB)",
                               p.silence_zone->duration_ms, p.silence_zone->start_s, p.silence_zone->end_s,
                               p.silence_zone->avg_db);
        else
            out += "\n    no silence found: the middle of the stretch";
        if (p.boundary.overlap_start_s)
            out += std::format("\n    a scene cut of the video meets a silence from {:.3f} s to {:.3f} s",
                               *p.boundary.overlap_start_s, *p.boundary.overlap_end_s);
        else if (p.boundary.video_scene)
            out += std::format("\n    the video has {} scene cuts and {} black stretches around it, none at a silence",
                               p.boundary.video_scene->cuts.size(), p.boundary.video_scene->black_zones.size());
        if (p.boundary.zone_overflow_ms > 0)
            out +=
                std::format("\n    the silence is {:.0f} ms too short for the correction", p.boundary.zone_overflow_ms);
        if (p.boundary.near_transient) out += "\n    a sudden loud moment is within 50 ms";
        for (const stepping::TrackValidation &t : p.boundary.track_validations)
            out += std::format("\n    {}: {:.1f} dB, {}", t.track_name, t.db, t.status);
        if (p.video_snapped) out += std::format("\n    moved {:+.3f} s to a keyframe", p.video_snap_offset_s);
        if (p.multitrack_residual)
            out += std::format("\n    {} is at {:+.1f} dB there", p.multitrack_residual->loudest_track,
                               p.multitrack_residual->loudest_db);
    }
    if (!e.cuts_file.empty()) out += "\n  written: " + e.cuts_file;
    return out;
}

std::string text_of(const EventSteppingRefine &e) {
    std::string out =
        std::format("{} places, by the pictures of {} and {}", e.points.size(), e.src1_video, e.src2_video);
    for (size_t i = 0; i < e.points.size(); ++i) {
        const stepping::SplicePoint &p = e.points[i];
        out += std::format("\n  cut {}: at {:.6f} s of the source", i + 1, p.src2_time_s);
        if (!p.frame_refinement) continue;
        const stepping::FrameRefinementResult &r = *p.frame_refinement;
        if (r.mode == "refined")
            out += std::format(": the pictures' place, frame {} ({:+.1f} ms from the audio's {:.6f} s)",
                               r.first_after_frame.value_or(0), r.frame_drift_ms, r.audio_src2_time_s);
        else
            out += std::format(": the audio's place stays ({}{}{})", r.mode, r.reason.empty() ? "" : ": ", r.reason);
        if (r.before_anchor_offset_frames && r.after_anchor_offset_frames)
            out +=
                std::format("\n    the source is {:+d} frames from Source 1 before it (sure to {:.3f}) and {:+d} after "
                            "(sure to {:.3f})",
                            *r.before_anchor_offset_frames, r.before_anchor_score, *r.after_anchor_offset_frames,
                            r.after_anchor_score);
    }
    if (!e.written.empty()) out += "\n  written: " + e.written;
    return out;
}

std::string text_of(const EventSteppingSeams &e) {
    std::string out =
        std::format("{} (audio {}): {} place(s) where the delay changes", e.src2_file, e.track, e.seams.size());
    for (const stepping::Seam &s : e.seams) {
        if (!s.found) {
            out += std::format("\n  seam {}: not found ({})", s.index, s.reason);
            continue;
        }
        out += std::format("\n  seam {}: {:+.3f} ms up to {:.3f} s of the source, {:+.3f} ms from {:.3f} s", s.index,
                           s.delay_before_ms, s.before_end_s, s.delay_after_ms, s.after_start_s);
        const double between = (s.after_start_s - s.before_end_s) * 1000;
        out += between <= 0 ? std::string("\n    nothing between")
                            : std::format("\n    {:.0f} ms between, {:.0f} ms of it quiet, the loudest {:.1f} dB",
                                          between, s.quiet_ms, s.loudest_db);
        if (s.stray > 0) out += std::format("\n    {} ms at the wrong delay for their side", s.stray);
        const size_t at = static_cast<size_t>(s.index - 1);
        if (at >= e.pictures.size()) continue;
        const EventSteppingSeams::Pictures &p = e.pictures[at];
        if (!p.done) {
            out += std::format("\n    the pictures: not compared ({})", p.reason);
            continue;
        }
        const auto told = [](const std::vector<stepping::PictureRun> &runs) {
            std::string text;
            for (const stepping::PictureRun &r : runs)
                text += std::format("{}{}x {}", text.empty() ? "" : ", ", r.length,
                                    // (a video's brightness as a rule runs from 16 to 235)
                                    r.brightness < 20    ? std::string("black")
                                    : r.brightness > 230 ? std::string("white")
                                                         : std::format("grey {:.0f}", r.brightness));
            return text;
        };
        const int64_t net = p.found.net();
        out += std::format(
            "\n    the pictures ({} frames of Source 1 from {}, {} of the source from {}): the source {} {} "
            "frame(s); the audio's step is {} frame(s): {}",
            p.ref_frames, p.ref_first, p.src_frames, p.src_first, net > 0 ? "has" : "lacks", std::abs(net),
            std::abs(p.expected), p.agrees ? "they agree" : "THEY DO NOT AGREE");
        for (const stepping::SequenceDifference &d : p.found.differences) {
            out += std::format("\n      Source 1 has {} frame(s) of its own, the source {}", d.ref_alone, d.src_alone);
            out += std::format("\n        Source 1's pictures there (from frame {}): {}",
                               d.ref_runs.empty() ? 0 : d.ref_runs.front().first, told(d.ref_runs));
            out += std::format("\n        the source's pictures there (from frame {}): {}",
                               d.src_runs.empty() ? 0 : d.src_runs.front().first, told(d.src_runs));
            out += std::format("\n        the same sequence goes on at Source 1's frame {} = the source's frame {}",
                               d.ref_resumes, d.src_resumes);
        }
    }
    return out;
}

std::string text_of(const EventSteppingPlace &e) {
    int64_t placed = 0;
    for (const stepping::Placement &p : e.placements) placed += p.placed;
    std::string out = std::format("{}: {} of {} edits placed, held against {} audio track(s)", e.src2_file, placed,
                                  e.placements.size(), e.tracks.size());
    for (const stepping::Placement &p : e.placements) {
        if (p.placed)
            out += p.correction_ms < 0
                       ? std::format("\n  edit {}: {:.3f} ms taken out from {:.6f} s of the source on", p.index,
                                     -p.correction_ms, p.src_time_s)
                       : std::format("\n  edit {}: {:.3f} ms of silence put in at {:.6f} s of the source (quiet in "
                                     "every track from {:.3f} s to {:.3f} s)",
                                     p.index, p.correction_ms, p.src_time_s, p.quiet_from_s, p.quiet_to_s);
        else {
            out += std::format("\n  edit {}: NOT PLACED ({})", p.index, p.reason);
            for (const auto &[label, db] : p.quietest_db)
                out += std::format("\n    {}: its quietest in the seam is {:.1f} dB", label, db);
        }
    }
    if (!e.written.empty()) out += "\n  written: " + e.written;
    return out;
}

std::string text_of(const EventSteppingVerify &e) {
    if (!e.checked)
        return std::format("{} cuts not checked: the source's audio is at {} Hz, Source 1's is taken at 48000 Hz",
                           e.cuts, e.sample_rate);
    std::string out = std::format("{} cuts checked against Source 1: {}", e.cuts,
                                  e.issues.empty() ? "each lines up on both sides"
                                                   : std::format("{} do not line up", e.issues.size()));
    for (const stepping::SpliceIssue &issue : e.issues) {
        out += std::format("\n  cut {} at {:.3f} s: {} of the windows before it and {} after it are off",
                           issue.transition_index, issue.src2_time_s, issue.before_failures, issue.after_failures);
        for (const std::string &detail : issue.details) out += "\n    " + detail;
    }
    return out;
}

std::string text_of(const EventSteppingTrial &e) {
    const stepping::QaOutcome &o = e.outcome;
    std::string out =
        std::format("trial track: {} pieces, {} samples at {} Hz", e.segments.size(), e.samples.value, e.sample_rate);
    if (!e.track.empty()) out += "\n  kept: " + e.track;
    out += std::format("\n  {} of {} windows match Source 1 at {:.0f} % or more (needed: {:.0f} % of them)", o.accepted,
                       o.total, e.qa_threshold, e.qa_min_accepted_pct);
    if (o.reason != "insufficient_accepted" && o.reason != "exception")
        out += std::format("\n  their delays: median {:+.1f} ms, spread {:.1f} ms", o.median_delay, o.std_dev);
    out += o.passed ? "\n  the correction passes" : std::format("\n  the correction does not pass ({})", o.reason);
    return out;
}

std::string text_of(const EventSteppingEdits &e) {
    std::string out = std::format("{} pieces at {} Hz", e.segments.size(), e.rate);
    for (const stepping::Segment &s : e.segments)
        out += std::format("\n  from {:.6f} s: {:+.6f} ms", s.start_s, s.delay_raw);
    for (const stepping::IgnoredStep &s : e.edits.ignored_steps)
        out += std::format("\n  left out: +{:.3f} ms at {:.3f} s", s.step_ms, s.at_s);
    out += "\n  plan: " + e.plan;
    return out;
}

std::string text_of(const EventAudioFrames &e) {
    std::string out = std::format("{}: {}, {} Hz\n  {} units ({} a decoder can start on), {} samples", e.path, e.family,
                                  e.rate, e.units, e.entry_units, e.samples.value);
    if (e.rate > 0)
        out += std::format(" = {:.3f} s", static_cast<double>(e.samples.value) / static_cast<double>(e.rate));
    out += std::format("\n  bytes 0 to {} of {}", e.end, e.file_size);
    for (const std::string &problem : e.problems) out += "\n  problem: " + problem;
    return out;
}

std::string text_of(const EventAudioOpus &e) {
    std::string out = std::format("{}: Opus, stream {:#x}\n  {} packets", e.path, e.serial, e.packets);
    if (e.samples) out += std::format(", {} samples decoded", e.samples->value);
    if (e.pre_skip) {
        const int64_t audible = e.final_granule.value - e.pre_skip->value;
        out += std::format("\n  pre-skip {}, ends at {}: {} samples heard = {:.3f} s", e.pre_skip->value,
                           e.final_granule.value, audible, static_cast<double>(audible) / 48000.0);
    } else {
        out += std::format("\n  no pre-skip (the head packet is too short), ends at {}", e.final_granule.value);
    }
    return out;
}

std::string text_of(const EventAudioCut &e) {
    const audio::PassthroughCut &c = e.cut;
    const char *unit = audio::unit_name(c.kind);
    auto ms = [](Ns ns) { return static_cast<double>(ns.value) / 1e6; };
    std::string out =
        std::format("{}: {}, {} Hz, delay {:.6f} ms", e.source, audio::kind_name(c.kind), c.rate, ms(e.delay));
    if (e.video_end) out += std::format(", video ends at {:.6f} ms", ms(*e.video_end));
    out += std::format("\n  {} {} of {} kept ({} dropped at the start, {} at the end)",
                       c.units_total - c.dropped_start - c.dropped_end, unit, c.units_total, c.dropped_start,
                       c.dropped_end);
    out += std::format("\n  mkvmerge gets --sync {} ms; the first kept one lands at {:.6f} ms", c.sync.value,
                       ms(c.first_kept));
    if (c.end_overrun)
        out += std::format("\n  the last kept one runs {:.6f} ms past the video end", ms(*c.end_overrun));
    if (c.dialnorm_frames) out += std::format("\n  dialogue normalisation removed from {} frames", c.dialnorm_frames);
    out += c.output ? "\n  written: " + *c.output : std::string("\n  nothing to cut: the file is muxed as it is");
    return out;
}

std::string text_of(const EventAudioFinish &e) {
    const audio::FinishResult &r = e.result;
    const audio::SourceFormat &f = r.format;
    std::string out = std::format("{}: {}, {} Hz, {} ch{}, {}{} -> FLAC {}-bit", e.source, f.codec_name, f.sample_rate,
                                  f.channels, f.channel_layout ? " " + *f.channel_layout : std::string(),
                                  f.bits ? std::format("{}-bit ", f.bits) : std::string(), f.sample_fmt, f.out_bits());
    if (f.requantized()) out += " (the samples are cut to 24 bits)";
    out += std::format("\n  delay {:.6f} ms: ", static_cast<double>(e.delay.value) / 1e6);
    if (e.bake.samples.value > 0)
        out += std::format("{} samples of silence added at the start", e.bake.samples.value);
    else if (e.bake.samples.value < 0)
        out += std::format("{} samples cut from the start", -e.bake.samples.value);
    else
        out += "nothing added or cut";
    out += std::format("; plan {}", e.plan);
    out += std::format("\n  source {} samples, output {} samples", r.expected.source_samples.value,
                       r.expected.output_samples.value);
    if (!r.check) {
        out += "\n  the encode failed";
    } else if (r.check->ok()) {
        out += "\n  checked: the decoded samples, the sample total, the MD5, the format and the channel layout are as "
               "planned";
        if (!r.native_layout())
            out += "\n  the layout is not one of FLAC's own channel orders: it is stored as a channel mask tag";
    } else {
        for (const std::string &problem : r.check->problems) out += "\n  problem: " + problem;
    }
    out += r.ok() ? "\n  written: " + r.out : std::string("\n  not written: the original track is kept");
    return out;
}

std::string text_of(const EventDecoded &e) {
    return std::format("{}: audio stream {} as {} Hz mono\n  {} samples = {:.3f} s\n  SHA-256 {}", e.path, e.stream,
                       e.rate, e.samples.value, static_cast<double>(e.samples.value) / static_cast<double>(e.rate),
                       e.sha256);
}

std::string text_of(const EventCorrelation &e) {
    const double rate = static_cast<double>(e.windows.rate);
    std::string out =
        std::format("{} (audio {}) against {} (audio {})\n  {} windows of {:.1f} s every {:.1f} s, {} of them silent",
                    e.tgt_path, e.tgt_stream, e.ref_path, e.ref_stream, e.windows.total_positions,
                    static_cast<double>(e.windows.window_samples) / rate,
                    static_cast<double>(e.windows.hop_samples) / rate, e.silent_windows);
    if (e.separation)
        out += e.separation->applied
                   ? std::format("\n  both separated first: {} ({})", e.separation->mode, e.separation->model)
                   : std::format("\n  separation ({}, {}) failed: both correlated as they are", e.separation->mode,
                                 e.separation->model);
    for (const EventCorrelation::MethodRun &run : e.methods) {
        int64_t accepted = 0;
        for (const analysis::WindowResult &r : run.results) accepted += r.accepted ? 1 : 0;
        out += std::format("\n  {}: {} of {} windows matched", run.name, accepted, run.results.size());
    }
    if (e.delay)
        out +=
            std::format("\n  delay: {:+d} ms (unrounded {:+.6f} ms; {}, from {} of {} windows)", e.delay->rounded.value,
                        e.delay->raw_ms, e.delay->selection_method, e.delay->accepted_windows, e.delay->total_windows);
    else
        out += "\n  delay: none could be chosen (too few windows matched)";
    const analysis::Diagnosis &d = e.diagnosis;
    switch (d.kind) {
    case analysis::DiagnosisKind::Uniform: out += "\n  kind: one delay for the whole file"; break;
    case analysis::DiagnosisKind::PalDrift:
        out += std::format("\n  kind: PAL drift, the delay changes by {:.2f} ms every second", d.rate);
        break;
    case analysis::DiagnosisKind::LinearDrift:
        out += std::format("\n  kind: a steady drift, the delay changes by {:.2f} ms every second", d.rate);
        break;
    case analysis::DiagnosisKind::Stepping:
        out += std::format("\n  kind: stepped, {} groups of delays", d.cluster_count);
        for (const analysis::ClusterDiagnostic &c : d.cluster_details)
            out += std::format("\n    {:+.1f} ms: {} windows, {:.1f} s to {:.1f} s", c.mean_delay_ms, c.chunk_count,
                               c.time_start, c.time_end);
        break;
    }
    if (e.stability && !e.stability->reason)
        out += e.stability->variance_detected
                   ? std::format("\n  steadiness: the delays vary by {:.4f} ms; {} windows stand out",
                                 e.stability->max_variance_ms, e.stability->outlier_count)
                   : std::format("\n  steadiness: steady (the delays vary by {:.4f} ms)", e.stability->max_variance_ms);
    return out;
}

// A subtitle's time (milliseconds with a fraction) as h:mm:ss.mmm; as the plain number when it is none a clock can
// show.
std::string subtitle_time(double ms) {
    if (!(ms >= 0 && ms < 3.6e12)) return std::format("{} ms", ms);
    return clock_text(Ns(static_cast<int64_t>(ms) * 1'000'000));
}

std::string text_of(const EventSubtitles &e) {
    std::string out = std::format("{}\n  {} in {}{}: {} dialogue lines, {} comment lines", e.path, e.format, e.encoding,
                                  e.has_mark ? " (with a byte order mark)" : "", e.dialogue_lines, e.comment_lines);
    if (e.dialogue_lines + e.comment_lines > 0)
        out += std::format("\n  from {} to {}", subtitle_time(e.first_ms), subtitle_time(e.last_ms));
    if (!e.sections.empty()) {
        out += "\n  sections:";
        for (const std::string &section : e.sections) out += " " + section;
    }
    for (const auto &[style, lines] : e.style_counts) out += std::format("\n  style {}: {} lines", style, lines);
    for (const std::string &warning : e.warnings) out += "\n  " + warning;
    if (e.delay_ms) out += std::format("\n  {} lines moved by {:+.3f} ms", e.lines_moved, *e.delay_ms);
    for (const EventSubtitles::Operation &done : e.operations)
        out += std::format("\n  {}: {}", done.operation, done.summary);
    if (!e.written.empty())
        out += std::format("\n  written: {} ({} bytes, times rounded: {})", e.written, e.written_bytes, e.rounding);
    if (!e.frame_grid.empty())
        out += std::format(
            "\n  kept on their frames by {}: {} starts and {} ends rounded up, {} lines changed in length",
            e.frame_grid, e.surgical.starts_adjusted, e.surgical.ends_adjusted, e.surgical.durations_changed);
    return out;
}

std::string text_of(const EventVideoProperties &e) {
    const media::VideoProperties &p = e.props;
    std::string out =
        std::format("{}\n  {} {}x{}, {:.3f} fps ({}/{}){}", e.path, p.codec_name.value_or("?"), p.width, p.height,
                    p.fps, p.fps_fraction.first, p.fps_fraction.second, p.is_vfr ? ", variable" : "");
    if (p.original_fps) out += std::format(", the stream's own rate {:.3f}", *p.original_fps);
    out += std::format("\n  {}{}{} (confidence: {}); field order {}", p.content_type, p.is_dvd ? ", a DVD" : "",
                       p.is_soft_telecine ? ", soft telecine" : "", p.detection_confidence.value_or("none"),
                       p.field_order);
    out += std::format("\n  {} long, about {} frames; read from: {}", subtitle_time(p.duration_ms), p.frame_count,
                       p.detection_source);
    out += e.clock ? std::format("\n  exact constant-rate frame grid: {}/{}", e.clock->first, e.clock->second)
                   : std::string("\n  no constant-rate frame grid (its real frame times are used)");
    return out;
}

std::string text_of(const EventVideoComparison &e) {
    const media::VideoComparison &r = e.result;
    std::string out = std::format("{} against {}\n  {}: {} (confidence: {})\n  frame rates {}, ratio {:.6f}",
                                  e.source_path, e.target_path, r.pair_type, r.strategy, r.detection_confidence,
                                  r.fps_match ? "match" : "differ", r.fps_ratio);
    if (r.needs_scaling) out += std::format(", scale by {:.6f}", r.scale_factor);
    for (const std::string &warning : r.warnings) out += "\n  " + warning;
    return out;
}

std::string text_of(const EventFonts &e) {
    if (!e.there) return std::format("fonts folder: {} (not there)", e.folder);
    std::string out = std::format("fonts folder: {}\n  {} font file(s):", e.folder, e.fonts.size());
    for (const subtitles::FontChoice &choice : e.choices)
        if (!choice.path.empty()) out += std::format("\n    {}  ({})", choice.shown, choice.path);
    return out;
}

std::string text_of(const EventFontLibrary &e) {
    if (!e.there) return std::format("fonts folder: {} (not there)", e.folder);
    const subtitles::LibraryPlan &plan = e.plan;
    const auto to_move = std::count_if(plan.fonts.begin(), plan.fonts.end(),
                                       [](const subtitles::LibraryEntry &f) { return !f.in_place; });
    std::string out =
        std::format("fonts folder: {}\n  {} font(s), {} not at their place, {} file(s) there twice, {} not read",
                    e.folder, plan.fonts.size(), to_move, plan.duplicates.size(), plan.unread.size());
    std::string folder;
    for (const subtitles::LibraryEntry &font : plan.fonts) {
        if (font.folder != folder) out += std::format("\n  {}/", folder = font.folder);
        const subtitles::FontDetails &d = font.font.details;
        out += std::format("\n    {}  [{}; {}; {}; {} glyphs]", font.name, font.style.empty() ? "-" : font.style,
                           d.version_text.empty() ? "no version" : d.version_text, d.date.empty() ? "no date" : d.date,
                           d.glyphs);
        if (!font.in_place) out += std::format("\n        now {}", font.font.path);
    }
    for (const subtitles::LibraryDuplicate &twice : plan.duplicates)
        out += std::format("\n  there twice: {}\n        the same as {}", twice.path, twice.same_as);
    for (const std::string &path : plan.unread) out += std::format("\n  not read: {}", path);
    if (e.applied)
        out += std::format("\n  done: {} moved, {} removed", e.moved, e.removed);
    else if (to_move > 0 || !plan.duplicates.empty())
        out += "\n  nothing was moved (--apply moves the fonts to their places; --delete-duplicates removes the "
               "files there twice)";
    return out;
}

std::string text_of(const EventFontsAdded &e) {
    int added = 0, versions = 0, there = 0, same = 0, unread = 0;
    std::string lines;
    for (const subtitles::LibraryAdded &file : e.addition.files) {
        switch (file.outcome) {
        case subtitles::AddOutcome::Added:
            added++, lines += std::format("\n  added: {}  (from {})", file.place, file.from);
            break;
        case subtitles::AddOutcome::NewVersion:
            versions++, lines += std::format("\n  another version: {}  (from {})", file.place, file.from);
            break;
        case subtitles::AddOutcome::AlreadyThere: there++; break;
        case subtitles::AddOutcome::SameVersion: same++; break;
        case subtitles::AddOutcome::Unread: unread++, lines += std::format("\n  not read: {}", file.from); break;
        }
    }
    for (const subtitles::LibraryRename &rename : e.addition.renames)
        lines += std::format("\n  renamed: {} is now {}", rename.from, rename.place);
    return std::format("fonts folder: {}\n  {} added, {} as another version, {} already there, {} the same version "
                       "in other bytes (not taken), {} not read{}{}",
                       e.folder, added, versions, there, same, unread, lines,
                       e.applied ? "" : "\n  nothing was copied");
}

std::string text_of(const EventPreview &e) {
    return std::format("preview of {}: {} frames, {} by {}{}", e.video, e.frames, e.width, e.height,
                       e.built ? " (its frames were indexed now)" : "");
}

std::string text_of(const EventPreviewFrame &e) {
    return std::format("preview: frame {} at {} ms, {} piece(s)", e.frame, e.time_ms, e.pieces);
}

std::string text_of(const EventSubtitleFrame &e) {
    return std::format("frame {} of {} ({} by {}, at {} ms) with {} drawn on it: {} piece(s)\n  written to {}", e.frame,
                       e.frames, e.width, e.height, e.time_ms, e.subtitles, e.pieces, e.out);
}

std::string text_of(const EventFrameTable &e) {
    std::string out = std::format("{}\n  {}\n  first frame at {}, last at {}; index {}: {}", e.path, e.label,
                                  subtitle_time(e.first_ms), subtitle_time(e.last_ms),
                                  e.rebuilt ? "built again"
                                  : e.built ? "built"
                                            : "read",
                                  e.index_file);
    for (const subtitles::TimelineGap &gap : e.gaps)
        out += std::format("\n  gap of {:.0f} ms before frame {} (at {})", gap.jump_ms(), gap.frame,
                           subtitle_time(gap.before_ms));
    for (const subtitles::FrameGridNote &note : e.notes)
        out += std::format("\n  {}{}", note.warning ? "warning: " : "", note.message);
    return out;
}

std::string text_of(const EventVideoDiff &e) {
    const analysis::VideoDiffResult &r = e.result;
    std::string out = std::format(
        "{} against {}\n  frames read: {} at {:.3f} fps, {} at {:.3f} fps\n  matched: {}, of which {} agree ({:.1f}%)",
        e.tgt_path, e.ref_path, r.target_frames_extracted, e.tgt_fps, r.ref_frames_extracted, e.ref_fps,
        r.matched_frames, r.inlier_count, r.inlier_ratio * 100);
    out += std::format("\n  delay: {:+d} ms (unrounded {:+.3f} ms; confidence {}, off by {:.1f} ms on average)",
                       r.offset.value, r.raw_offset_ms, r.confidence, r.mean_residual_ms);
    if (r.speed_drift_detected)
        out += "\n  the two videos seem to run at different speeds: the delay changes over the file";
    return out;
}

std::string text_of(const EventPictureMap &e) {
    std::string out =
        std::format("{} onto {}\n  Source 1: {} stored frames, {} halves as they play; the other video: {} frames",
                    e.other, e.source1, e.stored_frames, e.halves, e.other_frames);
    out += std::format(
        "\n  their picture on ours: size {:.4f} x {:.4f}, moved {:+.2f} {:+.2f}; brightness x{:.3f} {:+.1f}; "
        "from {} stills; laid by {}",
        e.lay.scale_x, e.lay.scale_y, e.lay.shift_x, e.lay.shift_y, e.lay.gain, e.lay.offset, e.lay.stills,
        e.lay.whole ? "whole points" : "parts of a point");
    out += std::format("\n  parts: {}", e.parts.size());
    for (const EventPictureMap::Part &part : e.parts)
        out += std::format("\n    from {:.1f} s: the other video's time less Source 1's {:+.0f} ms", part.from_s,
                           part.distance_s * 1000.0);
    out += std::format(
        "\n  one distance for the file: {:+.2f} ms ({} distances fit exactly alike; the next costs {:.1f} more){}",
        e.distance_ms, e.distances_alike, e.distance_next_best_more,
        e.held_to_distance ? "; every frame held within one stored frame of it"
                           : "; not held to it (the file has parts)");
    out += std::format("\n  clear changes: {}, straying {:.2f} halves from their neighbours", e.clear_changes,
                       e.strays_halves);
    out += std::format("\n  frames of the other video with two halves or more of Source 1: {} of {}",
                       e.frames_with_two_halves, e.other_frames);
    if (!e.map_file.empty()) out += "\n  written: " + e.map_file;
    return out;
}

std::string text_of(const EventPictureMapApply &e) {
    std::string out = std::format("{} by {}\n  lines moved: {} (only their times); starts whose picture begins on a frame's second half: {}",
                                  e.subtitle, e.map_file, e.lines, e.on_second_half);
    out += std::format("\n  times the map does not cover: {}; times not on the half given: {}; changes that are no time: {}",
                       e.not_placed, e.read_back_wrong, e.other_changes);
    out += std::format("\n  lines to look at: {}", e.flagged.size());
    size_t shown = 0;
    for (const EventPictureMapApply::Flagged &line : e.flagged) {
        if (shown++ == 40) {
            out += std::format("\n    ... and {} more (all are in the report)", e.flagged.size() - 40);
            break;
        }
        out += std::format("\n    line {} at {:.2f} s: {} | {}", line.line, line.start_ms / 1000.0, line.flags, line.text);
    }
    out += "\n  written: " + e.out + "\n  report: " + e.report_file;
    return out;
}

std::string text_of(const EventFrameMatch &e) {
    const auto one = [](const analysis::FrameMatchResult &m) {
        if (!m.matched())
            return std::format("not matched ({}{}): the audio delay stands, {:+.3f} ms", m.reason,
                               m.error.empty() ? "" : ": " + m.error, m.final_offset_ms);
        return std::format("{:+d} frames = {:+.3f} ms ({}; {} of {} places agree, mean score {:.4f}); with the global "
                           "shift {:+.3f} ms",
                           m.frame_offset, m.video_offset_ms, m.confidence, m.consensus_count, m.num_positions,
                           m.mean_score, m.final_offset_ms);
    };
    std::string out = std::format("{} against {}\n  {}: {}", e.source, e.target, e.match.backend, one(e.match));
    if (e.cross_match && e.cross_check) {
        out += std::format("\n  {}: {}", e.cross_match->backend, one(*e.cross_match));
        out += e.cross_check->failed ? "\n  the second backend gave no answer: the first stands unconfirmed"
               : e.cross_check->agreed
                   ? "\n  the two agree"
                   : std::format("\n  the two disagree by {:.1f} frames: the first stands", e.cross_check->diff_frames);
    }
    return out;
}

std::string text_of(const EventOcr &e) {
    std::string out =
        std::format("{} ({}): {} subtitles read{}, {} events in the track ({} before repeats were merged)", e.input,
                    e.format, e.subtitles, e.replayed ? " from saved answers" : "", e.events, e.results);
    out += std::format("\n  average confidence {:.1f}%, {} fixes, {} unknown words", e.average_confidence,
                       e.total_fixes, e.unknown_words);
    const auto counts = [](const std::vector<std::pair<std::string, int64_t>> &all) {
        std::string text;
        for (const auto &[name, count] : all) text += std::format("{}{} {}", text.empty() ? "" : ", ", count, name);
        return text;
    };
    out += "\n  pixel check: " + counts(e.verification) + "\n  groups: " + counts(e.grouping);
    if (e.sized_lines) out += std::format("\n  {} positioned lines sized to their disc boxes", e.sized_lines);
    if (!e.output.empty()) out += "\n  written: " + e.output;
    if (!e.json_out.empty()) out += "\n  track as JSON: " + e.json_out;
    if (!e.report_path.empty()) out += "\n  report: " + e.report_path;
    if (!e.debug_dir.empty()) out += "\n  debug folder: " + e.debug_dir;
    out += e.replayed ? std::format("\n  {:.1f} s", e.seconds)
                      : std::format("\n  {:.1f} s (the model loaded in {:.1f} s)", e.seconds, e.model_load_seconds);
    return out;
}

std::string text_of(const EventToolOutput &e) {
    return e.output;
}

std::string text_of(const EventResult &e) {
    return e.status == Status::Ok ? std::string() : std::format("{}: {}", e.command, status_name(e.status));
}

} // namespace

std::string_view status_name(Status status) {
    switch (status) {
    case Status::Ok: return "ok";
    case Status::Failed: return "failed";
    case Status::Cancelled: return "cancelled";
    }
    return "failed";
}

std::string event_text(const Event &event) {
    return std::visit([](const auto &e) { return text_of(e); }, event);
}

} // namespace vsg
