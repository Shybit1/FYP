import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "demo" / "backend"))

from dashboard_server import DashboardService  # noqa: E402
from observability import (  # noqa: E402
    DeterministicFakeTelemetrySource,
    DisabledTelemetrySource,
    EvidenceError,
    build_layer_events,
    filter_events,
    load_run,
)


class DashboardObservabilityTests(unittest.TestCase):
    def test_disabled_source_fails_closed_without_live_data(self):
        source = DisabledTelemetrySource()
        snapshot = source.snapshot()
        self.assertEqual(snapshot["connection_state"], "DISCONNECTED")
        self.assertFalse(snapshot["available"])
        self.assertFalse(snapshot["is_live"])
        self.assertEqual(snapshot["fields"], {})

    def test_fake_source_exercises_connection_quality_and_recovery_states(self):
        canonical = {
            "contract": "canonical_aircraft_state.v2",
            "planning_state": {
                "sampled_at_epoch_ms": 1000,
                "source": {"system_id": 1, "component_id": 1},
            },
            "fields": {
                "latitude_deg": {
                    "value": 37.0,
                    "unit": "deg",
                    "status": "AVAILABLE",
                    "validity": "VALID",
                    "source_id": "1:1",
                }
            },
        }
        source = DeterministicFakeTelemetrySource(canonical)
        states = [source.snapshot() for _ in range(6)]
        self.assertEqual(
            [item["connection_state"] for item in states],
            ["CONNECTING", "CONNECTED", "STALE", "DATA INVALID", "CONNECTION LOST", "CONNECTED"],
        )
        self.assertEqual(states[0]["fields"], {})
        self.assertEqual(states[2]["fields"]["latitude_deg"]["status"], "STALE")
        self.assertEqual(states[3]["fields"]["latitude_deg"]["validity"], "INVALID")
        self.assertEqual(states[4]["fields"], {})
        self.assertTrue(all(item["is_simulated"] and not item["is_live"] for item in states))

    def test_run_api_filters_events_and_exports_evidence_read_only(self):
        with tempfile.TemporaryDirectory(prefix="five-layer-dashboard-") as temp:
            root = Path(temp)
            run_id = "20261112T000000Z-1234abcd"
            run_dir = root / run_id
            run_dir.mkdir()
            summary = {
                "run_id": run_id,
                "result": "PASS",
                "scenarios": [],
                "evidence_limitations": ["offline fake only"],
            }
            events = {
                "schema": "five_layer_observability_events.v1",
                "run_id": run_id,
                "events": [{
                    "schema": "five_layer_observability_event.v1",
                    "run_id": run_id,
                    "correlation_id": "command-1",
                    "scenario_id": "normal",
                    "layer": 2,
                    "layer_name": "Constraint validation",
                    "event_id": "event-1",
                    "timestamp_utc": "2026-11-12T00:00:00+00:00",
                    "input_summary": {},
                    "operation": "validate_canonical_cfr_json",
                    "output_summary": {},
                    "status": "VALIDATED",
                    "reason_code": None,
                    "duration_ms": 1.2,
                    "provenance": {"kind": "offline_in_memory"},
                }],
            }
            outputs = {
                "scenarios": {
                    "normal_processing": {
                        "run_id": run_id,
                        "scenario_id": "normal_processing",
                        "layer4": {
                            "canonical_document": {
                                "contract": "canonical_aircraft_state.v2",
                                "planning_state": {"source": {}, "sampled_at_epoch_ms": 1},
                                "fields": {},
                            }
                        }
                    }
                }
            }
            telemetry = {
                "source": {"kind": "offline_in_memory", "transport": "fake"},
                "fields": {},
            }
            health = {"assessment": {"state": "DEGRADED", "signals": []}}
            for name, payload in (
                ("summary.json", summary),
                ("layer_events.json", events),
                ("scenario_outputs.json", outputs),
                ("telemetry_snapshot.json", telemetry),
                ("health_assessment.json", health),
            ):
                (run_dir / name).write_text(json.dumps(payload), encoding="utf-8")

            service = DashboardService(root)
            status, _, body = service.get("/api/runs/latest?layer=2")
            self.assertEqual(status, 200)
            result = json.loads(body)
            self.assertEqual(result["events"]["total"], 1)
            self.assertEqual(len(result["event_history"]["events"]), 1)
            self.assertEqual(result["health_assessment"]["assessment"]["state"], "DEGRADED")

            status, content_type, markdown = service.get(f"/api/export/markdown?run_id={run_id}")
            self.assertEqual(status, 200)
            self.assertTrue(content_type.startswith("text/markdown"))
            self.assertIn(b"Constraint validation", markdown)

            status, content_type, json_export = service.get(
                f"/api/export/json?run_id={run_id}"
            )
            self.assertEqual(status, 200)
            self.assertEqual(content_type, "application/json")
            self.assertEqual(json.loads(json_export)["run_id"], run_id)

            status, _, telemetry_body = service.get("/api/telemetry")
            self.assertEqual(status, 200)
            self.assertEqual(json.loads(telemetry_body)["connection_state"], "DISCONNECTED")

            status, _, body = service.get("/api/runs/latest?limit=invalid")
            self.assertEqual(status, 400)
            self.assertIn("error", json.loads(body))

            old_dir = root / "20261111T000000Z-abcd1234"
            old_dir.mkdir()
            (old_dir / "summary.json").write_text(json.dumps(summary), encoding="utf-8")

            bad_run_id = "20261110T000000Z-acde1234"
            bad_dir = root / bad_run_id
            bad_dir.mkdir()
            bad_events = {
                **events,
                "run_id": bad_run_id,
                "events": [{**events["events"][0], "run_id": bad_run_id}],
            }
            for name, payload in (
                ("summary.json", {**summary, "run_id": bad_run_id}),
                ("layer_events.json", bad_events),
                ("scenario_outputs.json", {
                    "scenarios": {
                        "normal_processing": {
                            "run_id": bad_run_id,
                            "scenario_id": "healthy",
                            "layer4": outputs["scenarios"]["normal_processing"]["layer4"],
                        }
                    }
                }),
                ("telemetry_snapshot.json", telemetry),
                ("health_assessment.json", health),
            ):
                (bad_dir / name).write_text(json.dumps(payload), encoding="utf-8")
            with self.assertRaises(EvidenceError):
                load_run(root, bad_run_id)

            self.assertEqual(service.get("/api/runs")[0], 200)
            self.assertEqual(
                json.loads(service.get("/api/runs")[2])["runs"], [run_id]
            )

            status, content_type, html = service.static("/")
            self.assertEqual(status, 200)
            self.assertIn("text/html", content_type)
            self.assertIn(b"Five-Layer Read-Only Dashboard", html)

    def test_event_history_is_bounded_and_filterable(self):
        events = [
            {"layer": 1, "status": "SUCCESS", "timestamp_utc": "2026-11-12T00:00:00Z", "label": "input"},
            {"layer": 5, "status": "CRITICAL", "timestamp_utc": "2026-11-12T00:01:00Z", "label": "missing latitude"},
        ]
        result = filter_events(events, layer="5", errors_only=True, limit=1)
        self.assertEqual(result["total"], 1)
        self.assertEqual(result["events"][0]["label"], "missing latitude")
        bounded = filter_events(events, limit=1)
        self.assertTrue(bounded["truncated"])

    def test_layer_event_factory_correlates_actual_component_results(self):
        outputs = {
            "normal": {
                "observed_at_utc": "2026-11-12T00:00:00Z",
                "layer1": {"status": "SUCCESS", "cfr": {
                    "command_id": "cmd-1", "intent": "WAYPOINT_NAVIGATION", "constraints": []
                }},
                "layer2": {"status": "VALIDATED", "command_id": "cmd-1", "vmp_id": "vmp-1"},
                "layer3": {"status": "GENERATED", "mission_intent": "WAYPOINT_NAVIGATION", "trajectory_points": []},
                "layer4": {"status": "COMPLETED", "adapter": "ArduPilotAdapter", "transport": "in-memory fake",
                           "canonical_document": {"contract": "canonical_aircraft_state.v2"}},
                "layer5": {"scenario_assessment": {"status": "ASSESSED", "assessment": {
                    "state": "DEGRADED", "recovery_established": True, "signals": []
                }}},
                "timings": {
                    "layer2_validation_ms": 1.0,
                    "layer3_total_ms": 2.0,
                    "layer4_connect_ms": 0.1,
                    "canonical_handoff_ms": 0.2,
                    "layer4_execution_ms": 0.3,
                    "layer5_assessment_ms": 0.4,
                },
            }
        }
        events = build_layer_events(
            "20261112T000000Z-1234abcd",
            "GO TO WAYPOINT ALPHA",
            [{"scenario": "normal"}],
            outputs,
            0.5,
        )["events"]
        self.assertEqual([event["layer"] for event in events], [1, 2, 3, 4, 5])
        self.assertEqual(events[0]["correlation_id"], "cmd-1")
        self.assertAlmostEqual(events[3]["duration_ms"], 0.6)
        self.assertEqual(events[4]["output_summary"]["assessment_state"], "DEGRADED")


if __name__ == "__main__":
    unittest.main()
