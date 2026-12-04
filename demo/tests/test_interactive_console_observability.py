import io
import json
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "demo"))

from backend import server  # noqa: E402


def canonical_document():
    return {
        "contract": "canonical_aircraft_state.v2",
        "planning_state": {
            "contract": "planning_aircraft_state.v2",
            "sampled_at_epoch_ms": 1000,
            "source": {
                "autopilot_id": 3,
                "system_id": 1,
                "component_id": 1,
                "vehicle_type": 2,
                "source_host": "127.0.0.1",
                "source_port": 14550,
            },
        },
        "state": {"is_valid": True},
        "fields": {
            "latitude_deg": {
                "value": 37.0,
                "unit": "deg",
                "status": "AVAILABLE",
                "validity": "VALID",
                "age_ms": 0,
                "freshness_limit_ms": 3000,
                "source_id": "1:1",
                "provenance": {"protocol": "fixture", "field": "latitude_deg"},
            },
        },
    }


def advisory_report(status="ASSESSED"):
    return {
        "schema": "layer5_advisory_assessment.v1",
        "status": status,
        "observed_source": {
            "canonical_contract": "canonical_aircraft_state.v2",
            "identity": {"system_id": 1, "component_id": 1},
            "fields": canonical_document()["fields"],
        },
        "assessment": {
            "state": "DEGRADED",
            "recovery_established": False,
            "evidence_complete": False,
            "evidence_classified": True,
            "recovery_decision": "Required evidence is incomplete",
            "unresolved_conditions": ["latitude_deg is missing"],
            "signals": [{
                "signal_id": "latitude_deg",
                "status": "MISSING",
                "availability": "UNAVAILABLE",
                "validity": "UNKNOWN",
                "criticality": "CRITICAL",
                "required": True,
                "value": None,
                "observed_at_ms": 0,
                "freshness_limit_ms": 3000,
                "provenance": "not supplied",
                "reason": "Required signal is missing",
            }],
            "faults": [{
                "fault_id": "fault-1",
                "category": "SENSOR_MISSING",
                "component": "latitude_deg",
                "detected_at_ms": 1001,
                "severity": "CRITICAL",
                "description": "Required signal is missing",
                "status": "ACTIVE",
            }],
        },
        "allocation_recommendation": {
            "kind": "SCALAR_ADVISORY_ONLY",
            "status": "UNAVAILABLE",
            "value": None,
            "reason": "No measured actuator feedback is available.",
            "evidence_limitations": ["Actuator feedback is unavailable."],
        },
        "monitor_history": {
            "retained_records": 1,
            "dropped_records": 0,
            "truncated": False,
            "events": [{
                "type": "ASSESSMENT",
                "timestamp_ms": 1001,
                "detail": "DEGRADED: Required evidence is incomplete",
            }],
        },
        "history": {
            "storage": "bounded_in_process",
            "durable_persistence": False,
            "history_available": True,
            "capacity": 256,
            "retained_records": 1,
            "dropped_records": 0,
            "truncated": False,
        },
    }


class RunnerInput(io.StringIO):
    def __init__(self, stdout, advisory, canonical):
        super().__init__()
        self.stdout = stdout
        self.advisory = advisory
        self.canonical = canonical

    def close(self):
        cfr = json.loads(self.getvalue())
        bridge = {
            "status": "SUCCESS",
            "adapter_mode": "webots_simple",
            "mode_label": "Offline Webots adapter fixture",
            "vmp": {"command_id": cfr["command_id"], "constraint_results": []},
            "mission": {"command_id": cfr["command_id"], "mission_parameters": {}},
            "tcs": {"command_id": cfr["command_id"], "contract_version": "2.0", "points": []},
            "flight_execution": {
                "execution_id": "adapter-exec-1",
                "status": "COMPLETED",
                "transitions": [{"stage": "submitted", "status": "SUBMITTED", "timestamp_ms": 1002}],
                "stages": {
                    "generated": {"status": "GENERATED", "timestamp_ms": 1000},
                    "submitted": {"status": "SUBMITTED", "timestamp_ms": 1002},
                    "acknowledged": {"status": "NOT_REACHED", "timestamp_ms": None},
                    "executing": {"status": "NOT_REACHED", "timestamp_ms": None},
                    "completed": {"status": "COMPLETED", "timestamp_ms": 1003},
                    "failed": {"status": "NOT_REACHED", "timestamp_ms": None},
                    "unknown": {"status": "NOT_REACHED", "timestamp_ms": None},
                },
            },
            "timings": {"stages": {
                "adapter_connect": {"status": "SUCCEEDED", "duration_ms": 1.0},
                "adapter_prepare": {"status": "SUCCEEDED", "duration_ms": 2.0},
                "adapter_submit": {"status": "SUCCEEDED", "duration_ms": 1.0},
                "layer4_total": {"status": "SUCCEEDED", "duration_ms": 4.0},
            }},
            "layer5_advisory": self.advisory,
        }
        self.stdout.write(json.dumps(bridge))
        self.stdout.flush()
        super().close()


class FakeRunnerProcess:
    def __init__(self, stdout, advisory, canonical, **_kwargs):
        self.stdin = RunnerInput(stdout, advisory, canonical)

    def poll(self):
        return 0

    def wait(self, timeout=None):
        return 0


class InteractiveConsoleObservabilityTests(unittest.TestCase):
    def test_dashboard_is_mounted_with_a_separate_read_only_api_prefix(self):
        class MemoryGetHandler(server.Handler):
            def __init__(self, path):
                self.path = path
                self.wfile = io.BytesIO()
                self.status = None

            def send_response(self, status, message=None):
                self.status = status

            def send_header(self, _name, _value):
                return

            def end_headers(self):
                return

        page = MemoryGetHandler("/dashboard")
        page.do_GET()
        self.assertEqual(page.status, 200)
        self.assertIn(b'data-api-prefix="/dashboard-api"', page.wfile.getvalue())

        health = MemoryGetHandler("/dashboard-api/health")
        health.do_GET()
        self.assertEqual(health.status, 200)
        self.assertFalse(json.loads(health.wfile.getvalue())["external_connections"])

    def test_offline_scenario_configuration_is_scoped_and_validated(self):
        with self.assertRaisesRegex(ValueError, "scenario_config is supported only"):
            server.execute_command(
                "GO TO WAYPOINT ALPHA",
                adapter_mode="webots_simple",
                execution_id="scenario-config-wrong-mode",
                scenario_config={"scenario": "healthy"},
            )
        with self.assertRaisesRegex(ValueError, "scenario is not supported"):
            server.execute_command(
                "GO TO WAYPOINT ALPHA",
                adapter_mode="offline_in_memory",
                execution_id="scenario-config-invalid",
                scenario_config={"scenario": "unknown"},
            )

    def test_api_adds_actual_layer4_and_layer5_outputs_without_changing_primary_result(self):
        canonical = canonical_document()
        layer5 = advisory_report()

        def fake_popen(_args, **kwargs):
            return FakeRunnerProcess(kwargs["stdout"], layer5, canonical)

        with (
            patch.object(server, "ensure_runner"),
            patch.object(server, "webots_telemetry_snapshot", return_value={"available": True}),
            patch.object(server, "configured_canonical_planning_state", return_value=canonical),
            patch.object(server.subprocess, "Popen", side_effect=fake_popen),
        ):
            result = server.execute_command(
                "GO TO WAYPOINT ALPHA",
                adapter_mode="webots_simple",
                execution_id="observability-api-success",
            )

        self.assertEqual(result["status"], "SUCCESS")
        self.assertEqual(result["run_id"], "observability-api-success")
        self.assertEqual(result["correlation_id"], result["layer1"]["cfr"]["command_id"])
        self.assertEqual(result["layer4"]["canonical_state"]["document"], canonical)
        self.assertEqual(result["layer4"]["telemetry"]["fields"], canonical["fields"])
        self.assertEqual(result["layer4"]["adapter"]["implementation"], "WebotsAdapter")
        self.assertEqual(result["layer4"]["adapter_lifecycle"]["mission_execution"]["status"], "COMPLETED")
        self.assertEqual(result["layer4"]["adapter_lifecycle"]["readback"]["status"], "UNKNOWN")
        self.assertEqual(result["layer5_advisory"], layer5)
        self.assertEqual(result["layer5_advisory"]["assessment"]["state"], "DEGRADED")

    def test_layer5_error_is_exposed_without_changing_layer2_to_layer4_result(self):
        canonical = canonical_document()
        layer5 = {"schema": "layer5_advisory_assessment.v1", "status": "ERROR", "reason": "controlled test"}

        def fake_popen(_args, **kwargs):
            return FakeRunnerProcess(kwargs["stdout"], layer5, canonical)

        with (
            patch.object(server, "ensure_runner"),
            patch.object(server, "webots_telemetry_snapshot", return_value={"available": True}),
            patch.object(server, "configured_canonical_planning_state", return_value=canonical),
            patch.object(server.subprocess, "Popen", side_effect=fake_popen),
        ):
            result = server.execute_command(
                "GO TO WAYPOINT ALPHA",
                adapter_mode="webots_simple",
                execution_id="observability-api-l5-error",
            )

        self.assertEqual(result["status"], "SUCCESS")
        self.assertEqual(result["layer2"]["status"], "SUCCESS")
        self.assertEqual(result["layer3"]["status"], "SUCCESS")
        self.assertEqual(result["layer4"]["status"], "COMPLETED")
        self.assertEqual(result["layer5_advisory"]["status"], "ERROR")

    def test_missing_canonical_state_and_malformed_runner_reports_fail_closed(self):
        layer4 = server._layer4_observability("demo_synthetic", None, None)
        self.assertEqual(layer4["canonical_state"]["status"], "UNAVAILABLE")
        self.assertEqual(layer4["telemetry"]["fields"], {})
        self.assertIn("not canonical", layer4["telemetry"]["reason"])
        self.assertEqual(
            server._not_assessed_layer5()["status"],
            "NOT_ASSESSED",
        )

    def test_upstream_rejection_does_not_invent_layer5_error(self):
        layer5 = server._not_assessed_layer5(
            "Upstream validation or adaptation rejected the command before Layer 5."
        )
        self.assertEqual(layer5["status"], "NOT_ASSESSED")


if __name__ == "__main__":
    unittest.main()
