// vsg-unit: checks on code that has no command of its own to be tested
// through (the base module, the audio module's arithmetic).
//
//   vsg-unit [filter]             every check whose name contains filter
//   vsg-unit pytext <cases.json>  runs base/pytext.h on reference cases
//                                 (pytext_cases.cpp)
//   vsg-unit crmath <cases.json>  the correctly rounded maths functions on
//                                 reference values (crmath_cases.cpp)
//   vsg-unit subtitles <cases.json>  subtitle files read, changed and written
//                                 (subtitles_cases.cpp)
//   vsg-unit encoding <cases.json>  the Encoding Standard's decoders against a
//                                 browser's (encoding_cases.cpp)
//   vsg-unit frame-timing <cases.json>  frame grids, rounding that keeps a
//                                 time on its frame (frame_cases.cpp)
//   vsg-unit subtitle-sync <cases.json>  a delay or a frame shift applied to a
//                                 track, saving with a frame grid, lines past
//                                 the video's end (sync_cases.cpp)
//   vsg-unit style-ops <cases.json>  rescale, style patches, fonts, sizes,
//                                 the style filter (style_cases.cpp)
//   vsg-unit track-extras <cases.json>  the stepping adjustment of a track, its
//                                 JSON form, the timestamp diagnostics
//                                 (extras_cases.cpp)
//   vsg-unit video-props <cases.json>  what a video is, from what ffprobe and
//                                 mediainfo printed (media_cases.cpp)
//   vsg-unit analysis <cases.json>
//                                 runs the analysis module on reference cases
//                                 (analysis_cases.cpp)
//   vsg-unit audio <cases.json> [<folder>]
//                                 runs the audio module on reference cases
//                                 (audio_cases.cpp); cut cases write their
//                                 files into the folder
//   vsg-unit chapters <cases.json>
//                                 runs the chapter rules on reference cases
//                                 (chapters_cases.cpp)
//   vsg-unit final-audit <cases.json> <work folder>
//                                 the final audit's rules run on the jobs and
//                                 tool answers of a reference file
//                                 (final_audit_cases.cpp)
//   vsg-unit audio-route <cases.json>
//                                 runs the rules that send an audio track
//                                 its way before the merge on reference
//                                 cases (audio_route_cases.cpp)
//   vsg-unit frames-file <family> <file>
//                                 a real file's packet map, as bytes
//   vsg-unit dialnorm-file <file> a real AC-3 / E-AC-3 file with dialogue
//                                 normalisation removed, to stdout
//   vsg-unit opus-file <file>     a real Ogg Opus file read and written again
//   vsg-unit frame-index <video> <index file> [<timecodes out>]
//                                 a video's frame index (media_cases.cpp)
//   vsg-unit frames-raw <video> <index file> <first> <last> <out>
//                                 a run of a video's pictures as RGB, to a
//                                 file (media_cases.cpp)
//   vsg-unit image-subs <file>    an image subtitle track, .idx/.sub or .sup
//                                 (image_cases.cpp)
//   vsg-unit frame-audit <cases.json>
//                                 the frame audit of a moved track (audit_cases.cpp)
//   vsg-unit bitmap-timing <cases.json>
//                                 an image subtitle track moved by a delay,
//                                 and where it lands (bitmap_cases.cpp)
//   vsg-unit ocr-reading <cases.json>
//                                 a subtitle picture's lines checked against its
//                                 pixels and grouped (ocr_cases.cpp)
//   vsg-unit ocr-output <cases.json>
//                                 OCR results made into a subtitle track
//                                 (ocr_cases.cpp)
//   vsg-unit font-files <request.json>
//   vsg-unit bars-drawn <request.json>
//                                 font files' names and widths, and the file of
//                                 a font by its name (font_cases.cpp)
//   vsg-unit layouts <cases.json> <folder>
//                                 a job's id, its layout and the rules of its
//                                 set-up; which source can give the chapters
//                                 (layout_cases.cpp); layout files are written
//                                 into the folder
//   vsg-unit favorite-colors <cases.json> <folder>
//                                 the favourite colours' file and rules
//                                 (favorite_colors_cases.cpp); the file is
//                                 written into the folder
//   vsg-unit ocr-tools <cases.json>
//                                 the XML reader and the spell checker of the
//                                 OCR module (ocr_tools_cases.cpp)
//   vsg-unit ocr-dicts <request.json>
//                                 OCR folders read: rules, word lists, Subtitle
//                                 Edit's lists, which words are known
//                                 (ocr_dicts_cases.cpp)
//   vsg-unit ocr-dict-edit <request.json>
//                                 the OCR dictionary editor's rules on made
//                                 OCR folders (ocr_dict_edit_cases.cpp)
//   vsg-unit stepping <cases.json> <work folder>
//                                 stepping correction from the analysis to the
//                                 edits in samples (stepping_cases.cpp)
//   vsg-unit stepping-verify <cases.json>
//                                 stepping correction's checks against Source 1
//                                 (stepping_verify_cases.cpp)
//   vsg-unit stepping-refine <cases.json>
//                                 stepping correction's frame refinement
//                                 (stepping_refine_cases.cpp)
//   vsg-unit stepping-cuts <cases.json> [<folder of videos>]
//                                 stepping correction's place to cut, by the
//                                 audio and by the video's scene cuts
//                                 (stepping_cuts_cases.cpp)
//   vsg-unit attachment-plan <cases.json>
//                                 which font files a job attaches, and under
//                                 which names (attachment_cases.cpp)
//   vsg-unit romaji <request.json>
//                                 kana into Latin letters, JMdict files read,
//                                 the romaji list built (romaji_cases.cpp)
//   vsg-unit app-log <folder>     lines of every kind through the log, into files
//                                 in the folder (log_cases.cpp)
//   vsg-unit pyregex <cases.json>
//                                 regular expressions written for Python, run
//                                 through PCRE2 (ocr_fixups_cases.cpp)
//   vsg-unit ocr-fixups <request.json>
//                                 lines of text through the OCR fix-ups
//                                 (ocr_fixups_cases.cpp)
//   vsg-unit ocr-debug <request.json>
//                                 made-up tracks read, and the OCR report and
//                                 debug folder written (ocr_debug_cases.cpp)
//   vsg-unit frame-match <cases.json>
//                                 the frame matcher of video-verified sync
//                                 on made-up videos (match_cases.cpp)
//   vsg-unit frames <video> <index file> <frame numbers file>
//                                 a video's pictures as RGB (media_cases.cpp)
//   vsg-unit hold-child <file>    starts a long-running child through the
//                                 process runner, writing the child's pid to
//                                 <file>, and waits: tests/test_process.py
//                                 kills this program and expects the child gone

#include <cstdio>
#include <cstring>
#include <string>

#include "base/process.h"
#include "check.h"

namespace unit {

namespace {
int failures_in_current = 0;
}

std::vector<Test> &tests() {
    static std::vector<Test> all;
    return all;
}

void record_failure(const char *file, int line, const std::string &what) {
    failures_in_current++;
    std::printf("    %s:%d: %s\n", file, line, what.c_str());
}

} // namespace unit

int run_pytext_cases(const char *path);                                                     // pytext_cases.cpp
int run_analysis_cases(const char *path);                                                   // analysis_cases.cpp
int run_crmath_cases(const char *path);                                                     // crmath_cases.cpp
int run_subtitles_cases(const char *path);                                                  // subtitles_cases.cpp
int run_encoding_cases(const char *path);                                                   // encoding_cases.cpp
int run_frame_cases(const char *path);                                                      // frame_cases.cpp
int run_sync_cases(const char *path);                                                       // sync_cases.cpp
int run_style_cases(const char *path);                                                      // style_cases.cpp
int run_extras_cases(const char *path);                                                     // extras_cases.cpp
int run_audio_cases(const char *path, const char *work);                                    // audio_cases.cpp
int run_chapters_cases(const char *path);                                                   // chapters_cases.cpp
int run_final_audit_cases(const char *path, const char *work);                              // final_audit_cases.cpp
int run_audio_route_cases(const char *path);                                                // audio_route_cases.cpp
int dump_frame_file(const char *family, const char *path);                                  // audio_cases.cpp
int dialnorm_file(const char *path);                                                        // audio_cases.cpp
int opus_file(const char *path);                                                            // audio_cases.cpp
int frame_index_file(const char *video, const char *index_path, const char *timecodes_out); // media_cases.cpp
int run_match_cases(const char *path);                                                      // match_cases.cpp
int run_audit_cases(const char *path);                                                      // audit_cases.cpp
int image_subs_file(const char *path);                                                      // image_cases.cpp
int run_bitmap_cases(const char *path);                                                     // bitmap_cases.cpp
int run_ocr_cases(const char *path);                                                        // ocr_cases.cpp
int run_ocr_output_cases(const char *path);                                                 // ocr_cases.cpp
int run_font_cases(const char *path);                                                       // font_cases.cpp
int run_bars_cases(const char *path);                                                       // bars_cases.cpp
int run_ocr_tools_cases(const char *path);                                                  // ocr_tools_cases.cpp
int run_layout_cases(const char *path, const char *folder);                                 // layout_cases.cpp
int run_editor_rules_cases(const char *path, const char *fonts_folder);
int run_favorite_colors_cases(const char *path, const char *folder); // favorite_colors_cases.cpp
int run_blend_cases();                                               // blend_cases.cpp
int run_edit_cases(const char *path);                                // edit_cases.cpp
int run_ocr_dicts_cases(const char *path);                           // ocr_dicts_cases.cpp
int run_attachment_cases(const char *path);                          // attachment_cases.cpp
int run_stepping_cases(const char *path, const char *work);          // stepping_cases.cpp
int run_stepping_cuts_cases(const char *path, const char *videos);   // stepping_cuts_cases.cpp
int run_stepping_refine_cases(const char *path);                     // stepping_refine_cases.cpp
int run_stepping_verify_cases(const char *path);                     // stepping_verify_cases.cpp
int run_romaji_cases(const char *path);                              // romaji_cases.cpp
int run_ocr_dict_edit_cases(const char *path);                       // ocr_dict_edit_cases.cpp
int run_log_cases(const char *folder);                               // log_cases.cpp
int run_pyregex_cases(const char *path);                             // ocr_fixups_cases.cpp
int run_ocr_fixups_cases(const char *path);                          // ocr_fixups_cases.cpp
int run_ocr_debug_cases(const char *path);                           // ocr_debug_cases.cpp
int frames_raw(const char *video, const char *index_path, const char *first, const char *last,
               const char *out_path);                                                 // media_cases.cpp
int frames_file(const char *video, const char *index_path, const char *numbers_path); // media_cases.cpp
int run_video_props_cases(const char *path);                                          // media_cases.cpp

int main(int argc, char **argv) {
    if (argc == 3 && std::strcmp(argv[1], "pytext") == 0) return run_pytext_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "analysis") == 0) return run_analysis_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "crmath") == 0) return run_crmath_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "subtitles") == 0) return run_subtitles_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "encoding") == 0) return run_encoding_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "frame-timing") == 0) return run_frame_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "subtitle-sync") == 0) return run_sync_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "style-ops") == 0) return run_style_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "track-extras") == 0) return run_extras_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "video-props") == 0) return run_video_props_cases(argv[2]);
    if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "audio") == 0)
        return run_audio_cases(argv[2], argc == 4 ? argv[3] : nullptr);
    if (argc == 3 && std::strcmp(argv[1], "chapters") == 0) return run_chapters_cases(argv[2]);
    if (argc == 4 && std::strcmp(argv[1], "final-audit") == 0) return run_final_audit_cases(argv[2], argv[3]);
    if (argc == 3 && std::strcmp(argv[1], "audio-route") == 0) return run_audio_route_cases(argv[2]);
    if (argc == 4 && std::strcmp(argv[1], "frames-file") == 0) return dump_frame_file(argv[2], argv[3]);
    if (argc == 3 && std::strcmp(argv[1], "dialnorm-file") == 0) return dialnorm_file(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "opus-file") == 0) return opus_file(argv[2]);
    if ((argc == 4 || argc == 5) && std::strcmp(argv[1], "frame-index") == 0)
        return frame_index_file(argv[2], argv[3], argc == 5 ? argv[4] : nullptr);
    if (argc == 3 && std::strcmp(argv[1], "frame-match") == 0) return run_match_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "frame-audit") == 0) return run_audit_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "image-subs") == 0) return image_subs_file(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "bitmap-timing") == 0) return run_bitmap_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "ocr-reading") == 0) return run_ocr_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "ocr-output") == 0) return run_ocr_output_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "font-files") == 0) return run_font_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "bars-drawn") == 0) return run_bars_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "ocr-tools") == 0) return run_ocr_tools_cases(argv[2]);
    if (argc == 4 && std::strcmp(argv[1], "layouts") == 0) return run_layout_cases(argv[2], argv[3]);
    if (argc == 2 && std::strcmp(argv[1], "blend") == 0) return run_blend_cases();
    if (argc == 3 && std::strcmp(argv[1], "edit") == 0) return run_edit_cases(argv[2]);
    if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "editor-rules") == 0)
        return run_editor_rules_cases(argv[2], argc == 4 ? argv[3] : nullptr);
    if (argc == 4 && std::strcmp(argv[1], "favorite-colors") == 0) return run_favorite_colors_cases(argv[2], argv[3]);
    if (argc == 3 && std::strcmp(argv[1], "ocr-dicts") == 0) return run_ocr_dicts_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "ocr-dict-edit") == 0) return run_ocr_dict_edit_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "romaji") == 0) return run_romaji_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "attachment-plan") == 0) return run_attachment_cases(argv[2]);
    if (argc == 4 && std::strcmp(argv[1], "stepping") == 0) return run_stepping_cases(argv[2], argv[3]);
    if (argc == 3 && std::strcmp(argv[1], "stepping-refine") == 0) return run_stepping_refine_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "stepping-verify") == 0) return run_stepping_verify_cases(argv[2]);
    if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "stepping-cuts") == 0)
        return run_stepping_cuts_cases(argv[2], argc == 4 ? argv[3] : nullptr);
    if (argc == 3 && std::strcmp(argv[1], "app-log") == 0) return run_log_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "pyregex") == 0) return run_pyregex_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "ocr-fixups") == 0) return run_ocr_fixups_cases(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "ocr-debug") == 0) return run_ocr_debug_cases(argv[2]);
    if (argc == 7 && std::strcmp(argv[1], "frames-raw") == 0)
        return frames_raw(argv[2], argv[3], argv[4], argv[5], argv[6]);
    if (argc == 5 && std::strcmp(argv[1], "frames") == 0) return frames_file(argv[2], argv[3], argv[4]);
    if (argc == 3 && std::strcmp(argv[1], "hold-child") == 0) {
        std::string script = std::string("echo $$ > '") + argv[2] + "'; exec sleep 300";
        auto status = vsg::run_process({"/bin/sh", "-c", script}, {});
        return status && status->ok() ? 0 : 1;
    }

    const char *filter = argc > 1 ? argv[1] : "";
    int failed = 0, ran = 0;
    for (const unit::Test &test : unit::tests()) {
        if (!std::strstr(test.name, filter)) continue;
        unit::failures_in_current = 0;
        test.run();
        ran++;
        if (unit::failures_in_current > 0) failed++;
        std::printf("%s %s\n", unit::failures_in_current > 0 ? "FAILED" : "ok    ", test.name);
    }
    std::printf("%d checks, %d failed\n", ran, failed);
    return failed > 0 || ran == 0 ? 1 : 0;
}
