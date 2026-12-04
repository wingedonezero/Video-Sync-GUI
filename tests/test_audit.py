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
    assert len(CASES) == 448 and len(CHECKS) == 28 and len(NOT_BUILT) == 7
    by_check = {}
    for case in CASES:
        by_check.setdefault(case["check"], []).append(case)
    assert set(by_check) == {label for label in CHECKS if label not in NOT_BUILT and label != "Stepping Correction Quality"} | {"all"}
    said = [line for case in CASES for line in case["want"]["log"]]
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
    # a late source's longer look, and a file asked only once in a whole audit
    for case in by_check["all"]:
        asked = [line for line in case["want"]["log"] if line.startswith("$ ")]
        assert len(asked) == len(set(asked)), case["name"]
