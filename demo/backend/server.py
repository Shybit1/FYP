#!/usr/bin/env python3
"""Thin HTTP bridge for the frozen Layer 1 -> Layer 3 pipeline."""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import uuid
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import unquote

if __package__:
    from .planning_state import (
        PlanningStateConfig,
        PlanningStateRejected,
        build_canonical_planning_state,
        build_planning_state,
        build_sitl_canonical_planning_state,
        sitl_required_fields_for_mission,
    )
    from .ardupilot_sitl import read_sitl_telemetry_snapshot
    from .webots_diagnostic import DiagnosticProviderClient
    from .dashboard_server import DashboardService
else:
    from planning_state import (
        PlanningStateConfig,
        PlanningStateRejected,
        build_canonical_planning_state,
        build_planning_state,
        build_sitl_canonical_planning_state,
        sitl_required_fields_for_mission,
    )
    from ardupilot_sitl import read_sitl_telemetry_snapshot
    from webots_diagnostic import DiagnosticProviderClient
    from dashboard_server import DashboardService

ROOT = Path(__file__).resolve().parents[2]
NORMALIZER = ROOT / "CNL-Normalizer-main"
FRONTEND = ROOT / "demo" / "frontend"
BACKEND = ROOT / "demo" / "backend"
RUNNER = BACKEND / "mission_runner"
RUNNER_SOURCE = BACKEND / "mission_runner.cpp"
BUILD_SCRIPT = BACKEND / "build_runner.sh"
CORE_LIB = ROOT / "CFR-Validator-main" / "build" / "src" / "libcfr_validator_impl.a"
ADAPTER_MODES = {
    "webots_simple": "kinematic simulation, no flight dynamics",
    "ardupilot_sitl": "ArduPilot SITL (fail-closed adapter)",
    "demo_synthetic": "Synthetic demo state (no live telemetry)",
    "offline_software": "Offline software mission (mock Layer 4; no sockets)",
}
TEST_HOOKS_ENABLED = os.environ.get("MISSION_CONSOLE_ENABLE_TEST_HOOKS") == "1"
IN_MEMORY_ACCEPTANCE_MODE = "in_memory_acceptance"
OFFLINE_IN_MEMORY_MODE = "offline_in_memory"
ADAPTER_MODES[OFFLINE_IN_MEMORY_MODE] = (
    "Offline production pipeline with in-memory Layer 4 transport; no sockets"
)
FIVE_LAYER_HARNESS = Path(os.environ.get(
    "MISSION_CONSOLE_FIVE_LAYER_HARNESS",
    str(ROOT / "CFR-Validator-main" / "build" / "harness_offline" / "tests" / "unit" / "five_layer_functional_harness"),
))
if TEST_HOOKS_ENABLED:
    ADAPTER_MODES[IN_MEMORY_ACCEPTANCE_MODE] = (
        "Test-only production pipeline with in-memory Layer 4 transport"
    )
STATUS_LOCK = threading.RLock()
EXECUTION_RECORDS: dict[str, dict[str, Any]] = {}
STATUS_DIRECTORY = Path(tempfile.gettempdir()) / "mission-console-status"
STATUS_NAMESPACE = uuid.uuid4().hex
DIAGNOSTIC_PROVIDER: DiagnosticProviderClient | None = None
DIAGNOSTIC_CONFIGURATION_STATUS: dict[str, Any] = {
    "provider_status": "CONFIGURATION_MISSING",
    "reason_code": "CONFIGURATION_MISSING",
    "detail": "Provider settings are not configured",
    "available": False,
    "planning_ready": False,
    "execution_authorized": False,
}
sys.path.insert(0, str(NORMALIZER))

from cfr_builder.errors import CFRBuildError  # noqa: E402
from cfr_builder.pipeline import build_cfr_from_command  # noqa: E402


PRESETS = [
    {"label": "Altitude", "command": "CLIMB TO 100 METERS AGL"},
    {"label": "Waypoint", "command": "GO TO WAYPOINT ALPHA"},
    {"label": "Loiter", "command": "LOITER AT 100 METERS AGL FOR 30 SECONDS"},
    {"label": "Formation", "command": "FORMATION WEDGE"},
    {"label": "Missing frame", "command": "CLIMB TO 100 METERS"},
]
DASHBOARD_SERVICE = DashboardService()


def ensure_runner() -> None:
    if not RUNNER.exists():
        subprocess.run(["bash", str(BUILD_SCRIPT)], check=True, cwd=ROOT)
        return

    source_times = [RUNNER_SOURCE.stat().st_mtime]
    if BUILD_SCRIPT.exists():
        source_times.append(BUILD_SCRIPT.stat().st_mtime)
    if CORE_LIB.exists():
        source_times.append(CORE_LIB.stat().st_mtime)

    if RUNNER.stat().st_mtime < max(source_times):
        subprocess.run(["bash", str(BUILD_SCRIPT)], check=True, cwd=ROOT)


def layer1_failure(command: str, error: CFRBuildError, execution_id: str, adapter_mode: str) -> dict[str, Any]:
    return {
        "execution_id": execution_id,
        "command": command,
        "adapter_mode": adapter_mode,
        "mode_label": ADAPTER_MODES[adapter_mode],
        "presets": PRESETS,
        "context": {"kind": "simulated_runtime_context", "label": "Demo-only deterministic context"},
        "layer1": {
            "status": "REJECTED",
            "failure": {"code": error.code, "message": error.message, "stage": "layer1"},
        },
        "layer2": {"status": "NOT_EXECUTED"},
        "layer3": {"status": "NOT_EXECUTED"},
    }


def webots_telemetry_snapshot() -> dict[str, Any]:
    snapshot = (
        DIAGNOSTIC_PROVIDER.snapshot()
        if DIAGNOSTIC_PROVIDER is not None
        else DIAGNOSTIC_CONFIGURATION_STATUS
    )
    if not isinstance(snapshot, dict):
        raise PlanningStateRejected("TELEMETRY_SNAPSHOT_INVALID: provider snapshot is not an object")
    return snapshot


def webots_execution_preflight(snapshot: dict[str, Any] | None = None) -> dict[str, Any] | None:
    if snapshot is None:
        snapshot = webots_telemetry_snapshot()
    if snapshot.get("available") is True:
        return None
    reason_code = str(snapshot.get("reason_code") or "WEBOTS_TELEMETRY_UNAVAILABLE")
    detail = str(snapshot.get("detail") or "Webots telemetry is unavailable or stale")
    return {
        "code": reason_code,
        "message": f"{reason_code}: {detail}",
    }


def planning_state_status() -> dict[str, Any]:
    config_json = os.environ.get("MISSION_CONSOLE_PLANNING_STATE_CONFIG")
    if not config_json:
        return {
            "planning_ready": False,
            "reason_code": "PLANNING_CONFIGURATION_MISSING",
            "detail": "MISSION_CONSOLE_PLANNING_STATE_CONFIG is not configured",
            "planning_state": None,
        }
    try:
        config = PlanningStateConfig.from_dict(json.loads(config_json))
        snapshot = DIAGNOSTIC_PROVIDER.snapshot() if DIAGNOSTIC_PROVIDER is not None else DIAGNOSTIC_CONFIGURATION_STATUS
        state = build_planning_state(snapshot, config)
    except (json.JSONDecodeError, PlanningStateRejected) as error:
        return {
            "planning_ready": False,
            "reason_code": error.reason_code
            if isinstance(error, PlanningStateRejected)
            else "PLANNING_CONFIGURATION_INVALID",
            "detail": str(error),
            "planning_state": None,
        }
    return {
        "planning_ready": True,
        "reason_code": "PLANNING_STATE_READY",
        "detail": "Truthful planning state available; execution remains disabled",
        "planning_state": state,
    }


def configured_canonical_planning_state(snapshot: dict[str, Any] | None = None) -> dict[str, Any]:
    config_json = os.environ.get("MISSION_CONSOLE_PLANNING_STATE_CONFIG")
    if not config_json:
        raise PlanningStateRejected(
            "MISSION_CONSOLE_PLANNING_STATE_CONFIG is not configured",
            reason_code="PLANNING_CONFIGURATION_MISSING",
        )
    try:
        config = PlanningStateConfig.from_dict(json.loads(config_json))
        if snapshot is None:
            snapshot = webots_telemetry_snapshot()
        return build_canonical_planning_state(snapshot, config)
    except json.JSONDecodeError as error:
        raise PlanningStateRejected(
            f"PLANNING_CONFIGURATION_INVALID: {error}",
            reason_code="PLANNING_CONFIGURATION_INVALID",
        ) from error
    except PlanningStateRejected as error:
        raise PlanningStateRejected(
            f"{error.reason_code}: {error}",
            reason_code=error.reason_code,
        ) from error


def configured_sitl_canonical_planning_state(cfr: dict[str, Any]) -> dict[str, Any]:
    snapshot = read_sitl_telemetry_snapshot()
    return build_sitl_canonical_planning_state(
        snapshot,
        expected_system_id=1,
        expected_component_id=1,
        required_fields=sitl_required_fields_for_mission(cfr),
    )


def _now_ms() -> int:
    return int(time.time() * 1000)


def _duration_ms(start_ns: int, end_ns: int | None = None) -> float:
    end_value = time.perf_counter_ns() if end_ns is None else end_ns
    return (end_value - start_ns) / 1_000_000.0


def _latency_stage(duration_ms: float | None, status: str, category: str) -> dict[str, Any]:
    return {
        "duration_ms": duration_ms,
        "clock_domain": "time.perf_counter",
        "category": category,
        "status": status,
    }


def _not_assessed_layer5(reason: str = "Layer 5 runtime output was not emitted") -> dict[str, Any]:
    return {
        "schema": "layer5_advisory_assessment.v1",
        "status": "NOT_ASSESSED",
        "reason": reason,
        "authority": "ADVISORY_ONLY",
    }


def _layer4_observability(
    adapter_mode: str,
    bridge: dict[str, Any] | None,
    canonical_document: dict[str, Any] | None,
) -> dict[str, Any]:
    bridge = bridge if isinstance(bridge, dict) else {}
    flight = bridge.get("flight_execution")
    timing_document = bridge.get("timings")
    timings = timing_document.get("stages", {}) if isinstance(timing_document, dict) else {}
    if not isinstance(timings, dict):
        timings = {}
    canonical = canonical_document if isinstance(canonical_document, dict) else None
    fields = canonical.get("fields") if canonical is not None else None
    if not isinstance(fields, dict):
        fields = {}

    implementation = {
        "webots_simple": "WebotsAdapter",
        "ardupilot_sitl": "ArduPilotAdapter",
        "demo_synthetic": "WebotsAdapter",
        IN_MEMORY_ACCEPTANCE_MODE: "ArduPilotAdapter",
        OFFLINE_IN_MEMORY_MODE: "ArduPilotAdapter",
    }.get(adapter_mode, "UNKNOWN")
    transport_kind = {
        "webots_simple": "Webots simulation adapter; transport details are not emitted",
        "ardupilot_sitl": "MavlinkArduPilotTransport",
        "demo_synthetic": "Webots simulation adapter with explicit synthetic planning state",
        IN_MEMORY_ACCEPTANCE_MODE: "In-memory fake transport; no sockets",
        OFFLINE_IN_MEMORY_MODE: "In-memory fake transport; no sockets",
    }.get(adapter_mode, "UNKNOWN")

    return {
        "status": flight.get("status", "NOT_EXECUTED") if isinstance(flight, dict) else "NOT_EXECUTED",
        "adapter": {
            "mode": adapter_mode,
            "implementation": implementation,
            "mode_label": bridge.get("mode_label", ADAPTER_MODES.get(adapter_mode, "Unknown adapter")),
        },
        "transport": {
            "kind": transport_kind,
            "status": "NOT_EXPOSED_BY_ADAPTER",
            "configuration": "Sensitive transport configuration is not included.",
        },
        "adapter_lifecycle": {
            "connection": timings.get("adapter_connect", {"status": "NOT_REPORTED"}),
            "preparation": timings.get("adapter_prepare", {"status": "NOT_REPORTED"}),
            "submission": timings.get("adapter_submit", {"status": "NOT_REPORTED"}),
            "mission_execution": flight if isinstance(flight, dict) else {
                "status": "NOT_EXECUTED",
                "reason": "Layer 2 or Layer 3 did not produce an executable TCS.",
            },
            "transitions": flight.get("transitions", []) if isinstance(flight, dict) else [],
            "readback": {
                "status": "UNKNOWN",
                "reason": "No mission read-back result is emitted by this console execution path.",
            },
            "verification": {
                "status": "UNKNOWN",
                "reason": "No mission verification result is emitted by this console execution path.",
            },
        },
        "telemetry": {
            "status": "AVAILABLE" if canonical is not None else "UNAVAILABLE",
            "fields": fields,
            "reason": None if canonical is not None else (
                "Synthetic demo state is not canonical Layer 4 telemetry evidence."
                if adapter_mode in {"demo_synthetic", "offline_software"}
                else "No canonical Layer 4 state was emitted for this execution."
            ),
        },
        "canonical_state": {
            "status": "AVAILABLE" if canonical is not None else "UNAVAILABLE",
            "contract": canonical.get("contract") if canonical is not None else None,
            "document": canonical,
            "reason": None if canonical is not None else (
                "Synthetic demo state is not canonical Layer 4 telemetry evidence."
                if adapter_mode in {"demo_synthetic", "offline_software"}
                else "No canonical Layer 4 state was emitted for this execution."
            ),
        },
    }


def _execute_in_memory_acceptance(
    command: str,
    cfr: dict[str, Any],
    execution_id: str,
    scenario: str,
    scenario_id: str,
    signal_id: str,
    adapter_mode: str = IN_MEMORY_ACCEPTANCE_MODE,
) -> tuple[dict[str, Any], dict[str, Any]]:
    if not FIVE_LAYER_HARNESS.is_file():
        raise RuntimeError(
            f"Production five-layer in-memory harness is unavailable: {FIVE_LAYER_HARNESS}"
        )
    request = {
        "cfr": cfr,
        "scenario": scenario,
        "scenario_id": scenario_id,
        "signal_id": signal_id,
        "transport": "in_memory",
        "run_id": execution_id,
    }
    started_ns = time.perf_counter_ns()
    completed = subprocess.run(
        [str(FIVE_LAYER_HARNESS)],
        input=json.dumps(request),
        capture_output=True,
        text=True,
        cwd=ROOT,
        timeout=15,
        check=False,
    )
    duration_ms = _duration_ms(started_ns)
    if not completed.stdout.strip():
        raise RuntimeError(
            completed.stderr.strip() or "Production five-layer harness returned no output"
        )
    harness_result = json.loads(completed.stdout.strip().splitlines()[-1])
    if completed.returncode != 0 or harness_result.get("status") not in {
        "SUCCESS", "EXPECTED_REJECTION"
    }:
        raise RuntimeError(
            harness_result.get("reason")
            or completed.stderr.strip()
            or "Production five-layer harness failed"
        )

    layer4_output = harness_result.get("layer4", {})
    if layer4_output.get("status") in {"CANONICAL_REJECTED", "TELEMETRY_REJECTED"}:
        rejection_reason = layer4_output.get("rejection_reason", "Canonical state was rejected")
        layer5_advisory = harness_result.get("layer5", {
            "status": "NOT_ASSESSED",
            "reason": "Layer 4 rejected the telemetry before emitting canonical state",
        })
        input_quality = layer4_output.get("telemetry_input", {})
        flight_execution = {
            "status": "REJECTED",
            "adapter_mode": adapter_mode,
            "mode_label": ADAPTER_MODES[adapter_mode],
            "rejection_reason": rejection_reason,
            "stages": {
                name: {"status": "NOT_REACHED"}
                for name in (
                    "generated", "submitted", "acknowledged", "executing",
                    "completed", "failed", "unknown",
                )
            },
        }
        result = {
            "execution_id": execution_id,
            "run_id": execution_id,
            "scenario_id": scenario_id,
            "correlation_id": cfr.get("command_id", execution_id),
            "command": command,
            "adapter_mode": adapter_mode,
            "mode_label": ADAPTER_MODES[adapter_mode],
            "presets": PRESETS,
            "status": "REJECTED",
            "layer1": {"status": "SUCCESS", "cfr": harness_result["layer1"]["cfr"]},
            "layer2": {"status": "NOT_EXECUTED", "vmp": None},
            "layer3": {"status": "NOT_EXECUTED", "mission": None, "tcs": None},
            "flight_execution": flight_execution,
            "layer4": {
                "status": layer4_output["status"],
                "adapter": {
                    "mode": adapter_mode,
                    "implementation": layer4_output.get("adapter", "ArduPilotAdapter"),
                    "mode_label": ADAPTER_MODES[adapter_mode],
                },
                "transport": {
                    "kind": layer4_output.get("transport", "in-memory fake; no sockets"),
                    "status": "IN_MEMORY_ONLY",
                    "configuration": "No network or socket transport is used.",
                },
                "telemetry": {
                    "status": "UNAVAILABLE",
                    "fields": {},
                    "reason": (
                        f"{input_quality.get('signal_id', 'signal')} is "
                        f"{input_quality.get('quality', 'INVALID')} at "
                        f"{input_quality.get('boundary', 'Layer 4 input')}; rejected at "
                        f"{input_quality.get('rejection_stage', 'Layer 4')}: {rejection_reason}"
                    ),
                },
                "canonical_state": {
                    "status": "UNAVAILABLE",
                    "contract": None,
                    "document": None,
                    "reason": rejection_reason,
                },
                "adapter_lifecycle": {
                    "connection": {"status": "SUCCEEDED"},
                    "preparation": {"status": "NOT_REACHED", "reason": rejection_reason},
                    "submission": {"status": "NOT_REACHED", "reason": rejection_reason},
                    "mission_execution": flight_execution,
                    "readback": {"status": "NOT_APPLICABLE"},
                    "verification": {"status": "NOT_APPLICABLE"},
                },
            },
            "layer5_advisory": layer5_advisory,
            "acceptance_evidence": {
                "schema": harness_result.get("schema"),
                "scenario": scenario,
                "scenario_id": harness_result.get("scenario_id"),
                "transport": harness_result.get("transport"),
                "canonical_state_is_layer4_output": False,
                "layer5_received_canonical_state": False,
                "layer4_input_quality": input_quality,
                "fault_injection_boundary": (
                    "Layer 4 in-memory transport input; canonical state rejected before Layer 5"
                ),
                "no_actuator_commands_or_flight_control_outputs": (
                    harness_result.get("no_actuator_commands_or_flight_control_outputs", True)
                ),
            },
        }
        runner_timing = {
            "clock_domain": "std::chrono::steady_clock",
            "duration_unit": "ms",
            "stages": {
                name: _latency_stage(
                    value,
                    "REJECTED" if name == "canonical_handoff_ms" else "SUCCEEDED",
                    "harness_stage",
                )
                for name, value in harness_result.get("timings", {}).items()
                if isinstance(value, (int, float))
            },
            "duration_ms": duration_ms,
            "status": "EXPECTED_REJECTION",
        }
        return result, runner_timing

    canonical = layer4_output["canonical_document"]
    if harness_result.get("layer2", {}).get("status") == "REJECTED":
        rejection = harness_result["layer2"]
        layer4_status = layer4_output.get("status", "UNKNOWN")
        layer4_rejection_result = {
            "execution_id": execution_id,
            "run_id": execution_id,
            "scenario_id": scenario_id,
            "correlation_id": cfr.get("command_id", execution_id),
            "command": command,
            "adapter_mode": adapter_mode,
            "mode_label": ADAPTER_MODES[adapter_mode],
            "presets": PRESETS,
            "status": "REJECTED",
            "layer1": {"status": "SUCCESS", "cfr": harness_result["layer1"]["cfr"]},
            "layer2": {
                "status": "REJECTED",
                "vmp": rejection,
            },
            "layer3": {"status": "NOT_EXECUTED", "mission": None, "tcs": None},
            "flight_execution": {
                "status": "REJECTED",
                "adapter_mode": adapter_mode,
                "mode_label": ADAPTER_MODES[adapter_mode],
                "rejection_reason": rejection.get("reason"),
                "stages": {
                    name: {"status": "NOT_REACHED"}
                    for name in (
                        "generated", "submitted", "acknowledged", "executing",
                        "completed", "failed", "unknown",
                    )
                },
            },
            "layer4": {
                "status": layer4_status,
                "adapter": {
                    "mode": adapter_mode,
                    "implementation": layer4_output.get("adapter", "ArduPilotAdapter"),
                    "mode_label": ADAPTER_MODES[adapter_mode],
                },
                "transport": {
                    "kind": layer4_output.get("transport", "in-memory fake; no sockets"),
                    "status": "IN_MEMORY_ONLY",
                    "configuration": "No network or socket transport is used.",
                },
                "telemetry": {
                    "status": "AVAILABLE",
                    "fields": canonical.get("fields", {}),
                    "reason": "Canonical evidence was produced; Layer 2 rejected before Layer 3 and Layer 5.",
                },
                "canonical_state": {
                    "status": "AVAILABLE",
                    "contract": canonical.get("contract"),
                    "document": canonical,
                },
                "adapter_lifecycle": {
                    "connection": {"status": "SUCCEEDED"},
                    "preparation": {"status": "NOT_REACHED"},
                    "submission": {"status": "NOT_REACHED"},
                    "mission_execution": {"status": "NOT_REACHED"},
                    "readback": {"status": "NOT_APPLICABLE"},
                    "verification": {"status": "NOT_APPLICABLE"},
                },
            },
            "layer5_advisory": {
                "schema": "layer5_advisory_assessment.v1",
                "status": "NOT_ASSESSED",
                "reason": "Layer 2 rejected the mission before Layer 5 assessment",
                "authority": "ADVISORY_ONLY",
            },
            "acceptance_evidence": {
                "schema": harness_result.get("schema"),
                "scenario": scenario,
                "scenario_id": harness_result.get("scenario_id"),
                "transport": harness_result.get("transport"),
                "canonical_state_is_layer4_output": True,
                "layer5_received_canonical_state": False,
                "layer5_observed_fields_match_canonical": None,
                "no_actuator_commands_or_flight_control_outputs": (
                    harness_result.get("no_actuator_commands_or_flight_control_outputs", True)
                ),
                "constraint_rejection": rejection.get("test_constraint_id"),
            },
        }
        return layer4_rejection_result, {
            "clock_domain": "std::chrono::steady_clock",
            "duration_unit": "ms",
            "stages": {
                name: _latency_stage(value, "SUCCEEDED", "harness_stage")
                for name, value in harness_result.get("timings", {}).items()
                if isinstance(value, (int, float))
            },
            "duration_ms": duration_ms,
            "status": "EXPECTED_REJECTION",
        }

    scenario_advisory = harness_result["layer5"].get("scenario_assessment")
    advisory = scenario_advisory or harness_result["layer5"]["enabled"]
    layer3_output = harness_result.get("layer3", {})
    canonical_fields = canonical.get("fields", {})
    layer5_copy_scenarios = {
        "critical_missing", "critical_stale", "critical_invalid",
        "critical_invalid_value", "critical_unavailable", "warning_missing",
        "warning_stale", "warning_invalid", "warning_valid",
        "warning_unavailable", "mixed", "recovery",
    }
    assesses_copy = scenario in layer5_copy_scenarios
    flight_execution = {
        "status": "SUCCESS",
        "execution_id": layer4_output.get("execution_id"),
        "adapter_mode": adapter_mode,
        "mode_label": ADAPTER_MODES[adapter_mode],
        "stages": {
            "generated": {"status": "GENERATED"},
            "submitted": {"status": "SUBMITTED"},
            "acknowledged": {"status": "ACKNOWLEDGED"},
            "executing": {"status": "NOT_REACHED"},
            "completed": {"status": "COMPLETED"},
            "failed": {"status": "NOT_REACHED"},
            "unknown": {"status": "NOT_REACHED"},
        },
    }
    status = (
        "REJECTED"
        if harness_result["status"] == "EXPECTED_REJECTION"
        else "SUCCESS"
    )
    layer2_status = harness_result.get("layer2", {}).get("status", "NOT_EXECUTED")
    result = {
        "execution_id": execution_id,
        "run_id": execution_id,
        "scenario_id": scenario_id,
        "correlation_id": cfr.get("command_id", execution_id),
        "command": command,
        "adapter_mode": adapter_mode,
        "mode_label": ADAPTER_MODES[adapter_mode],
        "presets": PRESETS,
        "status": status,
        "layer1": {"status": "SUCCESS", "cfr": harness_result["layer1"]["cfr"]},
        "layer2": {
            "status": "SUCCESS" if layer2_status == "VALIDATED" else layer2_status,
            "vmp": harness_result.get("layer2"),
        },
        "layer3": {
            "status": "SUCCESS" if layer3_output.get("status") == "GENERATED" else layer3_output.get("status", "NOT_EXECUTED"),
            "mission": {
                "command_id": layer3_output.get("command_id"),
                "intent": layer3_output.get("mission_intent"),
                "mission_parameters": layer3_output.get("mission_parameters"),
                "resolved_targets": layer3_output.get("resolved_targets", []),
            },
            "tcs": {
                "contract_version": layer3_output.get("tcs_contract_version"),
                "command_id": layer3_output.get("tcs_command_id"),
                "sequence_id": layer3_output.get("tcs_sequence_id"),
                "points": layer3_output.get("trajectory_points", []),
            },
        },
        "flight_execution": flight_execution,
        "layer4": {
            "status": layer4_output.get("status", "UNKNOWN"),
            "adapter": {
                "mode": adapter_mode,
                "implementation": layer4_output.get("adapter", "UNKNOWN"),
                "mode_label": ADAPTER_MODES[adapter_mode],
            },
            "transport": {
                "kind": layer4_output.get("transport", "UNKNOWN"),
                "status": "IN_MEMORY_ONLY",
                "configuration": "No network or socket transport is used.",
            },
            "telemetry": {
                "status": "AVAILABLE",
                "fields": canonical_fields,
                "reason": (
                    "Fault-quality scenarios assess a Layer 5 canonical-evidence assessment copy; "
                    "the canonical document shown here is the unmodified Layer 4 output."
                    if assesses_copy
                    else None
                ),
            },
            "canonical_state": {
                "status": "AVAILABLE",
                "contract": canonical.get("contract"),
                "document": canonical,
            },
            "adapter_lifecycle": {
                "connection": {"status": "SUCCEEDED"},
                "preparation": {"status": "SUCCEEDED"},
                "submission": {"status": "SUCCEEDED"},
                "mission_execution": flight_execution,
                "readback": {
                    "status": "NOT_APPLICABLE",
                    "reason": "The in-memory adapter has no external mission store.",
                },
                "verification": {
                    "status": "NOT_APPLICABLE",
                    "reason": "The in-memory adapter has no external mission store.",
                },
            },
        },
        "layer5_advisory": advisory,
        "acceptance_evidence": {
            "schema": harness_result.get("schema"),
            "scenario": scenario,
            "scenario_id": harness_result.get("scenario_id"),
            "transport": harness_result.get("transport"),
            "layer4_input_quality": harness_result.get("layer4_input_quality"),
            "canonical_state_is_layer4_output": True,
            "layer5_observed_fields_match_canonical": (
                harness_result.get("layer5_assessment_provenance_matches_layer4", False)
                if not assesses_copy else None
            ),
            "non_interference": harness_result.get("non_interference"),
            "layer5_disabled_status": harness_result.get(
                "layer5", {}
            ).get("disabled", {}).get("status"),
            "layer5_forced_error_status": harness_result.get(
                "layer5", {}
            ).get("forced_error", {}).get("status"),
            "no_actuator_commands_or_flight_control_outputs": (
                harness_result.get("no_actuator_commands_or_flight_control_outputs", True)
            ),
            "fault_injection_boundary": (
                "Layer 5 canonical-evidence assessment copy; Layer 4 output remains unmodified"
                if assesses_copy
                else (
                    "Layer 4 in-memory transport input; canonical field presence is reported separately"
                    if scenario.startswith("layer4_") else None
                )
            ),
        },
    }
    runner_timing = {
        "clock_domain": "std::chrono::steady_clock",
        "duration_unit": "ms",
        "stages": {
            name: _latency_stage(value, "SUCCEEDED", "harness_stage")
            for name, value in harness_result.get("timings", {}).items()
            if isinstance(value, (int, float))
        },
        "duration_ms": duration_ms,
        "status": "SUCCEEDED",
    }
    return result, runner_timing


def _status_path(execution_id: str) -> Path:
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,128}", execution_id):
        raise ValueError("execution_id must contain only letters, digits, underscores, or hyphens")
    run_directory = STATUS_DIRECTORY / STATUS_NAMESPACE
    run_directory.mkdir(parents=True, exist_ok=True)
    return run_directory / f"{execution_id}.jsonl"


def _append_transition(execution_id: str, transition: dict[str, Any]) -> None:
    with STATUS_LOCK:
        record = EXECUTION_RECORDS.get(execution_id)
        if record is None:
            return
        record["transitions"].append(transition)
        record["current_state"] = transition["status"]
        if transition.get("reason"):
            record["reason"] = transition["reason"]


def _read_status_events(execution_id: str, status_path: Path) -> None:
    with STATUS_LOCK:
        record = EXECUTION_RECORDS.get(execution_id)
        if record is None or not status_path.exists():
            return
        offset = record["status_offset"]
        with status_path.open("r", encoding="utf-8") as source:
            source.seek(offset)
            lines = source.readlines()
            record["status_offset"] = source.tell()
        for line in lines:
            try:
                event = json.loads(line)
            except json.JSONDecodeError:
                continue
            if isinstance(event, dict) and isinstance(event.get("stage"), str) and isinstance(event.get("status"), str):
                record["transitions"].append(event)
                record["current_state"] = event["status"]
                if event.get("reason"):
                    record["reason"] = event["reason"]


def _register_execution(execution_id: str, adapter_mode: str, status_path: Path) -> None:
    with STATUS_LOCK:
        if execution_id in EXECUTION_RECORDS:
            raise ValueError("execution_id has already been used")
        EXECUTION_RECORDS[execution_id] = {
            "execution_id": execution_id,
            "adapter_mode": adapter_mode,
            "mode_label": ADAPTER_MODES[adapter_mode],
            "current_state": "RECEIVED",
            "outcome": None,
            "reason": None,
            "finished": False,
            "in_memory_only": True,
            "transitions": [{"stage": "received", "status": "RECEIVED", "timestamp_ms": _now_ms()}],
            "status_file": str(status_path),
            "status_offset": 0,
        }


def _finish_execution(execution_id: str, result: dict[str, Any], status_path: Path) -> None:
    _read_status_events(execution_id, status_path)
    flight = result.get("flight_execution") or {}
    outcome = flight.get("status") or result.get("status", "ERROR")
    reason = flight.get("rejection_reason")
    if not reason:
        for layer in ("layer1", "layer2", "layer3"):
            failure = result.get(layer, {}).get("failure")
            if failure:
                reason = failure.get("message")
                break
    with STATUS_LOCK:
        record = EXECUTION_RECORDS.get(execution_id)
        if record is None:
            return
        record["outcome"] = outcome
        record["reason"] = reason
        record["finished"] = True
        if outcome == "SUCCESS":
            record["current_state"] = "COMPLETED"
        elif outcome in {"FAILED", "REJECTED", "ERROR"}:
            record["current_state"] = outcome
        elif outcome == "UNKNOWN":
            record["current_state"] = "UNKNOWN"


def execution_status(execution_id: str) -> tuple[int, dict[str, Any]]:
    with STATUS_LOCK:
        record = EXECUTION_RECORDS.get(execution_id)
    if record is None:
        return 404, {
            "execution_id": execution_id,
            "current_state": "UNKNOWN",
            "outcome": "UNKNOWN",
            "reason": "Unknown execution identifier; no success is implied",
            "transitions": [],
            "finished": True,
            "in_memory_only": True,
        }
    _read_status_events(execution_id, Path(record["status_file"]))
    with STATUS_LOCK:
        snapshot = dict(EXECUTION_RECORDS[execution_id])
        snapshot["transitions"] = list(snapshot["transitions"])
    snapshot.pop("status_file", None)
    snapshot.pop("status_offset", None)
    stages = {
        name: {"status": "NOT_REACHED", "timestamp_ms": None}
        for name in ("generated", "submitted", "acknowledged", "executing", "completed", "failed", "unknown")
    }
    for event in snapshot["transitions"]:
        stage = event.get("stage")
        if stage in stages:
            stages[stage] = {key: value for key, value in event.items() if key != "stage"}
    snapshot["flight_execution"] = {
        "adapter_mode": snapshot["adapter_mode"],
        "mode_label": snapshot["mode_label"],
        "status": snapshot["outcome"] or snapshot["current_state"],
        "stages": stages,
        "rejection_reason": snapshot["reason"],
    }
    return 200, snapshot


def execute_command(
    command: str,
    adapter_mode: str = "webots_simple",
    execution_id: str | None = None,
    test_only: dict[str, Any] | None = None,
    scenario_config: dict[str, Any] | None = None,
    geographic_no_fly_zones: list[dict[str, Any]] | None = None,
    target_position: dict[str, Any] | None = None,
) -> dict[str, Any]:
    request_started_ns = time.perf_counter_ns()
    python_stages: dict[str, dict[str, Any]] = {
        "layer1_normalize_and_cfr": _latency_stage(None, "NOT_REACHED", "computation"),
        "runner_ensure_build": _latency_stage(None, "NOT_REACHED", "build_or_cache_check"),
        "runner_round_trip": _latency_stage(None, "NOT_REACHED", "runner_and_adapter_wait"),
    }
    if adapter_mode not in ADAPTER_MODES:
        raise ValueError(
            "adapter_mode must be webots_simple, ardupilot_sitl, or demo_synthetic"
        )
    if geographic_no_fly_zones is not None and (
        not isinstance(geographic_no_fly_zones, list) or
        any(not isinstance(zone, dict) for zone in geographic_no_fly_zones)
    ):
        raise ValueError("geographic_no_fly_zones must be an array of objects")
    if geographic_no_fly_zones is not None and adapter_mode in {
        IN_MEMORY_ACCEPTANCE_MODE, OFFLINE_IN_MEMORY_MODE
    }:
        raise ValueError(
            "geographic_no_fly_zones require a mission_runner-backed adapter mode"
        )
    if target_position is not None and (
        not isinstance(target_position, dict) or
        adapter_mode not in {"webots_simple", "demo_synthetic", "offline_software"} or test_only
    ):
        raise ValueError(
            "target_position requires a normal Webots, synthetic-demo, or offline-software mission request"
        )
    if test_only is not None and (not TEST_HOOKS_ENABLED or not isinstance(test_only, dict)):
        raise ValueError("test_only hooks are disabled")
    test_only = test_only or {}
    execution_id = execution_id or f"exec-{uuid.uuid4().hex}"
    if scenario_config is not None and (
        adapter_mode != OFFLINE_IN_MEMORY_MODE or not isinstance(scenario_config, dict)
    ):
        raise ValueError("scenario_config is supported only by offline_in_memory mode")
    if adapter_mode in {IN_MEMORY_ACCEPTANCE_MODE, OFFLINE_IN_MEMORY_MODE}:
        allowed_test_fields = {"scenario", "scenario_id", "signal_id"}
        if adapter_mode == IN_MEMORY_ACCEPTANCE_MODE:
            if not TEST_HOOKS_ENABLED or set(test_only) - allowed_test_fields or scenario_config is not None:
                raise ValueError("in_memory_acceptance requires enabled test hooks and valid scenario fields")
            scenario_options = test_only
        else:
            if test_only:
                raise ValueError("test_only hooks are not accepted by offline_in_memory mode")
            scenario_options = scenario_config or {}
            if set(scenario_options) - allowed_test_fields:
                raise ValueError("offline_in_memory scenario_config contains unsupported fields")
        scenario = scenario_options.get("scenario", "healthy")
        scenario_id = scenario_options.get("scenario_id", execution_id)
        signal_id = scenario_options.get("signal_id", "")
        if not isinstance(scenario, str) or scenario not in {
            "healthy", "critical_missing", "critical_stale", "critical_invalid",
            "critical_invalid_value", "warning_missing", "warning_stale",
            "warning_invalid", "warning_valid", "warning_unavailable",
            "critical_unavailable", "mixed", "recovery", "non_interference",
            "invalid_input", "constraint_violation", "trajectory_adaptation",
            "layer4_critical_missing", "layer4_critical_stale",
            "layer4_critical_invalid_value", "layer4_warning_missing",
            "layer4_warning_stale", "layer4_warning_invalid_value",
        }:
            raise ValueError(f"{adapter_mode} scenario is not supported")
        if not isinstance(scenario_id, str) or not scenario_id or len(scenario_id) > 128:
            raise ValueError(f"{adapter_mode} scenario_id must be a non-empty string of at most 128 characters")
        if not isinstance(signal_id, str) or len(signal_id) > 128:
            raise ValueError(f"{adapter_mode} signal_id must be a string of at most 128 characters")
    else:
        unknown_test_flags = set(test_only) - {"max_speed_violation", "expired_tcs"}
        if unknown_test_flags or any(value is not True for value in test_only.values()):
            raise ValueError("test_only accepts enabled max_speed_violation/expired_tcs flags only")
    status_path = _status_path(execution_id)
    _register_execution(execution_id, adapter_mode, status_path)
    status_path.write_text("", encoding="utf-8")
    canonical_document: dict[str, Any] | None = None

    def finish(result: dict[str, Any], runner_timing: dict[str, Any] | None = None) -> dict[str, Any]:
        flight = result.get("flight_execution") or {}
        outcome = result.get("status")
        if outcome is None:
            if any(result.get(layer, {}).get("status") in {"REJECTED", "ERROR"} for layer in ("layer1", "layer2", "layer3")):
                outcome = "REJECTED" if any(result.get(layer, {}).get("status") == "REJECTED" for layer in ("layer1", "layer2", "layer3")) else "ERROR"
            else:
                outcome = flight.get("status", "UNKNOWN")
        result["latency"] = {
            "execution_id": execution_id,
            "adapter_execution_id": flight.get("execution_id"),
            "end_to_end": _latency_stage(_duration_ms(request_started_ns), outcome, "pipeline"),
            "python_stages": dict(python_stages),
            "runner_timings": runner_timing or {
                "clock_domain": "std::chrono::steady_clock",
                "duration_unit": "ms",
                "stages": {},
                "status": "NOT_REACHED",
            },
        }
        result.setdefault("run_id", execution_id)
        result.setdefault(
            "correlation_id",
            result.get("layer1", {}).get("cfr", {}).get("command_id", execution_id),
        )
        result.setdefault(
            "layer4",
            _layer4_observability(adapter_mode, None, canonical_document),
        )
        result.setdefault("layer5_advisory", _not_assessed_layer5())
        _finish_execution(execution_id, result, status_path)
        return result

    layer1_started_ns = time.perf_counter_ns()
    try:
        cfr = build_cfr_from_command(command)
    except CFRBuildError as error:
        python_stages["layer1_normalize_and_cfr"] = _latency_stage(
            _duration_ms(layer1_started_ns), "FAILED", "computation")
        result = layer1_failure(command, error, execution_id, adapter_mode)
        return finish(result)
    except Exception as error:  # Infrastructure boundary: never expose a traceback.
        python_stages["layer1_normalize_and_cfr"] = _latency_stage(
            _duration_ms(layer1_started_ns), "ERROR", "computation")
        result = {
            "execution_id": execution_id,
            "command": command,
            "adapter_mode": adapter_mode,
            "mode_label": ADAPTER_MODES[adapter_mode],
            "presets": PRESETS,
            "layer1": {"status": "ERROR", "failure": {"code": "LAYER1_RUNTIME_ERROR", "message": str(error), "stage": "layer1"}},
            "layer2": {"status": "NOT_EXECUTED"},
            "layer3": {"status": "NOT_EXECUTED"},
        }
        return finish(result)
    python_stages["layer1_normalize_and_cfr"] = _latency_stage(
        _duration_ms(layer1_started_ns), "SUCCEEDED", "computation")

    if adapter_mode in {IN_MEMORY_ACCEPTANCE_MODE, OFFLINE_IN_MEMORY_MODE}:
        try:
            result, runner_timing = _execute_in_memory_acceptance(
                command,
                cfr,
                execution_id,
                scenario,
                scenario_id,
                signal_id,
                adapter_mode,
            )
        except (OSError, subprocess.SubprocessError, json.JSONDecodeError, RuntimeError) as error:
            response = {
                "execution_id": execution_id,
                "run_id": execution_id,
                "scenario_id": scenario_id,
                "command": command,
                "adapter_mode": adapter_mode,
                "mode_label": ADAPTER_MODES[adapter_mode],
                "presets": PRESETS,
                "status": "ERROR",
                "layer1": {"status": "SUCCESS", "cfr": cfr},
                "layer2": {"status": "NOT_EXECUTED"},
                "layer3": {"status": "NOT_EXECUTED"},
                "acceptance_error": str(error),
            }
            return finish(response)
        python_stages["runner_round_trip"] = _latency_stage(
            runner_timing["duration_ms"], "SUCCEEDED", "in_memory_harness_round_trip"
        )
        return finish(result, runner_timing)

    if adapter_mode in {"demo_synthetic", "offline_software"}:
        context = {
            "kind": "synthetic_demo_context",
            "label": "Explicit offline deterministic context",
        }
    elif adapter_mode == "ardupilot_sitl":
        context = {
            "kind": "runtime_context",
            "label": "ArduPilot SITL planning telemetry required",
        }
    else:
        context = {
            "kind": "runtime_context",
            "label": "Live Webots telemetry required for planning",
        }
    response: dict[str, Any] = {
        "execution_id": execution_id,
        "command": command,
        "adapter_mode": adapter_mode,
        "mode_label": ADAPTER_MODES[adapter_mode],
        "presets": PRESETS,
        "context": context,
        "layer1": {"status": "SUCCESS", "cfr": cfr},
    }
    canonical_state_path: Path | None = None
    if adapter_mode == "ardupilot_sitl":
        try:
            canonical_state = configured_sitl_canonical_planning_state(cfr)
            canonical_document = canonical_state
        except PlanningStateRejected as error:
            response["status"] = "REJECTED"
            response["layer2"] = {
                "status": "REJECTED",
                "failure": {
                    "code": (
                        "SITL_CANONICAL_STATE_REJECTED"
                        if error.reason_code == "PLANNING_STATE_REJECTED"
                        else error.reason_code
                    ),
                    "message": str(error),
                    "stage": "canonical_planning_state",
                },
            }
            response["layer3"] = {"status": "NOT_EXECUTED"}
            return finish(response)
        canonical_file = tempfile.NamedTemporaryFile(
            mode="w", suffix=".planning-state.json", delete=False
        )
        canonical_state_path = Path(canonical_file.name)
        with canonical_file:
            json.dump(canonical_state, canonical_file)

    if adapter_mode == "webots_simple":
        try:
            planning_snapshot = webots_telemetry_snapshot()
        except PlanningStateRejected as error:
            response["status"] = "REJECTED"
            response["layer2"] = {
                "status": "REJECTED",
                "failure": {
                    "code": "TELEMETRY_SNAPSHOT_INVALID",
                    "message": str(error),
                    "stage": "planning_snapshot",
                },
            }
            response["layer3"] = {"status": "NOT_EXECUTED"}
            return finish(response)
        preflight_failure = webots_execution_preflight(planning_snapshot)
        if preflight_failure is not None:
            response["status"] = "REJECTED"
            response["layer2"] = {
                "status": "REJECTED",
                "failure": preflight_failure,
            }
            response["layer3"] = {"status": "NOT_EXECUTED"}
            return finish(response)
        try:
            canonical_state = configured_canonical_planning_state(planning_snapshot)
            canonical_document = canonical_state
        except PlanningStateRejected as error:
            response["status"] = "REJECTED"
            response["layer2"] = {
                "status": "REJECTED",
                "failure": {
                    "code": error.reason_code,
                    "message": str(error),
                    "stage": "canonical_planning_state",
                },
            }
            response["layer3"] = {"status": "NOT_EXECUTED"}
            return finish(response)
        canonical_file = tempfile.NamedTemporaryFile(
            mode="w", suffix=".planning-state.json", delete=False
        )
        canonical_state_path = Path(canonical_file.name)
        with canonical_file:
            json.dump(canonical_state, canonical_file)
    try:
        runner_adapter_mode = "webots_simple" if adapter_mode == "demo_synthetic" else adapter_mode
        ensure_started_ns = time.perf_counter_ns()
        ensure_runner()
        python_stages["runner_ensure_build"] = _latency_stage(
            _duration_ms(ensure_started_ns), "SUCCEEDED", "build_or_cache_check")
        runner_args = [str(RUNNER), runner_adapter_mode, f"--status-file={status_path}"]
        if canonical_state_path is not None:
            runner_args.append(f"--canonical-state-file={canonical_state_path}")
        elif adapter_mode in {"demo_synthetic", "offline_software"}:
            runner_args.append("--demo-synthetic-state")
        if test_only.get("max_speed_violation"):
            runner_args.append("--test-max-speed-violation")
        if test_only.get("expired_tcs"):
            runner_args.append("--test-expired-tcs")
        runner_env = os.environ.copy()
        if test_only:
            runner_env["MISSION_CONSOLE_ENABLE_TEST_HOOKS"] = "1"
        stdout_path = status_path.with_suffix(".stdout.log")
        stderr_path = status_path.with_suffix(".stderr.log")
        runner_started_ns = time.perf_counter_ns()
        runner_timed_out = False
        with stdout_path.open("w+", encoding="utf-8") as stdout_file, \
             stderr_path.open("w+", encoding="utf-8") as stderr_file:
            process = subprocess.Popen(
                runner_args,
                stdin=subprocess.PIPE,
                text=True,
                stdout=stdout_file,
                stderr=stderr_file,
                cwd=ROOT,
                env=runner_env,
            )
            if process.stdin is None:
                raise RuntimeError("Could not open runner stdin")
            runner_input: dict[str, Any]
            if geographic_no_fly_zones is None and target_position is None:
                runner_input = cfr
            else:
                runner_input = {"cfr": cfr}
                if geographic_no_fly_zones is not None:
                    runner_input["environment"] = {
                        "geographic_no_fly_zones": geographic_no_fly_zones
                    }
                if target_position is not None:
                    runner_input["target_position"] = target_position
            process.stdin.write(json.dumps(runner_input))

            process.stdin.close()
            deadline = time.monotonic() + 25
            while process.poll() is None and time.monotonic() < deadline:
                _read_status_events(execution_id, status_path)
                time.sleep(0.025)
            if process.poll() is None:
                runner_timed_out = True
                process.kill()
            process.wait(timeout=2)
            _read_status_events(execution_id, status_path)
            stdout_file.seek(0)
            stdout = stdout_file.read()
            stderr_file.seek(0)
            stderr = stderr_file.read()
        if canonical_state_path is not None:
            canonical_state_path.unlink(missing_ok=True)
        python_stages["runner_round_trip"] = _latency_stage(
            _duration_ms(runner_started_ns), "TIMEOUT" if runner_timed_out else "SUCCEEDED",
            "runner_and_adapter_wait")
        if not stdout.strip():
            raise RuntimeError(stderr.strip() or "Layer 2/3 runner returned no response")
        bridge = json.loads(stdout.strip().splitlines()[-1])
        if not isinstance(bridge, dict) or not isinstance(bridge.get("status"), str):
            raise RuntimeError("Layer 2/3 runner returned a malformed response object")
        runner_timing = bridge.get("timings")
    except subprocess.TimeoutExpired:
        if canonical_state_path is not None:
            canonical_state_path.unlink(missing_ok=True)
        if "runner_started_ns" in locals():
            python_stages["runner_round_trip"] = _latency_stage(
                _duration_ms(runner_started_ns), "TIMEOUT", "runner_and_adapter_wait")
        response["layer2"] = {"status": "ERROR", "failure": {"code": "PIPELINE_TIMEOUT", "message": "Layer 2/3 bridge timed out", "stage": "bridge"}}
        response["layer3"] = {"status": "NOT_EXECUTED"}
        return finish(response)
    except Exception as error:
        if canonical_state_path is not None:
            canonical_state_path.unlink(missing_ok=True)
        if python_stages["runner_ensure_build"]["status"] == "NOT_REACHED":
            python_stages["runner_ensure_build"] = _latency_stage(
                _duration_ms(ensure_started_ns), "FAILED", "build_or_cache_check")
        if "runner_started_ns" in locals():
            python_stages["runner_round_trip"] = _latency_stage(
                _duration_ms(runner_started_ns), "TIMEOUT" if runner_timed_out else "ERROR",
                "runner_and_adapter_wait")
        response["layer2"] = {"status": "ERROR", "failure": {"code": "PIPELINE_RUNTIME_ERROR", "message": str(error), "stage": "bridge"}}
        response["layer3"] = {"status": "NOT_EXECUTED"}
        return finish(response)

    if bridge["status"] == "REJECTED" and bridge.get("stage") == "LAYER_2":
        response["status"] = "REJECTED"
        response["layer2"] = {"status": "REJECTED", "failure": bridge["failure"]}
        response["layer3"] = {"status": "NOT_EXECUTED"}
    elif bridge["status"] == "REJECTED":
        response["status"] = "REJECTED"
        response["layer2"] = {"status": "SUCCESS", "vmp": bridge.get("vmp")}
        response["layer3"] = {
            "status": "REJECTED",
            "mission": bridge.get("mission"),
            "geographic_safety": bridge.get("geographic_safety"),
            "failure": bridge["failure"],
        }
    elif "vmp" in bridge and "tcs" in bridge:
        response["status"] = bridge["status"]
        response["layer2"] = {"status": "SUCCESS", "vmp": bridge["vmp"]}
        response["layer3"] = {
            "status": "SUCCESS",
            "mission": bridge["mission"],
            "tcs": bridge["tcs"],
            "geographic_safety": bridge.get("geographic_safety"),
        }
        response["flight_execution"] = bridge.get("flight_execution")
    else:
        response["status"] = bridge.get("status", "ERROR")
        response["layer2"] = {"status": "ERROR", "failure": bridge.get("failure", {"code": "PIPELINE_RUNTIME_ERROR", "message": "Unknown bridge response"})}
        response["layer3"] = {"status": "NOT_EXECUTED"}
    response["run_id"] = execution_id
    response["correlation_id"] = cfr.get("command_id", execution_id)
    response["layer4"] = _layer4_observability(
        adapter_mode,
        bridge,
        canonical_document,
    )
    layer5_report = bridge.get("layer5_advisory")
    if isinstance(layer5_report, dict):
        response["layer5_advisory"] = layer5_report
    elif bridge.get("status") == "REJECTED" or bridge.get("stage") == "LAYER_2":
        response["layer5_advisory"] = _not_assessed_layer5(
            "Upstream validation or adaptation rejected the command before Layer 5."
        )
    else:
        response["layer5_advisory"] = {
            **_not_assessed_layer5("Layer 5 runner output was malformed or absent"),
            "status": "ERROR",
        }
    return finish(response, runner_timing)


class Handler(BaseHTTPRequestHandler):
    def _send(self, status: int, payload: Any, content_type: str = "application/json") -> None:
        body = payload if isinstance(payload, bytes) else json.dumps(payload).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self) -> None:  # noqa: N802
        route = self.path.split("?", 1)[0]
        if route.startswith("/dashboard-api/"):
            dashboard_target = "/api/" + route.removeprefix("/dashboard-api/")
            if "?" in self.path:
                dashboard_target += "?" + self.path.split("?", 1)[1]
            status, content_type, body = DASHBOARD_SERVICE.get(dashboard_target)
            self._send(status, body, content_type)
            return
        if route in {"/dashboard", "/dashboard.html"}:
            target = FRONTEND / "dashboard.html"
            page = target.read_bytes().replace(
                b'data-api-prefix="/api"',
                b'data-api-prefix="/dashboard-api"',
            )
            self._send(200, page, "text/html; charset=utf-8")
            return
        if self.path == "/api/health":
            self._send(200, {
                "status": "ok",
                "pipeline": "Layer 1 -> Layer 2 -> Layer 3 -> Layer 4 -> Layer 5",
                "in_memory_acceptance_enabled": TEST_HOOKS_ENABLED,
                "offline_in_memory_available": FIVE_LAYER_HARNESS.is_file(),
            })
            return
        if self.path == "/api/presets":
            self._send(200, {"presets": PRESETS})
            return
        if self.path == "/api/telemetry":
            provider = DIAGNOSTIC_PROVIDER
            payload = provider.snapshot() if provider is not None else dict(DIAGNOSTIC_CONFIGURATION_STATUS)
            self._send(200, payload)
            return
        if self.path == "/api/planning-state":
            self._send(200, planning_state_status())
            return
        route = self.path.split("?", 1)[0]
        if route.startswith("/status/"):
            execution_id = unquote(route.removeprefix("/status/"))
            status, payload = execution_status(execution_id)
            self._send(status, payload)
            return
        relative = self.path.split("?", 1)[0].lstrip("/") or "index.html"
        target = (FRONTEND / relative).resolve()
        if FRONTEND not in target.parents or not target.is_file():
            self._send(404, {"error": "Not found"})
            return
        content_type = "text/html; charset=utf-8" if target.suffix == ".html" else "text/css; charset=utf-8" if target.suffix == ".css" else "application/javascript; charset=utf-8"
        self._send(200, target.read_bytes(), content_type)

    def do_POST(self) -> None:  # noqa: N802
        if self.path != "/command":
            self._send(404, {"error": "Not found"})
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if length <= 0 or length > 16_384:
                raise ValueError("Request body must be between 1 and 16384 bytes")
            data = json.loads(self.rfile.read(length))
            command = data.get("command")
            if not isinstance(command, str) or not command.strip():
                raise ValueError("command must be a non-empty string")
            adapter_mode = data.get("adapter_mode", "webots_simple")
            if not isinstance(adapter_mode, str) or adapter_mode not in ADAPTER_MODES:
                raise ValueError("adapter_mode is not supported")
            execution_id = data.get("execution_id")
            if execution_id is not None and not isinstance(execution_id, str):
                raise ValueError("execution_id must be a string")
            test_only = data.get("test_only")
            if test_only is not None and not TEST_HOOKS_ENABLED:
                raise ValueError("test_only hooks are disabled")
            scenario_config = data.get("scenario_config")
            if scenario_config is not None and not isinstance(scenario_config, dict):
                raise ValueError("scenario_config must be an object")
            geographic_no_fly_zones = data.get("geographic_no_fly_zones")
            if geographic_no_fly_zones is not None and (
                not isinstance(geographic_no_fly_zones, list) or
                any(not isinstance(zone, dict) for zone in geographic_no_fly_zones)
            ):
                raise ValueError("geographic_no_fly_zones must be an array of objects")
            target_position = data.get("target_position")
            if target_position is not None and not isinstance(target_position, dict):
                raise ValueError("target_position must be an object")
            self._send(200, execute_command(
                command,
                adapter_mode,
                execution_id,
                test_only,
                scenario_config,
                geographic_no_fly_zones,
                target_position,
            ))
        except (ValueError, json.JSONDecodeError) as error:
            self._send(400, {"error": "INVALID_REQUEST", "message": str(error)})
        except Exception:
            self._send(500, {"error": "PIPELINE_RUNTIME_ERROR", "message": "Request could not be completed"})

    def log_message(self, format: str, *args: Any) -> None:
        return


def main() -> None:
    global DIAGNOSTIC_PROVIDER, DIAGNOSTIC_CONFIGURATION_STATUS
    port = int(os.environ.get("MISSION_CONSOLE_PORT", "8000"))
    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    try:
        DIAGNOSTIC_PROVIDER = DiagnosticProviderClient.from_env()
    except ValueError as error:
        reason = getattr(error, "reason_code", "CONFIGURATION_INVALID")
        DIAGNOSTIC_CONFIGURATION_STATUS = {
            "provider_status": reason,
            "reason_code": reason,
            "detail": str(error),
            "available": False,
            "planning_ready": False,
            "execution_authorized": False,
        }
        print(f"Webots diagnostic provider unavailable {reason}: {error}", file=sys.stderr, flush=True)
    else:
        DIAGNOSTIC_CONFIGURATION_STATUS = {}
        DIAGNOSTIC_PROVIDER.start()
    print(f"Mission Console: http://127.0.0.1:{port}", flush=True)
    try:
        server.serve_forever()
    finally:
        if DIAGNOSTIC_PROVIDER is not None:
            DIAGNOSTIC_PROVIDER.stop()
            DIAGNOSTIC_PROVIDER = None
        server.server_close()


if __name__ == "__main__":
    main()
