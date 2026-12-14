"""The settings file (src/base/settings.cpp) through `vsg settings`: written
on the first run, brought up to date on every later one, and never lost."""

import tomllib

from helpers import vsg

# message numbers (src/base/msg.h)
INVALID, REMOVED, ADDED, BAD_VALUE, UNKNOWN = 101, 102, 103, 104, 105


# every setting the settings view shows, at its default
DEFAULTS = {
    "log.level": "info",
    "log.compact": "true",
    "log.autoscroll": "true",
    "log.show_options_pretty": "false",
    "log.show_options_json": "false",
    "log.tail_lines": "0",
    "log.archive_logs": "true",
    "log.error_tail": "20",
    "log.progress_step": "20",
    "tools.mkvmerge": "",
    "tools.mkvextract": "",
    "tools.mkvpropedit": "",
    "tools.ffmpeg": "",
    "tools.ffprobe": "",
    "tools.mediainfo": "",
    "mux.apply_dialog_norm_gain": "false",
    "mux.trim_audio_to_video_duration": "false",
    "mux.disable_track_statistics_tags": "false",
    "mux.disable_header_compression": "true",
    "mux.verify_passthrough_frames": "false",
    "mux.verify_track_content": "true",
    "chapters.rename_chapters": "false",
    "chapters.snap_chapters": "false",
    "chapters.snap_mode": "previous",
    "chapters.snap_threshold_ms": "250",
    "chapters.snap_starts_only": "true",
    "subtitle.sync_mode": "time-based",
    "subtitle.rounding": "floor",
    "subtitle.clamp_to_video_end": "false",
    "subtitle.bitmap_frame_alignment_audit": "true",
    "subtitle.time_based_use_raw_values": "false",
    "subtitle.bitmap_timing_debug_report": "false",
    "analysis.correlation_method": "Phase Correlation (GCC-PHAT)",
    "analysis.lang_source1": "",
    "analysis.lang_others": "",
    "analysis.sync_mode": "positive_only",
    "analysis.drift_correction_enabled": "false",
    "analysis.stepping_enabled": "false",
    "analysis.audio_peak_fit": "false",
    "analysis.multi_correlation_enabled": "false",
    "analysis.multi_corr_scc": "true",
    "analysis.multi_corr_gcc_phat": "true",
    "analysis.multi_corr_onset": "false",
    "analysis.multi_corr_gcc_scot": "false",
    "analysis.multi_corr_gcc_whiten": "false",
    "analysis.multi_corr_spectrogram": "false",
    "analysis.dense_window_s": "10.0",
    "analysis.dense_hop_s": "2.0",
    "analysis.dense_silence_threshold_db": "-60.0",
    "analysis.min_match_pct": "10.0",
    "analysis.scan_start_percentage": "0.0",
    "analysis.scan_end_percentage": "100.0",
    "analysis.dense_outlier_threshold_ms": "50.0",
    "analysis.detection_dbscan_epsilon_ms": "20.0",
    "analysis.detection_dbscan_min_samples_pct": "1.5",
    "analysis.drift_detection_r2_threshold": "0.9",
    "analysis.drift_detection_r2_threshold_lossless": "0.95",
    "analysis.drift_detection_slope_threshold_lossy": "0.7",
    "analysis.drift_detection_slope_threshold_lossless": "0.2",
    "analysis.stepping_correction_mode": "full",
    "analysis.stepping_quality_mode": "normal",
    "analysis.stepping_min_cluster_percentage": "5.0",
    "analysis.stepping_min_cluster_duration_s": "20.0",
    "analysis.stepping_min_match_quality_pct": "85.0",
    "analysis.stepping_min_total_clusters": "2",
    "analysis.stepping_filtered_fallback": "nearest",
    "analysis.stepping_diagnostics_verbose": "true",
    "analysis.stepping_scene_detection_enabled": "true",
    "analysis.stepping_silero_vad_enabled": "true",
    "analysis.stepping_noise_recovery_enabled": "true",
    "analysis.stepping_silence_search_window_s": "5.0",
    "analysis.stepping_silence_threshold_db": "-70.0",
    "analysis.stepping_silence_min_duration_ms": "30.0",
    "analysis.stepping_transient_detection_enabled": "true",
    "analysis.stepping_transient_threshold": "8.0",
    "analysis.stepping_snap_to_video_frames": "false",
    "analysis.stepping_video_snap_max_offset_s": "2.0",
    "analysis.stepping_frame_refinement_enabled": "true",
    "analysis.stepping_seam_placement": "true",
    "analysis.stepping_qa_threshold": "85.0",
    "analysis.stepping_qa_min_accepted_pct": "90.0",
    "analysis.stepping_corrected_track_label": "",
    "analysis.stepping_preserved_track_label": "",
    "analysis.stepping_adjust_subtitles": "false",
    "analysis.stepping_adjust_subtitles_no_audio": "false",
    "analysis.stepping_boundary_mode": "start",
    "analysis.sync_stability_enabled": "true",
    "analysis.sync_stability_variance_threshold": "1.0",
    "analysis.sync_stability_min_windows": "3",
    "analysis.sync_stability_outlier_mode": "threshold",
    "analysis.sync_stability_outlier_threshold": "1.0",
    "analysis.videodiff_sample_fps": "0.0",
    "analysis.videodiff_match_threshold": "5",
    "analysis.videodiff_min_matches": "50",
    "analysis.videodiff_inlier_threshold_ms": "100.0",
    "analysis.filtering_method": "Dialogue Band-Pass Filter",
    "analysis.filter_bandpass_lowcut_hz": "300.0",
    "analysis.filter_bandpass_highcut_hz": "3400.0",
    "analysis.filter_bandpass_order": "5",
    "analysis.audio_bandlimit_hz": "0",
    "analysis.filter_lowpass_taps": "101",
    "analysis.use_soxr": "false",
    "analysis.delay_selection_mode": "Mode (Most Common)",
    "analysis.min_accepted_pct": "5.0",
    "analysis.first_stable_early_pct": "15.0",
    "analysis.early_cluster_early_pct": "15.0",
    "analysis.early_cluster_min_presence_pct": "10.0",
    "analysis.source_separation_mode": "none",
    "analysis.source_separation_model": "htdemucs.yaml",
    "analysis.source_separation_model_dir": "",
    "analysis.source_separation_timeout": "900",
    "analysis.correlation_method_source_separated": "Phase Correlation (GCC-PHAT)",
    "analysis.delay_selection_mode_source_separated": "Mode (Clustered)",
    "video_verified.backend": "sscd_mixup",
    "video_verified.cross_check_backend": "none",
    "video_verified.cross_check_tolerance_frames": "0",
    "video_verified.window_seconds": "10",
    "video_verified.slide_range_seconds": "5",
    "video_verified.num_positions": "9",
    "video_verified.batch_size": "32",
    "video_verified.hash_size": "32",
    "video_verified.frame_audit": "false",
    "video_verified.debug_report": "false",
    "video_verified.picture_map": "false",
    "video_verified.picture_map_shift_first": "true",
    "video_verified.model_dir": "",
    "ocr.cleanup_enabled": "true",
    "ocr.spell_checker": "true",
    "ocr.low_confidence_threshold": "60.0",
    "ocr.font_size_ratio": "5.8",
    "ocr.font_name": "",
    "ocr.font_name_sd": "",
    "ocr.generate_report": "true",
    "ocr.debug_output": "false",
    "ocr.pgs_save_object_crops": "false",
    "ocr.pgs_keep_bot_colors": "false",
    "ocr.pgs_keep_top_colors": "false",
    "ocr.pgs_keep_pos_colors": "false",
    "ocr.model_dir": "",
    "ocr.config_dir": "",
    "fonts.directory": "",
    "fonts.add_from_jobs": "true",
    "paths.output_folder": "",
    "paths.temp_root": "",
    "gpu.device": "0",
    "gpu.memory_share": "0.75",
}


def values(run) -> dict[str, str]:
    return {e["name"]: e["value"] for e in run.of("setting")}


def test_first_run_writes_every_setting_with_its_help(config):
    assert not config.exists()
    run = vsg(config, "settings")
    assert run.code == 0 and run.status == "ok"
    assert values(run) == DEFAULTS
    # the file is valid TOML, holds the kept values too, and explains itself
    data = tomllib.loads(config.read_text())
    assert data["gpu"]["device"] == 0 and data["log"]["level"] == "info"
    assert data["mux"] == {"apply_dialog_norm_gain": False, "trim_audio_to_video_duration": False,
                           "disable_track_statistics_tags": False, "disable_header_compression": True, "verify_passthrough_frames": False,
                           "verify_track_content": True}
    assert data["gui"] == {"window_width": 1100, "window_height": 700}
    text = config.read_text()
    assert "# choices: info detail" in text and "# range: 0 to 15" in text and '# default: "info"' in text
    assert not config.with_suffix(".toml.bak").exists()  # nothing was replaced
    assert not run.log(ADDED)  # a new file is not "settings added"


def test_a_second_run_changes_nothing(config):
    vsg(config, "settings")
    before = config.read_text()
    stamp = config.stat().st_mtime_ns
    run = vsg(config, "settings")
    assert run.code == 0
    assert config.read_text() == before and config.stat().st_mtime_ns == stamp
    assert not config.with_suffix(".toml.bak").exists()


def test_a_value_set_in_the_file_is_kept(config):
    vsg(config, "settings")
    config.write_text(config.read_text().replace("device = 0", "device = 1").replace('level = "info"', 'level = "detail"'))
    run = vsg(config, "settings")
    assert values(run)["gpu.device"] == "1" and values(run)["log.level"] == "detail"
    changed = {e["name"] for e in run.of("setting") if e["changed"]}
    assert changed == {"gpu.device", "log.level"}
    assert tomllib.loads(config.read_text())["gpu"]["device"] == 1


def test_a_setting_the_program_no_longer_has_is_removed_and_said(config):
    config.write_text('[tools]\nmkvmerge = "/opt/mkvmerge"\nold_tool = "x"\n\n[gone]\nkey = 1\n')
    original = config.read_text()
    run = vsg(config, "settings")
    assert run.code == 0
    removed = sorted(e["text"] for e in run.log(REMOVED))
    assert len(removed) == 2 and "gone.key" in removed[0] and "tools.old_tool" in removed[1]
    assert all(e["level"] == "warning" for e in run.log(REMOVED))
    assert values(run)["tools.mkvmerge"] == "/opt/mkvmerge"  # the value given is kept
    data = tomllib.loads(config.read_text())
    assert "gone" not in data and "old_tool" not in data["tools"]
    # settings missing from the old file were added at their default, and said
    added = " ".join(e["text"] for e in run.log(ADDED))
    assert "gpu.device" in added and "log.level" in added
    # the file that was replaced is still there
    assert config.with_suffix(".toml.bak").read_text() == original


def test_a_top_level_key_is_removed_and_said(config):
    config.write_text('stray = true\n\n[gpu]\ndevice = 2\n')
    run = vsg(config, "settings")
    assert [e["text"] for e in run.log(REMOVED)] == ["Settings file: stray is no setting: removed"]
    assert values(run)["gpu.device"] == "2"


def test_a_value_that_is_not_valid_is_reported_and_the_default_used(config):
    config.write_text('[gpu]\ndevice = 99\n\n[log]\nlevel = "loud"\n\n[tools]\nmkvmerge = 5\n')
    original = config.read_text()
    run = vsg(config, "settings")
    assert run.code == 0
    bad = " | ".join(e["text"] for e in run.log(BAD_VALUE))
    assert len(run.log(BAD_VALUE)) == 3 and all(e["level"] == "error" for e in run.log(BAD_VALUE))
    assert "gpu.device: 99 is outside 0 to 15" in bad
    assert "log.level: 'loud' is not one of its choices" in bad
    assert "tools.mkvmerge must be text" in bad
    assert values(run) == DEFAULTS
    assert config.with_suffix(".toml.bak").read_text() == original  # what was written is not lost


def test_a_number_with_a_fraction_is_kept_in_one_form(config):
    """A number setting takes a whole number or one with a fraction, from the
    file or from --set, and is written back with a fraction."""
    config.write_text("[analysis]\ndense_window_s = 12\ndense_hop_s = 0.5\nmin_match_pct = 1e1\n"
                      "dense_silence_threshold_db = -45.25\n")
    run = vsg(config, "settings")
    assert run.code == 0 and not run.log(BAD_VALUE)
    got = values(run)
    assert (got["analysis.dense_window_s"], got["analysis.dense_hop_s"], got["analysis.min_match_pct"],
            got["analysis.dense_silence_threshold_db"]) == ("12.0", "0.5", "10.0", "-45.25")
    kept = tomllib.loads(config.read_text())["analysis"]
    assert kept["dense_window_s"] == 12.0 and isinstance(kept["dense_window_s"], float)
    assert kept["dense_silence_threshold_db"] == -45.25 and "# range: -120.0 to 0.0" in config.read_text()
    kinds = {e["name"]: e["kind"] for e in run.of("setting")}
    assert kinds["analysis.dense_window_s"] == "number" and kinds["analysis.filter_bandpass_order"] == "int"
    for text, value in (("2", "2.0"), ("2.5", "2.5"), ("6e1", "60.0"), ("59.999999999999993", "59.99999999999999"), ("+3", None)):
        run = vsg(config, "--set", f"analysis.dense_window_s={text}", "settings")
        if value is None:
            assert run.code == 1 and len(run.log(BAD_VALUE)) == 1
        else:
            assert values(run)["analysis.dense_window_s"] == value, text


def test_a_number_that_is_not_valid_is_reported_and_the_default_used(config):
    config.write_text('[analysis]\ndense_window_s = 1.5\ndense_hop_s = "2"\nmin_match_pct = nan\n'
                      "scan_end_percentage = inf\nmin_accepted_pct = true\n[gpu]\nmemory_share = 1.01\n")
    run = vsg(config, "settings")
    assert run.code == 0
    bad = " | ".join(e["text"] for e in run.log(BAD_VALUE))
    assert len(run.log(BAD_VALUE)) == 6
    assert "analysis.dense_window_s: 1.5 is outside 2.0 to 60.0" in bad
    assert "gpu.memory_share: 1.01 is outside 0.05 to 1.0" in bad
    for name in ("dense_hop_s", "min_match_pct", "scan_end_percentage", "min_accepted_pct"):
        assert f"analysis.{name} must be a number" in bad
    assert values(run) == DEFAULTS
    for assignment in ("analysis.dense_window_s=ten", "analysis.dense_window_s=", "analysis.dense_window_s=nan",
                       "analysis.dense_window_s=inf", "analysis.dense_window_s=10,5", "analysis.dense_window_s=0x10",
                       "analysis.dense_window_s=61", "analysis.dense_window_s=1.9999999999999998"):
        run = vsg(config, "--set", assignment, "settings")
        assert run.code == 1 and len(run.log(BAD_VALUE)) == 1, assignment


def test_a_file_that_cannot_be_parsed_is_left_alone(config):
    broken = "[gpu\ndevice = 1\n"
    config.write_text(broken)
    run = vsg(config, "settings")
    assert run.code == 1
    assert len(run.log(INVALID)) == 1 and run.log(INVALID)[0]["level"] == "error"
    assert config.read_text() == broken
    assert not config.with_suffix(".toml.bak").exists()
    assert not run.of("setting")


def test_set_changes_one_run_and_not_the_file(config):
    vsg(config, "settings")
    before = config.read_text()
    run = vsg(config, "--set", "gpu.device=3", "--set", "tools.mkvmerge=/x y/mkvmerge", "settings")
    assert values(run)["gpu.device"] == "3" and values(run)["tools.mkvmerge"] == "/x y/mkvmerge"
    assert config.read_text() == before
    assert values(vsg(config, "settings"))["gpu.device"] == "0"


def test_set_refuses_what_is_not_a_setting_or_not_valid(config):
    for assignment, code in (("gpu.nothing=1", UNKNOWN), ("gpu.device=abc", BAD_VALUE), ("gpu.device", UNKNOWN),
                             ("log.level=Info", BAD_VALUE), ("gpu.device=-1", BAD_VALUE)):
        run = vsg(config, "--set", assignment, "settings")
        assert run.code == 1, assignment
        assert len(run.log(code)) == 1, (assignment, run.events)
        assert not run.of("setting")


def test_text_values_survive_quotes_and_backslashes(config):
    vsg(config, "settings")
    odd = 'C:\\tools\\"mkv merge"\ttab'
    text = config.read_text().replace('mkvmerge = ""', 'mkvmerge = ' + '"C:\\\\tools\\\\\\"mkv merge\\"\\ttab"')
    config.write_text(text + "\n# a comment of the user's\n")
    run = vsg(config, "settings")
    assert values(run)["tools.mkvmerge"] == odd
    # the program wrote the file again (the user's comment is not part of it) and the value reads back the same
    assert tomllib.loads(config.read_text())["tools"]["mkvmerge"] == odd
    assert values(vsg(config, "settings"))["tools.mkvmerge"] == odd


def test_the_app_log_is_kept_beside_the_settings_file(config):
    config.write_text("stray = 1\n")
    vsg(config, "settings")
    log_file = config.parent / "logs" / "vsg.log"
    first_run = log_file.read_text().splitlines()
    # the run's first line, then what the program did to its settings file while it started
    # (here: the removal, then each setting added), then how the command ended
    assert f"=== vsg 0.1.0 started: vsg --json --config {config} settings ===" in first_run[0]
    assert "WARNING: Settings file: stray is no setting: removed (#102)" in first_run[1]
    assert all("added at its default" in line and "(#103)" in line for line in first_run[2:-1]) and len(first_run) > 4
    assert first_run[-1].endswith(" settings: ok")
    assert all(line[:4].isdigit() and line[4] == "-" for line in first_run)  # each line starts with its date

    vsg(config, "--set", "gpu.nothing=1", "settings")
    both_runs = log_file.read_text().splitlines()
    assert both_runs[: len(first_run)] == first_run  # appended to, not replaced
    assert len(both_runs) == len(first_run) + 2 and "started" in both_runs[-2] and "ERROR: " in both_runs[-1]
    assert "ERROR: gpu.nothing is no setting (#105)" in both_runs[-1]
