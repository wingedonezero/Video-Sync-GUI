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
# Rows of the Python window this window does not show: what they set has no use here (the maintainer, 2026-12-04):
# set under another name, always so in this app, or read by nothing in the Python app either.
LEFT_OUT = {"ffmpeg_dir", "videodiff_path", "logs_folder", "ocr_engine_vobsub", "ocr_engine_pgs", "correlation_run_in_subprocess",
            "video_verified_run_in_subprocess", "ocr_enabled", "log_audio_drift", "ocr_custom_wordlist_path", "ocr_language", "ocr_output_format",
            "stepping_triage_std_dev_ms", "stepping_frame_refinement_run_in_subprocess", "segment_resample_engine", "segment_rb_pitch_correct",
            "segment_rb_transients", "segment_rb_smoother", "segment_rb_pitchq"}

NOT_BUILT = {
    "Storage & Tools": [],
    "Analysis": [],
    "Stepping Correction": [],
    "Subtitles": ["video_verified_ssim_input_size", "video_verified_visual_verify"],
    "Chapters": [],
    "OCR": [],
    "Merge Behavior": ["post_mux_normalize_timestamps", "post_mux_strip_tags"],
    "Logging": [],
}

# The native settings the Python window has no control for, and the tab each is shown in.
NATIVE_ONLY = {
    "Storage & Tools": ["fonts.directory", "fonts.add_from_jobs", "ocr.config_dir", "tools.mkvmerge", "tools.mkvextract", "tools.mkvpropedit", "tools.ffmpeg", "tools.ffprobe",
                        "tools.mediainfo", "ocr.model_dir", "video_verified.model_dir", "gpu.device", "gpu.memory_share"],
    "Analysis": ["analysis.source_separation_timeout", "analysis.min_accepted_pct", "analysis.videodiff_sample_fps", "analysis.videodiff_match_threshold",
                 "analysis.videodiff_min_matches", "analysis.videodiff_inlier_threshold_ms"],
    "Subtitles": ["video_verified.picture_map", "video_verified.picture_map_shift_first"],
    "Stepping Correction": ["analysis.stepping_seam_placement"],
    "Merge Behavior": ["mux.verify_track_content"],
    "OCR": ["ocr.spell_checker", "ocr.font_name_sd"],
    "Logging": ["log.level", "log.tail_lines", "log.archive_logs"],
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
    assert [(t["tab"], b["text"]) for t in REFERENCE for b in t["buttons"]] == [
        ("Storage & Tools", "Remove Invalid Config Entries"), ("Analysis", "Manage Models..."), ("OCR", "Edit Dictionaries..."), ("OCR", "Scan"),
        ("Merge Behavior", "Manage Saved Track Names…")]
    boxes = [r for t in REFERENCE for r in t["rows"] if r["kind"] in ("int", "number")]
    assert len(boxes) == 46 and all(r["step"] > 0 for r in boxes) and {r["suffix"] for r in boxes} >= {"", " s", " ms", " %", " Hz", " dB"}


def test_the_tabs_and_rows_are_the_python_windows(opened):
    settings = opened["settings"]
    assert opened["buttons"]["settings"] is True
    assert [t["title"] for t in settings["tabs"]] == TABS and settings["current_tab"] == TABS[0]
    for tab, want in zip(settings["tabs"], REFERENCE):
        python_rows = [r for r in tab["rows"] if r["python"]]
        assert [(r["python"], r["group"], r["heading"], r["label"]) for r in python_rows] == [
            (r["setting"], r["group"], r["heading"], r["label"].strip()) for r in want["rows"] if r["setting"] not in LEFT_OUT], tab["title"]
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
                                  else f"All {python} settings of this tab are here." if not missing
                                  else f"{len(missing)} of the {python} settings of this tab are not built yet (greyed out).")
    assert sum(len(v) for v in NOT_BUILT.values()) == 4 and len(LEFT_OUT) == 19
    assert LEFT_OUT <= {r["setting"] for t in REFERENCE for r in t["rows"]}
    assert opened["settings"]["footer"].startswith(
        "118 of the Python app's 141 settings are here; 4 are not built yet; 19 have no use in this app and are left out.")


def test_the_buttons_that_open_other_windows_are_there_and_not_built(opened):
    for tab, want in zip(opened["settings"]["tabs"], REFERENCE):
        assert [(b["text"], b["group"]) for b in tab["buttons"]] == [(b["text"], b["group"]) for b in want["buttons"]], tab["title"]
        for button, python in zip(tab["buttons"], want["buttons"]):
            # built: tests/test_gui_track_settings.py, tests/test_gui_dictionaries.py
            if button["text"] in ("Manage Saved Track Names…", "Edit Dictionaries..."):
                assert button["enabled"] is True and button["tooltip"] == python["tooltip"]
                continue
            # built, and another window than the Python app's (every model the app uses): tests/test_gui_models.py
            if button["text"] == "Manage Models...":
                assert button["enabled"] is True and button["tooltip"].startswith("Open the models window")
                continue
            # built as more than the Python window's "Scan": the fonts window (tests/test_gui_fonts.py)
            if button["text"] == "Scan":
                assert button["enabled"] is True and button["tooltip"].startswith("Open the fonts window")
                continue
            assert button["enabled"] is False
            assert button["tooltip"] == "Not built yet." + ("\n\n" + python["tooltip"] if python["tooltip"] else "")


def test_a_number_is_a_box_with_arrows_as_in_the_python_window(opened):
    """A whole number or a number is set in a box with arrows: one press goes as far as in
    the Python window, with its unit after the number, and inside the engine's range."""
    python = {r["setting"]: r for t in REFERENCE for r in t["rows"]}
    engine = {e["name"]: e for e in opened["engine"]}
    # (a whole number the Python window offers as a list is a list here too: the hash's size)
    rows = [r for tab in opened["settings"]["tabs"] for r in tab["rows"] if r["built"] and r["kind"] in ("int", "number") and r["control"] == "number"]
    assert len(rows) == sum(e["kind"] in ("int", "number") for e in engine.values()) - 1 and len(rows) > 40
    seen_steps = set()
    for row in rows:
        box, setting = row["box"], engine[row["native"]]
        assert box is not None, row["native"]
        if row["python"] and python[row["python"]]["kind"] in ("int", "number"):  # (a whole number here may be a list there)
            want = python[row["python"]]
            assert (box["step"], box["suffix"]) == (want["step"], want["suffix"]), row["native"]
            assert box["decimals"] >= want["decimals"]
            seen_steps.add(box["step"])
        if row["kind"] == "number":
            # as many decimals as the value is written with: showing a value must not round it
            assert box["decimals"] >= 1 and float(box["shown"].removesuffix(box["suffix"])) == float(setting["value"]), row["native"]
            assert row["value"] == setting["value"]  # untouched, it is the engine's own text
        else:
            assert box["shown"] == setting["value"] + box["suffix"] and box["decimals"] == 0
    assert len(seen_steps) >= 4  # not one step for all: 1, 2, 0.1, 0.001, ...
    # everything else is no number box
    assert all(r["box"] is None for tab in opened["settings"]["tabs"] for r in tab["rows"] if not (r["built"] and r["kind"] in ("int", "number")))


def test_a_number_box_holds_what_is_typed_to_its_range_and_decimals(tmp_path):
    steps = [dict(OPEN), {"do": "set-value", "name": "gpu.memory_share", "value": "7"}, {"do": "set-value", "name": "analysis.dense_window_s", "value": "12.34"},
             {"do": "set-value", "name": "analysis.sync_stability_variance_threshold", "value": "0.0125"},
             {"do": "set-value", "name": "analysis.filter_lowpass_taps", "value": "9"}, dict(STATE), {"do": "save-settings"}, dict(STATE)]
    edited, saved = window(tmp_path, steps)
    shown = {r["native"]: r for tab in edited["settings"]["tabs"] for r in tab["rows"] if r["built"]}
    assert shown["gpu.memory_share"]["value"] == "1.0"                          # the most it may be
    assert shown["analysis.dense_window_s"]["value"] == "12.3"                  # one decimal, as the Python box
    assert shown["analysis.sync_stability_variance_threshold"]["value"] == "0.013"  # three
    assert shown["analysis.filter_lowpass_taps"]["value"] == "11"               # the least it may be
    assert saved["settings"] is None
    engine = {e["name"]: e["value"] for e in vsg(tmp_path / "vsg.toml", "settings").of("setting")}
    assert (engine["gpu.memory_share"], engine["analysis.dense_window_s"], engine["analysis.sync_stability_variance_threshold"],
            engine["analysis.filter_lowpass_taps"]) == ("1.0", "12.3", "0.013", "11")


def test_every_setting_of_the_engine_is_in_the_window_once_with_its_value(opened):
    engine = {e["name"]: e for e in opened["engine"]}
    built = [(tab["title"], r) for tab in opened["settings"]["tabs"] for r in tab["rows"] if r["built"]]
    assert sorted(r["native"] for _, r in built) == sorted(engine) and len(engine) == 146
    for title, row in built:
        setting = engine[row["native"]]
        assert row["value"] == setting["value"] and row["kind"] == setting["kind"], row["native"]
        # the engine's help is in every tip (after the Python window's words where it has some: the test below)
        assert (setting["help"] + "\n\nDefault: ") in row["tooltip"] and row["tooltip"].endswith(f"\nSetting: {row['native']}")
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


def test_what_the_engine_cannot_store_is_said_and_the_window_stays(tmp_path):
    """The controls leave little to refuse; a settings file that cannot be written is still refused."""
    config = tmp_path / "vsg.toml"
    assert vsg(config, "settings").status == "ok"  # the file is there and up to date
    steps = [dict(OPEN), {"do": "set-value", "name": "gpu.device", "value": "3"}, {"do": "set-value", "name": "tools.mediainfo", "value": "some-program"},
             {"do": "save-settings"}, dict(STATE), {"do": "close-settings"}]
    config.chmod(0o444)
    tmp_path.chmod(0o555)  # nothing can be made beside the file either (its logs folder is already there)
    try:
        (refused,) = window(tmp_path / "logs" / "run", steps, "--config", str(config))
    finally:
        tmp_path.chmod(0o755)
        config.chmod(0o644)
    problem = refused["settings"]["problem"].split("\n")
    assert len(problem) == 1 and "vsg.toml" in problem[0]  # (the file is written once for the whole save)
    assert refused["settings"]["busy"] is False
    shown = {r["native"]: r["value"] for tab in refused["settings"]["tabs"] for r in tab["rows"] if r["built"]}
    assert (shown["gpu.device"], shown["tools.mediainfo"]) == ("3", "some-program")  # as set, to be saved again
    assert not any(e["changed"] for e in vsg(config, "settings").of("setting"))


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
    for name, value in (("log.level", "loud"), ("analysis.dense_window_s", "abc")):  # nor a number box for letters
        script.write_text(json.dumps([dict(OPEN), {"do": "set-value", "name": name, "value": value}]))
        done = subprocess.run([str(VSG_GUI), "--config", str(tmp_path / "vsg.toml"), "--test-script", str(script)], capture_output=True, text=True,
                              timeout=120, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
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


def test_a_save_of_several_settings_keeps_the_file_from_before_it_as_the_backup(config):
    assert vsg(config, "settings").status == "ok"  # (the file is made)
    before = config.read_text(encoding="utf-8")
    assert vsg(config, "set", "gpu.device", "2", "ocr.font_name", "A Font").status == "ok"
    assert Path(f"{config}.bak").read_text(encoding="utf-8") == before


def test_a_setting_given_for_one_run_is_not_written_when_another_is_saved(config):
    assert vsg(config, "--set", "gpu.device=3", "set", "ocr.font_name", "A Font").status == "ok"
    values = {e["name"]: e["value"] for e in vsg(config, "settings").of("setting")}
    assert (values["gpu.device"], values["ocr.font_name"]) == ("0", "A Font")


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


# ---- rows that follow what other rows are set to ----


def test_rows_are_shown_hidden_and_greyed_by_what_other_rows_are_set_to(tmp_path):
    steps = [dict(OPEN), dict(STATE),
             {"do": "set-value", "name": "analysis.filtering_method", "value": "Low-Pass Filter"},
             {"do": "set-value", "name": "analysis.delay_selection_mode", "value": "Mode (Early Cluster)"},
             {"do": "set-value", "name": "analysis.multi_correlation_enabled", "value": "true"},
             {"do": "set-value", "name": "subtitle.sync_mode", "value": "video-verified"},
             {"do": "set-value", "name": "video_verified.backend", "value": "phash"}, dict(STATE),
             {"do": "set-value", "name": "video_verified.backend", "value": "sscd_mixup"},
             {"do": "set-value", "name": "video_verified.cross_check_backend", "value": "phash"}, dict(STATE), {"do": "close-settings"}]
    first, picked, crossed = window(tmp_path, steps)

    def rows(state):
        return {r["python"]: r for t in state["settings"]["tabs"] for r in t["rows"] if r["python"]}

    methods = ["multi_corr_scc", "multi_corr_gcc_phat", "multi_corr_onset", "multi_corr_gcc_scot", "multi_corr_gcc_whiten", "multi_corr_spectrogram"]
    pictures = ["video_verified_backend", "video_verified_cross_check_backend", "video_verified_window_seconds", "video_verified_slide_range_seconds",
                "video_verified_num_positions", "video_verified_batch_size", "video_verified_debug_report", "video_verified_frame_audit"]
    # as the app starts: the band-pass filter, the commonest delay, one method, time-based sync
    before = rows(first)
    assert {k for k, r in before.items() if r["hidden"]} == {"audio_bandlimit_hz", "first_stable_early_pct", "early_cluster_early_pct", "early_cluster_min_presence_pct", *methods}
    assert {k for k, r in before.items() if r["built"] and not r["enabled"]} == {*pictures, "video_verified_cross_check_tolerance_frames", "video_verified_hash_size"}
    assert before["time_based_use_raw_values"]["enabled"]
    after = rows(picked)
    assert {k for k, r in after.items() if r["hidden"]} == {"first_stable_early_pct"}
    assert {k for k, r in after.items() if r["built"] and not r["enabled"]} == {"time_based_use_raw_values", "video_verified_cross_check_tolerance_frames"}
    last = rows(crossed)  # the hash's size counts for the second backend too, and the tolerance once there is one
    assert {k for k, r in last.items() if r["built"] and not r["enabled"]} == {"time_based_use_raw_values"}
    # the lists that were boxes to type into
    assert before["video_verified_hash_size"]["control"] == "list" and before["source_separation_model"]["control"] == "list"
    assert before["source_separation_model"]["value"] == "htdemucs.yaml"
