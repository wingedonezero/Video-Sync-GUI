"""The final audit's rules (src/audit) against the Python app's auditors (postprocess/final_auditor.py and the files
under postprocess/auditors/). tests/data/audit.json holds the jobs, the answers of the tools and what the Python code
said of each (tests/reference/gen_audit.py).

For every case the native rules must log the same lines in the same order (a tool that is run is a line too, with
its arguments, so the order the files are asked in and the longer look at a late file are compared with it) and give
the same issues. In the cases of the whole audit the checks that are not built yet say only their heading, on both
sides (the reference leaves them out), and the native audit names them as not built.
"""

import json
import subprocess

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "audit.json"
LOADED = json.loads(DATA.read_text(encoding="utf-8"))
CASES, NOT_BUILT, CHECKS = LOADED["cases"], LOADED["not_built"], LOADED["checks"]


def ours(tmp_path) -> list:
    out = subprocess.run([str(VSG_UNIT), "final-audit", str(DATA), str(tmp_path)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stderr[-2000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_python(tmp_path):
    mine = ours(tmp_path)
    assert len(mine) == len(CASES)
    wrong = []
    for case, got in zip(CASES, mine):
        want = case["want"]
        if got["notes"] != want["notes"]:
            wrong.append((case["name"], "notes", got["notes"][:3], want["notes"][:3]))
        if (got["log"], got["issues"]) != (want["log"], want["issues"]):
            at = next((i for i, (a, b) in enumerate(zip(got["log"], want["log"])) if a != b), min(len(got["log"]), len(want["log"])))
            wrong.append((case["name"], "line", at, got["log"][at:at + 2], want["log"][at:at + 2], got["issues"][:3], want["issues"][:3]))
        if case["check"] == "all":
            # (the checks that are not built are named, when the audit got as far as the checks; those that need
            # ffprobe's answer only when it was there)
            ran = [line[len("\n--- Auditing "):-len(" ---")] for line in want["log"] if line.startswith("\n--- Auditing ")]
            if got["not_built"] != [label for label in ran if label in NOT_BUILT]:
                wrong.append((case["name"], "not built", got["not_built"]))
    assert not wrong, f"{len(wrong)} of {len(mine)} differ:\n" + "\n".join(str(w)[:1500] for w in wrong[:8])


def test_every_rule_has_cases():
    assert len(CASES) == 644 and len(CHECKS) == 28 and NOT_BUILT == []
    by_check = {}
    for case in CASES:
        by_check.setdefault(case["check"], []).append(case)
    assert set(by_check) == set(CHECKS) | {"all"}
    said = [line for case in CASES for line in case["want"]["log"]]
    # the stepping check: every way a place is judged, what the pictures said, the seams read back from the output
    assert len(by_check["Stepping Correction Quality"]) == 16
    for part in ("Stepping applied without smart boundary detection", "Issue: No silence zone found in search window", "Issue: Removal exceeds silence by",
                 "Issue: Low quality boundary (weak silence)", "Issue: Speech detected near boundary", "Note: Transient detected near boundary",
                 "Note: Unusually large correction", "Note: Video snap skipped to maintain silence guarantee", "frame refinement applied",
                 "frame refinement fell back (kept audio splice)", "frame refinement skipped (low anchor confidence)", "frame refinement skipped (jump mismatch)",
                 "frame refinement skipped (Source 2 is MPEG-2)", "frame refinement mode='something else'", "(multi-track):",
                 "Issue: Audible sample discontinuity in produced output", "Edge: start_of_after @", "STEPPING QUALITY SUMMARY: All quality checks passed",
                 "potential issue(s) requiring review:", "-f f32le pipe:1"):
        assert any(part in line for line in said), part
    for part in (
            # the audit's frame
            "=== POST-MERGE FINAL AUDIT STARTING ===", "[ERROR] Could not read metadata from final file. Aborting audit.", "Track count mismatch! Plan expected 5",
            "Enhanced ffprobe will be used", "-analyzeduration 30000M -probesize 100M -show_streams -show_format /out/s1.mkv",
            "Re-sorting audit plan to match final mux order", "✅ FINAL AUDIT PASSED - NO ISSUES FOUND", "POTENTIAL ISSUE(S)",
            "[INFO] Detected large timestamp offset (9000ms) in s2.mkv",
            # the track list
            "Multiple default video tracks", "No default audio track set", "Multiple default audio tracks", "Multiple default subtitle tracks",
            "Multiple forced subtitle tracks", "Audio tracks appear before some video tracks", "Subtitle tracks appear before some audio tracks",
            "appears without a main track before it", "Language tag mismatch for", "actual 'None'", "Track name mismatch for track 1",
            "Codec mismatch for", "expected S_TEXT/ASS, actual DVD_SUBTITLE", "✅ All codecs preserved correctly",
            # FLAC and attachments
            "No FLAC conversions were requested", "muxed as FLAC (converted, verified)", "expected A_FLAC in output, found 'A_PCM/INT/LIT'", "found ''",
            "FLAC conversion failed (original track kept)", "[INFO] FLAC conversion skipped", "not found in final file", "the source names no layout for its 6 channels",
            "non-native channel layout (5.1(side))", "No attachments were planned or found", "(likely from source files)", "but only found 4",
            "Extra attachments may be from source files", "verified (123,456,789 bytes)", "appears corrupted (expected 123,456,789 bytes, got 99 bytes",
            "5.1% difference", "within tolerance", "present (size unknown)", "Could not verify attachment details",
            # the video
            "Resolution mismatch! Source: 1920x1080, Output: 1280x720", "Output: Nonex576", "CRITICAL: Interlaced content marked as progressive",
            "MKV field_order flag mismatch! Source: 1, Output: None - field order information was lost", "MKV field_order flag mismatch! Source: 0, Output: None",
            "Stereo mode (3D) mismatch! Source: 1, Output: None", "HDR10 metadata was lost", "HLG metadata was lost", "Color primaries mismatch", "Output: 'None'",
            "CRITICAL: 10-bit video downgraded to 8-bit", "CRITICAL: chroma subsampling was downgraded", "Chroma subsampling mismatch! Source: 4:2:0, Output: 4:4:4",
            "✓ Chroma subsampling preserved: 4:4:4", "Display aspect ratio mismatch", "Frame rate mismatch", "lost data: {'side_data_type': 'Mastering display metadata'",
            "'note': 'it\\'s \"so\"'", "'n': 1.5, 'flag': True, 'none': None, 'list': [1, 'a', {'k': 0.1}]", "Mastering display red_x mismatch",
            "Mastering display min_luminance mismatch", "MaxCLL=None, MaxFALL=5", "Content light level mismatch! Source: MaxCLL=1000/MaxFALL=400, Output: MaxCLL=4000/MaxFALL=400",
            "Dolby Vision metadata was present in source but is MISSING", "✅ Dolby Vision metadata preserved successfully.", "✅ No Dolby Vision metadata to preserve.",
            # the audio
            "Dolby Atmos metadata was lost", "DTS:X metadata was lost", "✅ Dolby Atmos preserved", "✅ DTS:X preserved", "CRITICAL: Audio was downmixed!",
            "source 8 channels, output 16 channels", "Channel layout changed for", "CRITICAL: audio was downsampled", "[WARNING] Sample rate changed",
            "CRITICAL: bit depth reduced", "[WARNING] Bit depth changed",
            # what the analysis flagged
            "PAL drift detected in Source 2 (-40.96 ms/s) but not corrected", "Linear drift detected in Odd (+1.00 ms/s)", "(+0.00 ms/s)", "(-0.01 ms/s)",
            "Note: stepping flagged for Source 2 but no verified EDL", "✅ All 1 flagged timing issue(s) handled.", "Source 3: Stepping detected but correction skipped",
            "No delays calculated", "No global shift was required", "Global shift of +250ms verified", "(expected delay -30.0ms, global shift +50ms)",
            "(expected delay -20.0ms, global shift +10ms)", "✅ Global shift of +10ms verified",
            # what the subtitle step recorded
            "No text-subtitle duration results", "— OK (delta -1.000s)", "end past the video — last ends 75.000s vs video 60.000s (+15000ms); 1 line(s) start entirely",
            "video duration unknown, not compared", "line end(s) clamped to video end (60.000s)", "line(s) dropped (started at/after video end",
            "[INFO] No FrameLocked subtitles found", "[FrameLocked] Track 2:", "[FrameLocked] Named:", "Source 1 frame grid: 3 gap(s)", "[INFO] Source 1 frame grid: first frame",
            "No frame audit results available", "a: 3 start, 7 end, 5 span, 21 duration issues", "issues CORRECTED (3 timing points", "90 duration delta(s) ≤10ms (OCR-origin",
            "from frame-snapped times", "✅ All frame audits passed", "No bitmap shifter results", "source: video-verified (frame-derived))",
            "source: video-verified fallback (correlation))", "source: audio correlation)", "source: no shift (Source 1 / zero delay))", "source: something else)",
            "Delay: -250 ms applied (requested -250.000 ms", "event(s) extend past video duration", "with negative duration", "with zero duration", "duration > 60 s",
            "duration < 100 ms", "violate chronological ordering", "skipped (shifter returned no result)", "skipped (no Source 1 frame grid)",
            "frame_shift +6 frame(s), grid: real timestamps", "frame_shift +0 frame(s)", "Starts on target frame: 97/100 (97.0%) — 3 drifted, max ±12 ms",
            "Ends   on target frame: 33/99 (33.3%)", "Starts on target frame: 0/0 (0.0%)", "No bytes have been rewritten", "[OK] No subtitle events were clamped to 0ms",
            "3 event(s) clamped to 0ms", "Negative range: -250ms to -0ms", "2 subtitle track(s) had events clamped"):
        assert any(part in line for line in said), part
    # the seven checks of the second go: the audio's sync and length, the frame match's confidence, the chapters, the
    # tracks cut in their codec, the subtitle formats, rescaled subtitles against black bars
    for part in (
        "No delays were calculated", "[SYNC MODE] Negative delays are allowed", "starts +80 ms from the correlated track 1",
        "so it plays 12 ms late", "Audio track count mismatch! Expected 2, got 1.", "cut in its codec: timing checked by the passthrough audit",
        "has large delay (+5001.0ms) - skipping metadata check", "is sample-accurate codec (A_FLAC)", "negative delay calculation (codec: A_AC3):",
        "Frame size: 32.0ms (1536 samples @ 48000Hz = 32.000000ms)", "Frame size: 34.83ms (1536 samples @ 44100Hz", "Frames to cut: 8",
        "(Matroska: +6ms)", "matches calculated +6.000ms", "has negative delay with unknown frame size (codec: A_WEIRD)",
        "Using generous tolerance: ±100ms", "Audio sync mismatch (metadata) for", "Audio sync mismatch (packet timestamp) for",
        "NOTE: Expected negative delay in allow_negative mode, but got positive.", "Calculated delay:", "Tolerance used:          ±10ms",
        "Tolerance used:          ±2ms", "could not convert string to float: 'N/A'", "dual verification passed",
        "Could not determine video end time", "Video ends at 60.000s", "Enable 'Trim audio to the video end' to trim it.",
        "Source 1 audio is never trimmed.", "Converted but not trimmed", "Its codec is not cut by the app, or the cut was refused",
        "trimmed to the video end — ends at", "was trimmed to the video end but ends", "cut at the video end in its codec — ends at",
        "was cut at the video end in whole units to end +20.0 ms after it, but ends", "Audio #2 extends",
        "All audio tracks end within video duration.", "-read_intervals 3585%+60", "-read_intervals 0%+60",
        "video verification FAILED (isc, fallback-open-failed)", "video verification FAILED (unknown, fallback-no-consensus)",
        "Error: could not open the video", "LOW confidence (pHash (64-bit), 4/9 positions, score 0.8765)", "MEDIUM confidence (phash, 7/9 positions",
        "UNKNOWN confidence (unknown,", "PTS correction applied (+2f / +83.4ms)", "Source start_pts=-0.041708s, Target start_pts=+1.500000s",
        "TIMELINE GAP CORRECTION (-8f frame-index -> -7f wall-clock, +1f)", "Source: 1 missing frame slot(s) at ~123.457s",
        "Target: 2 extra frame slot(s)", "Source: 0 extra frame slot(s)",
        "Timeline integrity OK (no pts gaps; frame-index and wall-clock agree at all 9 positions)",
        "Source has 3 missing frame slot(s) at ~0.000s; all 9 positions",
        "timeline integrity UNVERIFIED (timestamps unavailable for 3/9 position(s))", "index-vs-timestamp divergence varies",
        "Cross-check agreed: sscd within 2 frame(s)", "cross-check backend sscd FAILED (fallback-open-failed)", "FAILED (no result)",
        "Cross-check disagreement (primary=-291.7ms vs sscd=-250.0ms)", "isc=83.41666666666667ms", "sscd=1e-05ms", "Diff: 1.0 frames (tolerance: 1)",
        "All sliding-window verification checks passed.", "sliding-window warning(s)", "No chapters in source or final file",
        "Final file has 3 chapter(s) (none in source).", "Source file had chapters but they are MISSING",
        "Chapters preserved successfully (3 chapter(s) found)", "Chapter count mismatch! Source: 3, Final: 2",
        "No Source 1 file to check for chapters", "Chapters intentionally suppressed", "Chapter donor 'Source 2' was honored as requested.",
        "Chapter donor 'Source 2' fell back to 'Source 1' (reason: donor is MPEG-2/DVD)", "(reason: unknown)",
        "was pinned to 00:00:00 (would have been at +250.000ms after donor offset)", "(would have been at -41.708ms",
        "Chapter processing was enabled", "Chapter processing was not enabled", "Processed chapters XML file not found: {FILES}/gone.xml",
        "Chapters were processed but are MISSING from the final file", "Chapter count mismatch! Processed: 3, Final: 1",
        "✓ Chapter count: 3 chapters", "Chapter 1 start time mismatch!", "Processed: 00:00:00.000000000", "[INFO] Chapter 2 end time differs",
        "All chapter timestamps match processed version", "Chapter renaming applied correctly",
        "Chapter 2 was not renamed: 'Chapter 2' (expected 'Chapter 02')", "Chapter 3 was not renamed: 'Chapter 030'",
        "Found duplicate chapter start times", "No duplicate chapter timestamps", "Chapter 2 timestamp is not in ascending order",
        "Chapter 3 start time >= end time", "Chapter timestamps are in correct order",
        "Processed chapters correctly merged (3 chapter(s) verified).", "No tracks were cut in their codec.",
        "Not cut by the app (mkvmerge --sync as before): Source 2 audio track 1: no entry frame",
        "[WARNING] Source 2 audio track 5: Opus is muxed with lacing", "first frame at 6 ms (frame-by-frame check off",
        "no first timestamp reported; check skipped", "first frame at 7.000 ms, expected 6 ms", "first frame at 0.500 ms, expected 0 ms",
        "Audio track count mismatch (5 planned, 1 in the file); passthrough check skipped", "Every passthrough cut starts where planned.",
        "Every passthrough cut is in the file exactly as written.", "frames identical to the cut file, first at 6 ms",
        "the track is not byte-identical to the written file", "frames in the file, 8 units written", "first frame at 7.000 ms, expected 6 ms",
        "frame 3 at 103.000 ms, exact time 102.000 ms", "first frame at nothing, expected 6 ms", "could not extract it from the final file",
        "muxed file no longer on disk; check skipped", "4 frames in the file, 8 units", "AAC frames differ from the written file",
        "Opus packets differ from the written file", "PCM samples differ from the written file",
        "$ mkvextract /out/s1.mkv tracks 2:{FILES}/tmp/passthrough_audit/2.track timestamps_v2 1:{FILES}/tmp/passthrough_audit/1.times 2:{FILES}/tmp/passthrough_audit/2.times",
        "$ mkvextract /out/s1.mkv timestamps_v2 1:{FILES}/tmp/passthrough_audit/1.times", "No subtitle tracks to audit",
        "Subtitle track count verified: 2 (including 1 generated)",
        "Subtitle track count mismatch! Expected 6 tracks (including 3 generated), actual 1 tracks in final output (missing 5 track(s))",
        "(missing -2 track(s))", "Subtitle track 'Custom' missing from final file!", "Generated track 'Signs' missing from final file!",
        "Source: Source 2 Track 1", "Filter: include ['Signs', \"it's\"]", "Filter: exclude []", "Source: Source 2 Track None",
        "OCR track 'Read' successfully converted to text", "is not in text format (codec: S_VOBSUB)",
        "was not converted to ASS/SSA (codec: S_TEXT/UTF8)", "(codec: )", "successfully converted to ASS",
        "OCR 'A': 5 subtitle(s) had content but OCR engine returned nothing", "OCR 'C': 3 subtitle(s) had content but",
        "4 paddle_empty sub(s) recovered via OCR fallback", "OCR 'A': 3 subtitle(s) had content outside OCR detection boxes", "H [Generated]",
        "correctly rescaled to 1920x1080", "Rescaling verification failed for 'R0': expected 1920x1080, actual 640x480",
        "Cannot verify rescaling for 'R0' - file not found", "Font size multiplier 2.00x applied to 'M0' (avg: 70.0)",
        "Font size multiplier 1.51x may not have been applied to 'M1' (average font size 45.0, expected >45)",
        "Font size multiplier 0.50x applied to 'M0' (avg: 17.5)", "may not have been applied to 'M1' (average font size 25.1, expected <25)",
        "Font sizes appear normal for 'M0' (multiplier 1.20x)", "Cannot verify font size for 'M0' - file not found", "(avg: inf)", "(avg: nan)",
        "All subtitle processing verified correctly.", "No rescale added black bars; nothing to check.",
        "Black-bar checks skipped: Source 1 video not readable",
        "Source 1 picture measured x 8-56, y 0-48 over 2 keyframes; the rescale placed it at x 8-56, y 0-48",
        "Source 1 has black bars where the rescale put them", "no subtitle pixels land in the black bars",
        "subtitles land in Source 1's black bars in 7 frame(s), 4 moment(s): 0:00.00-0:00.13, 0:00.42-0:00.46", "(+20 more)",
        "'Schilder' (Source 2)", "'track 2' (Source 2)",
        "$ mkvextract /out/s1.mkv attachments 1:{FILES}/tmp/bars_check/fonts/A b.ttf 2:{FILES}/tmp/bars_check/fonts/2 3:{FILES}/tmp/bars_check/fonts/y.otf",
        "ass=subs.ass:fontsdir=fonts,format=gray", "split=2[a][b];[a]crop=8:48:0:0[p];[b]crop=8:48:56:0[q];[p][q]hstack=inputs=2[out]",
        "color=black:s=64x48:r=24000/1001:d=2.002", "r=25/1:d=2.500", "Source 1 has picture where the rescale put black bars (picture x 5-56",
        "Source 1's picture is smaller than the rescale assumed (picture x 11-56", "Source 1 looked black in all 1 keyframes",
        "no Source 1 frames decoded", "could not read Source 1 to check its black bars: ffmpeg failed with exit code 69: boom",
        "could not render subtitles to check the bars: ffmpeg failed with exit code 1: No such filter: 'ass'",
        "frame rate / duration unknown; bar overflow not checked", "crop=64:6:0:0[p];[b]crop=64:6:0:42[q];[p][q]vstack=inputs=2[out]",
        "format=gray,crop=8:48:0:0[out]", "the rescale placed it at x 8-64, y 0-48",
    ):
        assert any(part in line for line in said), part
    # a late source's longer look, and a file asked only once in a whole audit
    for case in by_check["all"]:
        asked = [line for line in case["want"]["log"] if line.startswith("$ ")]
        assert len(asked) == len(set(asked)), case["name"]
