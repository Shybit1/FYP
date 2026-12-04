"""Shared framing, configuration, and validation for Webots diagnostic telemetry."""

from __future__ import annotations

import json
import math
import os
import re
import struct
import time
from collections import deque
from dataclasses import dataclass
from typing import Any


PROTOCOL = "webots-state"
PROTOCOL_VERSION = "1.0"
REQUIRED_FEATURES = ("field-validity-v1", "run-identity-v1")
OPTIONAL_FEATURES = ("source-monotonic-time-v1",)
FIELD_KEYS = (
    "north_m",
    "east_m",
    "down_m",
    "velocity_north_mps",
    "velocity_east_mps",
    "velocity_down_mps",
    "heading_deg",
    "world_height_m",
    "latitude_deg",
    "longitude_deg",
    "altitude_agl_m",
    "altitude_amsl_m",
    "ground_speed_mps",
    "airspeed_mps",
    "fuel_remaining_percent",
    "energy_state",
)
COMMON_KEYS = (
    "protocol",
    "protocol_version",
    "message_type",
    "message_id",
    "deployment_id",
    "vehicle_id",
    "bridge_run_id",
    "provider_session_id",
    "session_challenge",
    "source_sequence",
    "simulation_time_s",
    "source_monotonic_ns",
    "frame",
    "payload",
)


class ProtocolError(ValueError):
    def __init__(self, reason_code: str, message: str) -> None:
        super().__init__(message)
        self.reason_code = reason_code


class ConfigurationError(ValueError):
    def __init__(self, reason_code: str, message: str) -> None:
        super().__init__(message)
        self.reason_code = reason_code


@dataclass(frozen=True)
class DiagnosticConfig:
    port: int
    deployment_id: str
    vehicle_id: str
    world_frame_id: str
    local_frame_id: str
    origin_id: str
    max_frame_bytes: int
    frame_timeout_s: float
    handshake_timeout_s: float
    freshness_timeout_s: float
    reconnect_backoff_s: float

    @classmethod
    def from_env(cls, environ: dict[str, str] | None = None) -> "DiagnosticConfig":
        values = os.environ if environ is None else environ
        prefix = "WEBOTS_DIAGNOSTIC_"
        required = (
            "PORT",
            "DEPLOYMENT_ID",
            "VEHICLE_ID",
            "WORLD_FRAME_ID",
            "LOCAL_FRAME_ID",
            "ORIGIN_ID",
            "MAX_FRAME_BYTES",
            "FRAME_TIMEOUT_S",
            "HANDSHAKE_TIMEOUT_S",
            "FRESHNESS_TIMEOUT_S",
            "RECONNECT_BACKOFF_S",
        )
        missing = [key for key in required if not values.get(prefix + key, "").strip()]
        if missing:
            raise ConfigurationError(
                "CONFIGURATION_MISSING",
                "Missing required settings: " + ", ".join(prefix + key for key in missing),
            )

        def nonempty(key: str) -> str:
            value = values[prefix + key].strip()
            if not value:
                raise ConfigurationError("CONFIGURATION_INVALID", f"{prefix + key} must not be empty")
            return value

        def integer(key: str, minimum: int, maximum: int) -> int:
            raw = values[prefix + key].strip()
            if not re.fullmatch(r"[0-9]+", raw):
                raise ConfigurationError("CONFIGURATION_INVALID", f"{prefix + key} must be an integer")
            value = int(raw)
            if not minimum <= value <= maximum:
                raise ConfigurationError(
                    "CONFIGURATION_INVALID",
                    f"{prefix + key} must be in [{minimum}, {maximum}]",
                )
            return value

        def positive_float(key: str) -> float:
            raw = values[prefix + key].strip()
            try:
                value = float(raw)
            except ValueError as error:
                raise ConfigurationError(
                    "CONFIGURATION_INVALID", f"{prefix + key} must be a positive finite number"
                ) from error
            if not math.isfinite(value) or value <= 0:
                raise ConfigurationError(
                    "CONFIGURATION_INVALID", f"{prefix + key} must be a positive finite number"
                )
            return value

        return cls(
            port=integer("PORT", 1, 65535),
            deployment_id=nonempty("DEPLOYMENT_ID"),
            vehicle_id=nonempty("VEHICLE_ID"),
            world_frame_id=nonempty("WORLD_FRAME_ID"),
            local_frame_id=nonempty("LOCAL_FRAME_ID"),
            origin_id=nonempty("ORIGIN_ID"),
            max_frame_bytes=integer("MAX_FRAME_BYTES", 1, 0xFFFFFFFF),
            frame_timeout_s=positive_float("FRAME_TIMEOUT_S"),
            handshake_timeout_s=positive_float("HANDSHAKE_TIMEOUT_S"),
            freshness_timeout_s=positive_float("FRESHNESS_TIMEOUT_S"),
            reconnect_backoff_s=positive_float("RECONNECT_BACKOFF_S"),
        )

    def frame_metadata(self, run_id: str | None = None) -> dict[str, Any]:
        origin_id = self.origin_id if run_id is None else f"{self.origin_id}:{run_id}"
        return {
            "world_frame_id": self.world_frame_id,
            "local_frame_id": self.local_frame_id,
            "origin_id": origin_id,
            "axis_convention": "NED",
            "geodetic_anchor_id": None,
            "transform_version": None,
            "north_alignment_id": None,
        }


def _reject_duplicate_keys(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise ProtocolError("INVALID_MESSAGE", f"duplicate JSON key: {key}")
        result[key] = value
    return result


def _reject_nonfinite_constant(value: str) -> None:
    raise ProtocolError("INVALID_MESSAGE", f"non-finite JSON number: {value}")


class FrameDecoder:
    """Incremental decoder that preserves partial reads and coalesced frames."""

    def __init__(self, max_frame_bytes: int) -> None:
        if isinstance(max_frame_bytes, bool) or not isinstance(max_frame_bytes, int) or max_frame_bytes < 1:
            raise ConfigurationError("CONFIGURATION_INVALID", "max_frame_bytes must be a positive integer")
        self.max_frame_bytes = max_frame_bytes
        self._buffer = bytearray()
        self._messages: deque[dict[str, Any]] = deque()

    def feed(self, data: bytes) -> None:
        self._buffer.extend(data)
        while len(self._buffer) >= 4:
            size = struct.unpack("!I", self._buffer[:4])[0]
            if size == 0:
                self._buffer.clear()
                raise ProtocolError("INVALID_MESSAGE", "zero-length frame")
            if size > self.max_frame_bytes:
                self._buffer.clear()
                raise ProtocolError("INVALID_MESSAGE", "frame exceeds configured maximum")
            if len(self._buffer) < size + 4:
                return
            payload = bytes(self._buffer[4 : size + 4])
            del self._buffer[: size + 4]
            try:
                text = payload.decode("utf-8", errors="strict")
                message = json.loads(
                    text,
                    object_pairs_hook=_reject_duplicate_keys,
                    parse_constant=_reject_nonfinite_constant,
                )
            except (UnicodeDecodeError, json.JSONDecodeError) as error:
                raise ProtocolError("INVALID_MESSAGE", "frame is not valid UTF-8 JSON") from error
            if not isinstance(message, dict):
                raise ProtocolError("INVALID_MESSAGE", "JSON frame root must be an object")
            self._messages.append(message)

    def pop(self) -> dict[str, Any] | None:
        return self._messages.popleft() if self._messages else None

    @property
    def has_partial_frame(self) -> bool:
        return bool(self._buffer)

    def finish(self) -> None:
        if self._buffer:
            raise ProtocolError("INVALID_MESSAGE", "truncated frame")


def encode_frame(message: dict[str, Any], max_frame_bytes: int) -> bytes:
    try:
        payload = json.dumps(message, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode("utf-8")
    except (TypeError, ValueError) as error:
        raise ProtocolError("INVALID_MESSAGE", "message cannot be encoded as finite UTF-8 JSON") from error
    if not payload:
        raise ProtocolError("INVALID_MESSAGE", "zero-length frame")
    if len(payload) > max_frame_bytes:
        raise ProtocolError("INVALID_MESSAGE", "frame exceeds configured maximum")
    return struct.pack("!I", len(payload)) + payload


def recv_message(sock: Any, decoder: FrameDecoder, timeout_s: float) -> dict[str, Any]:
    deadline = time.monotonic() + timeout_s
    while True:
        message = decoder.pop()
        if message is not None:
            return message
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("incomplete-frame timeout")
        sock.settimeout(remaining)
        chunk = sock.recv(65536)
        if not chunk:
            decoder.finish()
            raise EOFError("connection closed")
        decoder.feed(chunk)


def validate_envelope(message: dict[str, Any], expected_type: str | None = None) -> None:
    if set(message) != set(COMMON_KEYS):
        raise ProtocolError("INVALID_MESSAGE", "message is missing common envelope members")
    if message["protocol"] != PROTOCOL:
        raise ProtocolError("INVALID_MESSAGE", "unsupported protocol identifier")
    version = message["protocol_version"]
    if not isinstance(version, str) or not re.fullmatch(r"[0-9]+\.[0-9]+", version):
        raise ProtocolError("INVALID_MESSAGE", "protocol_version must be major.minor")
    message_type = message["message_type"]
    if not isinstance(message_type, str) or message_type not in {"HELLO", "WELCOME", "STATE", "STATUS", "ERROR"}:
        raise ProtocolError("INVALID_MESSAGE", "unknown message_type")
    if expected_type is not None and message_type != expected_type:
        raise ProtocolError("INVALID_MESSAGE", f"expected {expected_type}")
    for key in ("message_id",):
        if not isinstance(message[key], str) or not message[key]:
            raise ProtocolError("INVALID_MESSAGE", f"{key} must be a non-empty string")
    for key in ("deployment_id", "vehicle_id", "bridge_run_id", "provider_session_id", "session_challenge"):
        value = message[key]
        if value is not None and (not isinstance(value, str) or not value):
            raise ProtocolError("INVALID_MESSAGE", f"{key} must be a non-empty string or null")
    sequence = message["source_sequence"]
    if sequence is not None and (isinstance(sequence, bool) or not isinstance(sequence, int) or sequence < 0):
        raise ProtocolError("INVALID_MESSAGE", "source_sequence must be an unsigned integer or null")
    for key in ("simulation_time_s",):
        value = message[key]
        if value is not None and (
            isinstance(value, bool) or not isinstance(value, (int, float))
            or not math.isfinite(value) or value < 0
        ):
            raise ProtocolError("INVALID_MESSAGE", f"{key} must be finite and non-negative or null")
    source_clock = message["source_monotonic_ns"]
    if source_clock is not None and (
        isinstance(source_clock, bool) or not isinstance(source_clock, int) or source_clock < 0
    ):
        raise ProtocolError("INVALID_MESSAGE", "source_monotonic_ns must be unsigned or null")
    if message["frame"] is not None and not isinstance(message["frame"], dict):
        raise ProtocolError("INVALID_MESSAGE", "frame must be an object or null")
    if not isinstance(message["payload"], dict):
        raise ProtocolError("INVALID_MESSAGE", "payload must be an object")


def make_envelope(message_type: str, message_id: str, config: DiagnosticConfig, **values: Any) -> dict[str, Any]:
    envelope = {
        "protocol": PROTOCOL,
        "protocol_version": PROTOCOL_VERSION,
        "message_type": message_type,
        "message_id": message_id,
        "deployment_id": None,
        "vehicle_id": None,
        "bridge_run_id": None,
        "provider_session_id": None,
        "session_challenge": None,
        "source_sequence": None,
        "simulation_time_s": None,
        "source_monotonic_ns": None,
        "frame": None,
        "payload": {},
    }
    envelope.update(values)
    return envelope
