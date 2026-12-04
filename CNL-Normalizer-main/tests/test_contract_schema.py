import json
from pathlib import Path

import jsonschema
import pytest

from normalizer import normalize

ROOT = Path(__file__).resolve().parents[1]


SCHEMA_CFR = json.loads((ROOT / "schemas" / "cfr.schema.json").read_text())
SCHEMA_VMP = json.loads((ROOT / "normalizer" / "vmp_schema.json").read_text())


def test_normalizer_contract_round_trip():
    command = normalize("Go up to 500 meters")
    assert command == "CLIMB TO 500 METERS"


def test_valid_cfr_schema_accepts_final_contract():
    valid = {
        "schema_version": "1.0",
        "command_id": "cmd-1",
        "intent": "ALTITUDE_CHANGE",
        "parameters": {
            "direction": "UP",
            "target_altitude": {"value": 500.0, "unit": "METERS", "reference_frame": "AGL"},
        },
        "constraints": [
            {"constraint_id": "c1", "kind": "MAX_SPEED", "operator": "LE", "operand": {"value": 18.0, "unit": "MPS"}},
            {"constraint_id": "c2", "kind": "NO_FLY_ZONE", "operator": "EXCLUDES", "operand": {"kind": "ZONE", "name": "ALPHA"}},
        ],
    }
    jsonschema.Draft202012Validator(SCHEMA_CFR).validate(valid)


def test_invalid_cfr_rejects_missing_altitude_reference_frame():
    invalid = {
        "schema_version": "1.0",
        "command_id": "cmd-2",
        "intent": "ALTITUDE_CHANGE",
        "parameters": {
            "direction": "UP",
            "target_altitude": {"value": 500.0, "unit": "METERS"},
        },
        "constraints": [],
    }
    with pytest.raises(jsonschema.ValidationError):
        jsonschema.Draft202012Validator(SCHEMA_CFR).validate(invalid)


@pytest.mark.parametrize(
    "parameters",
    [
        {"mode": "LOITER", "hold_position": True},
        {"mode": "LOITER", "hold_position": True, "duration": {"value": 0, "unit": "SECONDS"}},
        {"mode": "LOITER", "hold_position": True, "duration": {"value": -5, "unit": "SECONDS"}},
    ],
)
def test_hold_schema_requires_positive_explicit_duration(parameters):
    invalid = {
        "schema_version": "1.0",
        "command_id": "cmd-hold",
        "intent": "HOLD_LOITER",
        "parameters": parameters,
        "constraints": [],
    }
    with pytest.raises(jsonschema.ValidationError):
        jsonschema.Draft202012Validator(SCHEMA_CFR).validate(invalid)


def test_valid_vmp_schema_accepts_final_contract():
    valid_vmp = {
        "schema_version": "1.0",
        "vmp_id": "vmp-1",
        "command_id": "cmd-1",
        "intent": "ALTITUDE_CHANGE",
        "status": "VALIDATED",
        "validated_cfr": {
            "schema_version": "1.0",
            "command_id": "cmd-1",
            "intent": "ALTITUDE_CHANGE",
            "parameters": {
                "direction": "UP",
                "target_altitude": {"value": 500.0, "unit": "METERS", "reference_frame": "AGL"},
            },
            "constraints": [],
        },
        "constraint_results": [],
    }
    jsonschema.Draft202012Validator(SCHEMA_VMP).validate(valid_vmp)


def test_invalid_cfr_rejects_legacy_metadata_fields():
    invalid = {
        "schema_version": "1.0",
        "command_id": "cmd-3",
        "intent": "HOLD_LOITER",
        "parameters": {"mode": "LOITER", "hold_position": True},
        "constraints": [],
        "confidence": 0.95,
    }
    with pytest.raises(jsonschema.ValidationError):
        jsonschema.Draft202012Validator(SCHEMA_CFR).validate(invalid)
