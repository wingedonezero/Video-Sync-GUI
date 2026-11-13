"""`vsg mux-options` against the Python app.

tests/data/mux_options.json holds merge plans and what the Python app's own
MkvmergeOptionsBuilder made of each (written by
tests/reference/gen_mux_options.py). The native builder must give the same
tokens, the same options file byte for byte, and the same account of why each
track got its delay, for every plan."""

import json

import pytest

from helpers import ROOT, vsg

CASES = json.loads((ROOT / "tests" / "data" / "mux_options.json").read_text(encoding="utf-8"))["cases"]
MISSING_PATH, UNREADABLE, INVALID = 500, 501, 502


def run(config, tmp_path, case):
    plan = tmp_path / "plan.json"
    plan.write_text(json.dumps(case["plan"], ensure_ascii=False), encoding="utf-8")
    sets = [arg for key, value in case["settings"].items() for arg in ("--set", f"mux.{key}={str(value).lower()}")]
    return vsg(config, *sets, "mux-options", str(plan))


def test_there_are_cases_of_every_kind():
    assert len(CASES) > 300
    assert sum("expected_error" in c for c in CASES) >= 5
    reasons = {d["reason"].split("[")[0].split("(")[0] for c in CASES for d in c.get("expected", {}).get("track_delays", [])}
    # every rule that decides a delay is exercised
    assert len(reasons) >= 8, reasons


@pytest.mark.parametrize("case", CASES, ids=lambda c: c["name"])
def test_same_as_the_python_app(config, tmp_path, case):
    result = run(config, tmp_path, case)

    if "expected_error" in case:
        assert result.code == 1 and result.status == "failed" and not result.of("mux_options")
        errors = result.log(MISSING_PATH)
        assert len(errors) == 1 and errors[0]["text"] == case["expected_error"]
        return

    assert result.code == 0 and result.status == "ok", result.events
    ours, expected = result.one("mux_options"), case["expected"]
    assert ours["tokens"] == expected["tokens"]
    assert ours["options_file"] == expected["options_file"]
    assert len(ours["track_delays"]) == len(expected["track_delays"])
    for mine, theirs in zip(ours["track_delays"], expected["track_delays"]):
        assert mine == {
            "index": theirs["track_idx"],
            "source": theirs["source"],
            "type": theirs["track_type"],
            "track_id": theirs["track_id"],
            "delay_ms": theirs["final_delay_ms"],
            "reason": theirs["reason"],
            "raw_delay_available_ms": theirs["raw_delay_available_ms"],
            "stepping_adjusted": theirs["stepping_adjusted"],
            "frame_adjusted": theirs["frame_adjusted"],
            "sync_key": theirs["sync_key"],
        }


def test_settings_come_from_the_settings_file_too(config, tmp_path):
    """Without --set, the defaults apply: header compression off, the other two not asked for."""
    case = next(c for c in CASES if c["name"] == "typical job")
    plan = tmp_path / "plan.json"
    plan.write_text(json.dumps(case["plan"], ensure_ascii=False), encoding="utf-8")
    assert vsg(config, "mux-options", str(plan)).one("mux_options")["tokens"] == case["expected"]["tokens"]


def test_a_plan_file_that_is_missing_or_wrong(config, tmp_path):
    result = vsg(config, "mux-options", str(tmp_path / "none.json"))
    assert result.code == 1 and len(result.log(UNREADABLE)) == 1

    plan = tmp_path / "plan.json"
    for text, expect in (
        ("not json", "not valid JSON"),
        ("[]", "plan: must be an object"),
        ('{"itmes": []}', "plan: field 'items' is missing"),
        ('{"items": [], "extra": 1}', "plan: unknown field 'extra'"),
        ('{"items": [{"track": {"source": "Source 1", "type": "vid"}}]}', "plan.items[0].track.type: 'vid' is not"),
        ('{"items": [{"track": {"source": "Source 1", "type": "audio"}, "is_default": 1}]}',
         "plan.items[0].is_default: must be true or false"),
        ('{"items": [{"track": {"source": "Source 1", "type": "audio"}, "mux_sync_ms": 1.5}]}',
         "plan.items[0].mux_sync_ms: must be a whole number or null"),
        ('{"items": [{"track": {"source": "Source 1", "type": "audio", "tpye": "x"}}]}',
         "plan.items[0].track: unknown field 'tpye'"),
        ('{"items": [], "delays": {"source_delays_ms": {"Source 2": "12"}}}',
         "plan.delays.source_delays_ms.Source 2: must be a number"),
    ):
        plan.write_text(text)
        result = vsg(config, "mux-options", str(plan))
        errors = result.log(INVALID)
        assert result.code == 1 and len(errors) == 1 and expect in errors[0]["text"], (text, result.events)
        assert not result.of("mux_options")
