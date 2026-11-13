"""Writes tests/data/mux_options.json: merge plans, and for each one what the
Python app's own MkvmergeOptionsBuilder makes of it. tests/test_mux_options.py
then requires the native builder to give the same for every plan.

Run it with a Python that can import the Python app (python/vsg_core needs
pydantic), from the repo root:

    python tests/reference/gen_mux_options.py

The output is committed, so the tests themselves need neither that Python
nor the Python app. Regenerate only when the cases change; the Python app is
frozen, so its side of the comparison cannot.
"""

from __future__ import annotations

import json
import random
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from vsg_core.models.jobs import Delays, MergePlan, PlanItem  # noqa: E402
from vsg_core.models.media import StreamProps, Track  # noqa: E402
from vsg_core.models.settings import AppSettings  # noqa: E402
from vsg_core.mux.options_builder import MkvmergeOptionsBuilder  # noqa: E402

SOURCES = ["Source 1", "Source 2", "Source 3", "External"]
CODECS = {
    "video": ["V_MPEG4/ISO/AVC", "V_MPEGH/ISO/HEVC", "V_MPEG2"],
    "audio": ["A_AC3", "A_EAC3", "a_ac3", "A_eac3", "A_DTS", "A_FLAC", "A_TRUEHD", "A_AAC", ""],
    "subtitles": ["S_TEXT/ASS", "S_TEXT/UTF8", "S_HDMV/PGS", "S_VOBSUB", "S_AC3_LOOKALIKE"],
}
LANGS = ["eng", "jpn", "und", "", "fre", "zh-Hant"]
NAMES = ["", "  ", "\t", "　", "  ", "Commentary", 'Signs "&" Songs', "日本語", "back\\slash",
         "tab\there", " padded ", "new\nline", "bell\x07", "x　y"]
# Whole numbers, fractions, and exact halves on both sides of zero: Python's
# round() sends a half to the even neighbour, and the native code must too.
DELAYS = [0, 1, -1, 120, -1001, 0.5, -0.5, 1.5, -1.5, 2.5, -2.5, 3.5, 1001.5, -1001.5, -1002.5, 119.49999,
          119.5, 119.50001, -41.708333, 83.4, 2147483.5, 1e-9, -1e-9, 0.49999999999999994]


class RecordingAudit:
    """Stands in for the audit trail: keeps what the builder reports."""

    def __init__(self) -> None:
        self.track_delays: list[dict] = []

    def record_mux_track_delay(self, **fields) -> None:
        self.track_delays.append(fields)

    def record_mux_tokens(self, tokens) -> None:
        pass


def item_to_json(item: PlanItem) -> dict:
    return {
        "track": {"source": item.track.source, "id": item.track.id, "type": item.track.type,
                  "codec_id": item.track.props.codec_id, "lang": item.track.props.lang, "name": item.track.props.name},
        "extracted_path": None if item.extracted_path is None else str(item.extracted_path),
        "is_default": item.is_default, "is_forced_display": item.is_forced_display,
        "apply_track_name": item.apply_track_name, "is_preserved": item.is_preserved,
        "delay_baked": item.delay_baked, "mux_sync_ms": item.mux_sync_ms,
        "dialnorm_removed": item.dialnorm_removed, "keep_dialnorm": item.keep_dialnorm,
        "container_delay_ms": item.container_delay_ms, "custom_lang": item.custom_lang,
        "custom_name": item.custom_name, "aspect_ratio": item.aspect_ratio, "sync_to": item.sync_to,
        "stepping_adjusted": item.stepping_adjusted, "frame_adjusted": item.frame_adjusted,
    }


def plan_to_json(plan: MergePlan) -> dict:
    return {
        "chapters_xml": None if plan.chapters_xml is None else str(plan.chapters_xml),
        "attachments": [str(a) for a in plan.attachments],
        "delays": {"source_delays_ms": plan.delays.source_delays_ms,
                   "raw_source_delays_ms": plan.delays.raw_source_delays_ms,
                   "global_shift_ms": plan.delays.global_shift_ms},
        "subtitle_delays_ms": plan.subtitle_delays_ms,
        "items": [item_to_json(i) for i in plan.items],
    }


def run_case(name: str, plan: MergePlan, mux: dict[str, bool]) -> dict:
    settings = AppSettings().model_copy(update=mux)
    audit = RecordingAudit()
    case = {"name": name, "settings": mux, "plan": plan_to_json(plan)}
    try:
        tokens = MkvmergeOptionsBuilder().build(plan, settings, audit=audit)
    except ValueError as error:
        case["expected_error"] = str(error)
        return case
    case["expected"] = {
        "tokens": tokens,
        # what the Python app writes into the file mkvmerge is run with
        "options_file": json.dumps(tokens, ensure_ascii=False),
        "track_delays": audit.track_delays,
    }
    return case


def item(source: str, track_id: int, kind: str, path: str | None, codec: str | None = None, lang: str = "und",
         name: str = "", **fields) -> PlanItem:
    track = Track(source=source, id=track_id, type=kind, props=StreamProps(codec or CODECS[kind][0], lang, name))
    return PlanItem(track=track, extracted_path=None if path is None else Path(path), **fields)


def hand_cases() -> list[dict]:
    off = {"apply_dialog_norm_gain": False, "disable_track_statistics_tags": False, "disable_header_compression": True}
    on = {"apply_dialog_norm_gain": True, "disable_track_statistics_tags": True, "disable_header_compression": False}
    cases = [run_case("empty plan", MergePlan(items=[], delays=Delays()), off)]

    typical = MergePlan(
        items=[
            item("Source 1", 0, "video", "/work/S1_0.h264", lang="jpn", aspect_ratio="16:9"),
            item("Source 1", 1, "audio", "/work/S1_1.ac3", "A_AC3", "jpn", "Stereo", is_default=True,
                 apply_track_name=True, container_delay_ms=-1001.825),
            item("Source 2", 1, "audio", "/work/S2_1.flac", "A_FLAC", "eng", delay_baked=True, custom_name="English 5.1"),
            item("Source 2", 1, "audio", "/work/S2_1.thd", "A_TRUEHD", "eng", is_preserved=True),
            item("Source 2", 3, "subtitles", "/work/S2_3.ass", "S_TEXT/ASS", "eng", "Full", is_default=True,
                 frame_adjusted=True),
            item("Source 2", 4, "subtitles", "/work/S2_4.sup", "S_HDMV/PGS", "eng", is_forced_display=True),
            item("Source 2", 4, "subtitles", "/work/S2_4.orig.sup", "S_HDMV/PGS", "eng", is_preserved=True),
            item("External", 0, "subtitles", "/subs/extra file.srt", "S_TEXT/UTF8", "eng", sync_to="Source 2"),
            item("External", 1, "subtitles", "/subs/unsynced.srt", "S_TEXT/UTF8"),
            item("Source 3", 2, "audio", "/work/S3_2.eac3", "A_EAC3", "fre", mux_sync_ms=17),
        ],
        delays=Delays(source_delays_ms={"Source 1": 0, "Source 2": 1250, "Source 3": -83},
                      raw_source_delays_ms={"Source 1": 0.0, "Source 2": 1250.4, "Source 3": -83.4},
                      global_shift_ms=0),
        chapters_xml=Path("/work/chapters.xml"),
        attachments=[Path("/work/fonts/A Font.ttf"), Path("/work/fonts/b.otf")],
        subtitle_delays_ms={"Source 2": 1251.5},
    )
    cases += [run_case("typical job", typical, off), run_case("typical job, other settings", typical, on)]

    shifted = MergePlan(
        items=[item("Source 1", 0, "video", "/w/v.h264"),
               item("Source 1", 1, "audio", "/w/a.ac3", "A_AC3", container_delay_ms=-2.5),
               item("Source 1", 2, "subtitles", "/w/s.ass", "S_TEXT/ASS"),
               item("Source 2", 1, "audio", "/w/b.ac3", "A_EAC3", keep_dialnorm=True),
               item("Source 2", 2, "audio", "/w/c.ac3", "a_ac3", dialnorm_removed=True),
               item("Source 2", 3, "audio", "/w/d.ac3", "A_AC3")],
        delays=Delays(source_delays_ms={"Source 1": 500, "Source 2": 499.5}, global_shift_ms=500),
    )
    cases += [run_case("global shift, dialnorm rules", shifted, on)]

    for value in DELAYS:
        halves = MergePlan(
            items=[item("Source 1", 1, "audio", "/w/a.ac3", "A_AC3", container_delay_ms=value),
                   item("Source 2", 1, "audio", "/w/b.ac3", "A_AC3"),
                   item("Source 2", 2, "subtitles", "/w/s.ass", "S_TEXT/ASS"),
                   item("Source 3", 2, "subtitles", "/w/t.ass", "S_TEXT/ASS")],
            delays=Delays(source_delays_ms={"Source 2": value, "Source 3": value},
                          raw_source_delays_ms={"Source 2": value}, global_shift_ms=7),
            subtitle_delays_ms={"Source 2": value},
        )
        cases.append(run_case(f"rounding of {value!r}", halves, off))

    for name in NAMES:
        named = MergePlan(items=[item("Source 2", 1, "audio", f"/w/{name.strip() or 'x'} file.ac3", "A_AC3", "eng", name,
                                      apply_track_name=True),
                                 item("Source 2", 2, "audio", "/w/y.ac3", "A_AC3", "eng", "ignored", custom_name=name)],
                          delays=Delays(), attachments=[Path(f"/w/att {name.strip() or 'x'}.ttf")])
        cases.append(run_case(f"track name {name!r}", named, off))

    missing = MergePlan(items=[item("Source 1", 0, "video", "/w/v.h264"),
                               item("Source 2", 1, "audio", None, "A_AC3", name="No File")], delays=Delays())
    cases.append(run_case("an item without its file", missing, off))
    cases.append(run_case("only preserved tracks", MergePlan(
        items=[item("Source 2", 1, "audio", "/w/a.thd", is_preserved=True),
               item("Source 2", 2, "subtitles", "/w/s.sup", "S_HDMV/PGS", is_preserved=True),
               item("Source 1", 0, "video", "/w/v.h264", is_preserved=True)], delays=Delays()), off))
    return cases


def random_cases(count: int) -> list[dict]:
    rng = random.Random(20261113)
    cases = []
    for n in range(count):
        items = []
        for i in range(rng.randint(0, 9)):
            kind = rng.choice(["video", "audio", "audio", "subtitles", "subtitles"])
            source = rng.choice(SOURCES)
            fields = {
                "is_default": rng.random() < 0.3, "is_forced_display": rng.random() < 0.2,
                "apply_track_name": rng.random() < 0.5, "is_preserved": rng.random() < 0.2,
                "delay_baked": rng.random() < 0.12,
                "mux_sync_ms": rng.choice([None, None, None, 0, 5, 31, 1000]),
                "dialnorm_removed": rng.random() < 0.2, "keep_dialnorm": rng.random() < 0.2,
                "container_delay_ms": rng.choice(DELAYS), "custom_lang": rng.choice(["", "", "ger", "ja"]),
                "custom_name": rng.choice(["", "", "", *NAMES]),
                "aspect_ratio": rng.choice([None, None, "", "16:9", "109:60"]),
                "sync_to": rng.choice([None, "Source 1", "Source 2", "Source 3", "Source 9"]),
                "stepping_adjusted": rng.random() < 0.12, "frame_adjusted": rng.random() < 0.12,
            }
            path = f"/work/job {n}/{source.replace(' ', '')}_{i}_{rng.choice(['a', 'é', 'q\"q', 'sp ace'])}.bin"
            if rng.random() < 0.01:
                path = None  # a track that was never extracted: the builder must refuse the plan
            items.append(item(source, rng.randint(0, 12), kind, path, rng.choice(CODECS[kind]), rng.choice(LANGS),
                              rng.choice(NAMES), **fields))
        def some(values=DELAYS):
            return {s: rng.choice(values) for s in SOURCES[:3] if rng.random() < 0.6}
        plan = MergePlan(
            items=items,
            delays=Delays(source_delays_ms=some(), raw_source_delays_ms=some(),
                          global_shift_ms=rng.choice([0, 0, 0, 250, 1001])),
            chapters_xml=rng.choice([None, Path(f"/work/job {n}/chapters.xml")]),
            attachments=[Path(f"/work/job {n}/att{k}.ttf") for k in range(rng.choice([0, 0, 1, 3]))],
            subtitle_delays_ms=some(),
        )
        mux = {key: rng.random() < 0.5 for key in
               ("apply_dialog_norm_gain", "disable_track_statistics_tags", "disable_header_compression")}
        cases.append(run_case(f"random {n}", plan, mux))
    return cases


def main() -> None:
    cases = hand_cases() + random_cases(300)
    out = ROOT / "tests" / "data" / "mux_options.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    # One case per line: a regenerated file then differs only in the lines that changed.
    lines = ",\n".join(json.dumps(c, ensure_ascii=False) for c in cases)
    out.write_text('{"generated_by": "tests/reference/gen_mux_options.py", "cases": [\n' + lines + "\n]}\n",
                   encoding="utf-8")
    errors = sum("expected_error" in c for c in cases)
    print(f"{len(cases)} cases ({errors} expecting an error) -> {out.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
