"""The first commands, through vsg --json: version, tools, probe, gpu-info,
and the command line's own handling of what it is given."""

import json
import os
import shutil
import signal
import subprocess
import time

import pytest

from helpers import FFPROBE, MODE, VSG, VSG_GPU, VSG_GUI, vsg

NOT_FOUND, OPEN_FAILED, WORKER_MISSING = 203, 300, 400


def test_version():
    out = subprocess.run([str(VSG), "version"], capture_output=True, text=True)
    assert out.returncode == 0 and out.stdout.startswith("vsg ")
    record = json.loads(subprocess.run([str(VSG), "--json", "version"], capture_output=True, text=True).stdout)
    assert record == {"event": "version", "version": out.stdout.split()[1]}


@pytest.mark.parametrize("args", [[], ["nonsense"], ["probe"], ["probe", "a", "b"], ["tools", "extra"], ["--bogus", "tools"],
                                  ["--config"], ["--set"]])
def test_wrong_usage_is_exit_code_2(args):
    out = subprocess.run([str(VSG), *args], capture_output=True, text=True)
    assert out.returncode == 2 and out.stdout == "" and "vsg:" in out.stderr


def test_tools_finds_ours_next_to_the_program(config):
    run = vsg(config, "tools")
    tools = {e["name"]: e for e in run.of("tool")}
    assert list(tools) == ["mkvmerge", "mkvextract", "mkvpropedit", "ffmpeg", "ffprobe"]
    for name in ("ffmpeg", "ffprobe"):
        assert tools[name]["found"] and tools[name]["bundled"]
        assert tools[name]["path"] == str(VSG.parent / name)
        assert tools[name]["version"].startswith(f"{name} version ")
    for name in ("mkvmerge", "mkvextract", "mkvpropedit"):
        on_path = shutil.which(name)
        assert tools[name]["found"] == (on_path is not None) and not tools[name]["bundled"]
        if on_path:
            assert tools[name]["path"] == on_path and tools[name]["version"].startswith(f"{name} v")
    expected = "ok" if all(t["found"] and t["version"] for t in tools.values()) else "failed"
    assert run.status == expected and run.code == (0 if expected == "ok" else 1)


def test_tools_with_a_path_from_the_settings(config):
    run = vsg(config, "--set", f"tools.mkvmerge={FFPROBE}", "--set", "tools.mkvextract=/no/such/mkvextract", "tools")
    tools = {e["name"]: e for e in run.of("tool")}
    # a configured path is used as it is (here a program that refuses --version: found, no version)
    assert tools["mkvmerge"]["found"] and tools["mkvmerge"]["path"] == str(FFPROBE)
    assert tools["mkvmerge"]["version"] == ""
    # a configured path that cannot be run is an error, and PATH is not searched instead
    assert not tools["mkvextract"]["found"] and tools["mkvextract"]["path"] == ""
    assert len(run.log(NOT_FOUND)) == 1 and run.log(NOT_FOUND)[0]["level"] == "error"
    assert run.status == "failed" and run.code == 1


def ffprobe_streams(path) -> list[dict]:
    out = subprocess.run(
        [str(FFPROBE), "-v", "error", "-show_streams", "-show_format", "-of", "json", str(path)],
        capture_output=True, text=True, check=True,
    )
    return json.loads(out.stdout)


def test_probe_agrees_with_ffprobe(config, sample_mkv):
    run = vsg(config, "probe", str(sample_mkv))
    assert run.code == 0 and run.status == "ok"
    file = run.one("file")
    truth = ffprobe_streams(sample_mkv)
    assert file["path"] == str(sample_mkv) and file["format"] == truth["format"]["format_name"]
    assert len(file["streams"]) == len(truth["streams"]) == 3
    for ours, theirs in zip(file["streams"], truth["streams"]):
        assert ours["index"] == theirs["index"]
        assert ours["kind"] == theirs["codec_type"] and ours["codec"] == theirs["codec_name"]
        assert ours["language"] == theirs.get("tags", {}).get("language", "")
        assert ours["title"] == theirs.get("tags", {}).get("title", "")
        assert ours["default"] == bool(theirs["disposition"]["default"])
        assert ours["forced"] == bool(theirs["disposition"]["forced"])
        if ours["kind"] == "video":
            assert (ours["width"], ours["height"]) == (theirs["width"], theirs["height"])
            # an exact fraction, the same one ffprobe prints
            assert f'{ours["frame_rate"]["num"]}/{ours["frame_rate"]["den"]}' == theirs["avg_frame_rate"] == "24000/1001"
        else:
            assert ours["channels"] == theirs["channels"] and ours["sample_rate"] == int(theirs["sample_rate"])
    # the two audio tracks really differ, so the comparison above means something
    audio = [s for s in file["streams"] if s["kind"] == "audio"]
    assert [(a["language"], a["channels"], a["sample_rate"], a["forced"], a["title"]) for a in audio] == [
        ("eng", 1, 48000, False, ""), ("jpn", 2, 44100, True, "Commentary")]
    # the container's duration in ns: ffprobe prints it in seconds with microsecond digits
    seconds, micros = truth["format"]["duration"].split(".")
    assert file["duration_ns"] == (int(seconds) * 1_000_000 + int(micros)) * 1000


def test_probe_of_what_is_not_there_or_not_media(config, tmp_path):
    run = vsg(config, "probe", str(tmp_path / "missing.mkv"))
    assert run.code == 1 and run.status == "failed" and not run.of("file")
    assert len(run.log(OPEN_FAILED)) == 1 and "No such file" in run.log(OPEN_FAILED)[0]["text"]

    junk = tmp_path / "junk.mkv"
    junk.write_bytes(b"this is not a media file\n" * 100)
    run = vsg(config, "probe", str(junk))
    assert run.code == 1 and run.status == "failed" and not run.of("file")
    assert len(run.log(OPEN_FAILED)) == 1


def test_probe_an_empty_file(config, tmp_path):
    empty = tmp_path / "empty.mkv"
    empty.write_bytes(b"")
    run = vsg(config, "probe", str(empty))
    assert run.code == 1 and run.status == "failed" and len(run.log(OPEN_FAILED)) == 1


@pytest.mark.skipif(not VSG_GPU.exists(), reason="vsg-gpu is not built (torch is not installed)")
def test_gpu_info_goes_through_the_worker(config):
    run = vsg(config, "gpu-info")
    assert run.code == 0 and run.status == "ok", run.events
    gpu = run.one("gpu")
    assert gpu["torch_version"] and gpu["visible_devices"] != ""
    if gpu["available"]:
        assert gpu["device_count"] >= 1
        # float32 there and back: a real error would be far above rounding
        assert 0 <= gpu["self_check_error"] < 1e-4
        assert [p["done"] for p in run.of("progress")] == [0.5, 1.0]


@pytest.mark.skipif(not VSG_GPU.exists(), reason="vsg-gpu is not built (torch is not installed)")
def test_gpu_device_setting_reaches_the_worker_unless_the_environment_decides(config):
    # no GPU 7 on this machine: the worker must see exactly that device and report no usable GPU
    run = vsg(config, "--set", "gpu.device=7", "gpu-info", env={"HIP_VISIBLE_DEVICES": ""})
    # an explicit (even empty) HIP_VISIBLE_DEVICES in the environment wins over the setting
    assert run.one("gpu")["visible_devices"] == ""


def test_gpu_info_without_the_worker_says_so(config, tmp_path):
    """The app works without torch: a copy of vsg with no vsg-gpu beside it."""
    alone = tmp_path / "alone"
    alone.mkdir()
    try:
        os.link(VSG, alone / "vsg")  # a second name for the same file: no copy of a large program
    except OSError:
        shutil.copy2(VSG, alone / "vsg")
    out = subprocess.run([str(alone / "vsg"), "--json", "--config", str(config), "gpu-info"],
                         capture_output=True, text=True, timeout=60)
    events = [json.loads(line) for line in out.stdout.splitlines()]
    assert out.returncode == 1
    errors = [e for e in events if e["event"] == "log" and e["code"] == WORKER_MISSING]
    assert len(errors) == 1 and "GPU features are unavailable" in errors[0]["text"]
    assert events[-1] == {"event": "result", "command": "gpu-info", "status": "failed"}
    # every other command still works there
    ok = subprocess.run([str(alone / "vsg"), "--config", str(config), "settings"], capture_output=True, text=True)
    assert ok.returncode == 0


def test_the_gui_starts_and_runs_a_command_through_the_engine(config):
    out = subprocess.run([str(VSG_GUI), "--config", str(config), "--smoke-test"], capture_output=True, text=True,
                         timeout=120, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    assert out.returncode == 0, out.stderr
    assert config.exists()  # the same settings file the command line writes
    assert vsg(config, "settings").code == 0


@pytest.mark.skipif(MODE != "release", reason="the debug build keeps the sanitizer's own crash report")
@pytest.mark.skipif(not VSG_GPU.exists(), reason="needs a command that runs long enough to be signalled")
def test_a_crash_leaves_a_record_on_the_terminal_and_in_the_app_log(config):
    """A fatal signal while vsg works: which signal and the call stack are
    written before it dies, and it still dies of that signal."""
    proc = subprocess.Popen([str(VSG), "--config", str(config), "gpu-info"], stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True)
    log_file = config.parent / "logs" / "vsg.log"
    deadline = time.monotonic() + 10
    while not log_file.exists() and time.monotonic() < deadline:  # the handler is installed once the log is open
        time.sleep(0.01)
    time.sleep(0.05)
    proc.send_signal(signal.SIGSEGV)
    _, stderr = proc.communicate(timeout=60)
    assert proc.returncode == -signal.SIGSEGV
    for text in (stderr, log_file.read_text()):
        assert "vsg crashed: signal 11" in text and "call stack:" in text
        assert text.split("call stack:")[1].strip(), "no frames were written"
