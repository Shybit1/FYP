import json
import os
import subprocess
import tempfile
from pathlib import Path

import jsonschema
import pytest

from cfr_builder import CFRBuildError, build_cfr_from_command, serialize_cfr

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "integration" / "fixtures" / "cfr"
SCHEMA = json.loads((ROOT / "schemas" / "cfr.schema.json").read_text())
CLI = Path(os.environ.get("CFR_VALIDATE_CLI", "/home/shreevidya-n/fyp/CFR-Validator-main/build/cfr_validate_cli"))

COMMANDS = {
    "altitude_change.json": "CLIMB TO 100 METERS AGL",
    "waypoint_navigation.json": "GO TO WAYPOINT ALPHA",
    "formation_change.json": "FORMATION WEDGE",
    "hold_loiter.json": "LOITER FOR 30 SECONDS",
    "abort_rtl.json": "RTL",
}


def without_id(value):
    result = json.loads(json.dumps(value))
    result.pop("command_id", None)
    return result


@pytest.mark.parametrize("fixture_name, command", COMMANDS.items())
def test_raw_command_builds_golden_cfr_and_layer2_vmp(fixture_name, command):
    generated = build_cfr_from_command(command)
    expected = json.loads((FIXTURES / fixture_name).read_text())
    jsonschema.Draft202012Validator(SCHEMA).validate(generated)
    assert without_id(generated) == without_id(expected)
    assert CLI.exists(), f"Build cfr_validate_cli first: {CLI}"
    with tempfile.NamedTemporaryFile(mode="w", suffix=".json") as stream:
        stream.write(serialize_cfr(generated))
        stream.flush()
        completed = subprocess.run([str(CLI), stream.name], text=True, capture_output=True)
    assert completed.returncode == 0
    assert completed.stdout.startswith(f"VALIDATED {generated['command_id']}")


def test_layer2_cli_consumes_golden_fixture():
    assert CLI.exists(), f"Build cfr_validate_cli first: {CLI}"
    fixture = FIXTURES / "altitude_change.json"
    completed = subprocess.run([str(CLI), str(fixture)], text=True, capture_output=True)
    assert completed.returncode == 0
    assert completed.stdout.startswith("VALIDATED fixture-altitude-001")


def test_missing_altitude_reference_produces_no_cfr_or_layer2_execution():
    with pytest.raises(CFRBuildError) as error:
        build_cfr_from_command("CLIMB TO 100 METERS")
    assert error.value.code == "MISSING_REQUIRED_SEMANTIC_INFO"


@pytest.mark.parametrize("command", ["HOLD", "HOLD POSITION"])
def test_bare_hold_intent_does_not_build_an_executable_cfr(command):
    with pytest.raises(CFRBuildError) as error:
        build_cfr_from_command(command)
    assert error.value.code == "MISSING_REQUIRED_SEMANTIC_INFO"
    assert error.value.message == "Hold duration is required"


@pytest.mark.parametrize("command", ["HOLD FOR 0 SECONDS", "HOLD FOR -5 SECONDS"])
def test_nonpositive_hold_duration_is_rejected(command):
    with pytest.raises(CFRBuildError):
        build_cfr_from_command(command)


@pytest.mark.parametrize(
    "command, expected",
    [
        ("HOLD POSITION FOR 30 SECONDS", {"value": 30.0, "unit": "SECONDS"}),
        ("HOLD POSITION FOR 5 MINUTES", {"value": 5.0, "unit": "MINUTES"}),
        ("HOLD POSITION FOR 1 HOUR", {"value": 1.0, "unit": "HOURS"}),
    ],
)
def test_explicit_hold_duration_is_preserved(command, expected):
    generated = build_cfr_from_command(command)
    assert generated["intent"] == "HOLD_LOITER"
    assert generated["parameters"]["duration"] == expected


def test_serialization_is_deterministic_except_command_id():
    first = build_cfr_from_command("FORMATION WEDGE")
    second = build_cfr_from_command("FORMATION WEDGE")
    assert serialize_cfr(without_id(first)) == serialize_cfr(without_id(second))


def test_invalid_cfr_schema_is_rejected_by_python():
    invalid = json.loads((FIXTURES / "altitude_change.json").read_text())
    invalid["parameters"]["target_altitude"].pop("reference_frame")
    with pytest.raises(jsonschema.ValidationError):
        jsonschema.Draft202012Validator(SCHEMA).validate(invalid)
