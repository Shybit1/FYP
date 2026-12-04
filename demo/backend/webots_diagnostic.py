"""Read-only Webots diagnostic telemetry client owned by the HTTP server."""

from __future__ import annotations

import copy
import math
import secrets
import socket
import sys
import threading
import time
import uuid
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
BRIDGE_MODULES = ROOT / "webots" / "controllers" / "bridge"
if str(BRIDGE_MODULES) not in sys.path:
    sys.path.insert(0, str(BRIDGE_MODULES))

from diagnostic_protocol import (  # noqa: E402
    FIELD_KEYS,
    OPTIONAL_FEATURES,
    PROTOCOL,
    PROTOCOL_VERSION,
    REQUIRED_FEATURES,
    ConfigurationError,
    DiagnosticConfig,
    FrameDecoder,
    ProtocolError,
    encode_frame,
    make_envelope,
    recv_message,
    validate_envelope,
)


_VALIDITY = {"VALID", "INVALID", "UNAVAILABLE", "REUSED"}
_PROVENANCE = {"sensor_derived", "simulator_world", "model_generated", "configured", "unavailable"}
_FIELD_UNITS = {
    "north_m": "m",
    "east_m": "m",
    "down_m": "m",
    "velocity_north_mps": "m/s",
    "velocity_east_mps": "m/s",
    "velocity_down_mps": "m/s",
    "heading_deg": "deg",
    "world_height_m": "m",
    "latitude_deg": "deg",
    "longitude_deg": "deg",
    "altitude_agl_m": "m",
    "altitude_amsl_m": "m",
    "ground_speed_mps": "m/s",
    "airspeed_mps": "m/s",
    "fuel_remaining_percent": "%",
}
_FIELD_CAPABILITIES = {
    "north_m": "local_ned_position",
    "east_m": "local_ned_position",
    "down_m": "local_ned_position",
    "velocity_north_mps": "local_ned_velocity",
    "velocity_east_mps": "local_ned_velocity",
    "velocity_down_mps": "local_ned_velocity",
    "heading_deg": "heading",
    "world_height_m": "local_ned_position",
    "latitude_deg": "geodetic_position",
    "longitude_deg": "geodetic_position",
    "altitude_agl_m": "altitude_agl",
    "altitude_amsl_m": "altitude_amsl",
    "ground_speed_mps": "local_ned_velocity",
    "airspeed_mps": "airspeed",
    "fuel_remaining_percent": "fuel_or_energy",
    "energy_state": "fuel_or_energy",
}


class DiagnosticProviderClient:
    """Reconnectable provider client with provider-owned receipt freshness."""

    def __init__(self, config: DiagnosticConfig) -> None:
        self.config = config
        self._lock = threading.RLock()
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self._socket: socket.socket | None = None
        self._status = "DISCONNECTED"
        self._reason_code: str | None = None
        self._detail: str | None = None
        self._session: dict[str, str] | None = None
        self._run_id: str | None = None
        self._watermark = -1
        self._last_sequence = -1
        self._last_simulation_time: float | None = None
        self._latest_fields: dict[str, Any] | None = None
        self._latest_message: dict[str, Any] | None = None
        self._received_monotonic: float | None = None
        self._received_epoch: float | None = None
        self._bridge_status: dict[str, Any] | None = None
        self._capabilities: dict[str, dict[str, bool]] | None = None
        self._backend: dict[str, str] | None = None

    @classmethod
    def from_env(cls, environ: dict[str, str] | None = None) -> "DiagnosticProviderClient":
        return cls(DiagnosticConfig.from_env(environ))

    def start(self) -> None:
        with self._lock:
            if self._thread is not None and self._thread.is_alive():
                return
            self._stop.clear()
            self._thread = threading.Thread(target=self._run, name="webots-diagnostic-client", daemon=True)
            self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        with self._lock:
            active = self._socket
            self._socket = None
            self._invalidate("DISCONNECTED", "PROVIDER_STOPPED", "provider stopped")
        if active is not None:
            try:
                active.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            active.close()
        thread = self._thread
        if thread is not None and thread is not threading.current_thread():
            thread.join(timeout=self.config.frame_timeout_s + 1.0)

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            if (
                self._received_monotonic is not None
                and time.monotonic() - self._received_monotonic > self.config.freshness_timeout_s
                and self._status in {"AVAILABLE_TELEMETRY", "INVALID_SAMPLE"}
            ):
                self._status = "STALE"
                self._reason_code = "RECEIPT_FRESHNESS_EXPIRED"
                self._detail = "No new accepted source sample arrived within the configured receipt-freshness interval"
            return copy.deepcopy({
                "provider_status": self._status,
                "reason_code": self._reason_code,
                "detail": self._detail,
                "available": self._status == "AVAILABLE_TELEMETRY",
                "planning_ready": False,
                "execution_authorized": False,
                "deployment_id": self.config.deployment_id,
                "vehicle_id": self.config.vehicle_id,
                "bridge_run_id": self._run_id,
                "provider_session_id": self._session["provider_session_id"] if self._session else None,
                "source_sequence": self._last_sequence if self._latest_message else None,
                "simulation_time_s": self._last_simulation_time,
                "provider_receive_monotonic_s": self._received_monotonic,
                "provider_receive_epoch_s": self._received_epoch,
                "frame": self._latest_message.get("frame") if self._latest_message else None,
                "capabilities": self._capabilities,
                "fields": self._latest_fields,
                "bridge_status": self._bridge_status,
            })

    def _set_status(self, status: str, reason_code: str | None = None, detail: str | None = None) -> None:
        with self._lock:
            self._status = status
            self._reason_code = reason_code
            self._detail = detail

    def _invalidate(self, status: str, reason_code: str, detail: str) -> None:
        self._status = status
        self._reason_code = reason_code
        self._detail = detail
        self._session = None
        self._run_id = None
        self._watermark = -1
        self._last_sequence = -1
        self._last_simulation_time = None
        self._latest_fields = None
        self._latest_message = None
        self._received_monotonic = None
        self._received_epoch = None
        self._bridge_status = None
        self._capabilities = None
        self._backend = None

    def _run(self) -> None:
        while not self._stop.is_set():
            try:
                self._run_connection()
            except (OSError, EOFError, TimeoutError, ProtocolError) as error:
                with self._lock:
                    if isinstance(error, ProtocolError):
                        status = (
                            "IDENTITY_MISMATCH"
                            if error.reason_code in {"IDENTITY_MISMATCH", "SESSION_MISMATCH"}
                            else "HANDSHAKE_REJECTED"
                            if self._run_id is None
                            else "INVALID_SAMPLE"
                        )
                    else:
                        status = "DISCONNECTED"
                    self._invalidate(status, getattr(error, "reason_code", "TRANSPORT_DISCONNECTED"), str(error))
            if not self._stop.is_set():
                self._stop.wait(self.config.reconnect_backoff_s)

    def _run_connection(self) -> None:
        self._set_status("CONNECTING")
        decoder = FrameDecoder(self.config.max_frame_bytes)
        session = {
            "provider_session_id": str(uuid.uuid4()),
            "session_challenge": secrets.token_urlsafe(32),
        }
        with self._lock:
            self._session = session
        connection = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        with self._lock:
            if self._stop.is_set():
                connection.close()
                return
            self._socket = connection
        try:
            connection.settimeout(self.config.handshake_timeout_s)
            connection.connect(("127.0.0.1", self.config.port))
            connection.settimeout(self.config.frame_timeout_s)
            hello = make_envelope(
                "HELLO",
                "provider-" + session["provider_session_id"],
                self.config,
                deployment_id=self.config.deployment_id,
                vehicle_id=self.config.vehicle_id,
                provider_session_id=session["provider_session_id"],
                session_challenge=session["session_challenge"],
                payload={
                    "preferred_protocol_version": PROTOCOL_VERSION,
                    "supported_protocol_versions": [PROTOCOL_VERSION],
                    "required_features": list(REQUIRED_FEATURES),
                    "optional_features": list(OPTIONAL_FEATURES),
                    "read_only": True,
                },
            )
            connection.sendall(encode_frame(hello, self.config.max_frame_bytes))
            deadline = time.monotonic() + self.config.handshake_timeout_s
            while time.monotonic() < deadline:
                welcome = recv_message(
                    connection,
                    decoder,
                    min(self.config.frame_timeout_s, max(0.001, deadline - time.monotonic())),
                )
                self._accept_welcome(welcome, session)
                break
            else:
                raise TimeoutError("handshake timeout")
            while not self._stop.is_set():
                message = recv_message(connection, decoder, self.config.frame_timeout_s)
                try:
                    self._accept_message(message)
                except ProtocolError as error:
                    if error.reason_code != "DUPLICATE_SAMPLE":
                        raise
        finally:
            with self._lock:
                if self._socket is connection:
                    self._socket = None
            connection.close()

    def _accept_welcome(self, message: dict[str, Any], session: dict[str, str]) -> None:
        validate_envelope(message, "WELCOME")
        if message["protocol_version"] != PROTOCOL_VERSION:
            raise ProtocolError("UNSUPPORTED_VERSION", "bridge selected an unsupported protocol version")
        payload = message["payload"]
        allowed_payload = {
            "accepted", "reason_code", "selected_protocol_version", "accepted_features",
            "rejected_features", "backend", "source_sequence_watermark", "capabilities",
        }
        if set(payload) != allowed_payload:
            raise ProtocolError("INVALID_MESSAGE", "WELCOME payload has missing or unknown members")
        if payload.get("accepted") is not True:
            reason = payload.get("reason_code", "SESSION_CONFIGURATION_INVALID")
            if not isinstance(reason, str) or reason not in {
                "UNSUPPORTED_VERSION", "UNSUPPORTED_REQUIRED_FEATURE", "IDENTITY_MISMATCH",
                "FRAME_CONFIGURATION_INVALID", "SESSION_CONFIGURATION_INVALID",
            }:
                raise ProtocolError("INVALID_MESSAGE", "WELCOME rejection reason_code is unknown")
            raise ProtocolError(str(reason), "bridge rejected diagnostic session")
        if message["deployment_id"] != self.config.deployment_id or message["vehicle_id"] != self.config.vehicle_id:
            raise ProtocolError("IDENTITY_MISMATCH", "bridge identity does not match provider configuration")
        if (
            message["provider_session_id"] != session["provider_session_id"]
            or message["session_challenge"] != session["session_challenge"]
        ):
            raise ProtocolError("SESSION_MISMATCH", "WELCOME did not echo the active session challenge")
        run_id = message["bridge_run_id"]
        watermark = message["source_sequence"]
        if not isinstance(run_id, str) or not run_id or isinstance(watermark, bool) or not isinstance(watermark, int):
            raise ProtocolError("INVALID_MESSAGE", "accepted WELCOME requires run ID and source sequence watermark")
        if payload.get("selected_protocol_version") != PROTOCOL_VERSION:
            raise ProtocolError("UNSUPPORTED_VERSION", "WELCOME selected an unsupported version")
        accepted = payload.get("accepted_features")
        rejected = payload.get("rejected_features")
        if not isinstance(accepted, list) or not all(isinstance(item, str) for item in accepted):
            raise ProtocolError("INVALID_MESSAGE", "WELCOME accepted_features must be a string array")
        if not isinstance(rejected, list) or not all(isinstance(item, str) for item in rejected):
            raise ProtocolError("INVALID_MESSAGE", "WELCOME rejected_features must be a string array")
        if not set(REQUIRED_FEATURES).issubset(accepted) or rejected:
            raise ProtocolError("UNSUPPORTED_REQUIRED_FEATURE", "bridge did not accept the required feature set")
        payload_watermark = payload.get("source_sequence_watermark")
        if (
            isinstance(payload_watermark, bool)
            or not isinstance(payload_watermark, int)
            or payload_watermark != watermark
        ):
            raise ProtocolError("INVALID_MESSAGE", "WELCOME watermark is inconsistent with its envelope")
        frame = message["frame"]
        if not isinstance(frame, dict) or frame != self.config.frame_metadata(run_id):
            raise ProtocolError("FRAME_CONFIGURATION_INVALID", "WELCOME frame metadata differs from configured frame")
        backend = payload.get("backend")
        if (
            not isinstance(backend, dict)
            or set(backend) != {"name", "version"}
            or not isinstance(backend.get("name"), str)
            or backend["name"] not in {"kinematic", "pid"}
            or not isinstance(backend.get("version"), str)
            or not backend["version"]
        ):
            raise ProtocolError("INVALID_MESSAGE", "WELCOME backend identity is missing or unsupported")
        capabilities = payload.get("capabilities")
        expected_capabilities = {
            "local_ned_position", "local_ned_velocity", "heading", "geodetic_position",
            "altitude_agl", "altitude_amsl", "airspeed", "fuel_or_energy",
        }
        if not isinstance(capabilities, dict) or set(capabilities) != expected_capabilities:
            raise ProtocolError("INVALID_MESSAGE", "WELCOME capabilities are incomplete")
        for capability in capabilities.values():
            if (
                not isinstance(capability, dict)
                or set(capability) != {"supported", "configured"}
                or not isinstance(capability["supported"], bool)
                or not isinstance(capability["configured"], bool)
            ):
                raise ProtocolError("INVALID_MESSAGE", "WELCOME capability metadata is malformed")
        with self._lock:
            self._run_id = run_id
            self._watermark = watermark
            self._last_sequence = watermark
            self._last_simulation_time = None
            self._status = "AWAITING_VALID_SAMPLE"
            self._reason_code = None
            self._detail = None
            self._capabilities = copy.deepcopy(capabilities)
            self._backend = copy.deepcopy(backend)

    def _accept_message(self, message: dict[str, Any]) -> None:
        validate_envelope(message)
        kind = message["message_type"]
        if kind not in {"STATE", "STATUS", "ERROR"}:
            raise ProtocolError("INVALID_MESSAGE", "unexpected message type after WELCOME")
        with self._lock:
            session = self._session
            run_id = self._run_id
        if session is None or run_id is None:
            raise ProtocolError("SESSION_MISMATCH", "message arrived without an accepted session")
        if (
            message["deployment_id"] != self.config.deployment_id
            or message["vehicle_id"] != self.config.vehicle_id
            or message["bridge_run_id"] != run_id
            or message["provider_session_id"] != session["provider_session_id"]
            or message["session_challenge"] != session["session_challenge"]
            or message["protocol_version"] != PROTOCOL_VERSION
        ):
            raise ProtocolError("IDENTITY_MISMATCH", "message identity/session differs from accepted WELCOME")
        if message["frame"] != self.config.frame_metadata(run_id):
            raise ProtocolError("FRAME_CONFIGURATION_INVALID", "message frame metadata differs from session")
        if kind == "STATE":
            self._accept_state(message)
        elif kind == "STATUS":
            payload = message["payload"]
            if (
                set(payload) != {
                    "status_code", "observed", "evidence_source", "details",
                    "observed_at_simulation_time_s",
                }
                or payload.get("observed") is not True
                or not isinstance(payload.get("status_code"), str)
                or payload["status_code"] not in {
                    "SIMULATOR_PAUSED", "SIMULATOR_RESET", "BACKEND_UNAVAILABLE", "SAMPLE_INVALID",
                }
                or not isinstance(payload.get("evidence_source"), str)
                or not payload["evidence_source"]
                or not isinstance(payload.get("details"), str)
                or (
                    payload["observed_at_simulation_time_s"] is not None
                    and (
                        isinstance(payload["observed_at_simulation_time_s"], bool)
                        or not isinstance(payload["observed_at_simulation_time_s"], (int, float))
                        or not math.isfinite(payload["observed_at_simulation_time_s"])
                    )
                )
                or payload.get("observed_at_simulation_time_s") != message["simulation_time_s"]
            ):
                raise ProtocolError("INVALID_MESSAGE", "STATUS must contain an observed bridge status")
            with self._lock:
                self._bridge_status = copy.deepcopy(payload)
        elif kind == "ERROR":
            payload = message["payload"]
            if (
                set(payload) != {"reason_code", "details", "retryable"}
                or not isinstance(payload.get("reason_code"), str)
                or payload["reason_code"] not in {
                    "INVALID_MESSAGE", "UNSUPPORTED_VERSION", "UNSUPPORTED_REQUIRED_FEATURE",
                    "IDENTITY_MISMATCH", "SESSION_MISMATCH", "FRAME_CONFIGURATION_INVALID",
                    "SEQUENCE_REJECTED", "SIMULATION_TIME_REWIND", "INTERNAL_PROTOCOL_ERROR",
                }
                or not isinstance(payload.get("retryable"), bool)
                or not isinstance(payload.get("details"), str)
            ):
                raise ProtocolError("INVALID_MESSAGE", "ERROR payload is malformed")
            raise ProtocolError(payload["reason_code"], payload["details"])

    def _accept_state(self, message: dict[str, Any]) -> None:
        sequence = message["source_sequence"]
        sim_time = message["simulation_time_s"]
        if isinstance(sequence, bool) or not isinstance(sequence, int) or sequence <= self._last_sequence:
            if sequence == self._last_sequence:
                raise ProtocolError("DUPLICATE_SAMPLE", "duplicate source sequence")
            raise ProtocolError("SEQUENCE_REJECTED", "source sequence reset or moved backwards")
        if self._last_simulation_time is not None and sim_time < self._last_simulation_time:
            raise ProtocolError("SIMULATION_TIME_REWIND", "simulation time moved backwards within a bridge run")
        if self._last_simulation_time is not None and sim_time == self._last_simulation_time:
            raise ProtocolError("DUPLICATE_SAMPLE", "simulation time did not advance")
        payload = message["payload"]
        allowed_payload = {"backend", "fields", "command_correlations"}
        if set(payload) not in ({"backend", "fields"}, allowed_payload):
            raise ProtocolError("INVALID_MESSAGE", "STATE payload has missing or unknown members")
        backend = payload.get("backend")
        if (
            not isinstance(backend, dict)
            or set(backend) != {"name", "version"}
            or not isinstance(backend.get("name"), str)
            or backend["name"] not in {"kinematic", "pid"}
            or not isinstance(backend.get("version"), str)
            or not backend["version"]
        ):
            raise ProtocolError("INVALID_MESSAGE", "STATE backend identity is missing or unsupported")
        if backend != self._backend:
            raise ProtocolError("IDENTITY_MISMATCH", "STATE backend differs from accepted WELCOME")
        if "command_correlations" in payload:
            correlations = payload["command_correlations"]
            if (
                not isinstance(correlations, dict)
                or set(correlations) != {"active_command_id", "active_sequence_id"}
                or any(
                    value is not None and (not isinstance(value, str) or not value)
                    for value in correlations.values()
                )
            ):
                raise ProtocolError("INVALID_MESSAGE", "diagnostic command correlations are malformed")
        fields = payload.get("fields")
        if not isinstance(fields, dict) or set(fields) != set(FIELD_KEYS):
            raise ProtocolError("INVALID_MESSAGE", "STATE must contain every defined field exactly once")
        any_current_valid = False
        for key in FIELD_KEYS:
            record = fields[key]
            if not isinstance(record, dict):
                raise ProtocolError("INVALID_MESSAGE", f"{key} field record must be an object")
            required = {
                "value", "unit", "reference", "validity", "provenance",
                "source_sequence", "source_simulation_time_s", "diagnostic_raw_value",
            }
            if set(record) != required:
                raise ProtocolError("INVALID_MESSAGE", f"{key} field record has missing or unknown members")
            validity = record["validity"]
            provenance = record["provenance"]
            if not isinstance(validity, str) or validity not in _VALIDITY or not isinstance(provenance, dict):
                raise ProtocolError("INVALID_MESSAGE", f"{key} has invalid validity/provenance metadata")
            if (
                not isinstance(provenance.get("kind"), str)
                or provenance["kind"] not in _PROVENANCE
                or provenance.get("backend") != backend["name"]
                or not isinstance(provenance.get("source_id"), str)
                or not provenance["source_id"]
                or set(provenance) != {"kind", "backend", "source_id"}
            ):
                raise ProtocolError("INVALID_MESSAGE", f"{key} provenance is incomplete or inconsistent")
            value = record["value"]
            source_sequence = record["source_sequence"]
            source_time = record["source_simulation_time_s"]
            if validity == "UNAVAILABLE":
                if key == "energy_state" and provenance["kind"] != "unavailable":
                    raise ProtocolError("INVALID_MESSAGE", "energy_state must remain unavailable in this profile")
                if any(record[field] is not None for field in (
                    "value", "unit", "reference", "source_sequence",
                    "source_simulation_time_s", "diagnostic_raw_value",
                )):
                    raise ProtocolError("INVALID_MESSAGE", f"{key} unavailable record must be null")
                if provenance["kind"] != "unavailable":
                    raise ProtocolError("INVALID_MESSAGE", f"{key} unavailable provenance must be explicit")
            elif validity == "INVALID":
                if (
                    key == "energy_state"
                    or value is not None
                    or record["unit"] != _FIELD_UNITS.get(key)
                    or not isinstance(record["reference"], str)
                    or not record["reference"]
                    or isinstance(source_sequence, bool)
                    or not isinstance(source_sequence, int)
                    or source_sequence != sequence
                    or isinstance(source_time, bool)
                    or not isinstance(source_time, (int, float))
                    or source_time != sim_time
                    or provenance["kind"] == "unavailable"
                    or record["reference"] != self._expected_reference(key)
                ):
                    raise ProtocolError("INVALID_MESSAGE", f"{key} invalid record must have null value and current source reference")
            elif validity == "VALID":
                if key == "energy_state":
                    raise ProtocolError("INVALID_MESSAGE", "energy_state semantics are not defined by this profile")
                if (
                    isinstance(value, bool) or not isinstance(value, (int, float))
                    or not math.isfinite(value) or not isinstance(record["unit"], str)
                    or not record["unit"] or not isinstance(record["reference"], str)
                    or not record["reference"]
                    or isinstance(source_sequence, bool)
                    or not isinstance(source_sequence, int)
                    or source_sequence != sequence
                    or isinstance(source_time, bool)
                    or not isinstance(source_time, (int, float))
                    or not math.isfinite(source_time)
                    or source_time != sim_time
                    or provenance["kind"] == "unavailable"
                    or record["unit"] != _FIELD_UNITS.get(key)
                    or record["reference"] != self._expected_reference(key)
                ):
                    raise ProtocolError("INVALID_MESSAGE", f"{key} valid record is malformed or not current")
                if key == "latitude_deg" and not -90 <= value <= 90:
                    raise ProtocolError("INVALID_MESSAGE", "latitude_deg is out of range")
                if key == "longitude_deg" and not -180 <= value <= 180:
                    raise ProtocolError("INVALID_MESSAGE", "longitude_deg is out of range")
                if key in {"ground_speed_mps", "airspeed_mps"} and value < 0:
                    raise ProtocolError("INVALID_MESSAGE", f"{key} must be non-negative")
                if key == "fuel_remaining_percent" and not 0 <= value <= 100:
                    raise ProtocolError("INVALID_MESSAGE", "fuel_remaining_percent must be in [0, 100]")
                if key == "heading_deg" and not 0 <= value < 360:
                    raise ProtocolError("INVALID_MESSAGE", "heading_deg must be in [0, 360)")
                capability = self._capabilities.get(_FIELD_CAPABILITIES[key], {}) if self._capabilities else {}
                if capability.get("supported") is not True or capability.get("configured") is not True:
                    raise ProtocolError("INVALID_MESSAGE", f"{key} is valid without a negotiated source capability")
                any_current_valid = True
            else:
                if (
                    key == "energy_state"
                    or isinstance(value, bool) or not isinstance(value, (int, float))
                    or not math.isfinite(value) or not isinstance(source_sequence, int)
                    or isinstance(source_sequence, bool) or source_sequence >= sequence
                    or source_sequence < 0
                    or not isinstance(source_time, (int, float)) or isinstance(source_time, bool)
                    or not math.isfinite(source_time) or source_time > sim_time
                    or not isinstance(record["unit"], str) or not record["unit"]
                    or not isinstance(record["reference"], str) or not record["reference"]
                    or provenance["kind"] == "unavailable"
                    or record["unit"] != _FIELD_UNITS.get(key)
                    or record["reference"] != self._expected_reference(key)
                ):
                    raise ProtocolError("INVALID_MESSAGE", f"{key} reused record lacks its original source reference")
        with self._lock:
            self._last_sequence = sequence
            self._last_simulation_time = sim_time
            self._latest_message = copy.deepcopy(message)
            self._latest_fields = copy.deepcopy(fields)
            if any_current_valid:
                self._received_monotonic = time.monotonic()
                self._received_epoch = time.time()
                self._status = "AVAILABLE_TELEMETRY"
                self._reason_code = None
                self._detail = None
            else:
                self._status = "INVALID_SAMPLE"
                self._reason_code = "NO_CURRENT_VALID_FIELD"
                self._detail = "Sample contains no current VALID diagnostic field"

    def _expected_reference(self, key: str) -> str | None:
        if key in {
            "north_m", "east_m", "down_m", "velocity_north_mps",
            "velocity_east_mps", "velocity_down_mps",
        }:
            return f"local_ned:{self.config.local_frame_id}"
        if key in {"heading_deg", "ground_speed_mps"}:
            return "simulator-local-unverified-north"
        return None
