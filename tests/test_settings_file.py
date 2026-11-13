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
    "log.tail_lines": "0",
    "log.error_tail": "20",
    "log.progress_step": "20",
    "tools.mkvmerge": "",
    "tools.mkvextract": "",
    "tools.mkvpropedit": "",
    "tools.ffmpeg": "",
    "tools.ffprobe": "",
    "mux.apply_dialog_norm_gain": "false",
    "mux.disable_track_statistics_tags": "false",
    "mux.disable_header_compression": "true",
    "gpu.device": "0",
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
    assert data["mux"] == {"apply_dialog_norm_gain": False, "disable_track_statistics_tags": False,
                           "disable_header_compression": True}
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
    # warnings and info lines are kept (here: the removal, then each setting added)
    assert "WARNING: Settings file: stray is no setting: removed (#102)" in first_run[0]
    assert all("added at its default" in line and "(#103)" in line for line in first_run[1:]) and len(first_run) > 1
    assert first_run[0][:4].isdigit() and first_run[0][4] == "-"  # each line starts with its date

    vsg(config, "--set", "gpu.nothing=1", "settings")
    both_runs = log_file.read_text().splitlines()
    assert both_runs[: len(first_run)] == first_run  # appended to, not replaced
    assert len(both_runs) == len(first_run) + 1
    assert "ERROR: gpu.nothing is no setting (#105)" in both_runs[-1]
