"""Canonical CFR v1.0 construction boundary for Layer 1."""

import json
import uuid
from pathlib import Path
from typing import Any

from constraint_extractor import ConstraintResult
from grammar_parser import ParseResult

from .errors import CFRBuildError

_SCHEMA_PATH = Path(__file__).resolve().parents[1] / "schemas" / "cfr.schema.json"

_INTENTS = {
    "ALTITUDE_CHANGE",
    "WAYPOINT_NAVIGATION",
    "FORMATION_CHANGE",
    "HOLD_LOITER",
    "ABORT_RTL",
}
_TARGET_KINDS = {"WAYPOINT", "SECTOR", "ZONE", "POINT", "HOME", "BASE", "RALLY", "LANDING"}
_SPEED_UNITS = {"KMH", "MPH", "MPS", "KNOTS"}
_ALTITUDE_UNITS = {"METERS", "FEET"}
_DURATION_UNITS = {"SECONDS", "MINUTES", "HOURS"}
_FILLER = {"NOW", "IMMEDIATELY"}
# Leftover words that are safe or handled below; any other leftover rejects the command
_ALLOWED_EXTRA = {
    "ALTITUDE_CHANGE": _FILLER | {"AGL", "AMSL"},
    "HOLD_LOITER": _FILLER | {"AGL", "AMSL"},
    "ABORT_RTL": _FILLER | {"HOME", "MISSION"},
}


def _command_id() -> str:
    return f"cmd-{uuid.uuid4().hex}"


def _number(value: Any, field: str) -> float:
    try:
        number = float(value)
    except (TypeError, ValueError) as exc:
        raise CFRBuildError("INVALID_NUMBER", f"Invalid number for {field}: {value}") from exc
    if number != number or number in (float("inf"), float("-inf")):
        raise CFRBuildError("INVALID_NUMBER", f"Non-finite number for {field}")
    return number


def _altitude(value: Any, unit: str, reference_frame: str) -> dict:
    unit = str(unit).upper()
    reference_frame = str(reference_frame).upper()
    if unit not in _ALTITUDE_UNITS:
        raise CFRBuildError("INVALID_UNIT", f"Invalid altitude unit: {unit}")
    if reference_frame not in {"AGL", "AMSL"}:
        raise CFRBuildError("MISSING_REQUIRED_SEMANTIC_INFO", "Altitude reference frame must be AGL or AMSL")
    return {"value": _number(value, "altitude"), "unit": unit, "reference_frame": reference_frame}


def _constraint_dict(constraint: Any, index: int) -> dict:
    data = constraint.to_dict()
    constraint_id = f"c{index + 1}"
    if data["type"] == "max_speed":
        unit = data["unit"].upper()
        if unit not in _SPEED_UNITS:
            raise CFRBuildError("INVALID_UNIT", f"Invalid speed unit: {unit}")
        return {"constraint_id": constraint_id, "kind": "MAX_SPEED", "operator": "LE", "operand": {"value": _number(data["value"], "max_speed"), "unit": unit}}
    if data["type"] == "min_speed":
        unit = data["unit"].upper()
        if unit not in _SPEED_UNITS:
            raise CFRBuildError("INVALID_UNIT", f"Invalid speed unit: {unit}")
        return {"constraint_id": constraint_id, "kind": "MIN_SPEED", "operator": "GE", "operand": {"value": _number(data["value"], "min_speed"), "unit": unit}}
    if data["type"] in {"max_altitude", "min_altitude"}:
        raise CFRBuildError("MISSING_REQUIRED_SEMANTIC_INFO", "Altitude constraints require an explicit reference frame")
    if data["type"] == "no_fly_zone":
        name = str(data["entity"]).upper()
        if not name:
            raise CFRBuildError("INVALID_TARGET", "No-fly zone name is empty")
        return {"constraint_id": constraint_id, "kind": "NO_FLY_ZONE", "operator": "EXCLUDES", "operand": {"kind": "ZONE", "name": name}}
    raise CFRBuildError("CONSTRAINT_EXTRACTION_FAILURE", f"Unsupported constraint type: {data.get('type')}")


def build_cfr(parse_result: ParseResult, constraint_result: ConstraintResult) -> dict:
    if not parse_result.success:
        raise CFRBuildError("SYNTAX_ERROR", "; ".join(parse_result.errors) or "Parsing failed")
    if not parse_result.intent or str(parse_result.intent) not in _INTENTS:
        raise CFRBuildError("UNSUPPORTED_COMMAND", f"Unsupported intent: {parse_result.intent}")
    if not constraint_result.success:
        raise CFRBuildError("CONSTRAINT_EXTRACTION_FAILURE", "; ".join(constraint_result.errors) or "Constraint extraction failed")

    intent = str(parse_result.intent)
    slots = parse_result.slots or {}
    parameters = {}
    unused = [str(w) for w in slots.get("extra", []) if str(w).upper() not in _ALLOWED_EXTRA.get(intent, _FILLER)]
    if unused:
        raise CFRBuildError("SYNTAX_ERROR", f"Unsupported words in command: {' '.join(unused)}")
    if intent == "ALTITUDE_CHANGE":
        extra = slots.get("extra", [])
        frames = [str(item).upper() for item in extra if str(item).upper() in {"AGL", "AMSL"}]
        if len(frames) != 1:
            raise CFRBuildError("MISSING_REQUIRED_SEMANTIC_INFO", "Altitude reference frame is required")
        parameters = {
            "direction": str(slots.get("direction", "")).upper(),
            "target_altitude": _altitude(slots.get("target_altitude"), slots.get("unit", ""), frames[0]),
        }
    elif intent == "WAYPOINT_NAVIGATION":
        kind = str(slots.get("waypoint_type", "WAYPOINT")).upper()
        name = str(slots.get("target", "")).upper()
        if kind not in _TARGET_KINDS or not name:
            raise CFRBuildError("INVALID_TARGET", "Navigation target is invalid")
        parameters = {"target": {"kind": kind, "name": name}}
    elif intent == "FORMATION_CHANGE":
        formation = str(slots.get("formation", "")).upper()
        if not formation:
            raise CFRBuildError("MISSING_REQUIRED_SEMANTIC_INFO", "Formation type is required")
        parameters = {"formation": {"type": formation}}
    elif intent == "HOLD_LOITER":
        parameters = {"mode": str(slots.get("mode", "LOITER")).upper(), "hold_position": True}
        if "duration" not in slots:
            raise CFRBuildError("MISSING_REQUIRED_SEMANTIC_INFO", "Hold duration is required")
        unit = str(slots.get("duration_unit", "SECONDS")).upper()
        if unit not in _DURATION_UNITS:
            raise CFRBuildError("INVALID_UNIT", f"Invalid duration unit: {unit}")
        duration = _number(slots["duration"], "duration")
        if duration <= 0:
            raise CFRBuildError("INVALID_DURATION", "Hold duration must be positive")
        parameters["duration"] = {"value": duration, "unit": unit}
        if "target_altitude" in slots:
            extra = slots.get("extra", [])
            frames = [str(item).upper() for item in extra if str(item).upper() in {"AGL", "AMSL"}]
            if len(frames) != 1:
                raise CFRBuildError("MISSING_REQUIRED_SEMANTIC_INFO", "Loiter altitude reference frame is required")
            parameters["altitude"] = _altitude(slots["target_altitude"], slots.get("unit", ""), frames[0])
    elif intent == "ABORT_RTL":
        parameters = {"action": "RTL"}

    cfr = {
        "schema_version": "1.0",
        "command_id": _command_id(),
        "intent": intent,
        "parameters": parameters,
        "constraints": [_constraint_dict(item, index) for index, item in enumerate(constraint_result.constraints)],
    }
    try:
        import jsonschema
        schema = json.loads(_SCHEMA_PATH.read_text())
        jsonschema.Draft202012Validator(schema).validate(cfr)
    except ImportError as exc:
        raise CFRBuildError("SCHEMA_VALIDATION_FAILURE", "jsonschema is required for CFR validation") from exc
    except Exception as exc:
        raise CFRBuildError("SCHEMA_VALIDATION_FAILURE", str(exc)) from exc
    return cfr


def serialize_cfr(cfr: dict) -> str:
    return json.dumps(cfr, sort_keys=True, separators=(",", ":"))
