"""The tool runner, the mkvmerge -J reader and extraction against the Python app.

tests/data/tool_run.json, mkv_info.json and extract.json hold what the Python
app's CommandRunner.run, get_stream_info_with_delays, extract_tracks and
extract_attachments did in each case (written by tests/reference/gen_tools.py).
The native app is run on the same cases, against the same stand-in tools
(tests/fake_tools.py), and has to log the same lines, write the same files
and return the same thing.

Folders differ between the reference run and a test run, so both are compared
with <WORK> and <TOOLS> in place of them."""

import json
import re

import pytest

import fake_tools
from helpers import ROOT, vsg

DATA = ROOT / "tests" / "data"


def cases(name):
    return json.loads((DATA / name).read_text(encoding="utf-8"))["cases"]


TOOL_RUN, MKV_INFO, EXTRACT = cases("tool_run.json"), cases("mkv_info.json"), cases("extract.json")
SAFE = re.compile(r"^[\w@%+=:,./-]+$")


@pytest.fixture
def work(tmp_path):
    """This test's folder. Its path goes into logged commands, where a path
    that needs shell quoting would be quoted and no longer compare equal to
    the reference (made in a folder that needs none)."""
    if not SAFE.match(str(tmp_path)):
        pytest.skip(f"the test folder's path needs shell quoting: {tmp_path}")
    return tmp_path


def fill(value, work, tools):
    if isinstance(value, str):
        return value.replace("<TOOLS>", str(tools)).replace("<WORK>", str(work))
    if isinstance(value, list):
        return [fill(v, work, tools) for v in value]
    return value


def blank(value, work, tools):
    if isinstance(value, str):
        return value.replace(str(tools), "<TOOLS>").replace(str(work), "<WORK>")
    if isinstance(value, list):
        return [blank(v, work, tools) for v in value]
    if isinstance(value, dict):
        return {k: blank(v, work, tools) for k, v in value.items()}
    return value


def log_texts(run):
    return [e["text"] for e in run.of("log")]


def log_settings(settings):
    return [arg for key, value in settings.items()
            for arg in ("--set", f"log.{key.removeprefix('log_')}={str(value).lower()}")]


# ---------------------------------------------------------------------------
@pytest.mark.parametrize("case", TOOL_RUN, ids=lambda c: c["name"])
def test_tool_run_logs_what_the_python_app_logs(config, work, case):
    # the reference made its files in its own folder; make the same ones here
    reference_outputs(work)
    argv = fill(case["argv"], work, work)
    run = vsg(config, *log_settings(case["settings"]), "tool-run", *argv)
    expected = case["expected"]
    assert blank(log_texts(run), work, work) == expected["log"]
    assert (run.code == 0) == expected["ok"] and run.status == ("ok" if expected["ok"] else "failed")
    if expected["ok"]:
        assert run.one("tool_output")["output"] == expected["output"]
    else:
        assert not run.of("tool_output")


def reference_outputs(work):
    """The files the reference's tool-run cases print, written the same way."""
    progress = b"".join(b"Progress: %d%%\n" % p for p in range(0, 101, 5))
    outputs = {
        "plain": b"line one\nline two\n",
        "empty": b"",
        "no final newline": b"first\nlast without newline",
        "progress": b"mkvmerge v1\n" + progress + b"Multiplexing took 1 second.\n",
        "progress with carriage returns": b"start\r" + progress.replace(b"\n", b"\r") + b"done\n",
        "progress crlf": progress.replace(b"\n", b"\r\n"),
        "odd progress lines": (b"Progress: abc\nProgress: \nProgress:\nProgress: 1_0%\nProgress: +5%\n"
                               b"Progress: 50%%\nProgress: 60 %\nProgress: 7\nProgress: -3%\nProgress: 100%\n"
                               b"Progress: 100%\n Progress: 10%\nprogress: 20%\nProgress: 30% extra\n"),
        "progress going down": b"Progress: 90%\nProgress: 10%\nProgress: 30%\nProgress: 29%\nProgress: 100%\n",
        "other line endings": b"a\x0bb\x0cc\x1cd\x1de\x1ef\xc2\x85g\xe2\x80\xa8h\xe2\x80\xa9i\x1fj\n",
        "bad bytes": b"ok \xff\xfe bad\n\xe2\x82 cut\ntail \xf0\x90\n\xc3",
        "many lines": b"".join(b"line %d\n" % i for i in range(60)),
        "blank tail": b"real line\n\n   \n\t\n",
        "long": b"x" * 70000 + b"\nend\n",
    }
    for name, data in outputs.items():
        (work / (re.sub(r"\W", "_", name) + ".bin")).write_bytes(data)


def test_tool_run_cases_cover_the_log_rules():
    logs = [line for c in TOOL_RUN for line in c["expected"]["log"]]
    for marker in ("$ ", "Progress: ", "[stdout/tail]\n", "[stderr/tail]\n", "[!] Command failed with exit code 3",
                   "[!] Command failed with exit code -15", "[!] Command failed with exit code -9"):
        assert any(line.startswith(marker) for line in logs), marker
    assert any("�" in (c["expected"]["output"] or "") for c in TOOL_RUN)  # bad bytes were decoded


def test_a_program_that_cannot_be_started(config):
    run = vsg(config, "tool-run", "/no/such/program", "x")
    assert run.code == 1 and run.status == "failed"
    texts = log_texts(run)
    assert texts[0] == "$ /no/such/program x"
    # the Python app's prefix; the words after it are ours
    assert texts[1].startswith("[!] Failed to execute command: ") and "No such file" in texts[1]


# ---------------------------------------------------------------------------
@pytest.mark.parametrize("case", MKV_INFO, ids=lambda c: c["name"])
def test_tracks_are_read_as_the_python_app_reads_them(config, work, case):
    tools = fake_tools.write(work / "tools")
    source = work / "out.json"
    source.write_text(case["mkvmerge_output"], encoding="utf-8")
    run = vsg(config, "--set", f"tools.mkvmerge={tools['mkvmerge']}", "tracks", "/media/film.mkv",
              env={"VSG_FAKE_MKVMERGE_JSON": str(source), "VSG_FAKE_MKVMERGE_EXIT": str(case["mkvmerge_exit"])})
    expected = case["expected"]
    if expected is None:
        assert run.code == 1 and run.status == "failed" and not run.of("tracks")
        # the Python app's log lines come first; ours may add why (it returns None without a word)
        ours = blank(log_texts(run), work, work / "tools")
        assert ours[: len(case["log"])] == case["log"]
        return
    assert run.code == 0 and run.status == "ok"
    assert blank(log_texts(run), work, work / "tools") == case["log"]
    info = run.one("tracks")
    assert [{"id": t["id"], "type": t["type"], "container_delay_ms": t["container_delay_ms"], "codec_id": t["codec_id"],
             "language": t["language"], "track_name": t["track_name"]} for t in info["tracks"]] == expected["tracks"]
    assert [{"id": a["id"], "file_name": a["file_name"], "content_type": a["content_type"]}
            for a in info["attachments"]] == expected["attachments"]


def test_container_delay_cases_cover_the_rounding():
    delays = {t["container_delay_ms"] for c in MKV_INFO if c["expected"] for t in c["expected"]["tracks"]}
    assert {0, 2, 4, 10, 12, 1002, 7200000} <= delays  # 2.5 -> 2, 3.5 -> 4, 10.5 -> 10, 11.5 -> 12, ...


# ---------------------------------------------------------------------------
@pytest.mark.parametrize("case", EXTRACT, ids=lambda c: c["name"])
def test_extraction_does_what_the_python_app_does(config, work, case):
    tools = fake_tools.write(work / "tools")
    out_dir = work / "out"
    out_dir.mkdir()
    (work / "info.json").write_text(json.dumps(case["mkvmerge_json"], ensure_ascii=False), encoding="utf-8")
    mkv = str(work / case["movie"])
    env = {"VSG_FAKE_MKVMERGE_JSON": str(work / "info.json"), "VSG_FAKE_MKVMERGE_EXIT": "0", "VSG_FAKE_EXTRACT": "",
           "VSG_FAKE_EXTRACT_EXIT": "0", "VSG_FAKE_FFMPEG": "", **case["env"]}
    args = [arg for name in ("mkvmerge", "mkvextract", "ffmpeg") for arg in ("--set", f"tools.{name}={tools[name]}")]
    args += ["--role", case["role"]]
    if case["tracks"] is not None:
        args += ["--tracks", ",".join(map(str, case["tracks"]))] if case["tracks"] else []
    command = "extract" if case["kind"] == "tracks" else "attachments"
    run = vsg(config, *args, command, mkv, str(out_dir), env=env)

    expected = dict(case["expected"])
    expected["log"] = corrected(case["name"], expected["log"])
    tools_dir = work / "tools"
    logs = blank(log_texts(run), work, tools_dir)
    if "error" in expected:
        assert run.code == 1 and run.status == "failed"
        # the report is the last log line, an error; everything before it is what the Python app logged
        assert logs[:-1] == expected["log"]
        assert logs[-1] == expected["error"]
        assert run.of("log")[-1]["level"] == "error"
    else:
        assert run.code == 0 and run.status == "ok", run.events
        assert logs == expected["log"]
        if case["kind"] == "tracks":
            assert blank(run.one("extracted")["tracks"], work, tools_dir) == expected["tracks"]
        else:
            assert blank(run.one("attachments")["files"], work, tools_dir) == expected["files"]
    assert {p.name: p.stat().st_size for p in sorted(out_dir.iterdir())} == expected["written"]


# Where the native code is right and the Python app is not: the Python log
# line in the reference, and the line the native app must log instead.
#
# A_MS/ACM audio is taken out by ffmpeg with -map 0:a:N, N counting all the
# file's audio tracks. The Python app counts only the chosen ones, so with an
# earlier audio track left out it names another track (shown on a real file
# in tests/test_tools_real.py). In the reference file the audio ids are 1 to
# 5, so id 2 is 0:a:1, id 3 is 0:a:2 and id 5 is 0:a:4.
PYTHON_IS_WRONG = {
    "ACM audio, only some tracks chosen": [
        ("-map 0:a:0 -vn -sn -c:a copy <WORK>/out/Source_2_track_old_3.wav",
         "-map 0:a:2 -vn -sn -c:a copy <WORK>/out/Source_2_track_old_3.wav"),
        ("-map 0:a:1 -vn -sn -c:a copy <WORK>/out/Source_2_track_old_5.wav",
         "-map 0:a:4 -vn -sn -c:a copy <WORK>/out/Source_2_track_old_5.wav"),
    ],
    "only ACM audio chosen": [
        ("-map 0:a:0 -vn -sn -c:a copy <WORK>/out/Source_2_track_old_2.wav",
         "-map 0:a:1 -vn -sn -c:a copy <WORK>/out/Source_2_track_old_2.wav"),
        ("-map 0:a:0 -vn -sn -acodec pcm_s24le <WORK>/out/Source_2_track_old_2.wav",
         "-map 0:a:1 -vn -sn -acodec pcm_s24le <WORK>/out/Source_2_track_old_2.wav"),
    ],
}


def corrected(name, log):
    """The reference's log lines with the known Python mistakes put right.
    Every correction listed for a case must apply, exactly once."""
    for wrong, right in PYTHON_IS_WRONG.get(name, []):
        hits = [i for i, line in enumerate(log) if wrong in line]
        assert len(hits) == 1, (name, wrong)
        log = [line.replace(wrong, right) if i == hits[0] else line for i, line in enumerate(log)]
    return log


def test_extraction_cases_cover_every_outcome():
    errors = [c["expected"]["error"] for c in EXTRACT if "error" in c["expected"]]
    for heading in ("EXTRACTION FAILED", "POST-EXTRACTION VERIFICATION FAILED", "A_MS/ACM AUDIO EXTRACTION FAILED",
                    "Could not get stream info for extraction"):
        assert any(heading in e for e in errors), heading
    logs = "\n".join(line for c in EXTRACT for line in c["expected"]["log"])
    for text in ("Falling back to PCM (pcm_s24le)", "pcm_s32le", "pcm_f64le", "pcm_s16le", "✓ Converted to",
                 "✓ Extracted successfully", "but none were identified as fonts", "font file(s)..."):
        assert text in logs, text


# ---------------------------------------------------------------------------
TRACK_LIST = cases("track_list.json")


@pytest.mark.parametrize("case", TRACK_LIST, ids=lambda c: c["name"])
def test_track_list_is_what_the_python_app_shows(config, work, case):
    tools = fake_tools.write(work / "tools")
    (work / "mkvmerge.json").write_text(case["mkvmerge_output"], encoding="utf-8")
    (work / "ffprobe.json").write_text(case["ffprobe_output"], encoding="utf-8")
    film = work / "A Film.mkv"
    if case["file_exists"]:
        film.write_bytes(b"")
    env = {"VSG_FAKE_MKVMERGE_JSON": str(work / "mkvmerge.json"), "VSG_FAKE_FFPROBE_JSON": str(work / "ffprobe.json"),
           "VSG_FAKE_MKVMERGE_EXIT": "0", "VSG_FAKE_FFPROBE_EXIT": "0", **case["env"]}
    run = vsg(config, "--set", f"tools.mkvmerge={tools['mkvmerge']}", "--set", f"tools.ffprobe={tools['ffprobe']}",
              "--role", "Source 2", "track-list", str(film), env=env)
    assert run.code == 0 and run.status == "ok", run.events
    tools_dir = work / "tools"
    assert blank(run.one("track_list")["tracks"], work, tools_dir) == case["expected"]["tracks"]
    assert blank(log_texts(run), work, tools_dir) == case["expected"]["log"]


def test_track_list_cases_cover_the_description_rules():
    descriptions = [t["description"] for c in TRACK_LIST for t in c["expected"]["tracks"]]
    assert len(descriptions) > 600
    for part in ("AVC/H.264", "HEVC/H.265", "MPEG (", "DTS-HD MA", "DTS-HD HRA", "TrueHD / Atmos", "MS-ACM", "VobSub",
                 "23.976 fps", "0.333 fps", " Mb/s", "1,536 kb/s", "12,345 kb/s", "-2 kb/s", "High@L4.1", "Main@L4",
                 "Main 10@L5.1", "Main@L3.1", "Main@L6.2", "Baseline@L9", "Main@L2.0", "HDR", "HLG", "Dolby Vision", " Hz", "-bit", "Mono", "Stereo", "5.1", "7.1", "5.1(side)",
                 "(Signed Little Endian)", "(Floating Point Big Endian)", "(Unsigned)", " 'Commentary'", "N/A"):
        assert any(part in d for d in descriptions) or any(
            part == t["codec_id"] for c in TRACK_LIST for t in c["expected"]["tracks"]), part
