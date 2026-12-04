#!/usr/bin/env python3
"""Webots-launched UDP/JSON bridge for the Mavic 2 Pro sample.

Wire coordinates are NED: position in metres, velocity in m/s, and heading
in degrees clockwise from north. minimal_bridge.wbt uses Webots ENU with local
GPS: X=east, Y=north, Z=up. Commands use north/east offsets from the GPS
position at the first accepted command (treated as the first TCS point); the
neutral message carries offsets, not an origin coordinate. command altitude_m
is positive-up relative height. State down_m/vd are positive down.

Roll/pitch/vertical PID gains and motor mixing come from mavic2pro.c. That
sample has no yaw PID; this bridge adds an experimental compass-heading P term.
The yaw correction sign/gain is an assumption, not yet live-verified.
"""

import json
import math
import socket
import sys
import time
import uuid
from typing import Any

from diagnostic_protocol import (
    DiagnosticConfig,
    FrameDecoder,
    ProtocolError,
    REQUIRED_FEATURES,
    encode_frame,
    make_envelope,
    validate_envelope,
)

COMMAND_HOST = "127.0.0.1"
COMMAND_PORT = 9100
STATE_HOST = "127.0.0.1"
STATE_PORT = 9101
STATE_PERIOD_S = 0.1
HOVER_ALTITUDE_M = 1.0
TAKEOFF_STABLE_TICKS = 10
TAKEOFF_ALTITUDE_TOLERANCE_M = 0.12
TAKEOFF_VERTICAL_SPEED_MPS = 0.25
MAX_HORIZONTAL_OFFSET_M = 20.0
MIN_COMMAND_ALTITUDE_M = 0.2
MAX_COMMAND_ALTITUDE_M = 8.0
MIN_TOLERANCE_M = 0.1
MAX_TOLERANCE_M = 2.0
MOTION_BACKEND = "kinematic"
KINEMATIC_MAX_HORIZONTAL_SPEED_MPS = 2.0
KINEMATIC_MAX_VERTICAL_SPEED_MPS = 1.0
KINEMATIC_MAX_ACCEL_MPS2 = 1.0
KINEMATIC_POSITION_EPSILON_M = 1e-6

# Existing mavic2pro.c stabilization and mixer constants.
K_VERTICAL_THRUST = 68.5
K_VERTICAL_OFFSET = 0.6
K_VERTICAL_P = 3.0
K_ROLL_P = 50.0
K_PITCH_P = 30.0
# Simple navigation/yaw outer-loop gains are new and remain unverified.
K_NAV_POSITION_P = 0.8
K_NAV_VELOCITY_P = 0.8
K_YAW_P = 0.8
MAX_NAV_VELOCITY_MPS = 1.2
MAX_NAV_TILT_RAD = math.radians(20.0)
ARRIVAL_SPEED_TOLERANCE_MPS = 0.2
MAX_YAW_DISTURBANCE = 1.3
MOTOR_VELOCITY_CAP = 250.0


def _finite_number(value: Any, field: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{field} must be a number")
    result = float(value)
    if not math.isfinite(result):
        raise ValueError(f"{field} must be finite")
    return result


def _identity(raw: Any) -> tuple[str | None, str | None]:
    if not isinstance(raw, dict):
        return None, None
    command_id = raw.get("command_id")
    sequence_id = raw.get("sequence_id")
    return (
        command_id if isinstance(command_id, str) and command_id else None,
        sequence_id if isinstance(sequence_id, str) and sequence_id else None,
    )


def parse_command(message: bytes | str | dict[str, Any]) -> dict[str, Any]:
    """Parse and validate one command datagram without importing Webots."""
    if isinstance(message, bytes):
        try:
            raw = json.loads(message.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            raise ValueError("datagram must contain one UTF-8 JSON object") from error
    elif isinstance(message, str):
        try:
            raw = json.loads(message)
        except json.JSONDecodeError as error:
            raise ValueError("message must contain one JSON object") from error
    else:
        raw = message
    if not isinstance(raw, dict):
        raise ValueError("message must be a JSON object")

    command_type = raw.get("type")
    if not isinstance(command_type, str) or command_type not in {"goto", "hold"}:
        raise ValueError("type must be 'goto' or 'hold'")
    command_id, sequence_id = _identity(raw)
    if command_id is None or len(command_id) > 128:
        raise ValueError("command_id must be a non-empty string of at most 128 characters")
    if sequence_id is None or len(sequence_id) > 128:
        raise ValueError("sequence_id must be a non-empty string of at most 128 characters")

    allowed = {"type", "command_id", "sequence_id", "heading_deg", "tolerance_m"}
    if command_type == "goto":
        allowed |= {"north_m", "east_m", "altitude_m"}
        missing = {"north_m", "east_m", "altitude_m"} - raw.keys()
        if missing:
            raise ValueError(f"goto is missing: {', '.join(sorted(missing))}")
    unknown = raw.keys() - allowed
    if unknown:
        raise ValueError(f"unknown fields: {', '.join(sorted(unknown))}")

    command: dict[str, Any] = {
        "type": command_type,
        "command_id": command_id,
        "sequence_id": sequence_id,
        "heading_deg": None,
        "tolerance_m": 0.5,
    }
    if "heading_deg" in raw:
        heading = _finite_number(raw["heading_deg"], "heading_deg")
        if not 0.0 <= heading < 360.0:
            raise ValueError("heading_deg must be in [0, 360)")
        command["heading_deg"] = heading
    if "tolerance_m" in raw:
        tolerance = _finite_number(raw["tolerance_m"], "tolerance_m")
        if not MIN_TOLERANCE_M <= tolerance <= MAX_TOLERANCE_M:
            raise ValueError(f"tolerance_m must be in [{MIN_TOLERANCE_M}, {MAX_TOLERANCE_M}]")
        command["tolerance_m"] = tolerance

    if command_type == "goto":
        north = _finite_number(raw["north_m"], "north_m")
        east = _finite_number(raw["east_m"], "east_m")
        altitude = _finite_number(raw["altitude_m"], "altitude_m")
        if abs(north) > MAX_HORIZONTAL_OFFSET_M:
            raise ValueError(f"north_m must be within +/-{MAX_HORIZONTAL_OFFSET_M}")
        if abs(east) > MAX_HORIZONTAL_OFFSET_M:
            raise ValueError(f"east_m must be within +/-{MAX_HORIZONTAL_OFFSET_M}")
        if not MIN_COMMAND_ALTITUDE_M <= altitude <= MAX_COMMAND_ALTITUDE_M:
            raise ValueError(f"altitude_m must be within [{MIN_COMMAND_ALTITUDE_M}, {MAX_COMMAND_ALTITUDE_M}]")
        command.update({"north_m": north, "east_m": east, "altitude_m": altitude})
    return command


def world_enu_to_ned(
    position_enu: tuple[float, float, float],
    velocity_enu: tuple[float, float, float],
    origin_enu: tuple[float, float, float],
) -> tuple[float, float, float, float, float, float]:
    """Convert Webots ENU position/velocity to relative NED."""
    x, y, z = position_enu
    vx, vy, vz = velocity_enu
    origin_x, origin_y, origin_z = origin_enu
    return y - origin_y, x - origin_x, -(z - origin_z), vy, vx, -vz


def ned_target_to_world_enu(
    north_m: float, east_m: float, altitude_m: float,
    origin_enu: tuple[float, float, float],
) -> tuple[float, float, float]:
    """Convert N/E and positive-up relative altitude to Webots ENU."""
    origin_x, origin_y, origin_z = origin_enu
    return origin_x + east_m, origin_y + north_m, origin_z + altitude_m


def compass_heading_deg(north_in_compass_frame: tuple[float, float, float]) -> float:
    """Use Webots' documented upright-compass bearing formula."""
    north_x, north_y, _ = north_in_compass_frame
    if not math.isfinite(north_x) or not math.isfinite(north_y):
        raise ValueError("compass vector must be finite")
    if math.hypot(north_x, north_y) < 1e-9:
        raise ValueError("compass horizontal vector has no direction")
    return math.degrees(math.atan2(north_y, north_x)) % 360.0


def _clamp(value: float, low: float, high: float) -> float:
    return max(low, min(high, value))


def _approach_vector(
    current_north: float, current_east: float,
    target_north: float, target_east: float,
    max_delta: float,
) -> tuple[float, float]:
    delta_north = target_north - current_north
    delta_east = target_east - current_east
    delta_length = math.hypot(delta_north, delta_east)
    if delta_length > max_delta:
        scale = max_delta / delta_length
        delta_north *= scale
        delta_east *= scale
    return current_north + delta_north, current_east + delta_east


def _kinematic_axis_step(
    position: float, velocity: float, target: float, dt: float,
    max_speed: float, max_accel: float,
) -> tuple[float, float]:
    error = target - position
    if abs(error) <= KINEMATIC_POSITION_EPSILON_M and abs(velocity) <= 1e-9:
        return target, 0.0
    desired_speed = math.copysign(
        min(max_speed, math.sqrt(2.0 * max_accel * abs(error))), error,
    ) if error else 0.0
    next_velocity = _clamp(
        desired_speed, velocity - max_accel * dt, velocity + max_accel * dt,
    )
    displacement = next_velocity * dt
    if error * displacement > 0.0 and abs(displacement) >= abs(error):
        return target, 0.0
    return position + displacement, next_velocity


def kinematic_step(
    position_ned: tuple[float, float, float],
    velocity_ned: tuple[float, float, float],
    target_ned: tuple[float, float, float],
    dt: float,
    max_horizontal_speed: float = KINEMATIC_MAX_HORIZONTAL_SPEED_MPS,
    max_vertical_speed: float = KINEMATIC_MAX_VERTICAL_SPEED_MPS,
    max_accel: float = KINEMATIC_MAX_ACCEL_MPS2,
) -> tuple[tuple[float, float, float], tuple[float, float, float], bool]:
    """Advance one bounded-acceleration step in north/east/down coordinates."""
    values = position_ned + velocity_ned + target_ned
    if not all(math.isfinite(value) for value in values):
        raise ValueError("kinematic state and target must be finite")
    if not math.isfinite(dt) or dt <= 0.0:
        raise ValueError("dt must be finite and positive")
    if (not math.isfinite(max_horizontal_speed) or max_horizontal_speed <= 0.0
            or not math.isfinite(max_vertical_speed) or max_vertical_speed <= 0.0
            or not math.isfinite(max_accel) or max_accel <= 0.0):
        raise ValueError("kinematic speed and acceleration limits must be finite and positive")

    north, east, down = position_ned
    vn, ve, vd = velocity_ned
    target_north, target_east, target_down = target_ned
    error_north, error_east = target_north - north, target_east - east
    horizontal_distance = math.hypot(error_north, error_east)
    if horizontal_distance > KINEMATIC_POSITION_EPSILON_M:
        desired_speed = min(max_horizontal_speed, math.sqrt(2.0 * max_accel * horizontal_distance))
        desired_vn = desired_speed * error_north / horizontal_distance
        desired_ve = desired_speed * error_east / horizontal_distance
    else:
        desired_vn = desired_ve = 0.0
    next_vn, next_ve = _approach_vector(vn, ve, desired_vn, desired_ve, max_accel * dt)
    next_horizontal_speed = math.hypot(next_vn, next_ve)
    if next_horizontal_speed > max_horizontal_speed:
        scale = max_horizontal_speed / next_horizontal_speed
        next_vn *= scale
        next_ve *= scale
    displacement_north, displacement_east = next_vn * dt, next_ve * dt
    if (displacement_north * error_north + displacement_east * error_east
            >= horizontal_distance**2 and horizontal_distance > 0.0):
        next_north, next_east = target_north, target_east
        next_vn = next_ve = 0.0
    else:
        next_north = north + displacement_north
        next_east = east + displacement_east

    next_down, next_vd = _kinematic_axis_step(
        down, vd, target_down, dt, max_vertical_speed, max_accel,
    )
    arrived = (
        math.hypot(target_north - next_north, target_east - next_east)
        <= KINEMATIC_POSITION_EPSILON_M
        and abs(target_down - next_down) <= KINEMATIC_POSITION_EPSILON_M
        and math.hypot(next_vn, next_ve) <= 1e-9
        and abs(next_vd) <= 1e-9
    )
    return (next_north, next_east, next_down), (next_vn, next_ve, next_vd), arrived


def kinematic_heading_deg(
    north_m: float, east_m: float,
    target_north_m: float, target_east_m: float,
    current_heading_deg: float, requested_heading_deg: float | None,
) -> float:
    if requested_heading_deg is not None:
        return requested_heading_deg
    north_error = target_north_m - north_m
    east_error = target_east_m - east_m
    if math.hypot(north_error, east_error) <= KINEMATIC_POSITION_EPSILON_M:
        return current_heading_deg
    return math.degrees(math.atan2(east_error, north_error)) % 360.0


def horizontal_attitude_setpoints(
    target_north_m: float, target_east_m: float,
    north_m: float, east_m: float, vn: float, ve: float,
    heading_deg: float,
) -> tuple[float, float]:
    """Return (roll, pitch) rad setpoints from N/E position and velocity.

    Positive pitch requests forward (nose-down) acceleration; positive roll
    requests rightward (right-side-down) acceleration. Heading is clockwise
    from north, and the local attitude convention is Webots roll/pitch.
    """
    heading_rad = math.radians(heading_deg)
    cos_heading = math.cos(heading_rad)
    sin_heading = math.sin(heading_rad)
    error_north = target_north_m - north_m
    error_east = target_east_m - east_m
    desired_vn = _clamp(K_NAV_POSITION_P * error_north,
                        -MAX_NAV_VELOCITY_MPS, MAX_NAV_VELOCITY_MPS)
    desired_ve = _clamp(K_NAV_POSITION_P * error_east,
                        -MAX_NAV_VELOCITY_MPS, MAX_NAV_VELOCITY_MPS)

    desired_forward = desired_vn * cos_heading + desired_ve * sin_heading
    desired_right = -desired_vn * sin_heading + desired_ve * cos_heading
    forward_velocity = vn * cos_heading + ve * sin_heading
    right_velocity = -vn * sin_heading + ve * cos_heading
    pitch_setpoint = _clamp(
        K_NAV_VELOCITY_P * (desired_forward - forward_velocity),
        -MAX_NAV_TILT_RAD, MAX_NAV_TILT_RAD,
    )
    roll_setpoint = _clamp(
        K_NAV_VELOCITY_P * (desired_right - right_velocity),
        -MAX_NAV_TILT_RAD, MAX_NAV_TILT_RAD,
    )
    return roll_setpoint, pitch_setpoint


def horizontal_arrived(
    north_error_m: float, east_error_m: float,
    vn: float, ve: float, tolerance_m: float,
) -> bool:
    return (
        math.hypot(north_error_m, east_error_m) <= tolerance_m
        and math.hypot(vn, ve) <= ARRIVAL_SPEED_TOLERANCE_MPS
    )


def vertical_control_delta(target_altitude_up: float, actual_altitude_up: float) -> float:
    """Apply the sample offset while preserving the bridge's requested height.

    mavic2pro.c's ``target - altitude + K_VERTICAL_OFFSET`` settles the model
    at ``target + K_VERTICAL_OFFSET``. Compensate its controller setpoint so
    bridge ``altitude_m`` continues to mean actual height above the origin.
    """
    controller_target = target_altitude_up - K_VERTICAL_OFFSET
    return _clamp(
        controller_target - actual_altitude_up + K_VERTICAL_OFFSET,
        -1.0,
        1.0,
    )


def _json_datagram(message: dict[str, Any]) -> bytes:
    return (json.dumps(message, separators=(",", ":"), allow_nan=False) + "\n").encode("utf-8")


class BridgeProtocol:
    """UDP command/ack/state transport; usable by fake-bridge tests."""

    def __init__(
        self,
        command_host: str = COMMAND_HOST,
        command_port: int = COMMAND_PORT,
        state_host: str = STATE_HOST,
        state_port: int = STATE_PORT,
    ) -> None:
        self.command_socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.command_socket.bind((command_host, command_port))
        self.command_socket.setblocking(False)
        self.command_address = self.command_socket.getsockname()
        self.state_socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.state_address = (state_host, state_port)
        self.msg_counter = 0

    @staticmethod
    def _ack(command_id: str | None, sequence_id: str | None, accepted: bool, reason: str) -> bytes:
        return _json_datagram({
            "type": "ack",
            "command_id": command_id,
            "sequence_id": sequence_id,
            "accepted": accepted,
            "reason": reason,
        })

    def receive_commands(self) -> list[dict[str, Any]]:
        commands = []
        while True:
            try:
                packet, peer = self.command_socket.recvfrom(65535)
            except BlockingIOError:
                break
            raw = None
            try:
                raw = json.loads(packet.decode("utf-8"))
                command = parse_command(raw)
            except (UnicodeDecodeError, json.JSONDecodeError, ValueError) as error:
                command_id, sequence_id = _identity(raw)
                self.command_socket.sendto(self._ack(command_id, sequence_id, False, str(error)), peer)
                continue
            self.command_socket.sendto(
                self._ack(command["command_id"], command["sequence_id"], True, ""), peer
            )
            commands.append(command)
        return commands

    def publish_state(
        self, sim_time_s: float, north_m: float, east_m: float, down_m: float,
        heading_deg: float, vn: float, ve: float, vd: float,
        active_command_id: str | None, active_sequence_id: str | None,
    ) -> dict[str, Any]:
        self.msg_counter += 1
        message = {
            "type": "state", "msg_counter": self.msg_counter, "sim_time_s": sim_time_s,
            "north_m": north_m, "east_m": east_m, "down_m": down_m,
            "heading_deg": heading_deg, "vn": vn, "ve": ve, "vd": vd,
            "active_command_id": active_command_id,
            "active_sequence_id": active_sequence_id,
        }
        self.state_socket.sendto(_json_datagram(message), self.state_address)
        return message

    def close(self) -> None:
        self.command_socket.close()
        self.state_socket.close()


class DiagnosticTcpServer:
    """Non-blocking, read-only TCP telemetry listener for one provider session."""

    def __init__(self, config: DiagnosticConfig, backend: str) -> None:
        self.config = config
        self.backend = backend
        self.bridge_run_id = str(uuid.uuid4())
        self.source_sequence = 0
        self.last_simulation_time: float | None = None
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            listener.bind(("127.0.0.1", config.port))
            listener.listen(1)
            listener.setblocking(False)
        except OSError:
            listener.close()
            raise
        self.listener = listener
        self.connection: socket.socket | None = None
        self.decoder = FrameDecoder(config.max_frame_bytes)
        self.pending = bytearray()
        self.session: dict[str, str] | None = None
        self.close_after_send = False
        self.connected_at: float | None = None
        self.incomplete_frame_since: float | None = None
        self.last_valid_fields: dict[str, dict[str, Any]] = {}

    @classmethod
    def from_env(cls, backend: str) -> "DiagnosticTcpServer | None":
        try:
            config = DiagnosticConfig.from_env()
            return cls(config, backend)
        except ValueError as error:
            reason = getattr(error, "reason_code", "CONFIGURATION_INVALID")
            print(f"WEBOTS_DIAGNOSTIC_UNAVAILABLE {reason}: {error}", file=sys.stderr, flush=True)
            return None
        except OSError as error:
            print(f"WEBOTS_DIAGNOSTIC_UNAVAILABLE LISTENER_BIND_FAILED: {error}", file=sys.stderr, flush=True)
            return None

    def poll(self) -> None:
        self._accept()
        connection = self.connection
        if connection is None:
            return
        now = time.monotonic()
        if self.session is None and self.connected_at is not None:
            if now - self.connected_at > self.config.handshake_timeout_s:
                self._close_client()
                return
        try:
            while True:
                try:
                    chunk = connection.recv(65536)
                except BlockingIOError:
                    break
                if not chunk:
                    self._close_client()
                    return
                self.decoder.feed(chunk)
            if self.decoder.has_partial_frame:
                if self.incomplete_frame_since is None:
                    self.incomplete_frame_since = now
                elif now - self.incomplete_frame_since > self.config.frame_timeout_s:
                    self._close_client()
                    return
            else:
                self.incomplete_frame_since = None
            while True:
                message = self.decoder.pop()
                if message is None:
                    break
                if self.session is None:
                    self._handle_hello(message)
                else:
                    self._validate_session_message(message)
            self._flush()
        except ProtocolError as error:
            if self.session is not None and self.connection is not None:
                try:
                    self._queue_error(error.reason_code, str(error))
                    self.close_after_send = True
                    self._flush()
                except (OSError, ProtocolError):
                    self._close_client()
            else:
                self._close_client()
        except (OSError, ValueError):
            self._close_client()

    def publish_state(
        self,
        sim_time_s: float,
        north_m: float,
        east_m: float,
        down_m: float,
        heading_deg: float,
        vn: float,
        ve: float,
        vd: float,
        active_command_id: str | None,
        active_sequence_id: str | None,
        sample_valid: bool = True,
        heading_valid: bool = True,
    ) -> None:
        if self.last_simulation_time is not None and sim_time_s < self.last_simulation_time:
            self._close_client()
            self.bridge_run_id = str(uuid.uuid4())
            self.source_sequence = 0
        self.last_simulation_time = sim_time_s
        self.source_sequence += 1
        if self.session is None:
            return
        values = {
            "north_m": north_m,
            "east_m": east_m,
            "down_m": down_m,
            "velocity_north_mps": vn,
            "velocity_east_mps": ve,
            "velocity_down_mps": vd,
            "heading_deg": heading_deg,
            "ground_speed_mps": math.hypot(vn, ve),
        }
        fields: dict[str, dict[str, Any]] = {}
        for key in (
            "north_m", "east_m", "down_m",
            "velocity_north_mps", "velocity_east_mps", "velocity_down_mps",
            "heading_deg", "ground_speed_mps",
        ):
            kind = "sensor_derived" if self.backend == "pid" else "simulator_world"
            source_id = "webots-gps" if self.backend == "pid" and key != "heading_deg" else (
                "webots-compass" if self.backend == "pid" else "webots-supervisor"
            )
            value = values[key]
            field_valid = sample_valid and (key != "heading_deg" or heading_valid)
            if field_valid and math.isfinite(value):
                fields[key] = self._field(
                    key, value, "VALID", kind, source_id,
                    self.source_sequence, sim_time_s,
                )
                self.last_valid_fields[key] = fields[key]
            elif key in self.last_valid_fields:
                prior = dict(self.last_valid_fields[key])
                prior["validity"] = "REUSED"
                prior["provenance"] = dict(prior["provenance"])
                prior["provenance"]["source_id"] += ":reused-after-read-failure"
                fields[key] = prior
            else:
                fields[key] = self._field(
                    key, None, "INVALID", kind, source_id,
                    self.source_sequence, sim_time_s,
                )
        for key, reason in (
            ("world_height_m", "NO_WORLD_HEIGHT_REFERENCE"),
            ("latitude_deg", "NO_GEODETIC_ANCHOR"),
            ("longitude_deg", "NO_GEODETIC_ANCHOR"),
            ("altitude_agl_m", "NO_TERRAIN_REFERENCE"),
            ("altitude_amsl_m", "NO_VERTICAL_DATUM"),
            ("airspeed_mps", "NO_AIR_RELATIVE_SOURCE"),
            ("fuel_remaining_percent", "NO_FUEL_SOURCE"),
            ("energy_state", "UNDEFINED_ENERGY_STATE"),
        ):
            fields[key] = self._unavailable_field(reason)
        message = make_envelope(
            "STATE",
            f"bridge-state-{self.source_sequence}",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            bridge_run_id=self.bridge_run_id,
            provider_session_id=self.session["provider_session_id"],
            session_challenge=self.session["session_challenge"],
            source_sequence=self.source_sequence,
            simulation_time_s=sim_time_s,
            source_monotonic_ns=None,
            frame=self.config.frame_metadata(self.bridge_run_id),
            payload={
                "backend": {"name": self.backend, "version": "1"},
                "fields": fields,
                "command_correlations": {
                    "active_command_id": active_command_id,
                    "active_sequence_id": active_sequence_id,
                },
            },
        )
        if not sample_valid or not heading_valid:
            self._queue_status("SAMPLE_INVALID", "webots-controller-sample", sim_time_s)
        try:
            self.pending.extend(encode_frame(message, self.config.max_frame_bytes))
            self._flush()
        except (OSError, ProtocolError):
            self._close_client()

    def close(self) -> None:
        self._close_client()
        self.listener.close()

    def _accept(self) -> None:
        try:
            connection, _ = self.listener.accept()
        except BlockingIOError:
            return
        if self.connection is not None:
            connection.close()
            return
        connection.setblocking(False)
        self.connection = connection
        self.decoder = FrameDecoder(self.config.max_frame_bytes)
        self.pending.clear()
        self.session = None
        self.close_after_send = False
        self.connected_at = time.monotonic()
        self.incomplete_frame_since = None
        self.last_valid_fields.clear()

    def _handle_hello(self, message: dict[str, Any]) -> None:
        validate_envelope(message, "HELLO")
        payload = message["payload"]
        if set(payload) != {
            "preferred_protocol_version", "supported_protocol_versions",
            "required_features", "optional_features", "read_only",
        }:
            raise ProtocolError("INVALID_MESSAGE", "HELLO payload has missing or unknown members")
        session_id = message["provider_session_id"]
        challenge = message["session_challenge"]
        reason = None
        if (
            message["protocol_version"] != "1.0"
            or not isinstance(payload.get("supported_protocol_versions"), list)
            or not all(isinstance(item, str) for item in payload.get("supported_protocol_versions", []))
            or "1.0" not in payload.get("supported_protocol_versions", [])
        ):
            reason = "UNSUPPORTED_VERSION"
        elif (
            message["deployment_id"] != self.config.deployment_id
            or message["vehicle_id"] != self.config.vehicle_id
            or not isinstance(session_id, str)
            or not isinstance(challenge, str)
        ):
            reason = "IDENTITY_MISMATCH"
        elif payload.get("read_only") is not True:
            reason = "SESSION_CONFIGURATION_INVALID"
        else:
            required = payload.get("required_features")
            optional = payload.get("optional_features")
            if (
                not isinstance(required, list) or not all(isinstance(item, str) for item in required)
                or not isinstance(optional, list) or not all(isinstance(item, str) for item in optional)
            ):
                reason = "SESSION_CONFIGURATION_INVALID"
            elif not set(required).issubset({"field-validity-v1", "run-identity-v1"}):
                reason = "UNSUPPORTED_REQUIRED_FEATURE"
            elif (
                payload.get("preferred_protocol_version") != "1.0"
                or message["bridge_run_id"] is not None
                or message["source_sequence"] is not None
                or message["simulation_time_s"] is not None
                or message["source_monotonic_ns"] is not None
                or message["frame"] is not None
            ):
                reason = "SESSION_CONFIGURATION_INVALID"
        accepted = reason is None
        if accepted:
            self.session = {"provider_session_id": session_id, "session_challenge": challenge}
        message_out = make_envelope(
            "WELCOME",
            f"bridge-welcome-{uuid.uuid4()}",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            bridge_run_id=self.bridge_run_id,
            provider_session_id=session_id,
            session_challenge=challenge,
            source_sequence=self.source_sequence,
            simulation_time_s=None,
            frame=self.config.frame_metadata(self.bridge_run_id),
            payload={
                "accepted": accepted,
                "reason_code": reason,
                "selected_protocol_version": "1.0" if accepted else None,
                "accepted_features": list(REQUIRED_FEATURES) if accepted else [],
                "rejected_features": (
                    []
                    if accepted
                    else payload.get("required_features", [])
                    if isinstance(payload.get("required_features"), list)
                    and all(isinstance(item, str) for item in payload.get("required_features", []))
                    else []
                ),
                "backend": {"name": self.backend, "version": "1"},
                "source_sequence_watermark": self.source_sequence,
                "capabilities": {
                    name: {"supported": supported, "configured": supported}
                    for name, supported in (
                        ("local_ned_position", True),
                        ("local_ned_velocity", True),
                        ("heading", True),
                        ("geodetic_position", False),
                        ("altitude_agl", False),
                        ("altitude_amsl", False),
                        ("airspeed", False),
                        ("fuel_or_energy", False),
                    )
                },
            },
        )
        self.pending.extend(encode_frame(message_out, self.config.max_frame_bytes))
        self.close_after_send = not accepted
        self._flush()

    def _validate_session_message(self, message: dict[str, Any]) -> None:
        validate_envelope(message)
        if message["message_type"] not in {"ERROR"}:
            raise ProtocolError("INVALID_MESSAGE", "provider may send only HELLO on the telemetry connection")
        if (
            message["provider_session_id"] != self.session["provider_session_id"]
            or message["session_challenge"] != self.session["session_challenge"]
        ):
            raise ProtocolError("SESSION_MISMATCH", "provider session correlation changed")
        payload = message["payload"]
        if (
            set(payload) != {"reason_code", "details", "retryable"}
            or not isinstance(payload.get("reason_code"), str)
            or payload["reason_code"] not in {
                "INVALID_MESSAGE", "UNSUPPORTED_VERSION", "UNSUPPORTED_REQUIRED_FEATURE",
                "IDENTITY_MISMATCH", "SESSION_MISMATCH", "FRAME_CONFIGURATION_INVALID",
                "SEQUENCE_REJECTED", "SIMULATION_TIME_REWIND", "INTERNAL_PROTOCOL_ERROR",
            }
            or not isinstance(payload.get("details"), str)
            or not isinstance(payload.get("retryable"), bool)
        ):
            raise ProtocolError("INVALID_MESSAGE", "provider ERROR payload is malformed")

    def _field(
        self, key: str, value: float | None, validity: str, kind: str, source_id: str,
        sequence: int, sim_time: float,
    ) -> dict[str, Any]:
        units = {
            "north_m": "m", "east_m": "m", "down_m": "m",
            "velocity_north_mps": "m/s", "velocity_east_mps": "m/s",
            "velocity_down_mps": "m/s", "heading_deg": "deg",
            "ground_speed_mps": "m/s",
        }
        local = key in {
            "north_m", "east_m", "down_m", "velocity_north_mps",
            "velocity_east_mps", "velocity_down_mps",
        }
        return {
            "value": value,
            "unit": units[key],
            "reference": f"local_ned:{self.config.local_frame_id}" if local else "simulator-local-unverified-north",
            "validity": validity,
            "provenance": {"kind": kind, "backend": self.backend, "source_id": source_id},
            "source_sequence": sequence,
            "source_simulation_time_s": sim_time,
            "diagnostic_raw_value": None,
        }

    def _unavailable_field(self, reason: str) -> dict[str, Any]:
        return {
            "value": None,
            "unit": None,
            "reference": None,
            "validity": "UNAVAILABLE",
            "provenance": {"kind": "unavailable", "backend": self.backend, "source_id": reason},
            "source_sequence": None,
            "source_simulation_time_s": None,
            "diagnostic_raw_value": None,
        }

    def _queue_status(self, code: str, evidence_source: str, sim_time_s: float) -> None:
        if self.session is None:
            return
        message = make_envelope(
            "STATUS",
            f"bridge-status-{self.source_sequence}",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            bridge_run_id=self.bridge_run_id,
            provider_session_id=self.session["provider_session_id"],
            session_challenge=self.session["session_challenge"],
            source_sequence=self.source_sequence,
            simulation_time_s=sim_time_s,
            frame=self.config.frame_metadata(self.bridge_run_id),
            payload={
                "status_code": code,
                "observed": True,
                "evidence_source": evidence_source,
                "details": "Bridge observed an invalid state-source sample",
                "observed_at_simulation_time_s": sim_time_s,
            },
        )
        self.pending.extend(encode_frame(message, self.config.max_frame_bytes))

    def _queue_error(self, reason_code: str, details: str) -> None:
        message = make_envelope(
            "ERROR",
            f"bridge-error-{uuid.uuid4()}",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            bridge_run_id=self.bridge_run_id,
            provider_session_id=self.session["provider_session_id"],
            session_challenge=self.session["session_challenge"],
            frame=self.config.frame_metadata(self.bridge_run_id),
            payload={"reason_code": reason_code, "details": details, "retryable": False},
        )
        self.pending.extend(encode_frame(message, self.config.max_frame_bytes))

    def _flush(self) -> None:
        if self.connection is None or not self.pending:
            return
        try:
            sent = self.connection.send(self.pending)
        except BlockingIOError:
            return
        if sent == 0:
            self._close_client()
            return
        if sent:
            del self.pending[:sent]
        if self.close_after_send and not self.pending:
            self._close_client()

    def _close_client(self) -> None:
        if self.connection is not None:
            self.connection.close()
        self.connection = None
        self.session = None
        self.pending.clear()
        self.decoder = FrameDecoder(self.config.max_frame_bytes)
        self.connected_at = None
        self.incomplete_frame_since = None
        self.last_valid_fields.clear()


def _start_diagnostic_server(backend: str) -> DiagnosticTcpServer | None:
    return DiagnosticTcpServer.from_env(backend)


def _run_kinematic_webots() -> None:
    from controller import Supervisor

    robot = Supervisor()
    timestep = int(robot.getBasicTimeStep())
    node = robot.getSelf()
    if node is None:
        raise RuntimeError("Supervisor could not resolve its robot node")
    translation_field = node.getField("translation")
    rotation_field = node.getField("rotation")
    if translation_field is None or rotation_field is None:
        raise RuntimeError("Mavic PROTO is missing translation or rotation fields")

    protocol = BridgeProtocol()
    diagnostic = _start_diagnostic_server(MOTION_BACKEND)
    initial_enu = tuple(float(value) for value in translation_field.getSFVec3f())
    provisional_origin_enu = initial_enu
    origin_enu = None
    position_ned = (0.0, 0.0, 0.0)
    velocity_ned = (0.0, 0.0, 0.0)
    rotation = rotation_field.getSFRotation()
    heading_deg = (90.0 - math.degrees(rotation[3])) % 360.0
    target_heading_deg = heading_deg
    active_command_id = None
    active_sequence_id = None
    target_tolerance = 0.5
    target_north = target_east = target_altitude_up = 0.0
    started = False
    phase = "idle"
    next_state_time = 0.0

    try:
        while robot.step(timestep) != -1:
            if diagnostic is not None:
                diagnostic.poll()
            sim_time_s = robot.getTime()
            position_enu = tuple(float(value) for value in translation_field.getSFVec3f())
            if origin_enu is None:
                state_origin_enu = provisional_origin_enu
                position_ned = world_enu_to_ned(position_enu, (0.0, 0.0, 0.0), state_origin_enu)[:3]

            for command in protocol.receive_commands():
                if not started:
                    origin_enu = position_enu
                    position_ned = (0.0, 0.0, 0.0)
                    started = True
                active_command_id = command["command_id"]
                active_sequence_id = command["sequence_id"]
                target_tolerance = command["tolerance_m"]
                if command["type"] == "goto":
                    target_north = command["north_m"]
                    target_east = command["east_m"]
                    target_altitude_up = command["altitude_m"]
                    phase = "goto"
                    target_heading_deg = command["heading_deg"]
                else:
                    target_north, target_east = position_ned[0], position_ned[1]
                    target_altitude_up = max(-position_ned[2], HOVER_ALTITUDE_M)
                    phase = "hold"
                    target_heading_deg = heading_deg if command["heading_deg"] is None else command["heading_deg"]

            if started and origin_enu is not None:
                target_down = -target_altitude_up
                next_position_ned, velocity_ned, arrived = kinematic_step(
                    position_ned,
                    velocity_ned,
                    (target_north, target_east, target_down),
                    timestep / 1000.0,
                )
                position_ned = next_position_ned
                if phase == "goto" and arrived:
                    phase = "hold"

                if target_heading_deg is None:
                    heading_deg = kinematic_heading_deg(
                        position_ned[0], position_ned[1], target_north, target_east,
                        heading_deg, None,
                    )
                else:
                    heading_deg = target_heading_deg
                world_position = ned_target_to_world_enu(
                    position_ned[0], position_ned[1], -position_ned[2], origin_enu,
                )
                translation_field.setSFVec3f(list(world_position))
                world_yaw_deg = (90.0 - heading_deg) % 360.0
                rotation_field.setSFRotation([0.0, 0.0, 1.0, math.radians(world_yaw_deg)])

            # Supervisor motion owns position and velocity; prevent gravity or
            # residual model dynamics from displacing the kinematic state.
            node.resetPhysics()

            if sim_time_s + 1e-9 >= next_state_time:
                if origin_enu is None:
                    state_values = world_enu_to_ned(
                        position_enu, (0.0, 0.0, 0.0), provisional_origin_enu,
                    )
                else:
                    state_values = (*position_ned, *velocity_ned)
                protocol.publish_state(
                    sim_time_s, state_values[0], state_values[1], state_values[2],
                    heading_deg, state_values[3], state_values[4], state_values[5],
                    active_command_id, active_sequence_id,
                )
                if diagnostic is not None:
                    diagnostic_position_enu = tuple(
                        float(value) for value in translation_field.getSFVec3f()
                    )
                    diagnostic_position_ned = world_enu_to_ned(
                        diagnostic_position_enu,
                        (0.0, 0.0, 0.0),
                        initial_enu,
                    )[:3]
                    diagnostic.publish_state(
                        sim_time_s, diagnostic_position_ned[0], diagnostic_position_ned[1],
                        diagnostic_position_ned[2], heading_deg,
                        velocity_ned[0], velocity_ned[1], velocity_ned[2],
                        active_command_id, active_sequence_id,
                    )
                while next_state_time <= sim_time_s:
                    next_state_time += STATE_PERIOD_S
    finally:
        protocol.close()
        if diagnostic is not None:
            diagnostic.close()
        robot.cleanup()


def _run_pid_webots() -> None:
    # Imported here so pure-Python tests do not need Webots' controller module.
    from controller import Robot

    robot = Robot()
    timestep = int(robot.getBasicTimeStep())
    imu = robot.getDevice("inertial unit")
    gps = robot.getDevice("gps")
    compass = robot.getDevice("compass")
    gyro = robot.getDevice("gyro")
    camera = robot.getDevice("camera")
    front_left_led = robot.getDevice("front left led")
    front_right_led = robot.getDevice("front right led")
    camera_roll_motor = robot.getDevice("camera roll")
    camera_pitch_motor = robot.getDevice("camera pitch")
    motors = [
        robot.getDevice("front left propeller"),
        robot.getDevice("front right propeller"),
        robot.getDevice("rear left propeller"),
        robot.getDevice("rear right propeller"),
    ]
    for device in (imu, gps, compass, gyro, camera):
        if device is None:
            raise RuntimeError("Mavic PROTO is missing a required sensor")
        device.enable(timestep)
    if any(motor is None for motor in motors):
        raise RuntimeError("Mavic PROTO is missing a propeller motor")
    camera_roll_motor.setPosition(float("inf"))
    camera_pitch_motor.setPosition(float("inf"))
    for motor in motors:
        motor.setPosition(float("inf"))
        motor.setVelocity(0.0)

    protocol = BridgeProtocol()
    diagnostic = _start_diagnostic_server(MOTION_BACKEND)
    origin_enu = None
    provisional_origin_enu = None
    last_state = (0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
    last_heading = 0.0
    active_command_id = None
    active_sequence_id = None
    target_heading = None
    target_tolerance = 0.5
    started = False
    phase = "idle"
    pending_goto = None
    target_north = target_east = target_altitude_up = 0.0
    takeoff_stable_ticks = 0
    next_state_time = 0.0

    try:
        while robot.step(timestep) != -1:
            if diagnostic is not None:
                diagnostic.poll()
            sim_time_s = robot.getTime()
            position = tuple(float(v) for v in gps.getValues())
            velocity = tuple(float(v) for v in gps.getSpeedVector())
            rpy = tuple(float(v) for v in imu.getRollPitchYaw())
            gyro_values = tuple(float(v) for v in gyro.getValues())
            compass_values = tuple(float(v) for v in compass.getValues())
            sample_valid = all(math.isfinite(v) for v in position + velocity + rpy + gyro_values + compass_values)
            heading_valid = False

            if sample_valid:
                if provisional_origin_enu is None:
                    provisional_origin_enu = position
                try:
                    heading = compass_heading_deg(compass_values)
                    last_heading = heading
                    heading_valid = True
                except ValueError:
                    heading = last_heading
                state_origin = origin_enu if origin_enu is not None else provisional_origin_enu
                state_values = world_enu_to_ned(position, velocity, state_origin)
                last_state = state_values
            else:
                heading = last_heading
                state_values = last_state

            # Do not consume/ACK commands until GPS provides an anchor.
            commands = protocol.receive_commands() if sample_valid else []
            for command in commands:
                # The first accepted command anchors the local frame to the
                # current position, treated as the first TCS point.
                if not started:
                    origin_enu = position
                    state_values = world_enu_to_ned(position, velocity, origin_enu)
                    last_state = state_values
                active_command_id = command["command_id"]
                active_sequence_id = command["sequence_id"]
                target_tolerance = command["tolerance_m"]
                target_heading = heading if command["heading_deg"] is None else command["heading_deg"]
                if not started:
                    started = True
                    phase = "takeoff"
                    target_north, target_east = state_values[0], state_values[1]
                    target_altitude_up = HOVER_ALTITUDE_M
                    pending_goto = command if command["type"] == "goto" else None
                    takeoff_stable_ticks = 0
                elif phase == "takeoff":
                    pending_goto = command if command["type"] == "goto" else None
                elif command["type"] == "goto":
                    target_north = command["north_m"]
                    target_east = command["east_m"]
                    target_altitude_up = command["altitude_m"]
                    phase = "goto"
                else:
                    target_north, target_east = state_values[0], state_values[1]
                    target_altitude_up = max(-state_values[2], HOVER_ALTITUDE_M)
                    phase = "hold"

            if started and origin_enu is not None and sample_valid:
                north_m, east_m, down_m, vn, ve, vd = state_values
                altitude_up = -down_m
                if phase == "takeoff":
                    if (abs(altitude_up - HOVER_ALTITUDE_M) <= TAKEOFF_ALTITUDE_TOLERANCE_M
                            and abs(vd) <= TAKEOFF_VERTICAL_SPEED_MPS):
                        takeoff_stable_ticks += 1
                    else:
                        takeoff_stable_ticks = 0
                    if takeoff_stable_ticks >= TAKEOFF_STABLE_TICKS:
                        if pending_goto is not None:
                            target_north = pending_goto["north_m"]
                            target_east = pending_goto["east_m"]
                            target_altitude_up = pending_goto["altitude_m"]
                            target_tolerance = pending_goto["tolerance_m"]
                            phase = "goto"
                        else:
                            phase = "hold"

                if phase == "goto" and horizontal_arrived(
                    target_north - north_m, target_east - east_m,
                    vn, ve, target_tolerance,
                ):
                    phase = "hold"

                roll_setpoint, pitch_setpoint = horizontal_attitude_setpoints(
                    target_north, target_east, north_m, east_m, vn, ve, heading,
                )

                roll, pitch = rpy[0], rpy[1]
                roll_rate, pitch_rate = gyro_values[0], gyro_values[1]
                roll_input = K_ROLL_P * _clamp(roll - roll_setpoint, -1.0, 1.0) + roll_rate
                pitch_input = K_PITCH_P * _clamp(pitch - pitch_setpoint, -1.0, 1.0) + pitch_rate
                yaw_input = 0.0
                if target_heading is not None:
                    error_deg = (target_heading - heading + 180.0) % 360.0 - 180.0
                    yaw_input = _clamp(K_YAW_P * math.radians(error_deg),
                                       -MAX_YAW_DISTURBANCE, MAX_YAW_DISTURBANCE)

                altitude_delta = vertical_control_delta(target_altitude_up, altitude_up)
                vertical_input = K_VERTICAL_P * altitude_delta**3
                thrust = K_VERTICAL_THRUST + vertical_input
                # Motor order/signs mirror mavic2pro.c exactly.
                motor_commands = (
                    thrust - roll_input + pitch_input - yaw_input,
                    -(thrust + roll_input + pitch_input + yaw_input),
                    -(thrust - roll_input - pitch_input + yaw_input),
                    thrust + roll_input - pitch_input - yaw_input,
                )
                for motor, motor_velocity in zip(motors, motor_commands):
                    motor.setVelocity(_clamp(motor_velocity, -MOTOR_VELOCITY_CAP, MOTOR_VELOCITY_CAP))
            else:
                for motor in motors:
                    motor.setVelocity(0.0)

            if sample_valid:
                camera_roll_motor.setPosition(-0.115 * gyro_values[0])
                camera_pitch_motor.setPosition(-0.1 * gyro_values[1])
                led_state = int(sim_time_s) % 2
                front_left_led.set(led_state)
                front_right_led.set(1 - led_state)

            if sim_time_s + 1e-9 >= next_state_time:
                protocol.publish_state(
                    sim_time_s, state_values[0], state_values[1], state_values[2],
                    heading, state_values[3], state_values[4], state_values[5],
                    active_command_id, active_sequence_id,
                )
                if diagnostic is not None:
                    diagnostic_state = (
                        world_enu_to_ned(position, velocity, provisional_origin_enu)
                        if sample_valid and provisional_origin_enu is not None
                        else state_values
                    )
                    diagnostic.publish_state(
                        sim_time_s, diagnostic_state[0], diagnostic_state[1], diagnostic_state[2],
                        heading, diagnostic_state[3], diagnostic_state[4], diagnostic_state[5],
                        active_command_id, active_sequence_id, sample_valid, heading_valid,
                    )
                while next_state_time <= sim_time_s:
                    next_state_time += STATE_PERIOD_S
    finally:
        for motor in motors:
            motor.setVelocity(0.0)
        protocol.close()
        if diagnostic is not None:
            diagnostic.close()
        robot.cleanup()


def _run_webots() -> None:
    if MOTION_BACKEND == "kinematic":
        _run_kinematic_webots()
    elif MOTION_BACKEND == "pid":
        _run_pid_webots()
    else:
        raise RuntimeError(f"Unsupported motion backend: {MOTION_BACKEND}")


if __name__ == "__main__":
    _run_webots()
