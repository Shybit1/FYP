"""Truthful, non-executing planning-state construction for diagnostic telemetry."""

from __future__ import annotations

import math
import time
from dataclasses import dataclass
from typing import Any


class PlanningStateRejected(ValueError):
    def __init__(self, message: str, reason_code: str = "PLANNING_STATE_REJECTED") -> None:
        super().__init__(message)
        self.reason_code = reason_code


@dataclass(frozen=True)
class PlanningStateConfig:
    anchor_latitude_deg: float
    anchor_longitude_deg: float
    north_alignment_deg: float
    terrain_height_m: float
    mean_sea_level_offset_m: float
    deployment_id: str
    vehicle_id: str
    bridge_run_id: str
    provider_session_id: str
    origin_id: str
    geodetic_anchor_id: str
    north_alignment_id: str
    terrain_reference_id: str
    vertical_datum_id: str
    max_state_age_ms: int = 5000

    @classmethod
    def from_dict(cls, value: dict[str, Any]) -> "PlanningStateConfig":
        try:
            return cls(
                anchor_latitude_deg=_finite_float(value["anchor_latitude_deg"]),
                anchor_longitude_deg=_finite_float(value["anchor_longitude_deg"]),
                north_alignment_deg=_finite_float(value["north_alignment_deg"]),
                terrain_height_m=_finite_float(value["terrain_height_m"]),
                mean_sea_level_offset_m=_finite_float(value["mean_sea_level_offset_m"]),
                deployment_id=_identifier(value["deployment_id"]),
                vehicle_id=_identifier(value["vehicle_id"]),
                bridge_run_id=_identifier(value["bridge_run_id"]),
                provider_session_id=_identifier(value["provider_session_id"]),
                origin_id=_identifier(value["origin_id"]),
                geodetic_anchor_id=_identifier(value["geodetic_anchor_id"]),
                north_alignment_id=_identifier(value["north_alignment_id"]),
                terrain_reference_id=_identifier(value["terrain_reference_id"]),
                vertical_datum_id=_identifier(value["vertical_datum_id"]),
                max_state_age_ms=_positive_int(value.get("max_state_age_ms", 5000)),
            )
        except (KeyError, TypeError) as error:
            raise PlanningStateRejected(f"PLANNING_CONFIGURATION_INCOMPLETE: {error}") from error


def _finite_float(value: Any) -> float:
    number = float(value)
    if not math.isfinite(number):
        raise PlanningStateRejected("NON_FINITE_CONFIGURATION")
    return number


def _identifier(value: Any) -> str:
    if not isinstance(value, str) or not value:
        raise PlanningStateRejected("IDENTITY_CONFIGURATION_MISSING")
    return value


def _positive_int(value: Any) -> int:
    number = int(value)
    if number <= 0:
        raise PlanningStateRejected("STATE_AGE_MUST_BE_POSITIVE")
    return number


def _field(snapshot: dict[str, Any], name: str) -> dict[str, Any]:
    try:
        value = snapshot["fields"][name]
    except (KeyError, TypeError) as error:
        raise PlanningStateRejected(f"REQUIRED_FIELD_MISSING: {name}") from error
    if not isinstance(value, dict):
        raise PlanningStateRejected(f"INVALID_FIELD_RECORD: {name}")
    return value


def _field_number(record: dict[str, Any], name: str) -> float:
    if record.get("validity") != "VALID":
        raise PlanningStateRejected(f"FIELD_NOT_VALID: {name}")
    provenance = record.get("provenance")
    if not isinstance(provenance, dict):
        raise PlanningStateRejected(f"FIELD_PROVENANCE_MISSING: {name}")
    if provenance.get("kind") not in {"simulator_world", "sensor_derived", "model_generated", "configured"}:
        raise PlanningStateRejected(f"FIELD_SOURCE_INVALID: {name}")
    try:
        value = float(record["value"])
    except (KeyError, TypeError, ValueError) as error:
        raise PlanningStateRejected(f"FIELD_VALUE_MISSING: {name}") from error
    if not math.isfinite(value):
        raise PlanningStateRejected(f"FIELD_VALUE_NON_FINITE: {name}")
    return value


def build_planning_state(snapshot: dict[str, Any], config: PlanningStateConfig, now_epoch_s: float | None = None) -> dict[str, Any]:
    """Build the minimal truthful planning snapshot; never fills unavailable fields."""
    if snapshot.get("provider_status") != "AVAILABLE_TELEMETRY":
        raise PlanningStateRejected(f"TELEMETRY_UNAVAILABLE: {snapshot.get('reason_code', 'UNKNOWN')}")

    identity_fields = (
        ("deployment_id", config.deployment_id),
        ("vehicle_id", config.vehicle_id),
        ("bridge_run_id", config.bridge_run_id),
        ("provider_session_id", config.provider_session_id),
    )
    for key, expected in identity_fields:
        if snapshot.get(key) != expected:
            raise PlanningStateRejected(f"IDENTITY_MISMATCH: {key}")

    frame = snapshot.get("frame") or {}
    if frame.get("axis_convention") != "NED":
        raise PlanningStateRejected("UNSUPPORTED_ORIGIN_FRAME")
    expected_origin_id = f"{config.origin_id}:{config.bridge_run_id}"
    if frame.get("origin_id") != expected_origin_id:
        raise PlanningStateRejected("ORIGIN_RUN_MISMATCH")
    if frame.get("geodetic_anchor_id") != config.geodetic_anchor_id:
        raise PlanningStateRejected("GEODETIC_ANCHOR_MISMATCH")
    if frame.get("north_alignment_id") != config.north_alignment_id:
        raise PlanningStateRejected("NORTH_ALIGNMENT_NOT_CONFIGURED")
    if frame.get("transform_version") not in {"DEMO_PLANAR_NED_TO_WGS84_V1"}:
        raise PlanningStateRejected("UNSUPPORTED_COORDINATE_TRANSFORM")

    received_epoch_s = snapshot.get("provider_receive_epoch_s")
    if not isinstance(received_epoch_s, (int, float)) or not math.isfinite(received_epoch_s):
        raise PlanningStateRejected("RECEIVE_EPOCH_UNAVAILABLE")
    current_epoch_s = time.time() if now_epoch_s is None else now_epoch_s
    age_ms = (current_epoch_s - float(received_epoch_s)) * 1000.0
    if age_ms < 0:
        raise PlanningStateRejected("FUTURE_TIMESTAMP")
    if age_ms > config.max_state_age_ms:
        raise PlanningStateRejected("STALE_STATE")

    north = _field_number(_field(snapshot, "north_m"), "north_m")
    east = _field_number(_field(snapshot, "east_m"), "east_m")
    down = _field_number(_field(snapshot, "down_m"), "down_m")
    velocity_north = _field_number(_field(snapshot, "velocity_north_mps"), "velocity_north_mps")
    velocity_east = _field_number(_field(snapshot, "velocity_east_mps"), "velocity_east_mps")
    velocity_down = _field_number(_field(snapshot, "velocity_down_mps"), "velocity_down_mps")
    local_heading = _field_number(_field(snapshot, "heading_deg"), "heading_deg")
    world_height = _field_number(_field(snapshot, "world_height_m"), "world_height_m")

    if not -90.0 <= config.anchor_latitude_deg <= 90.0:
        raise PlanningStateRejected("INVALID_ANCHOR_LATITUDE")
    if not -180.0 <= config.anchor_longitude_deg <= 180.0:
        raise PlanningStateRejected("INVALID_ANCHOR_LONGITUDE")

    lat_deg = config.anchor_latitude_deg + north / 111320.0
    lon_scale = 111320.0 * max(math.cos(math.radians(config.anchor_latitude_deg)), 1e-6)
    lon_deg = config.anchor_longitude_deg + east / lon_scale
    alignment = config.north_alignment_deg
    true_heading = (local_heading + alignment) % 360.0

    angle = math.radians(alignment)
    north_velocity = velocity_north * math.cos(angle) - velocity_east * math.sin(angle)
    east_velocity = velocity_north * math.sin(angle) + velocity_east * math.cos(angle)

    # The existing diagnostic backend does not publish a truthful airspeed source.
    airspeed = snapshot.get("fields", {}).get("airspeed_mps")
    if airspeed is None:
        raise PlanningStateRejected("AIRSPEED_UNAVAILABLE")
    airspeed_mps = _field_number(airspeed, "airspeed_mps")

    return {
        "contract": "planning_aircraft_state.v1",
        "position": {"latitude_deg": lat_deg, "longitude_deg": lon_deg, "local_down_m": down},
        "velocity_ned_mps": {
            "north": north_velocity,
            "east": east_velocity,
            "down": velocity_down,
        },
        "heading_deg_true_north": true_heading,
        "airspeed_mps": airspeed_mps,
        "altitude_agl_m": world_height - config.terrain_height_m,
        "altitude_amsl_m": world_height - config.terrain_height_m + config.mean_sea_level_offset_m,
        "timestamp_epoch_ms": int(received_epoch_s * 1000.0),
        "identity": {
            "deployment_id": config.deployment_id,
            "vehicle_id": config.vehicle_id,
            "bridge_run_id": config.bridge_run_id,
            "provider_session_id": config.provider_session_id,
        },
        "provenance": {
            "position": "configured_geographic_anchor + simulator_world_local_ned",
            "heading": "simulator_world_local_heading + configured_north_alignment",
            "altitude": "configured_terrain_reference + configured_vertical_datum",
            "airspeed": airspeed["provenance"]["kind"],
            "geodetic_anchor_id": config.geodetic_anchor_id,
            "north_alignment_id": config.north_alignment_id,
            "terrain_reference_id": config.terrain_reference_id,
            "vertical_datum_id": config.vertical_datum_id,
        },
    }


def build_canonical_planning_state(snapshot: dict[str, Any], config: PlanningStateConfig,
                                   now_epoch_s: float | None = None) -> dict[str, Any]:
    """Adapt an accepted planning projection to the canonical AircraftState boundary.

    This adapter is deliberately fail-closed.  It does not infer pitch, roll, fuel,
    energy, or another canonical field that the provider cannot prove.
    """
    planning = build_planning_state(snapshot, config, now_epoch_s)
    required = (
        "pitch_deg", "roll_deg", "fuel_remaining_percent", "energy_state",
    )
    values = {name: _field_number(_field(snapshot, name), name) for name in required}

    if not 0.0 <= values["fuel_remaining_percent"] <= 100.0:
        raise PlanningStateRejected("CANONICAL_FIELD_OUT_OF_RANGE: fuel_remaining_percent")
    if not 0.0 <= values["energy_state"] <= 1.0:
        raise PlanningStateRejected("CANONICAL_FIELD_OUT_OF_RANGE: energy_state")

    state = {
        "position": {
            "latitude": planning["position"]["latitude_deg"],
            "longitude": planning["position"]["longitude_deg"],
            "altitude": planning["altitude_amsl_m"],
        },
        "velocity": {
            "east": planning["velocity_ned_mps"]["east"],
            "north": planning["velocity_ned_mps"]["north"],
            "down": planning["velocity_ned_mps"]["down"],
        },
        "heading": planning["heading_deg_true_north"],
        "pitch": values["pitch_deg"],
        "roll": values["roll_deg"],
        "airspeed": planning["airspeed_mps"],
        "altitude_agl": planning["altitude_agl_m"],
        "altitude_amsl": planning["altitude_amsl_m"],
        "vertical_velocity": planning["velocity_ned_mps"]["down"],
        "fuel_remaining_percent": values["fuel_remaining_percent"],
        "energy_state": values["energy_state"],
        "is_valid": True,
        "position_valid": True,
        "velocity_valid": True,
        "airspeed_valid": True,
        "timestamp_ms": planning["timestamp_epoch_ms"],
    }
    return {
        "contract": "canonical_aircraft_state.v1",
        "state": state,
        "planning_state": planning,
    }


def build_sitl_canonical_planning_state(
    snapshot: dict[str, Any],
    expected_system_id: int,
    expected_component_id: int,
    now_epoch_ms: int | None = None,
    max_field_age_ms: int = 3000,
    max_snapshot_skew_ms: int = 1000,
    required_fields: set[str] | None = None,
) -> dict[str, Any]:
    """Convert one identified MAVLink snapshot without guessing missing state.

    The v2 envelope preserves field availability and provenance. Callers must
    pass operation-specific requirements for conditional measurements.
    """
    if not 1 <= expected_system_id <= 255 or not 1 <= expected_component_id <= 255:
        raise PlanningStateRejected("INVALID_EXPECTED_SITL_IDENTITY")
    if max_field_age_ms <= 0 or max_snapshot_skew_ms < 0:
        raise PlanningStateRejected("INVALID_SITL_FRESHNESS_CONFIGURATION")
    if snapshot.get("provider_status") != "AVAILABLE_TELEMETRY":
        raise PlanningStateRejected(
            f"SITL_TELEMETRY_UNAVAILABLE: {snapshot.get('reason_code', 'UNKNOWN')}"
        )
    source = snapshot.get("source")
    if not isinstance(source, dict):
        raise PlanningStateRejected("SITL_SOURCE_IDENTITY_MISSING")
    if source.get("autopilot_id") != 3:
        raise PlanningStateRejected("SITL_AUTOPILOT_NOT_ARDUPILOT")
    if source.get("system_id") != expected_system_id:
        raise PlanningStateRejected("SITL_SYSTEM_ID_MISMATCH")
    if source.get("component_id") != expected_component_id:
        raise PlanningStateRejected("SITL_COMPONENT_ID_MISMATCH")
    vehicle_type = source.get("vehicle_type")
    if type(vehicle_type) is not int or not 1 <= vehicle_type <= 255:
        raise PlanningStateRejected("SITL_VEHICLE_TYPE_MISSING_OR_INVALID")
    if source.get("source_host") != "127.0.0.1":
        raise PlanningStateRejected("SITL_SOURCE_NOT_LOOPBACK")
    source_port = source.get("source_port")
    if type(source_port) is not int or not 1 <= source_port <= 65535:
        raise PlanningStateRejected("SITL_SOURCE_PORT_MISSING_OR_INVALID")

    sample_time_ms = snapshot.get("sampled_at_epoch_ms")
    if not isinstance(sample_time_ms, int) or sample_time_ms <= 0:
        raise PlanningStateRejected("SITL_SAMPLE_TIMESTAMP_MISSING")
    current_time_ms = int(time.time() * 1000) if now_epoch_ms is None else now_epoch_ms
    sample_age_ms = current_time_ms - sample_time_ms
    if sample_age_ms < 0:
        raise PlanningStateRejected("SITL_SAMPLE_TIMESTAMP_IN_FUTURE")
    if sample_age_ms > max_field_age_ms:
        raise PlanningStateRejected("SITL_SNAPSHOT_STALE")

    definitions = {
        "latitude_deg": ("deg", "WGS84"),
        "longitude_deg": ("deg", "WGS84"),
        "altitude_amsl_m": ("m", "AMSL"),
        "altitude_agl_m": ("m", "AGL"),
        "velocity_north_mps": ("m/s", "NED"),
        "velocity_east_mps": ("m/s", "NED"),
        "velocity_down_mps": ("m/s", "NED"),
        "heading_deg_true_north": ("deg", "TRUE_NORTH"),
        "pitch_deg": ("deg", "BODY_ATTITUDE"),
        "roll_deg": ("deg", "BODY_ATTITUDE"),
        "airspeed_mps": ("m/s", "AIRSPEED"),
        "fuel_remaining_percent": ("%", "FUEL"),
        "energy_state": ("ratio", "BATTERY_ENERGY"),
    }
    mandatory = {
        "latitude_deg",
        "longitude_deg",
        "altitude_amsl_m",
        "velocity_north_mps",
        "velocity_east_mps",
        "velocity_down_mps",
        "heading_deg_true_north",
    }
    required_names = mandatory if required_fields is None else mandatory | required_fields
    unknown_required = required_names - definitions.keys()
    if unknown_required:
        raise PlanningStateRejected(
            f"UNKNOWN_REQUIRED_CANONICAL_FIELD: {sorted(unknown_required)[0]}"
        )
    fields = snapshot.get("fields")
    if not isinstance(fields, dict):
        raise PlanningStateRejected("SITL_FIELDS_MISSING")

    values: dict[str, float] = {}
    field_evidence: dict[str, dict[str, Any]] = {}
    source_id = f"{source['system_id']}:{source['component_id']}"
    source_messages = {
        "latitude_deg": "GLOBAL_POSITION_INT",
        "longitude_deg": "GLOBAL_POSITION_INT",
        "altitude_amsl_m": "ALTITUDE",
        "altitude_agl_m": "ALTITUDE",
        "velocity_north_mps": "GLOBAL_POSITION_INT",
        "velocity_east_mps": "GLOBAL_POSITION_INT",
        "velocity_down_mps": "GLOBAL_POSITION_INT",
        "heading_deg_true_north": "GPS_RAW_INT",
        "pitch_deg": "ATTITUDE",
        "roll_deg": "ATTITUDE",
        "airspeed_mps": "VFR_HUD",
        "fuel_remaining_percent": "BATTERY_STATUS",
        "energy_state": "SYS_STATUS",
    }

    def field_provenance(name: str, supplied: Any = None) -> dict[str, Any]:
        if isinstance(supplied, dict):
            return supplied
        return {
            "protocol": "MAVLink",
            "message": source_messages[name],
            "field": name,
        }

    for name, (unit, reference) in definitions.items():
        record = fields.get(name)
        if not isinstance(record, dict):
            if name in required_names:
                raise PlanningStateRejected(f"REQUIRED_FIELD_MISSING: {name}")
            field_evidence[name] = {
                "status": "UNAVAILABLE",
                "value": None,
                "unit": unit,
                "reference": reference,
                "source_id": source_id,
                "observed_at_epoch_ms": None,
                "freshness_limit_ms": max_field_age_ms,
                "reason": "SOURCE_FIELD_NOT_PUBLISHED",
                "provenance": field_provenance(name),
            }
            continue
        validity = record.get("validity")
        if validity in {"UNAVAILABLE", "NOT_APPLICABLE"}:
            if validity == "NOT_APPLICABLE" and not record.get("reason"):
                raise PlanningStateRejected(f"FIELD_STATUS_REASON_MISSING: {name}")
            if validity == "NOT_APPLICABLE" and not isinstance(record.get("provenance"), dict):
                raise PlanningStateRejected(f"FIELD_PROVENANCE_MISSING: {name}")
            record_source_id = record.get("source_id", source_id)
            if record_source_id != source_id:
                raise PlanningStateRejected(f"FIELD_SOURCE_MISMATCH: {name}")
            field_evidence[name] = {
                "status": validity,
                "value": None,
                "unit": unit,
                "reference": reference,
                "source_id": source_id,
                "observed_at_epoch_ms": None,
                "freshness_limit_ms": max_field_age_ms,
                "reason": record.get("reason", "SOURCE_FIELD_UNAVAILABLE"),
                "provenance": field_provenance(name, record.get("provenance")),
            }
            if name in required_names:
                raise PlanningStateRejected(
                    f"REQUIRED_FIELD_NOT_AVAILABLE: {name}:{validity}"
                )
            continue
        if validity != "VALID":
            raise PlanningStateRejected(f"FIELD_NOT_VALID: {name}")
        if record.get("unit") != unit or record.get("reference") != reference:
            raise PlanningStateRejected(f"FIELD_REFERENCE_INVALID: {name}")
        if record.get("source_id") != source_id:
            raise PlanningStateRejected(f"FIELD_SOURCE_MISMATCH: {name}")
        received_at = record.get("received_at_epoch_ms")
        if not isinstance(received_at, int) or received_at <= 0:
            raise PlanningStateRejected(f"FIELD_TIMESTAMP_MISSING: {name}")
        age_ms = current_time_ms - received_at
        if age_ms < 0:
            raise PlanningStateRejected(f"FIELD_TIMESTAMP_IN_FUTURE: {name}")
        if age_ms > max_field_age_ms:
            if name in required_names:
                raise PlanningStateRejected(f"FIELD_STALE: {name}")
            field_evidence[name] = {
                "status": "UNAVAILABLE",
                "value": None,
                "unit": unit,
                "reference": reference,
                "source_id": source_id,
                "observed_at_epoch_ms": received_at,
                "freshness_limit_ms": max_field_age_ms,
                "reason": "STALE",
                "provenance": field_provenance(name, record.get("provenance")),
            }
            continue
        try:
            number = float(record["value"])
        except (KeyError, TypeError, ValueError) as error:
            raise PlanningStateRejected(f"FIELD_VALUE_MISSING: {name}") from error
        if not math.isfinite(number):
            raise PlanningStateRejected(f"FIELD_VALUE_NON_FINITE: {name}")
        values[name] = number
        field_evidence[name] = {
            "status": "AVAILABLE",
            "value": number,
            "unit": unit,
            "reference": reference,
            "source_id": source_id,
            "observed_at_epoch_ms": received_at,
            "freshness_limit_ms": max_field_age_ms,
            "age_ms": age_ms,
            "provenance": field_provenance(name, record.get("provenance")),
        }

    required_timestamps = [
        field_evidence[name]["observed_at_epoch_ms"] for name in required_names
    ]
    if any(timestamp is None for timestamp in required_timestamps):
        missing_name = next(
            name for name in required_names
            if field_evidence[name]["observed_at_epoch_ms"] is None
        )
        raise PlanningStateRejected(f"REQUIRED_FIELD_MISSING: {missing_name}")
    if max(required_timestamps) - min(required_timestamps) > max_snapshot_skew_ms:
        raise PlanningStateRejected("SITL_SNAPSHOT_INCONSISTENT")
    if not -90.0 <= values["latitude_deg"] <= 90.0:
        raise PlanningStateRejected("INVALID_SITL_LATITUDE")
    if not -180.0 <= values["longitude_deg"] <= 180.0:
        raise PlanningStateRejected("INVALID_SITL_LONGITUDE")
    if not 0.0 <= values["heading_deg_true_north"] < 360.0:
        raise PlanningStateRejected("INVALID_SITL_TRUE_HEADING")
    if "airspeed_mps" in values and values["airspeed_mps"] < 0.0:
        raise PlanningStateRejected("INVALID_SITL_AIRSPEED")
    if "altitude_agl_m" in values and values["altitude_agl_m"] < 0.0:
        raise PlanningStateRejected("INVALID_SITL_ALTITUDE_AGL")
    if "fuel_remaining_percent" in values and not 0.0 <= values["fuel_remaining_percent"] <= 100.0:
        raise PlanningStateRejected("INVALID_SITL_FUEL_REMAINING")
    if "energy_state" in values and not 0.0 <= values["energy_state"] <= 1.0:
        raise PlanningStateRejected("INVALID_SITL_ENERGY_STATE")

    state = {
        "position": {
            "latitude": values["latitude_deg"],
            "longitude": values["longitude_deg"],
            "altitude": values["altitude_amsl_m"],
        },
        "velocity": {
            "east": values["velocity_east_mps"],
            "north": values["velocity_north_mps"],
            "down": values["velocity_down_mps"],
        },
        "heading": values["heading_deg_true_north"],
        "altitude_amsl": values["altitude_amsl_m"],
        "vertical_velocity": values["velocity_down_mps"],
        "is_valid": True,
        "position_valid": True,
        "velocity_valid": True,
        "airspeed_valid": "airspeed_mps" in values,
        "timestamp_ms": sample_time_ms,
    }
    optional_state_fields = {
        "pitch": "pitch_deg",
        "roll": "roll_deg",
        "airspeed": "airspeed_mps",
        "altitude_agl": "altitude_agl_m",
        "fuel_remaining_percent": "fuel_remaining_percent",
        "energy_state": "energy_state",
    }
    for state_name, field_name in optional_state_fields.items():
        if field_name in values:
            state[state_name] = values[field_name]

    return {
        "contract": "canonical_aircraft_state.v2",
        "state": state,
        "fields": field_evidence,
        "planning_state": {
            "contract": "planning_aircraft_state.v2",
            "source": dict(source),
            "sampled_at_epoch_ms": sample_time_ms,
            "requirements": sorted(required_names),
            "max_snapshot_skew_ms": max_snapshot_skew_ms,
        },
    }


def sitl_required_fields_for_mission(cfr: dict[str, Any]) -> set[str]:
    """Return conditional telemetry required by current Layer 2/3 semantics."""
    intent = cfr.get("intent")
    parameters = cfr.get("parameters")
    if not isinstance(intent, str) or not isinstance(parameters, dict):
        raise PlanningStateRejected("MISSION_REQUIREMENTS_INVALID")

    required: set[str] = set()
    if intent == "WAYPOINT_NAVIGATION":
        target = parameters.get("target")
        if isinstance(target, dict):
            reference = target.get(
                "reference_frame", target.get("altitude_reference_frame"))
            if reference == "AGL":
                required.add("altitude_agl_m")
            elif reference not in (None, "AMSL"):
                raise PlanningStateRejected("MISSION_TARGET_ALTITUDE_REFERENCE_INVALID")
    elif intent == "ALTITUDE_CHANGE":
        target_altitude = parameters.get("target_altitude", parameters.get("altitude"))
        if isinstance(target_altitude, dict) and target_altitude.get("reference_frame") == "AGL":
            required.add("altitude_agl_m")
    elif intent == "HOLD_LOITER":
        altitude = parameters.get("altitude")
        if not isinstance(altitude, dict) or altitude.get("reference_frame") == "AGL":
            required.add("altitude_agl_m")

    constraints = cfr.get("constraints", [])
    if not isinstance(constraints, list):
        raise PlanningStateRejected("MISSION_CONSTRAINTS_INVALID")
    for constraint in constraints:
        if not isinstance(constraint, dict):
            raise PlanningStateRejected("MISSION_CONSTRAINT_INVALID")
        parameters = constraint.get("parameters")
        if not isinstance(parameters, dict):
            continue
        kind = parameters.get("kind")
        operand = parameters.get("operand")
        if kind in {"MAX_SPEED", "MIN_SPEED"}:
            required.add("airspeed_mps")
        elif kind in {"MAX_ALTITUDE", "MIN_ALTITUDE"} and isinstance(operand, dict):
            if operand.get("reference_frame") == "AGL":
                required.add("altitude_agl_m")
    return required
