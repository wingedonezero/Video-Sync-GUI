"""Reference for src/media/video_properties (what a video is: its frame
rate, interlaced or soft-telecined, a DVD or not; how two videos compare):
the Python app's own detection gives the answers.

    cd tests/reference && <python with the app's packages> gen_video_properties.py

Writes tests/data/video_properties.json. The Python app runs ffprobe and
mediainfo itself; here both are replaced by stand-ins that print what the
case says, so every answer the two programs can give (and many they would
not) is met without a file. The native code is given the same printed text
by `vsg-unit video-props`.

A float is kept as its 8 bytes in hex. Where the Python app gives up on a
value, its log line ends in Python's own description of the fault; the line
is kept up to there.
"""

import json
import struct
import sys
from collections import Counter
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.subtitles.frame_utils import video_properties as vp  # noqa: E402

GAVE_UP = ("[VideoProps] WARNING: Detection failed: ", "[FPS Detection] WARNING: FPS detection failed: ", "[MediaInfo] WARNING: detection failed: ")


def bits(x) -> str:
    x = float(x)
    return "nan" if x != x else struct.pack(">d", x).hex()


class Runner:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def _log_message(self, message: str) -> None:
        for prefix in GAVE_UP:
            if message.startswith(prefix):
                message = prefix
        self.lines.append(message)


def with_programs(ffprobe: dict, mediainfo: dict | None, call):
    """Runs call() with ffprobe and mediainfo replaced by what the case says they print."""
    commands = []

    def run(cmd, **_kwargs):
        commands.append(cmd)
        answer = ffprobe if cmd[0] == "ffprobe" else mediainfo
        return mock.Mock(returncode=answer["code"], stdout=answer["stdout"])

    found = mediainfo is not None and mediainfo.get("found", True)
    with mock.patch.object(vp.subprocess, "run", run), mock.patch.object(vp.shutil, "which", lambda _name: "/usr/bin/mediainfo" if found else None):
        return call(), commands


def dump(props: dict) -> dict:
    mi = props.get("mediainfo")
    return {
        "fps": bits(props["fps"]), "fps_fraction": list(props["fps_fraction"]),
        "original_fps": None if props["original_fps"] is None else bits(props["original_fps"]),
        "original_fps_fraction": None if props["original_fps_fraction"] is None else list(props["original_fps_fraction"]),
        "is_vfr": props["is_vfr"], "is_soft_telecine": props["is_soft_telecine"], "interlaced": props["interlaced"], "field_order": props["field_order"],
        "scan_type": props["scan_type"], "content_type": props["content_type"], "is_sd": props["is_sd"], "is_dvd": props["is_dvd"],
        "duration_ms": bits(props["duration_ms"]), "frame_count": props["frame_count"], "width": props["width"], "height": props["height"],
        "detection_source": props["detection_source"], "codec_name": props.get("codec_name"), "detection_confidence": props.get("detection_confidence"),
        # (the six fields mediainfo is asked for; a line with any other key is kept by the Python app too, and used by nothing)
        "mediainfo": None if mi is None else {key: bits(mi[key]) if isinstance(mi.get(key), float) else mi.get(key)
                                              for key in ("mi_fps", "mi_fps_mode", "mi_scan_type", "mi_scan_order", "mi_original_fps", "mi_codec")},
    }


def props_of(case: dict) -> tuple[dict, list[str], list]:
    runner = Runner()
    props, commands = with_programs(case["ffprobe"], case["mediainfo"], lambda: vp.detect_video_properties("/videos/" + case["name"], runner))
    return props, runner.lines, commands


# ---- what ffprobe prints ----

def probe(stream: dict | None = None, fmt: dict | None = None, **changes) -> dict:
    """ffprobe's JSON for one video stream; changes replace or (None) remove its fields."""
    base = {"codec_name": "h264", "width": 1920, "height": 1080, "r_frame_rate": "24000/1001", "avg_frame_rate": "24000/1001", "field_order": "progressive"}
    base.update(stream or {})
    for key, value in changes.items():
        if value is None:
            base.pop(key, None)
        else:
            base[key] = value
    data = {"programs": [], "stream_groups": [], "streams": [base]}
    if fmt is not False:
        data["format"] = {"duration": "1420.461000"} if fmt is None else fmt
    return {"code": 0, "stdout": json.dumps(data, indent=4)}


DVD = {"codec_name": "mpeg2video", "width": 720, "height": 480, "r_frame_rate": "30000/1001", "avg_frame_rate": "30000/1001", "field_order": "tt"}

# the kinds of video the app meets
KINDS = {
    "bluray": probe(),
    "web_no_field_order": probe(field_order=None),
    "dvd_interlaced": probe(DVD),
    "dvd_bottom_first": probe(DVD, field_order="bb"),
    "dvd_soft_telecine": probe(DVD, avg_frame_rate="24024/1001", r_frame_rate="24000/1001", field_order="progressive"),
    "dvd_vfr_other": probe(DVD, avg_frame_rate="24000/1001"),
    "dvd_progressive": probe(DVD, field_order="progressive"),
    "dvd_pal": probe(DVD, height=576, r_frame_rate="25/1", avg_frame_rate="25/1"),
    "dvd_field_unknown": probe(DVD, field_order="unknown"),
    "encode_480p": probe(width=720, height=480, r_frame_rate="2997/100", avg_frame_rate="2997/100"),
    "h264_interlaced": probe(field_order="tb", r_frame_rate="30000/1001", avg_frame_rate="30000/1001"),
    "pal_film": probe(r_frame_rate="25/1", avg_frame_rate="25/1"),
    "mpeg1": probe(DVD, codec_name="mpeg1video", height=240, width=352),
    "hevc_60": probe(codec_name="hevc", r_frame_rate="60000/1001", avg_frame_rate="60000/1001", width=3840, height=2160),
    # rates a little apart, for the comparison's edges: 24 is 0.1 % from 24000/1001, 2997/125 a millionth;
    # 25.2 is 1.05 times 24 and 25.32 is 1.055 times
    "film_24": probe(r_frame_rate="24/1", avg_frame_rate="24/1"),
    "film_decimal": probe(r_frame_rate="2997/125", avg_frame_rate="2997/125"),
    "rate_2520": probe(r_frame_rate="2520/100", avg_frame_rate="2520/100"),
    "rate_2532": probe(r_frame_rate="2532/100", avg_frame_rate="2532/100"),
}

# every field in its other forms
ODD = {
    "rate_zero_over_zero": probe(r_frame_rate="0/0", avg_frame_rate="0/0"),
    "rate_no_slash": probe(r_frame_rate="25", avg_frame_rate="25"),
    "rate_decimal": probe(r_frame_rate="23.976", avg_frame_rate="23.976"),
    "rate_empty": probe(r_frame_rate="", avg_frame_rate=""),
    "rate_missing": probe(r_frame_rate=None, avg_frame_rate=None),
    "avg_missing": probe(r_frame_rate="30000/1001", avg_frame_rate=None),
    "avg_empty": probe(avg_frame_rate=""),
    "avg_empty_ntsc": probe(r_frame_rate="30000/1001", avg_frame_rate=""),  # (no average: the stream's own rate stands in, whatever it is)
    "avg_zero_over_zero_ntsc": probe(r_frame_rate="30000/1001", avg_frame_rate="0/0"),
    "avg_decimal_far": probe(avg_frame_rate="24.5"),
    "avg_zero_over_zero": probe(avg_frame_rate="0/0"),
    "rate_three_parts": probe(r_frame_rate="24000/1001/2"),
    "avg_three_parts": probe(avg_frame_rate="24000/1001/2"),
    "rate_letters": probe(r_frame_rate="abc/1"),
    "rate_letters_below": probe(r_frame_rate="24000/x"),
    "avg_letters": probe(avg_frame_rate="x/1"),
    "rate_spaces": probe(r_frame_rate=" 24000 / 1001 ", avg_frame_rate="24000/1001"),
    "rate_decimal_parts": probe(r_frame_rate="24000.0/1001"),
    "rate_word": probe(r_frame_rate="fast"),
    "avg_word": probe(avg_frame_rate="fast"),
    "rate_infinite": probe(r_frame_rate="inf", avg_frame_rate="inf"),
    "rate_not_a_number": probe(r_frame_rate="nan"),
    "avg_infinite": probe(avg_frame_rate="inf"),
    "rate_negative": probe(r_frame_rate="-5/1", avg_frame_rate="-5/1"),
    "rate_negative_below": probe(r_frame_rate="24000/-1001", avg_frame_rate="24000/-1001"),
    "rate_zero": probe(r_frame_rate="0/1", avg_frame_rate="25/1"),
    "rates_one_percent": probe(r_frame_rate="100/1", avg_frame_rate="99/1"),
    "rates_over_one_percent": probe(r_frame_rate="100/1", avg_frame_rate="9899/100"),
    "telecine_edge_low": probe(DVD, r_frame_rate="24000/1001", avg_frame_rate="24/1"),
    "telecine_edge_high": probe(DVD, r_frame_rate="24000/1001", avg_frame_rate="25/1"),
    "telecine_inside": probe(DVD, r_frame_rate="2397/100", avg_frame_rate="2499/100"),
    "telecine_far_rate": probe(DVD, r_frame_rate="2380/100", avg_frame_rate="2450/100"),
    "vfr_fraction_cut": probe(DVD, r_frame_rate="24000/1001", avg_frame_rate="24.3907"),  # 24390.7 thousandths: cut to 24390
    "rate_over_zero": probe(r_frame_rate="24000/0", avg_frame_rate="24000/0"),
    "mpeg1_dvd_size": probe(DVD, codec_name="mpeg1video"),
    "size_missing": probe(width=None, height=None),
    "size_704": probe(DVD, width=704),
    "size_486": probe(DVD, height=486),
    "size_578_pal": probe(DVD, height=578, width=704),
    "size_576_h264": probe(width=720, height=576),
    "size_577": probe(width=1024, height=577),
    "size_352": probe(DVD, width=352),
    "size_720p": probe(width=1280, height=720),
    "field_tb": probe(DVD, field_order="tb"),
    "field_bt": probe(DVD, field_order="bt"),
    "field_odd": probe(field_order="weird"),
    "field_empty": probe(field_order=""),
    "duration_in_stream": probe(duration="1420.5"),
    "duration_stream_na": probe(duration="N/A"),
    "duration_stream_empty": probe(duration=""),
    "duration_none": probe(fmt=False),
    "duration_format_na": probe(fmt={"duration": "N/A"}),
    "duration_format_empty": probe(fmt={}),
    "duration_word": probe(fmt={"duration": "long"}),
    "duration_stream_word": probe(duration="long"),
    "duration_exponent": probe(fmt={"duration": " 1.5e3 "}),
    "duration_zero": probe(fmt={"duration": "0"}),
    "duration_negative": probe(fmt={"duration": "-3"}),
    "frames_given": probe(nb_frames="34526"),
    "frames_na": probe(nb_frames="N/A"),
    "frames_empty": probe(nb_frames=""),
    "frames_decimal": probe(nb_frames="12.5"),
    "frames_word": probe(nb_frames="many"),
    "frames_spaces": probe(nb_frames=" 77 "),
    "frames_no_duration": probe(fmt=False, nb_frames=None),
    "codec_missing": probe(codec_name=None),
    "codec_empty": probe(codec_name=""),
    "stream_empty": {"code": 0, "stdout": json.dumps({"streams": [{}]})},
    "no_streams": {"code": 0, "stdout": json.dumps({"streams": []})},
    "no_streams_key": {"code": 0, "stdout": "{}"},
    "streams_null": {"code": 0, "stdout": json.dumps({"streams": None})},
    "not_json": {"code": 0, "stdout": "ffprobe: something went wrong"},
    "nothing_printed": {"code": 0, "stdout": ""},
    "a_list": {"code": 0, "stdout": "[]"},
    "failed": {"code": 1, "stdout": ""},
    "failed_with_json": {"code": 1, "stdout": probe()["stdout"]},
    "two_streams": {"code": 0, "stdout": json.dumps({"streams": [json.loads(probe(DVD)["stdout"])["streams"][0], json.loads(probe()["stdout"])["streams"][0]],
                                                     "format": {"duration": "10"}})},
}


def info(fps="29.970", mode="CFR", scan="Interlaced", order="TFF", original="", codec="MPEG Video", code=0, found=True) -> dict:
    lines = [f"mi_fps={fps}", f"mi_fps_mode={mode}", f"mi_scan_type={scan}", f"mi_scan_order={order}", f"mi_original_fps={original}", f"mi_codec={codec}"]
    return {"found": found, "code": code, "stdout": "\n".join(lines) + "\n\n"}


MEDIAINFO = {
    "not_installed": {"found": False, "code": 0, "stdout": ""},
    "failed": info(code=1),
    "interlaced": info(),
    "soft_telecine": info(fps="23.976", mode="VFR", scan="Progressive", order="2:3 Pulldown", original="29.970"),
    "soft_telecine_lower": info(fps="24.390", mode="vfr", scan="progressive", order="2:3 pulldown", original="23.976"),
    "vfr_no_pulldown": info(mode="VFR", scan="Interlaced", order="TFF"),
    "vfr_no_order": info(mode="VFR", scan="", order=""),
    "progressive": info(fps="23.976", scan="Progressive", order=""),
    "interlaced_upper": info(mode="cfr", scan="INTERLACED", order="BFF"),
    "mbaff": info(scan="MBAFF", order="TFF", codec="AVC"),
    "pulldown_cfr": info(mode="CFR", scan="Progressive", order="2:3 Pulldown", original="23.976"),
    "nothing": {"found": True, "code": 0, "stdout": ""},
    "blank_values": info(fps="", mode="", scan="", order="", original="", codec=""),
    "only_codec": info(fps="", mode="", scan="", order="", original="", codec="MPEG Video"),
    "original_25": info(mode="VFR", order="2:3 Pulldown", original="25.000"),
    "original_odd": info(mode="VFR", order="2:3 Pulldown", original="59.940"),
    "original_zero": info(mode="VFR", order="2:3 Pulldown", original="0"),
    "original_negative": info(original="-1"),
    "original_word": info(fps="fast", original="slow"),
    "original_infinite": info(original="inf"),
    "original_not_a_number": info(original="nan"),
    "spaced": {"found": True, "code": 0, "stdout": "\n  mi_fps = 29.970 \r\n mi_fps_mode= VFR\nno equals sign here\nmi_scan_order =2:3 Pulldown=yes\nmi_other=1\n=x\n"},
    "only_another_key": {"found": True, "code": 0, "stdout": "mi_other=1\n"},
    "only_a_bad_number": {"found": True, "code": 0, "stdout": "mi_fps=fast\nmi_original_fps=slow\n"},
}


def main() -> None:
    cases = []
    names = {}
    for kind, ffprobe in KINDS.items():
        for mi_name, mediainfo in MEDIAINFO.items():
            names[f"{kind}+{mi_name}"] = {"name": f"{kind}.mkv", "ffprobe": ffprobe, "mediainfo": mediainfo}
    for kind, ffprobe in ODD.items():
        for mi_name in ("not_installed", "soft_telecine", "interlaced"):
            names[f"{kind}+{mi_name}"] = {"name": f"{kind} file.mkv", "ffprobe": ffprobe, "mediainfo": MEDIAINFO[mi_name]}
    commands = {}
    kept = {}
    for label, case in names.items():
        props, log, ran = props_of(case)
        for cmd in ran:
            commands[cmd[0]] = cmd
        clock = vp.frame_clock_from_props(props)
        kept[label] = props
        cases.append({"op": "props", "label": label, **case, "out": {"props": dump(props), "log": log, "clock": None if clock is None else [clock.num, clock.den]}})

    # the frame rate alone
    for label, ffprobe in list(KINDS.items())[:4] + list(ODD.items()):
        runner = Runner()
        fps, ran = with_programs(ffprobe, None, lambda: vp.detect_video_fps(f"/videos/{label}.mkv", runner))
        commands["ffprobe fps"] = ran[0]
        cases.append({"op": "fps", "name": f"{label}.mkv", "ffprobe": ffprobe, "out": {"fps": bits(fps), "log": runner.lines}})

    # two videos compared: every kind against every kind, with and without mediainfo, and the odd ones that change a rate
    pairs = [f"{kind}+{mi}" for kind in KINDS for mi in ("not_installed", "soft_telecine")]
    pairs += ["dvd_interlaced+interlaced", "dvd_pal+interlaced", "h264_interlaced+interlaced", "dvd_progressive+progressive", "dvd_soft_telecine+vfr_no_pulldown"]
    pairs += [f"{odd}+not_installed" for odd in ("rate_zero_over_zero", "rate_zero", "rate_negative", "rate_infinite", "failed", "no_streams", "rate_letters",
                                                 "rate_not_a_number", "telecine_inside", "rates_over_one_percent")]
    # (every one as the source; as the target, each kind once and the odd ones)
    targets = [label for label in pairs if label.endswith("+not_installed")] + ["dvd_interlaced+interlaced", "dvd_soft_telecine+soft_telecine",
                                                                                 "dvd_pal+interlaced", "bluray+soft_telecine"]
    for source in pairs:
        for target in targets:
            runner = Runner()
            result = vp.compare_video_properties(kept[source], kept[target], runner)
            cases.append({"op": "compare", "source": source, "target": target,
                          "out": {"result": [result["strategy"], result["pair_type"], result["fps_match"], bits(result["fps_ratio"]), result["content_type_match"],
                                             result["needs_scaling"], bits(result["scale_factor"]), result["warnings"], result["detection_confidence"]],
                                  "log": runner.lines}})

    out = ROOT / "tests" / "data" / "video_properties.json"
    out.write_text(json.dumps({"made_with": "the Python app's video_properties.py, ffprobe and mediainfo replaced by stand-ins",
                               "commands": {"ffprobe": commands["ffprobe"], "mediainfo": commands["mediainfo"], "ffprobe fps": commands["ffprobe fps"]},
                               "cases": cases}, ensure_ascii=True, separators=(",", ":")) + "\n", encoding="utf-8")
    print(len(cases), dict(Counter(c["op"] for c in cases)), out.stat().st_size, "bytes")
    print(Counter(c["out"]["props"]["content_type"] + "/" + str(c["out"]["props"]["detection_confidence"]) for c in cases if c["op"] == "props"))
    print(Counter(c["out"]["result"][0] for c in cases if c["op"] == "compare"))
    print(Counter(line.split(":")[0][:60] for c in cases if c["op"] == "props" for line in c["out"]["log"] if "WARNING" in line or "NOTE" in line))


if __name__ == "__main__":
    main()
