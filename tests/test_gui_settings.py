"""The settings window (src/gui/SettingsDialog, SettingsLayout) and
`vsg set`.

The window is the Python app's options window, tab by tab: the tabs, the
groups, the headings, the rows and their labels are that window's own
(tests/data/settings_window.json, made by
tests/reference/gen_settings_window.py from the window itself). A row the
engine has a setting for is a control that changes it; a row it has none for
is greyed out. NOT_BUILT below is the list of those rows: when a setting is
added to the engine its row turns on, this test fails, and the name is taken
off the list. So the list is always what is still missing.

Every setting the engine has must be in the window exactly once, showing the
engine's value; what is saved must be what `vsg settings` then reports."""

import json
import os
import subprocess
import tomllib
from pathlib import Path

import pytest

from helpers import VSG_GUI, vsg

REFERENCE = json.loads((Path(__file__).parent / "data" / "settings_window.json").read_text(encoding="utf-8"))["tabs"]
TABS = ["Storage & Tools", "Analysis", "Stepping Correction", "Subtitles", "Chapters", "OCR", "Merge Behavior", "Logging"]

# The Python window's settings the native app does not have yet, by tab.
NOT_BUILT = {
    "Storage & Tools": ["logs_folder", "videodiff_path", "ffmpeg_dir", "ocr_custom_wordlist_path"],
    "Analysis": ["correlation_run_in_subprocess", "analysis_lang_source1", "analysis_lang_others", "sync_mode", "log_audio_drift"],
    "Stepping Correction": [
        "stepping_enabled", "drift_correction_enabled", "stepping_triage_std_dev_ms", "stepping_scene_detection_enabled", "stepping_silero_vad_enabled",
        "stepping_noise_recovery_enabled", "stepping_silence_search_window_s", "stepping_silence_threshold_db", "stepping_silence_min_duration_ms",
        "stepping_transient_detection_enabled", "stepping_transient_threshold", "stepping_snap_to_video_frames", "stepping_video_snap_max_offset_s",
        "stepping_frame_refinement_enabled", "stepping_frame_refinement_run_in_subprocess", "stepping_qa_threshold", "stepping_qa_min_accepted_pct",
        "segment_resample_engine", "segment_rb_pitch_correct", "segment_rb_transients", "segment_rb_smoother", "segment_rb_pitchq",
        "stepping_corrected_track_label", "stepping_preserved_track_label", "stepping_adjust_subtitles", "stepping_adjust_subtitles_no_audio",
        "stepping_boundary_mode"],
    "Subtitles": ["subtitle_sync_mode", "subtitle_rounding", "subtitle_clamp_to_video_end", "time_based_use_raw_values", "video_verified_ssim_input_size",
                  "video_verified_run_in_subprocess", "video_verified_frame_audit", "video_verified_visual_verify", "bitmap_frame_alignment_audit",
                  "bitmap_timing_debug_report"],
    "Chapters": ["rename_chapters", "snap_chapters", "snap_mode", "snap_threshold_ms", "snap_starts_only"],
    "OCR": ["ocr_enabled", "ocr_engine_vobsub", "ocr_engine_pgs", "ocr_language", "ocr_output_format"],
    "Merge Behavior": ["trim_audio_to_video_duration", "post_mux_normalize_timestamps", "post_mux_strip_tags", "verify_passthrough_frames"],
    "Logging": ["log_autoscroll", "log_show_options_pretty", "log_show_options_json"],
}

# The native settings the Python window has no control for, and the tab each is shown in.
NATIVE_ONLY = {
    "Storage & Tools": ["fonts.directory", "ocr.config_dir", "tools.mkvmerge", "tools.mkvextract", "tools.mkvpropedit", "tools.ffmpeg", "tools.ffprobe",
                        "tools.mediainfo", "ocr.model_dir", "video_verified.model_dir", "gpu.device", "gpu.memory_share"],
    "Analysis": ["analysis.source_separation_timeout", "analysis.min_accepted_pct", "analysis.videodiff_sample_fps", "analysis.videodiff_match_threshold",
                 "analysis.videodiff_min_matches", "analysis.videodiff_inlier_threshold_ms"],
    "OCR": ["ocr.spell_checker"],
    "Logging": ["log.level", "log.tail_lines"],
}


def window(work: Path, steps: list[dict], *args: str) -> list[dict]:
    """Runs the steps; the states asked for, in order."""
    work.mkdir(parents=True, exist_ok=True)
    states = 0
    for step in steps:
        if step["do"] == "state":
            step["file"] = str(work / f"state{states}.json")
            states += 1
    script = work / "steps.json"
    script.write_text(json.dumps(steps), encoding="utf-8")
    done = subprocess.run([str(VSG_GUI), "--config", str(work / "vsg.toml"), *args, "--test-script", str(script)], capture_output=True, text=True, timeout=300,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 0, done.stderr[-3000:]
    return [json.loads((work / f"state{i}.json").read_text(encoding="utf-8")) for i in range(states)]


OPEN = {"do": "press", "button": "settings"}
STATE = {"do": "state"}


@pytest.fixture(scope="module")
def opened(tmp_path_factory) -> dict:
    """The window as it opens on a new settings file."""
    work = tmp_path_factory.mktemp("settings_window")
    (state,) = window(work, [dict(OPEN), dict(STATE), {"do": "close-settings"}])
    state["engine"] = vsg(work / "vsg.toml", "settings").of("setting")
    return state


def test_the_reference_is_whole():
    assert [t["tab"] for t in REFERENCE] == TABS
    assert sum(len(t["rows"]) for t in REFERENCE) == 141
    assert all(r["label"].strip() and r["kind"] in ("bool", "choice", "int", "number", "text") for t in REFERENCE for r in t["rows"])
    headings = {r["heading"] for t in REFERENCE for r in t["rows"]}
    assert {"", "Detection Settings", "Quality Validation", "Boundary Refinement", "Track Naming"} <= headings
    assert "" in {r["group"] for t in REFERENCE for r in t["rows"]}  # the Chapters tab has no box


def test_the_tabs_and_rows_are_the_python_windows(opened):
    settings = opened["settings"]
    assert opened["buttons"]["settings"] is True
    assert [t["title"] for t in settings["tabs"]] == TABS and settings["current_tab"] == TABS[0]
    for tab, want in zip(settings["tabs"], REFERENCE):
        python_rows = [r for r in tab["rows"] if r["python"]]
        assert [(r["python"], r["group"], r["heading"], r["label"]) for r in python_rows] == [
            (r["setting"], r["group"], r["heading"], r["label"].strip()) for r in want["rows"]], tab["title"]
        # the Python window's rows come first, the native app's own after them
        assert [bool(r["python"]) for r in tab["rows"]] == sorted((bool(r["python"]) for r in tab["rows"]), reverse=True)


def test_what_is_not_built_is_greyed_out_and_says_what_it_will_be(opened):
    tips = {r["setting"]: r["tooltip"] for t in REFERENCE for r in t["rows"]}
    kinds = {r["setting"]: r["kind"] for t in REFERENCE for r in t["rows"]}
    for tab in opened["settings"]["tabs"]:
        missing = [r for r in tab["rows"] if not r["built"]]
        assert [r["python"] for r in missing] == NOT_BUILT[tab["title"]], tab["title"]
        for row in missing:
            assert row["enabled"] is False and row["native"] == "" and row["value"] == "" and row["kind"] == kinds[row["python"]]
            assert row["tooltip"] == ("Not built yet." + ("\n\n" + tips[row["python"]] if tips[row["python"]] else ""))
        python = sum(1 for r in tab["rows"] if r["python"])
        assert tab["summary"] == (f"None of the {python} settings of this tab is built yet." if len(missing) == python
                                  else f"{len(missing)} of the {python} settings of this tab are not built yet (greyed out).")
    assert sum(len(v) for v in NOT_BUILT.values()) == 63
    assert opened["settings"]["footer"].startswith("78 of the Python app's 141 settings are here; 63 are not built yet.")


def test_every_setting_of_the_engine_is_in_the_window_once_with_its_value(opened):
    engine = {e["name"]: e for e in opened["engine"]}
    built = [(tab["title"], r) for tab in opened["settings"]["tabs"] for r in tab["rows"] if r["built"]]
    assert sorted(r["native"] for _, r in built) == sorted(engine) and len(engine) == 99
    for title, row in built:
        setting = engine[row["native"]]
        assert row["enabled"] is True and row["value"] == setting["value"] and row["kind"] == setting["kind"], row["native"]
        assert row["tooltip"].startswith(setting["help"] + "\n\nDefault: ") and row["tooltip"].endswith(f"\nSetting: {row['native']}")
        if setting["range"]:
            assert f"\nFrom {setting['range'][0]} to {setting['range'][1]}\n" in row["tooltip"]
        # a Python row's setting has the Python name, with or without its group in front
        if row["python"]:
            group, key = row["native"].split(".", 1)
            assert row["python"] in (key, f"{group}_{key}"), row
    # the native app's own settings: each in the tab it was given, none left over in a tab of its own
    for tab in opened["settings"]["tabs"]:
        assert [r["native"] for r in tab["rows"] if not r["python"]] == NATIVE_ONLY.get(tab["title"], []), tab["title"]


def test_saving_stores_through_the_engine(tmp_path):
    steps = [dict(OPEN), {"do": "settings-tab", "title": "OCR"}, {"do": "set-value", "name": "ocr.cleanup_enabled", "value": "false"},
             {"do": "set-value", "name": "ocr.font_size_ratio", "value": "6.5"}, {"do": "set-value", "name": "log.level", "value": "detail"},
             {"do": "set-value", "name": "gpu.device", "value": "3"}, {"do": "set-value", "name": "paths.output_folder", "value": "/somewhere/out"},
             dict(STATE), {"do": "save-settings"}, dict(STATE),
             # opened again: the stored values; saving with nothing changed just closes
             dict(OPEN), dict(STATE), {"do": "save-settings"}, dict(STATE)]
    edited, saved, again, closed = window(tmp_path, steps)
    assert edited["settings"]["current_tab"] == "OCR" and edited["settings"]["problem"] == ""
    assert saved["settings"] is None and closed["settings"] is None
    changed = {"ocr.cleanup_enabled": "false", "ocr.font_size_ratio": "6.5", "log.level": "detail", "gpu.device": "3", "paths.output_folder": "/somewhere/out"}
    shown = {r["native"]: r["value"] for tab in again["settings"]["tabs"] for r in tab["rows"] if r["built"]}
    engine = {e["name"]: e["value"] for e in vsg(tmp_path / "vsg.toml", "settings").of("setting")}
    assert shown == engine and {name: engine[name] for name in changed} == changed
    assert sum(e["changed"] for e in vsg(tmp_path / "vsg.toml", "settings").of("setting")) == len(changed)
    data = tomllib.loads((tmp_path / "vsg.toml").read_text())
    assert data["ocr"]["cleanup_enabled"] is False and data["gpu"]["device"] == 3 and data["paths"]["output_folder"] == "/somewhere/out"
    # one command of the engine stored them: the window's own log has its end, twice a list and once a change
    (log_file,) = (tmp_path / "logs").glob("vsg-gui_*.log")
    ends = [line[20:] for line in log_file.read_text().split("\n") if line[20:] in ("settings: ok", "set: ok", "set: failed")]
    assert ends == ["settings: ok", "set: ok", "settings: ok"]


def test_a_value_the_engine_refuses_is_said_and_the_window_stays(tmp_path):
    steps = [dict(OPEN), {"do": "set-value", "name": "analysis.dense_window_s", "value": "abc"}, {"do": "set-value", "name": "gpu.memory_share", "value": "7"},
             {"do": "set-value", "name": "ocr.font_name", "value": "Some Font"}, {"do": "save-settings"}, dict(STATE),
             # put right and saved again: only what is still different is sent
             {"do": "set-value", "name": "analysis.dense_window_s", "value": "12.5"}, {"do": "set-value", "name": "gpu.memory_share", "value": "0.5"},
             {"do": "save-settings"}, dict(STATE)]
    refused, saved = window(tmp_path, steps)
    problem = refused["settings"]["problem"].split("\n")
    assert sorted(line.split(": ")[0] for line in problem) == ["analysis.dense_window_s", "gpu.memory_share"]  # every refusal, one a line
    assert refused["settings"]["busy"] is False
    shown = {r["native"]: r["value"] for tab in refused["settings"]["tabs"] for r in tab["rows"] if r["built"]}
    assert shown["analysis.dense_window_s"] == "abc" and shown["ocr.font_name"] == "Some Font"  # as typed, to be put right
    assert saved["settings"] is None
    engine = {e["name"]: e["value"] for e in vsg(tmp_path / "vsg.toml", "settings").of("setting")}
    assert (engine["analysis.dense_window_s"], engine["gpu.memory_share"], engine["ocr.font_name"]) == ("12.5", "0.5", "Some Font")
    (log_file,) = (tmp_path / "logs").glob("vsg-gui_*.log")
    assert [line[20:] for line in log_file.read_text().split("\n") if line[20:].startswith("set: ")] == ["set: failed", "set: ok"]


def test_cancel_changes_nothing_and_a_list_only_takes_what_is_in_it(tmp_path):
    steps = [dict(OPEN), {"do": "set-value", "name": "ocr.cleanup_enabled", "value": "false"}, {"do": "set-value", "name": "gpu.device", "value": "99"}, dict(STATE),
             {"do": "close-settings"}, dict(STATE)]
    edited, closed = window(tmp_path, steps)
    shown = {r["native"]: r["value"] for tab in edited["settings"]["tabs"] for r in tab["rows"] if r["built"]}
    assert shown["gpu.device"] == "15"  # a number box holds a value to its range, as for a user
    assert closed["settings"] is None
    assert not any(e["changed"] for e in vsg(tmp_path / "vsg.toml", "settings").of("setting"))
    # a list has no place for a word that is not one of its choices
    script = tmp_path / "bad.json"
    script.write_text(json.dumps([dict(OPEN), {"do": "set-value", "name": "log.level", "value": "loud"}]))
    done = subprocess.run([str(VSG_GUI), "--config", str(tmp_path / "vsg.toml"), "--test-script", str(script)], capture_output=True, text=True, timeout=120,
                          env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert done.returncode == 3


# ------------------------------------------------------------------ vsg set

def test_set_writes_settings_to_the_file(config):
    run = vsg(config, "set", "gpu.device", "2", "ocr.font_name", "A Font", "paths.temp_root", "/work here")
    assert run.status == "ok"
    assert [(e["name"], e["value"], e["changed"]) for e in run.of("setting")] == [("gpu.device", "2", True), ("ocr.font_name", "A Font", True),
                                                                                 ("paths.temp_root", "/work here", True)]
    values = {e["name"]: e["value"] for e in vsg(config, "settings").of("setting")}
    assert (values["gpu.device"], values["ocr.font_name"], values["paths.temp_root"]) == ("2", "A Font", "/work here")
    assert {f["name"]: f["path"] for f in vsg(config, "folders").one("folders")["folders"]}["temp"] == "/work here"
    # back to a default: the value is written like any other
    assert vsg(config, "set", "gpu.device", "0").one("setting")["changed"] is False


def test_set_refuses_what_a_setting_cannot_be_and_stores_the_rest(config):
    run = vsg(config, "set", "gpu.device", "99", "log.level", "loud", "no.such", "1", "ocr.font_size_ratio", "7")
    assert run.status == "failed" and run.code != 0
    assert len([e for e in run.of("log") if e["level"] == "error"]) == 3
    assert [e["name"] for e in run.of("setting")] == ["ocr.font_size_ratio"]  # only what was stored is reported
    values = {e["name"]: e["value"] for e in vsg(config, "settings").of("setting")}
    assert (values["gpu.device"], values["log.level"]) == ("0", "info") and float(values["ocr.font_size_ratio"]) == 7.0
    assert vsg(config, "set", "gpu.device").code == 2 and vsg(config, "set", "gpu.device", "1", "log.level").code == 2


def test_a_setting_says_its_range(config):
    settings = {e["name"]: e for e in vsg(config, "settings").of("setting")}
    assert settings["gpu.device"]["range"] == ["0", "15"] and settings["analysis.dense_window_s"]["range"] == ["2.0", "60.0"]
    assert settings["log.level"]["range"] is None and settings["tools.mkvmerge"]["range"] is None
    assert all(e["range"] is None for e in settings.values() if e["kind"] in ("bool", "choice", "text"))
