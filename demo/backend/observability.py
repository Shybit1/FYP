"""Read-only run evidence and deterministic telemetry-source abstractions."""

from __future__ import annotations

import json
import re
import threading
from pathlib import Path
from typing import Any, Protocol

RUN_ID_PATTERN = re.compile(r"^[0-9]{8}T[0-9]{6}Z-[0-9a-f]{8}$")
MAX_EVENT_HISTORY = 500
EVENT_SCHEMA = "five_layer_observability_event.v1"
RUN_EVIDENCE_FILES = (
    "summary.json",
    "layer_events.json",
    "scenario_outputs.json",
    "telemetry_snapshot.json",
    "health_assessment.json",
)


class EvidenceError(ValueError):
    pass


class TelemetrySource(Protocol):
    @property
    def source_name(self) -> str: ...

    def snapshot(self) -> dict[str, Any]: ...


class DisabledTelemetrySource:
    source_name = "disabled"

    def snapshot(self) -> dict[str, Any]:
        return {
            "schema": "dashboard_telemetry_snapshot.v1",
            "connection_state": "DISCONNECTED",
            "source": self.source_name,
            "is_live": False,
            "available": False,
            "reason": "Live telemetry is disabled by default.",
            "fields": {},
        }


class DeterministicFakeTelemetrySource:
    source_name = "deterministic_fake"
    _states = (
        "CONNECTING",
        "CONNECTED",
        "STALE",
        "DATA INVALID",
        "CONNECTION LOST",
        "CONNECTED",
    )

    def __init__(self, canonical_snapshot: dict[str, Any]) -> None:
        self._canonical_snapshot = canonical_snapshot
        self._index = 0
        self._lock = threading.Lock()

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            state = self._states[min(self._index, len(self._states) - 1)]
            self._index += 1
        fields = self._canonical_snapshot.get("fields", {})
        if state in {"CONNECTING", "CONNECTION LOST"}:
            fields = {}
        elif state == "STALE":
            fields = {
                name: {**record, "status": "STALE", "reason": "DETERMINISTIC_FAKE_STALE"}
                for name, record in fields.items()
            }
        elif state == "DATA INVALID":
            fields = {
                name: {
                    **record,
                    "validity": "INVALID" if name == "latitude_deg" else record.get("validity"),
                    "reason": "DETERMINISTIC_FAKE_INVALID"
                    if name == "latitude_deg" else record.get("reason"),
                }
                for name, record in fields.items()
            }
        return {
            "schema": "dashboard_telemetry_snapshot.v1",
            "connection_state": state,
            "source": self.source_name,
            "is_live": False,
            "is_simulated": True,
            "available": state == "CONNECTED",
            "canonical_schema": self._canonical_snapshot.get("contract"),
            "sampled_at_epoch_ms": self._canonical_snapshot.get(
                "planning_state", {}
            ).get("sampled_at_epoch_ms"),
            "identity": self._canonical_snapshot.get("planning_state", {}).get("source"),
            "fields": fields,
            "reason": None if state == "CONNECTED" else state,
        }


def _read_json(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise EvidenceError(f"Unable to read valid evidence {path.name}: {error}") from error
    if not isinstance(value, dict):
        raise EvidenceError(f"Evidence root must be a JSON object: {path.name}")
    return value


def available_run_ids(root: Path) -> list[str]:
    if not root.is_dir():
        return []
    run_ids = []
    for path in root.iterdir():
        if (
            path.is_dir()
            and RUN_ID_PATTERN.fullmatch(path.name)
            and all((path / filename).is_file() for filename in RUN_EVIDENCE_FILES)
        ):
            try:
                load_run(root, path.name)
            except EvidenceError:
                continue
            run_ids.append(path.name)
    return sorted(run_ids, reverse=True)


def load_run(root: Path, run_id: str | None = None) -> dict[str, Any]:
    if run_id is None:
        ids = available_run_ids(root)
        if not ids:
            raise EvidenceError("No offline demo evidence is available.")
        run_id = ids[0]
    if not RUN_ID_PATTERN.fullmatch(run_id):
        raise EvidenceError("Invalid run ID.")
    run_dir = root / run_id
    summary = _read_json(run_dir / "summary.json")
    events_doc = _read_json(run_dir / "layer_events.json")
    outputs = _read_json(run_dir / "scenario_outputs.json")
    telemetry = _read_json(run_dir / "telemetry_snapshot.json")
    health = _read_json(run_dir / "health_assessment.json")
    if summary.get("run_id") != run_id or events_doc.get("run_id") != run_id:
        raise EvidenceError("Run evidence identity mismatch.")
    events = events_doc.get("events")
    if events_doc.get("schema") != "five_layer_observability_events.v1" or not isinstance(events, list):
        raise EvidenceError("Layer event evidence is malformed.")
    for event in events:
        if (
            not isinstance(event, dict)
            or event.get("schema") != EVENT_SCHEMA
            or event.get("run_id") != run_id
            or event.get("layer") not in {1, 2, 3, 4, 5}
            or not isinstance(event.get("scenario_id"), str)
            or not isinstance(event.get("timestamp_utc"), str)
        ):
            raise EvidenceError("Layer event identity or schema is malformed.")
    scenario_outputs = outputs.get("scenarios")
    if not isinstance(scenario_outputs, dict) or not scenario_outputs:
        raise EvidenceError("Scenario output evidence is malformed.")
    if any(
        not isinstance(output, dict)
        or output.get("run_id") != run_id
        or output.get("scenario_id") != scenario_id
        for scenario_id, output in scenario_outputs.items()
    ):
        raise EvidenceError("Scenario output identity mismatch.")
    if not isinstance(telemetry.get("fields"), dict) or not isinstance(health, dict):
        raise EvidenceError("Telemetry or health evidence is malformed.")
    return {
        "run_id": run_id,
        "directory": run_dir,
        "summary": summary,
        "events": events,
        "scenario_outputs": scenario_outputs,
        "telemetry_snapshot": telemetry,
        "health_assessment": health,
    }


def filter_events(
    events: list[dict[str, Any]],
    *,
    layer: str = "",
    status: str = "",
    query: str = "",
    limit: int = 100,
    since: str = "",
    until: str = "",
    errors_only: bool = False,
) -> dict[str, Any]:
    limit = min(max(int(limit), 1), MAX_EVENT_HISTORY)
    lowered = query.casefold()
    filtered = [
        event for event in events
        if (not layer or str(event.get("layer")) == layer)
        and (not status or str(event.get("status", "")).casefold() == status.casefold())
        and (not since or str(event.get("timestamp_utc", "")) >= since)
        and (not until or str(event.get("timestamp_utc", "")) <= until)
        and (
            not errors_only
            or str(event.get("status", "")).casefold()
            in {"error", "rejected", "expected_rejection", "critical", "failed"}
        )
        and (
            not lowered
            or lowered in json.dumps(event, sort_keys=True, ensure_ascii=False).casefold()
        )
    ]
    return {
        "events": filtered[:limit],
        "total": len(filtered),
        "truncated": len(filtered) > limit,
        "limit": limit,
    }


def build_layer_events(
    run_id: str,
    command: str,
    scenarios: list[dict[str, Any]],
    outputs: dict[str, dict[str, Any]],
    layer1_duration_ms: float,
) -> dict[str, Any]:
    definitions = (
        (1, "Input and mission processing", "build_cfr_from_command", "layer1"),
        (2, "Constraint validation", "validate_canonical_cfr_json", "layer2"),
        (3, "Adaptation and trajectory generation", "L2ToL3Adapter and TrajectoryGenerator", "layer3"),
        (4, "Canonical telemetry and execution adapter", "ArduPilotAdapter and canonical_state_from_telemetry", "layer4"),
        (5, "Advisory health assessment", "RuntimeAdvisoryAdapter", "layer5"),
    )
    events: list[dict[str, Any]] = []
    first_output = outputs[scenarios[0]["scenario"]]
    cfr = first_output["layer1"]["cfr"]
    events.append({
        "schema": EVENT_SCHEMA,
        "run_id": run_id,
        "correlation_id": cfr.get("command_id", run_id),
        "scenario_id": "shared_input",
        "layer": 1,
        "layer_name": "Input and mission processing",
        "event_id": f"{run_id}:shared_input:layer1",
        "timestamp_utc": first_output["observed_at_utc"],
        "input_summary": {"command": command, "source": "offline_command_fixture"},
        "operation": "build_cfr_from_command",
        "output_summary": {
            "command_id": cfr.get("command_id"),
            "intent": cfr.get("intent"),
            "constraint_count": len(cfr.get("constraints", [])),
            "canonical_cfr": cfr,
        },
        "status": first_output["layer1"]["status"],
        "reason_code": None,
        "duration_ms": layer1_duration_ms,
        "provenance": {
            "kind": "offline_input",
            "source": "production_execution_result",
            "details_ref": f"scenario_outputs.json#/{scenarios[0]['scenario']}/layer1",
        },
    })
    for scenario in scenarios:
        scenario_id = scenario["scenario"]
        output = outputs[scenario_id]
        for layer, name, operation, key in definitions[1:]:
            layer_data = output.get(key, {})
            if layer == 4 and scenario_id == "invalid_input":
                status = layer_data.get("status", "UNKNOWN")
                output_summary = {
                    "canonical_schema": layer_data.get("canonical_document", {}).get("contract"),
                    "adapter": layer_data.get("adapter"),
                    "execution_submitted": False,
                }
            elif layer == 5 and scenario_id == "invalid_input":
                status = layer_data.get("status", "NOT_ASSESSED")
                output_summary = layer_data
            else:
                status = layer_data.get("status", "UNKNOWN")
                if layer == 1:
                    output_summary = {
                        "command_id": layer_data.get("cfr", {}).get("command_id"),
                        "intent": layer_data.get("cfr", {}).get("intent"),
                        "constraint_count": len(layer_data.get("cfr", {}).get("constraints", [])),
                    }
                elif layer == 2:
                    output_summary = {
                        "command_id": layer_data.get("command_id"),
                        "vmp_id": layer_data.get("vmp_id"),
                        "reason_code": layer_data.get("reason_code"),
                        "constraint_results": layer_data.get("constraint_results", []),
                    }
                elif layer == 3:
                    output_summary = {
                        "intent": layer_data.get("mission_intent"),
                        "tcs_contract_version": layer_data.get("tcs_contract_version"),
                        "waypoint_count": len(layer_data.get("trajectory_points", [])),
                    }
                elif layer == 4:
                    output_summary = {
                        "adapter": layer_data.get("adapter"),
                        "transport": layer_data.get("transport"),
                        "canonical_schema": layer_data.get("canonical_document", {}).get("contract"),
                        "execution_id": layer_data.get("execution_id"),
                    }
                else:
                    scenario_assessment = layer_data.get("scenario_assessment", {})
                    assessment = scenario_assessment.get("assessment", {})
                    output_summary = {
                        "status": scenario_assessment.get("status", layer_data.get("status")),
                        "assessment_state": assessment.get("state"),
                        "recovery_established": assessment.get("recovery_established"),
                        "signal_count": len(assessment.get("signals", [])),
                    }
            timing_key = {
                1: None,
                2: "layer2_validation_ms",
                3: "layer3_total_ms",
                4: "layer4_execution_ms",
                5: "layer5_assessment_ms",
            }[layer]
            if layer == 4:
                stage_timings = output.get("timings", {})
                duration = sum(
                    stage_timings.get(key, 0.0) or 0.0
                    for key in ("layer4_connect_ms", "canonical_handoff_ms", "layer4_execution_ms")
                )
                if all(stage_timings.get(key) is None for key in (
                    "layer4_connect_ms", "canonical_handoff_ms", "layer4_execution_ms"
                )):
                    duration = None
            else:
                duration = output.get("timings", {}).get(timing_key) if timing_key else None
            reason_code = (
                layer_data.get("reason_code")
                or layer_data.get("failure", {}).get("code")
                or (output.get("layer2", {}).get("reason_code") if layer == 2 else None)
            )
            events.append({
                "schema": EVENT_SCHEMA,
                "run_id": run_id,
                "correlation_id": output.get("layer1", {}).get("cfr", {}).get("command_id", run_id),
                "scenario_id": scenario_id,
                "layer": layer,
                "layer_name": name,
                "event_id": f"{run_id}:{scenario_id}:layer{layer}",
                "timestamp_utc": output.get("observed_at_utc"),
                "input_summary": output.get("layer1", {}).get("cfr", {}) if layer == 1 else (
                    output.get(f"layer{layer - 1}", {}) if layer > 1 else {}
                ),
                "operation": operation,
                "output_summary": output_summary,
                "status": (
                    layer_data.get("scenario_assessment", {}).get("status", status)
                    if layer == 5 else status
                ),
                "reason_code": reason_code,
                "duration_ms": duration,
                "provenance": {
                    "kind": "offline_in_memory",
                    "source": "production_execution_result",
                    "details_ref": f"scenario_outputs.json#/{scenario_id}",
                },
            })
    return {
        "schema": "five_layer_observability_events.v1",
        "run_id": run_id,
        "max_events": MAX_EVENT_HISTORY,
        "truncated": len(events) > MAX_EVENT_HISTORY,
        "events": events[-MAX_EVENT_HISTORY:],
    }


def evidence_bundle(run: dict[str, Any], query: dict[str, Any]) -> dict[str, Any]:
    event_page = filter_events(
        run["events"],
        layer=str(query.get("layer", "")),
        status=str(query.get("status", "")),
        query=str(query.get("q", "")),
        limit=int(query.get("limit", 100)),
        since=str(query.get("since", "")),
        until=str(query.get("until", "")),
        errors_only=str(query.get("errors", "")).casefold() in {"1", "true", "yes"},
    )
    return {
        "run_id": run["run_id"],
        "summary": run["summary"],
        "events": event_page,
        "event_history": filter_events(
            run["events"], limit=MAX_EVENT_HISTORY
        ),
        "telemetry_snapshot": run["telemetry_snapshot"],
        "health_assessment": run["health_assessment"],
        "scenario_outputs": run["scenario_outputs"],
    }
