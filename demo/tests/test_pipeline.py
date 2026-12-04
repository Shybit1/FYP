import json
import http.client
import io
import math
import os
import subprocess
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor
import unittest
import uuid
from pathlib import Path
from http.server import ThreadingHTTPServer
from unittest.mock import patch

import jsonschema

ROOT = Path(__file__).resolve().parents[2]
ROOT_DEMO = ROOT / "demo"
if str(ROOT_DEMO) not in __import__("sys").path:
    __import__("sys").path.insert(0, str(ROOT_DEMO))
import backend.server as server
from backend.planning_state import build_sitl_canonical_planning_state
import profile_latency

RUNNER = ROOT / "demo" / "backend" / "mission_runner"
RUNNER_SOURCE = ROOT / "demo" / "backend" / "mission_runner.cpp"
TCS_SCHEMA = json.loads((ROOT / "CFR-Validator-main" / "schemas" / "tcs.schema.json").read_text())


def run_cfr(cfr, adapter_mode="webots_simple", canonical_state_file=None):
    server.ensure_runner()
    runner_args = [str(RUNNER), adapter_mode]
    if canonical_state_file is not None:
        runner_args.append(f"--canonical-state-file={canonical_state_file}")
    else:
        runner_args.append("--demo-synthetic-state")
    result = subprocess.run(
        runner_args,
        input=json.dumps(cfr),
        text=True,
        capture_output=True,
        check=True,
        cwd=ROOT,
    )
    return json.loads(result.stdout)


def sitl_upload_canonical_state(now_ms):
    source = {
        "autopilot_id": 3,
        "system_id": 1,
        "component_id": 1,
        "vehicle_type": 2,
        "source_host": "127.0.0.1",
        "source_port": 14550,
    }
    values = {
        "latitude_deg": (37.0, "deg", "WGS84"),
        "longitude_deg": (-122.0, "deg", "WGS84"),
        "altitude_amsl_m": (100.09, "m", "AMSL"),
        "velocity_north_mps": (-0.01, "m/s", "NED"),
        "velocity_east_mps": (0.01, "m/s", "NED"),
        "velocity_down_mps": (0.0, "m/s", "NED"),
        "heading_deg_true_north": (0.0, "deg", "TRUE_NORTH"),
        "pitch_deg": (0.0, "deg", "BODY_ATTITUDE"),
        "roll_deg": (0.0, "deg", "BODY_ATTITUDE"),
        "airspeed_mps": (0.5, "m/s", "AIRSPEED"),
        "energy_state": (1.0, "ratio", "BATTERY_ENERGY"),
    }
    snapshot = {
        "provider_status": "AVAILABLE_TELEMETRY",
        "source": source,
        "sampled_at_epoch_ms": now_ms,
        "fields": {
            name: {
                "value": value,
                "unit": unit,
                "reference": reference,
                "validity": "VALID",
                "source_id": "1:1",
                "received_at_epoch_ms": now_ms,
            }
            for name, (value, unit, reference) in values.items()
        },
    }
    snapshot["fields"]["heading_deg_true_north"]["provenance"] = {
        "protocol": "MAVLink",
        "message": "GPS_RAW_INT",
        "field": "yaw",
    }
    return build_sitl_canonical_planning_state(snapshot, 1, 1, now_epoch_ms=now_ms)


class AvailableDiagnosticProvider:
    def snapshot(self):
        return {
            "provider_status": "AVAILABLE_TELEMETRY",
            "reason_code": None,
            "detail": None,
            "available": True,
        }


def cfr(intent, parameters, constraints=None):
    return {
        "schema_version": "1.0",
        "command_id": f"test-{intent.lower()}",
        "intent": intent,
        "parameters": parameters,
        "constraints": constraints or [],
    }


def demo_planning_config():
    return {
        "anchor_latitude_deg": 37.0,
        "anchor_longitude_deg": -122.0,
        "north_alignment_deg": 5.0,
        "terrain_height_m": 100.0,
        "mean_sea_level_offset_m": 30.0,
        "deployment_id": "dep-1",
        "vehicle_id": "veh-1",
        "bridge_run_id": "run-1",
        "provider_session_id": "session-1",
        "origin_id": "origin",
        "geodetic_anchor_id": "anchor-1",
        "north_alignment_id": "north-1",
        "terrain_reference_id": "terrain-1",
        "vertical_datum_id": "datum-1",
        "max_state_age_ms": 5000,
    }


def valid_planning_snapshot(now_epoch_s=None):
    received_at = time.time() if now_epoch_s is None else now_epoch_s
    fields = {
        "north_m": 1113.2,
        "east_m": 1113.2,
        "down_m": -100.0,
        "velocity_north_mps": 10.0,
        "velocity_east_mps": 0.0,
        "velocity_down_mps": 0.0,
        "heading_deg": 90.0,
        "world_height_m": 200.0,
        "airspeed_mps": 10.0,
        "pitch_deg": 2.0,
        "roll_deg": -3.0,
        "fuel_remaining_percent": 80.0,
        "energy_state": 0.9,
    }
    return {
        "provider_status": "AVAILABLE_TELEMETRY",
        "available": True,
        "deployment_id": "dep-1",
        "vehicle_id": "veh-1",
        "bridge_run_id": "run-1",
        "provider_session_id": "session-1",
        "provider_receive_epoch_s": received_at,
        "frame": {
            "world_frame_id": "world",
            "local_frame_id": "local",
            "origin_id": "origin:run-1",
            "axis_convention": "NED",
            "geodetic_anchor_id": "anchor-1",
            "transform_version": "DEMO_PLANAR_NED_TO_WGS84_V1",
            "north_alignment_id": "north-1",
        },
        "fields": {
            name: {
                "value": value,
                "unit": "m",
                "validity": "VALID",
                "provenance": {"kind": "simulator_world", "backend": "test", "source_id": name},
            }
            for name, value in fields.items()
        },
    }


def execute_demo_command(command, **kwargs):
    return server.execute_command(command, adapter_mode="demo_synthetic", **kwargs)


class DemoPipelineTests(unittest.TestCase):
    def setUp(self):
        self.provider_patcher = patch.object(
            server, "DIAGNOSTIC_PROVIDER", AvailableDiagnosticProvider()
        )
        self.provider_patcher.start()

    def tearDown(self):
        self.provider_patcher.stop()

    def test_canonical_planning_state_is_consumed_by_mission_runner(self):
        canonical = {
            "contract": "canonical_aircraft_state.v1",
            "state": {
                "position": {"latitude": 37.0001, "longitude": -122.0001, "altitude": 130.0},
                "velocity": {"east": 0.871557427, "north": 9.961946981, "down": 0.0},
                "heading": 95.0,
                "pitch": 2.0,
                "roll": -3.0,
                "airspeed": 10.0,
                "altitude_agl": 50.0,
                "altitude_amsl": 130.0,
                "vertical_velocity": 0.0,
                "fuel_remaining_percent": 80.0,
                "energy_state": 0.9,
                "is_valid": True,
                "position_valid": True,
                "velocity_valid": True,
                "airspeed_valid": True,
                "timestamp_ms": int(time.time() * 1000),
            },
            "planning_state": {"contract": "planning_aircraft_state.v1"},
        }
        with tempfile.NamedTemporaryFile(mode="w", suffix=".json") as source:
            json.dump(canonical, source)
            source.flush()
            value = run_cfr(
                cfr("WAYPOINT_NAVIGATION", {"target": {"kind": "WAYPOINT", "name": "ALPHA"}}),
                canonical_state_file=source.name,
            )
        self.assertEqual(value["vmp"]["status"], "VALIDATED")
        self.assertEqual(value["vmp"]["predicted_trajectory"][0]["latitude"], 37.0001)
        self.assertEqual(value["tcs"]["contract_version"], "2.0")
        self.assertGreater(len(value["tcs"]["points"]), 0)
        self.assertEqual(value["status"], "UNKNOWN")

    def test_dashboard_startup_is_read_only_and_exposes_readiness_indicators(self):
        html = (ROOT / "demo" / "frontend" / "index.html").read_text()
        javascript = (ROOT / "demo" / "frontend" / "app.js").read_text()
        self.assertIn('id="pipeline-readiness"', html)
        self.assertIn('id="telemetry-readiness"', html)
        self.assertIn('id="planning-readiness"', html)
        self.assertIn('id="execution-readiness"', html)
        self.assertIn("fetch('/api/telemetry'", javascript)
        self.assertIn("fetch('/api/planning-state'", javascript)
        startup = javascript.split("async function initialize()", 1)[1].split("initialize();", 1)[0]
        self.assertNotIn("fetch('/command'", startup)

    def test_health_and_presets_are_read_only_get_resources(self):
        httpd = ThreadingHTTPServer(("127.0.0.1", 0), server.Handler)
        worker = threading.Thread(target=httpd.serve_forever, daemon=True)
        worker.start()
        try:
            connection = http.client.HTTPConnection(*httpd.server_address, timeout=2)
            connection.request("GET", "/api/health")
            health_response = connection.getresponse()
            health = json.loads(health_response.read())
            self.assertEqual(health_response.status, 200)
            self.assertEqual(health["status"], "ok")

            connection.request("GET", "/api/presets")
            presets_response = connection.getresponse()
            presets = json.loads(presets_response.read())
            connection.close()
            self.assertEqual(presets_response.status, 200)
            self.assertEqual(presets["presets"], server.PRESETS)
        finally:
            httpd.shutdown()
            httpd.server_close()
            worker.join(timeout=2)

    def test_webots_stale_heartbeat_is_rejected_before_runner_submission(self):
        stale_provider = __import__("unittest").mock.Mock()
        stale_provider.snapshot.return_value = {
            "provider_status": "STALE",
            "reason_code": "RECEIPT_FRESHNESS_EXPIRED",
            "detail": "Webots state heartbeat became stale before accepted source sample could be refreshed",
            "available": False,
        }
        with patch.object(server, "DIAGNOSTIC_PROVIDER", stale_provider), \
             patch.object(server, "ensure_runner") as ensure_runner:
            value = server.execute_command("GO TO WAYPOINT ALPHA")

        ensure_runner.assert_not_called()
        stale_provider.snapshot.assert_called_once_with()
        self.assertEqual(value["status"], "REJECTED")
        self.assertEqual(value["layer1"]["status"], "SUCCESS")
        self.assertEqual(value["layer2"]["status"], "REJECTED")
        self.assertEqual(value["layer3"], {"status": "NOT_EXECUTED"})
        failure = value["layer2"]["failure"]
        self.assertEqual(failure["code"], "RECEIPT_FRESHNESS_EXPIRED")
        self.assertIn("heartbeat", failure["message"].lower())
        self.assertNotIn("flight_execution", value)
        self.assertNotIn("tcs", value["layer3"])

    def test_available_telemetry_without_planning_config_rejects_before_runner(self):
        provider = __import__("unittest").mock.Mock()
        provider.snapshot.return_value = valid_planning_snapshot()
        with tempfile.TemporaryDirectory() as tmpdir, \
             patch.object(server, "DIAGNOSTIC_PROVIDER", provider), \
             patch.object(server, "STATUS_DIRECTORY", Path(tmpdir)), \
             patch.dict(os.environ, {"MISSION_CONSOLE_PLANNING_STATE_CONFIG": ""}), \
             patch.object(server, "ensure_runner") as ensure_runner, \
             patch.object(server.subprocess, "Popen") as popen:
            value = server.execute_command("GO TO WAYPOINT ALPHA")

        ensure_runner.assert_not_called()
        popen.assert_not_called()
        provider.snapshot.assert_called_once_with()
        self.assertEqual(value["status"], "REJECTED")
        self.assertEqual(value["layer2"]["failure"]["code"], "PLANNING_CONFIGURATION_MISSING")
        self.assertEqual(value["layer2"]["failure"]["stage"], "canonical_planning_state")
        self.assertEqual(value["layer3"], {"status": "NOT_EXECUTED"})
        self.assertNotIn("flight_execution", value)

    def test_ardupilot_sitl_without_authoritative_state_rejects_before_runner(self):
        sitl_probe = __import__("unittest").mock.Mock()
        sitl_probe.return_value = {
            "provider_status": "CONFIGURATION_MISSING",
            "reason_code": "NO_SITL_TELEMETRY",
        }
        with tempfile.TemporaryDirectory() as tmpdir, \
             patch.object(server, "read_sitl_telemetry_snapshot", sitl_probe), \
             patch.object(server, "STATUS_DIRECTORY", Path(tmpdir)), \
             patch.dict(os.environ, {"MISSION_CONSOLE_PLANNING_STATE_CONFIG": json.dumps(demo_planning_config())}), \
             patch.object(server, "ensure_runner") as ensure_runner, \
             patch.object(server.subprocess, "Popen") as popen:
            value = server.execute_command(
                "GO TO WAYPOINT ALPHA",
                adapter_mode="ardupilot_sitl",
            )

        ensure_runner.assert_not_called()
        popen.assert_not_called()
        sitl_probe.assert_called_once_with()
        self.assertEqual(value["status"], "REJECTED")
        self.assertEqual(value["context"]["label"], "ArduPilot SITL planning telemetry required")
        self.assertEqual(value["layer2"]["failure"]["code"], "SITL_CANONICAL_STATE_REJECTED")
        self.assertIn("SITL_TELEMETRY_UNAVAILABLE", value["layer2"]["failure"]["message"])
        self.assertEqual(value["layer2"]["failure"]["stage"], "canonical_planning_state")
        self.assertEqual(value["layer3"], {"status": "NOT_EXECUTED"})
        self.assertNotIn("flight_execution", value)

    def test_sitl_upload_requires_runtime_verified_network_isolation_before_connect(self):
        server.ensure_runner()
        with tempfile.TemporaryDirectory() as tmpdir:
            now_ms = int(time.time() * 1000)
            canonical_path = Path(tmpdir) / "canonical-state.json"
            canonical_path.write_text(json.dumps(sitl_upload_canonical_state(now_ms)))
            pre_upload_path = Path(tmpdir) / "pre-upload-evidence.json"
            environment = os.environ.copy()
            environment.pop("MISSION_CONSOLE_SITL_PID", None)
            result = subprocess.run(
                [
                    str(RUNNER),
                    "ardupilot_sitl",
                    f"--canonical-state-file={canonical_path}",
                    f"--pre-upload-evidence-file={pre_upload_path}",
                    "--upload-sitl-mission-only",
                ],
                input=json.dumps(cfr(
                    "WAYPOINT_NAVIGATION",
                    {"target": {"kind": "WAYPOINT", "name": "ALPHA"}},
                )),
                text=True,
                capture_output=True,
                check=True,
                cwd=ROOT,
                env=environment,
                timeout=30,
            )
            pre_upload = json.loads(pre_upload_path.read_text())

        value = json.loads(result.stdout)
        self.assertEqual(value["timings"]["stages"]["layer2_validation"]["status"], "SUCCEEDED")
        self.assertEqual(value["timings"]["stages"]["layer3_generation"]["status"], "SUCCEEDED")
        self.assertFalse(value["network_isolation"]["verified"])
        self.assertIn("MISSION_CONSOLE_SITL_PID", value["network_isolation"]["reason"])
        self.assertEqual(value["mission_upload"]["outcome"], "REJECTED")
        self.assertEqual(value["flight_execution"]["status"], "NOT_STARTED")
        self.assertEqual(value["timings"]["stages"]["adapter_connect"]["status"], "NOT_REACHED")
        self.assertEqual(pre_upload["contract"], "prd25_pre_upload_evidence.v1")
        self.assertEqual(pre_upload["tcs"], value["tcs"])
        self.assertEqual(len(pre_upload["controller_mission"]["items"]), len(value["tcs"]["points"]))
        self.assertTrue(all(
            item["frame"] == 5 and item["command"] == 16
            for item in pre_upload["controller_mission"]["items"]
        ))

    def test_sitl_read_only_verification_requires_runtime_isolation_before_request(self):
        server.ensure_runner()
        with tempfile.TemporaryDirectory() as tmpdir:
            now_ms = int(time.time() * 1000)
            canonical_path = Path(tmpdir) / "canonical-state.json"
            canonical_path.write_text(json.dumps(sitl_upload_canonical_state(now_ms)))
            historical = json.loads(
                (ROOT / "demo" / "results" / "LAYER_1_TO_4_PRD2_EVIDENCE.json").read_text()
            )
            tcs = historical["pipeline"]["layer3"]["tcs"]
            prior_evidence = {
                "tcs": tcs,
                "vmp": {
                    "original_cfr": historical["pipeline"]["layer1"]["cfr"],
                },
                "mission_upload": {
                    "upload_acknowledged": True,
                    "item_count": len(tcs["points"]),
                    "submitted_at_ms": 1,
                    "acknowledged_at_ms": 2,
                },
            }
            evidence_path = Path(tmpdir) / "prior-upload-evidence.json"
            evidence_path.write_text(json.dumps(prior_evidence))
            environment = os.environ.copy()
            environment.pop("MISSION_CONSOLE_SITL_PID", None)
            environment["MISSION_CONSOLE_SITL_MISSION_TARGET_HOST"] = "127.0.0.1"
            environment["MISSION_CONSOLE_SITL_MISSION_TARGET_PORT"] = "14550"
            environment["MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT"] = "14551"
            result = subprocess.run(
                [
                    str(RUNNER),
                    "ardupilot_sitl",
                    f"--canonical-state-file={canonical_path}",
                    f"--upload-evidence-file={evidence_path}",
                    "--verify-sitl-mission-only",
                ],
                input=json.dumps(tcs),
                text=True,
                capture_output=True,
                check=False,
                cwd=ROOT,
                env=environment,
                timeout=30,
            )

        self.assertEqual(result.returncode, 0, f"{result.stderr}\n{result.stdout}")
        value = json.loads(result.stdout)
        self.assertFalse(value["network_isolation"]["verified"])
        self.assertIn("MISSION_CONSOLE_SITL_PID", value["network_isolation"]["reason"])
        self.assertEqual(value["mission_readback"]["outcome"], "REJECTED")
        self.assertEqual(
            value["mission_readback"]["reason"],
            "SITL network isolation was not verified: " + value["network_isolation"]["reason"],
        )
        self.assertEqual(value["flight_execution"]["status"], "NOT_STARTED")
        self.assertEqual(value["timings"]["stages"]["adapter_connect"]["status"], "NOT_REACHED")

    def test_available_telemetry_with_invalid_canonical_metadata_rejects_before_runner(self):
        snapshot = valid_planning_snapshot()
        snapshot["fields"].pop("fuel_remaining_percent")
        provider = __import__("unittest").mock.Mock()
        provider.snapshot.return_value = snapshot
        with tempfile.TemporaryDirectory() as tmpdir, \
             patch.object(server, "DIAGNOSTIC_PROVIDER", provider), \
             patch.object(server, "STATUS_DIRECTORY", Path(tmpdir)), \
             patch.dict(os.environ, {"MISSION_CONSOLE_PLANNING_STATE_CONFIG": json.dumps(demo_planning_config())}), \
             patch.object(server, "ensure_runner") as ensure_runner, \
             patch.object(server.subprocess, "Popen") as popen:
            value = server.execute_command("GO TO WAYPOINT ALPHA")

        ensure_runner.assert_not_called()
        popen.assert_not_called()
        provider.snapshot.assert_called_once_with()
        self.assertEqual(value["status"], "REJECTED")
        self.assertEqual(value["layer2"]["failure"]["code"], "PLANNING_STATE_REJECTED")
        self.assertIn("fuel_remaining_percent", value["layer2"]["failure"]["message"])
        self.assertEqual(value["layer3"], {"status": "NOT_EXECUTED"})

    def test_valid_live_snapshot_is_converted_once_before_runner(self):
        snapshot = valid_planning_snapshot()
        provider = __import__("unittest").mock.Mock()
        provider.snapshot.side_effect = [
            snapshot,
            {**snapshot, "provider_session_id": "must-not-be-read"},
        ]
        process = __import__("unittest").mock.Mock()
        process.stdin = io.StringIO()
        process.poll.return_value = 0
        process.wait.return_value = 0
        bridge = {
            "status": "UNKNOWN",
            "vmp": {"status": "VALIDATED"},
            "mission": {"command_id": "test-waypoint_navigation"},
            "tcs": {"contract_version": "2.0", "points": [{"time_from_start_s": 1}]},
            "flight_execution": {"status": "UNKNOWN"},
            "timings": {"clock_domain": "std::chrono::steady_clock", "duration_unit": "ms", "stages": {}},
        }

        def fake_popen(args, *, stdout, **kwargs):
            canonical_arg = next(arg for arg in args if arg.startswith("--canonical-state-file="))
            canonical_path = Path(canonical_arg.split("=", 1)[1])
            self.assertTrue(canonical_path.is_file())
            canonical = json.loads(canonical_path.read_text())
            self.assertEqual(canonical["contract"], "canonical_aircraft_state.v1")
            self.assertEqual(canonical["state"]["heading"], 95.0)
            stdout.write(json.dumps(bridge) + "\n")
            return process

        with tempfile.TemporaryDirectory() as tmpdir, \
             patch.object(server, "DIAGNOSTIC_PROVIDER", provider), \
             patch.object(server, "STATUS_DIRECTORY", Path(tmpdir)), \
             patch.dict(os.environ, {"MISSION_CONSOLE_PLANNING_STATE_CONFIG": json.dumps(demo_planning_config())}), \
             patch.object(server, "ensure_runner") as ensure_runner, \
             patch.object(server.subprocess, "Popen", side_effect=fake_popen) as popen:
            value = server.execute_command("GO TO WAYPOINT ALPHA")

        ensure_runner.assert_called_once_with()
        popen.assert_called_once()
        provider.snapshot.assert_called_once_with()
        self.assertIn("--canonical-state-file=", " ".join(popen.call_args.args[0]))
        self.assertEqual(value["layer2"]["status"], "SUCCESS")
        self.assertEqual(value["layer3"]["status"], "SUCCESS")
        self.assertEqual(value["layer3"]["tcs"]["contract_version"], "2.0")

    def test_configured_canonical_planning_state_reaches_direct_runner(self):
        now = time.time()
        snapshot = {
            "provider_status": "AVAILABLE_TELEMETRY",
            "available": True,
            "deployment_id": "dep-1",
            "vehicle_id": "veh-1",
            "bridge_run_id": "run-1",
            "provider_session_id": "session-1",
            "provider_receive_epoch_s": now,
            "frame": {
                "world_frame_id": "world",
                "local_frame_id": "local",
                "origin_id": "origin:run-1",
                "axis_convention": "NED",
                "geodetic_anchor_id": "anchor-1",
                "transform_version": "DEMO_PLANAR_NED_TO_WGS84_V1",
                "north_alignment_id": "north-1",
            },
            "fields": {
                name: {
                    "value": value,
                    "unit": "m",
                    "validity": "VALID",
                    "provenance": {"kind": source, "backend": "test", "source_id": name},
                }
                for name, value, source in (
                    ("north_m", 1113.2, "simulator_world"),
                    ("east_m", 1113.2, "simulator_world"),
                    ("down_m", -100.0, "simulator_world"),
                    ("velocity_north_mps", 10.0, "simulator_world"),
                    ("velocity_east_mps", 0.0, "simulator_world"),
                    ("velocity_down_mps", 0.0, "simulator_world"),
                    ("heading_deg", 90.0, "simulator_world"),
                    ("world_height_m", 200.0, "simulator_world"),
                    ("airspeed_mps", 10.0, "sensor_derived"),
                    ("pitch_deg", 2.0, "sensor_derived"),
                    ("roll_deg", -3.0, "sensor_derived"),
                    ("fuel_remaining_percent", 80.0, "sensor_derived"),
                    ("energy_state", 0.9, "sensor_derived"),
                )
            },
        }
        config = {
            "anchor_latitude_deg": 37.0,
            "anchor_longitude_deg": -122.0,
            "north_alignment_deg": 5.0,
            "terrain_height_m": 100.0,
            "mean_sea_level_offset_m": 30.0,
            "deployment_id": "dep-1",
            "vehicle_id": "veh-1",
            "bridge_run_id": "run-1",
            "provider_session_id": "session-1",
            "origin_id": "origin",
            "geodetic_anchor_id": "anchor-1",
            "north_alignment_id": "north-1",
            "terrain_reference_id": "terrain-1",
            "vertical_datum_id": "datum-1",
            "max_state_age_ms": 5000,
        }
        provider = __import__("unittest").mock.Mock()
        provider.snapshot.side_effect = [
            snapshot,
            {**snapshot, "provider_session_id": "session-that-must-not-be-used"},
        ]
        with patch.object(server, "DIAGNOSTIC_PROVIDER", provider), patch.dict(
            os.environ, {"MISSION_CONSOLE_PLANNING_STATE_CONFIG": json.dumps(config)}
        ):
            value = server.execute_command("GO TO WAYPOINT ALPHA")

        self.assertEqual(value["layer2"]["status"], "SUCCESS")
        self.assertEqual(value["layer3"]["status"], "SUCCESS")
        self.assertEqual(value["layer3"]["tcs"]["contract_version"], "2.0")
        provider.snapshot.assert_called_once_with()
        self.assertAlmostEqual(value["layer2"]["vmp"]["predicted_trajectory"][0]["latitude"], 37.01, places=6)
        self.assertAlmostEqual(value["layer2"]["vmp"]["predicted_trajectory"][0]["longitude"], -121.987478643, places=6)

    def test_status_endpoint_returns_unknown_for_unknown_execution(self):
        httpd = ThreadingHTTPServer(("127.0.0.1", 0), server.Handler)
        worker = threading.Thread(target=httpd.serve_forever, daemon=True)
        worker.start()
        try:
            connection = http.client.HTTPConnection(*httpd.server_address, timeout=2)
            connection.request("GET", "/status/does-not-exist")
            response = connection.getresponse()
            payload = json.loads(response.read())
            connection.close()
            self.assertEqual(response.status, 404)
            self.assertEqual(payload["current_state"], "UNKNOWN")
            self.assertEqual(payload["outcome"], "UNKNOWN")
            self.assertNotEqual(payload["outcome"], "SUCCESS")
        finally:
            httpd.shutdown()
            httpd.server_close()
            worker.join(timeout=2)

    def test_status_endpoint_reports_timestamped_transitions_and_memory_scope(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            old_directory = server.STATUS_DIRECTORY
            server.STATUS_DIRECTORY = Path(tmpdir)
            execution_id = f"test-{uuid.uuid4().hex}"
            status_path = server._status_path(execution_id)
            server._register_execution(execution_id, "webots_simple", status_path)
            status_path.write_text(
                json.dumps({"stage": "generated", "status": "GENERATED", "timestamp_ms": 100}) + "\n" +
                json.dumps({"stage": "submitted", "status": "SUBMITTED", "timestamp_ms": 110}) + "\n" +
                json.dumps({"stage": "unknown", "status": "UNKNOWN", "reason": "heartbeat stale"}) + "\n",
                encoding="utf-8",
            )
            try:
                code, payload = server.execution_status(execution_id)
            finally:
                with server.STATUS_LOCK:
                    server.EXECUTION_RECORDS.pop(execution_id, None)
                server.STATUS_DIRECTORY = old_directory
            self.assertEqual(code, 200)
            self.assertEqual(payload["current_state"], "UNKNOWN")
            self.assertTrue(payload["in_memory_only"])
            self.assertEqual([entry["status"] for entry in payload["transitions"][-3:]], ["GENERATED", "SUBMITTED", "UNKNOWN"])
            self.assertEqual(payload["flight_execution"]["stages"]["generated"]["timestamp_ms"], 100)
            self.assertNotIn("timestamp_ms", payload["flight_execution"]["stages"]["unknown"])

    def test_duplicate_execution_id_preserves_original_status_history(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            execution_id = f"duplicate-{uuid.uuid4().hex}"
            with patch.object(server, "STATUS_DIRECTORY", Path(tmpdir)), \
                 patch.object(server, "STATUS_NAMESPACE", "duplicate-history"):
                try:
                    server.execute_command("not a recognized flight command", execution_id=execution_id)
                    with self.assertRaisesRegex(ValueError, "already been used"):
                        server.execute_command("not a recognized flight command", execution_id=execution_id)
                    code, payload = server.execution_status(execution_id)
                finally:
                    with server.STATUS_LOCK:
                        server.EXECUTION_RECORDS.pop(execution_id, None)

        self.assertEqual(code, 200)
        self.assertEqual(payload["execution_id"], execution_id)
        self.assertEqual(payload["transitions"][0]["status"], "RECEIVED")
        self.assertTrue(payload["finished"])

    def test_concurrent_duplicate_execution_id_is_rejected_once(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            execution_id = f"concurrent-{uuid.uuid4().hex}"
            with patch.object(server, "STATUS_DIRECTORY", Path(tmpdir)), \
                 patch.object(server, "STATUS_NAMESPACE", "concurrent-identity"), \
                 ThreadPoolExecutor(max_workers=8) as executor:
                futures = [
                    executor.submit(
                        server.execute_command,
                        "not a recognized flight command",
                        execution_id=execution_id,
                    )
                    for _ in range(16)
                ]
                outcomes = []
                duplicate_errors = 0
                for future in futures:
                    try:
                        outcomes.append(future.result())
                    except ValueError as error:
                        duplicate_errors += 1
                        self.assertIn("already been used", str(error))

                code, status = server.execution_status(execution_id)
            with server.STATUS_LOCK:
                server.EXECUTION_RECORDS.pop(execution_id, None)

        self.assertEqual(code, 200)
        self.assertEqual(len(outcomes), 1)
        self.assertEqual(duplicate_errors, 15)
        self.assertEqual(status["execution_id"], execution_id)

    def test_reused_execution_id_is_isolated_by_restart_namespace(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            execution_id = f"restart-{uuid.uuid4().hex}"
            root = Path(tmpdir)
            try:
                with patch.object(server, "STATUS_DIRECTORY", root), \
                     patch.object(server, "STATUS_NAMESPACE", "run-old"):
                    old_path = server._status_path(execution_id)
                    server._register_execution(execution_id, "webots_simple", old_path)
                    old_path.write_text(
                        json.dumps({"stage": "completed", "status": "COMPLETED", "timestamp_ms": 100}) + "\n",
                        encoding="utf-8",
                    )
                    code_before_restart, old_status = server.execution_status(execution_id)

                with server.STATUS_LOCK:
                    server.EXECUTION_RECORDS.pop(execution_id, None)
                code_during_restart, unknown_status = server.execution_status(execution_id)

                with patch.object(server, "STATUS_DIRECTORY", root), \
                     patch.object(server, "STATUS_NAMESPACE", "run-new"):
                    new_path = server._status_path(execution_id)
                    server._register_execution(execution_id, "ardupilot_sitl", new_path)
                    new_path.write_text(
                        json.dumps({"stage": "failed", "status": "FAILED", "timestamp_ms": 200}) + "\n",
                        encoding="utf-8",
                    )
                    code_after_restart, new_status = server.execution_status(execution_id)
                old_namespace_path = root / "run-old" / f"{execution_id}.jsonl"
                new_namespace_path = root / "run-new" / f"{execution_id}.jsonl"
                old_namespace_text = old_namespace_path.read_text(encoding="utf-8")
                new_namespace_text = new_namespace_path.read_text(encoding="utf-8")
            finally:
                with server.STATUS_LOCK:
                    server.EXECUTION_RECORDS.pop(execution_id, None)

        self.assertEqual((code_before_restart, code_during_restart, code_after_restart), (200, 404, 200))
        self.assertEqual(unknown_status["outcome"], "UNKNOWN")
        self.assertEqual(old_status["flight_execution"]["stages"]["completed"]["status"], "COMPLETED")
        self.assertEqual(new_status["flight_execution"]["stages"]["failed"]["status"], "FAILED")
        self.assertEqual(new_status["flight_execution"]["stages"]["completed"]["status"], "NOT_REACHED")
        self.assertNotEqual(old_namespace_path, new_namespace_path)
        self.assertIn("COMPLETED", old_namespace_text)
        self.assertIn("FAILED", new_namespace_text)

    def test_status_history_is_isolated_between_concurrent_execution_ids(self):
        execution_ids = [f"isolated-a-{uuid.uuid4().hex}", f"isolated-b-{uuid.uuid4().hex}"]
        with tempfile.TemporaryDirectory() as tmpdir:
            try:
                with patch.object(server, "STATUS_DIRECTORY", Path(tmpdir)), \
                     patch.object(server, "STATUS_NAMESPACE", "isolation"):
                    paths = [server._status_path(execution_id) for execution_id in execution_ids]
                    for execution_id, path in zip(execution_ids, paths):
                        server._register_execution(execution_id, "webots_simple", path)
                        path.write_text("", encoding="utf-8")
                        server._append_transition(execution_id, {
                            "stage": "submitted",
                            "status": "SUBMITTED",
                            "timestamp_ms": 100,
                        })
                    server._append_transition(execution_ids[0], {
                        "stage": "completed",
                        "status": "COMPLETED",
                        "timestamp_ms": 110,
                    })
                    _, first = server.execution_status(execution_ids[0])
                    _, second = server.execution_status(execution_ids[1])
            finally:
                with server.STATUS_LOCK:
                    for execution_id in execution_ids:
                        server.EXECUTION_RECORDS.pop(execution_id, None)

        self.assertEqual([entry["status"] for entry in first["transitions"]], ["RECEIVED", "SUBMITTED", "COMPLETED"])
        self.assertEqual([entry["status"] for entry in second["transitions"]], ["RECEIVED", "SUBMITTED"])

    def test_latency_fields_are_valid_and_correlated(self):
        value = execute_demo_command("GO TO WAYPOINT ALPHA")
        latency = value["latency"]
        self.assertEqual(latency["execution_id"], value["execution_id"])
        self.assertEqual(latency["adapter_execution_id"], value["flight_execution"]["execution_id"])
        self.assertEqual(latency["end_to_end"]["clock_domain"], "time.perf_counter")
        self.assertGreaterEqual(latency["end_to_end"]["duration_ms"], 0)
        self.assertEqual(latency["runner_timings"]["clock_domain"], "std::chrono::steady_clock")
        expected = {
            "layer2_validation", "layer3_adaptation", "layer3_generation", "adapter_connect",
            "adapter_prepare", "adapter_submit", "adapter_status_polling", "layer4_total", "runner_total",
        }
        self.assertTrue(expected.issubset(latency["runner_timings"]["stages"]))
        for measurements in (latency["python_stages"], latency["runner_timings"]["stages"]):
            for measurement in measurements.values():
                duration = measurement.get("duration_ms")
                if duration is not None:
                    self.assertTrue(math.isfinite(duration))
                    self.assertGreaterEqual(duration, 0)

    def test_latency_summary_counts_missing_and_invalid_durations(self):
        summary = profile_latency.summarize([
            {"stages": {
                "measured": {"duration_ms": 2.0, "status": "SUCCEEDED"},
                "not_reached": {"duration_ms": None, "status": "NOT_REACHED"},
                "invalid": {"duration_ms": float("nan"), "status": "ERROR"},
            }},
            {"stages": {
                "measured": {"duration_ms": 4.0, "status": "FAILED"},
            }},
        ])
        self.assertEqual(summary["measured"]["sample_count"], 2)
        self.assertEqual(summary["measured"]["median_ms"], 3.0)
        self.assertEqual(summary["measured"]["statuses"], {"FAILED": 1, "SUCCEEDED": 1})
        self.assertEqual(summary["not_reached"]["sample_count"], 0)
        self.assertIsNone(summary["not_reached"]["median_ms"])
        self.assertEqual(summary["not_reached"]["statuses"], {"NOT_REACHED": 1})
        self.assertEqual(summary["not_reached"]["missing_duration_count"], 1)
        self.assertEqual(summary["invalid"]["invalid_duration_count"], 1)

    def test_layer1_failure_has_failed_timing_and_unreached_runner(self):
        value = execute_demo_command("not a recognized flight command")
        self.assertEqual(value["layer1"]["status"], "REJECTED")
        self.assertEqual(value["latency"]["python_stages"]["layer1_normalize_and_cfr"]["status"], "FAILED")
        self.assertEqual(value["latency"]["python_stages"]["runner_round_trip"]["status"], "NOT_REACHED")
        self.assertIsNone(value["latency"]["python_stages"]["runner_round_trip"]["duration_ms"])

    def test_bare_hold_is_rejected_before_layer4_submission(self):
        value = execute_demo_command("HOLD POSITION")
        self.assertEqual(value["layer1"]["status"], "REJECTED")
        self.assertEqual(value["layer1"]["failure"]["message"], "Hold duration is required")
        self.assertEqual(value["layer2"]["status"], "NOT_EXECUTED")
        self.assertEqual(value["layer3"]["status"], "NOT_EXECUTED")
        stages = value["latency"]["runner_timings"]["stages"]
        self.assertEqual(stages, {})
        self.assertEqual(value["latency"]["python_stages"]["runner_round_trip"]["status"], "NOT_REACHED")

    def test_layer1_rejects_zero_negative_and_malformed_hold_durations(self):
        for command in ("HOLD FOR 0 SECONDS", "HOLD FOR -5 SECONDS", "HOLD FOR 5 METERS"):
            with self.subTest(command=command):
                value = execute_demo_command(command)
                self.assertEqual(value["layer1"]["status"], "REJECTED")
                self.assertEqual(value["layer2"]["status"], "NOT_EXECUTED")
                self.assertEqual(value["layer3"]["status"], "NOT_EXECUTED")
                self.assertEqual(
                    value["latency"]["python_stages"]["runner_round_trip"]["status"],
                    "NOT_REACHED",
                )

    def test_layer2_rejects_external_hold_without_duration_before_layer4(self):
        invalid_durations = (
            (None, "duration"),
            ({"value": 0, "unit": "SECONDS"}, "positive"),
            ({"value": -5, "unit": "SECONDS"}, "positive"),
            ({"value": 30}, "unit"),
            ({"unit": "SECONDS"}, "value"),
            ({"value": "NaN", "unit": "SECONDS"}, "duration"),
            ({"value": 5, "unit": "DAYS"}, "duration"),
        )
        for duration, error_text in invalid_durations:
            with self.subTest(duration=duration):
                parameters = {"mode": "LOITER", "hold_position": True}
                if duration is not None:
                    parameters["duration"] = duration
                value = run_cfr(cfr("HOLD_LOITER", parameters))
                self.assertEqual(value["status"], "REJECTED")
                self.assertEqual(value["stage"], "LAYER_2")
                self.assertIn(error_text, value["failure"]["message"].lower())
                self.assertNotIn("tcs", value)
                self.assertNotIn("flight_execution", value)
                stages = value["timings"]["stages"]
                for stage in ("adapter_connect", "adapter_prepare", "adapter_submit"):
                    self.assertEqual(stages[stage]["status"], "NOT_REACHED")

    def test_five_second_hold_is_preserved_and_tcs_schema_valid(self):
        value = execute_demo_command("HOLD POSITION FOR 5 SECONDS")
        self.assertEqual(value["layer1"]["status"], "SUCCESS")
        self.assertEqual(value["layer1"]["cfr"]["parameters"]["duration"], {
            "value": 5.0,
            "unit": "SECONDS",
        })
        self.assertEqual(value["layer2"]["status"], "SUCCESS")
        self.assertEqual(value["layer3"]["status"], "SUCCESS")
        tcs = value["layer3"]["tcs"]
        jsonschema.Draft202012Validator(TCS_SCHEMA).validate(tcs)
        self.assertEqual(tcs["contract_version"], "2.0")
        self.assertEqual(tcs["parameters"]["duration_seconds"], 5)
        self.assertEqual(tcs["points"][-1]["time_from_start_s"], 5)
        stages = value["latency"]["runner_timings"]["stages"]
        self.assertEqual(stages["adapter_connect"]["status"], "SUCCEEDED")
        self.assertNotEqual(stages["adapter_prepare"]["status"], "NOT_REACHED")
        self.assertEqual(value["flight_execution"]["stages"]["generated"]["status"], "GENERATED")

    def test_three_hundred_second_hold_is_allowed_and_301_seconds_stops_before_layer4(self):
        accepted = execute_demo_command("HOLD POSITION FOR 300 SECONDS")
        self.assertEqual(accepted["layer1"]["status"], "SUCCESS")
        self.assertEqual(accepted["layer2"]["status"], "SUCCESS")
        self.assertEqual(accepted["layer3"]["status"], "SUCCESS")
        tcs = accepted["layer3"]["tcs"]
        jsonschema.Draft202012Validator(TCS_SCHEMA).validate(tcs)
        self.assertEqual(tcs["contract_version"], "2.0")
        self.assertEqual(tcs["parameters"]["duration_seconds"], 300)
        self.assertEqual(tcs["points"][-1]["time_from_start_s"], 300)

        rejected = execute_demo_command("HOLD POSITION FOR 301 SECONDS")
        self.assertEqual(rejected["layer1"]["status"], "SUCCESS")
        self.assertEqual(rejected["layer2"]["status"], "SUCCESS")
        self.assertEqual(rejected["layer3"]["status"], "REJECTED")
        self.assertIn("exceeds configured horizon", rejected["layer3"]["failure"]["message"])
        self.assertNotIn("tcs", rejected["layer3"])
        stages = rejected["latency"]["runner_timings"]["stages"]
        for stage in ("adapter_connect", "adapter_prepare", "adapter_submit"):
            self.assertEqual(stages[stage]["status"], "NOT_REACHED")

    def test_bridge_killed_runner_keeps_timeout_timing_status(self):
        process = __import__("unittest").mock.Mock()
        process.stdin = io.StringIO()
        process.poll.return_value = None
        process.wait.return_value = -9
        with patch.object(server, "ensure_runner"), \
             patch.object(server.subprocess, "Popen", return_value=process), \
             patch.object(server.time, "monotonic", side_effect=[0.0, 26.0]):
            value = execute_demo_command("GO TO WAYPOINT ALPHA")
        timing = value["latency"]["python_stages"]["runner_round_trip"]
        self.assertEqual(value["layer2"]["failure"]["code"], "PIPELINE_RUNTIME_ERROR")
        self.assertEqual(timing["status"], "TIMEOUT")
        self.assertIsInstance(timing["duration_ms"], (int, float))
        self.assertGreaterEqual(timing["duration_ms"], 0)

    def test_failed_prepare_timing_and_unreached_submit(self):
        with patch.object(server, "TEST_HOOKS_ENABLED", True):
            value = execute_demo_command("GO TO WAYPOINT ALPHA", test_only={"max_speed_violation": True})
        stages = value["latency"]["runner_timings"]["stages"]
        self.assertEqual(value["flight_execution"]["status"], "FAILED")
        self.assertEqual(stages["adapter_prepare"]["status"], "FAILED")
        self.assertIsInstance(stages["adapter_prepare"]["duration_ms"], (int, float))
        self.assertEqual(stages["adapter_submit"]["status"], "NOT_REACHED")
        self.assertIsNone(stages["adapter_submit"]["duration_ms"])

    def test_layer3_failure_timing_and_unreached_adapter(self):
        value = execute_demo_command("FORMATION WEDGE")
        stages = value["latency"]["runner_timings"]["stages"]
        self.assertEqual(value["layer3"]["status"], "REJECTED")
        self.assertEqual(stages["layer3_generation"]["status"], "FAILED")
        self.assertEqual(stages["adapter_prepare"]["status"], "NOT_REACHED")
        self.assertIsNone(stages["adapter_prepare"]["duration_ms"])

    def test_test_only_hooks_are_disabled_by_default(self):
        with patch.object(server, "TEST_HOOKS_ENABLED", False), self.assertRaises(ValueError):
            execute_demo_command(
                "GO TO WAYPOINT ALPHA",
                test_only={"expired_tcs": True},
            )

    def test_test_only_hard_constraint_reaches_adapter_validation(self):
        with patch.object(server, "TEST_HOOKS_ENABLED", True):
            value = execute_demo_command(
                "GO TO WAYPOINT ALPHA",
                test_only={"max_speed_violation": True},
            )
        self.assertEqual(value["flight_execution"]["status"], "FAILED")
        self.assertEqual(value["flight_execution"]["stages"]["failed"]["code"], "PRECONDITION_FAILED")
        self.assertIn("MAX_SPEED", value["flight_execution"]["rejection_reason"])
        self.assertEqual(value["flight_execution"]["stages"]["submitted"]["status"], "NOT_REACHED")

    def test_test_only_expired_tcs_reaches_adapter_validation(self):
        with patch.object(server, "TEST_HOOKS_ENABLED", True):
            value = execute_demo_command(
                "GO TO WAYPOINT ALPHA",
                test_only={"expired_tcs": True},
            )
        self.assertEqual(value["flight_execution"]["status"], "FAILED")
        self.assertEqual(value["flight_execution"]["stages"]["failed"]["code"], "PRECONDITION_FAILED")
        self.assertIn("invalid", value["flight_execution"]["rejection_reason"].lower())
        self.assertEqual(value["flight_execution"]["stages"]["submitted"]["status"], "NOT_REACHED")

    def test_run_cfr_rebuilds_stale_runner_before_lifecycle_probe(self):
        runner = RUNNER
        original_stat = runner.stat()
        try:
            stale_time = RUNNER_SOURCE.stat().st_mtime - 60
            os.utime(runner, (stale_time, stale_time))
            value = run_cfr(cfr("WAYPOINT_NAVIGATION", {"target": {"kind": "WAYPOINT", "name": "ALPHA"}}))
            self.assertGreater(runner.stat().st_mtime, RUNNER_SOURCE.stat().st_mtime)
        finally:
            if runner.stat().st_mtime <= RUNNER_SOURCE.stat().st_mtime:
                os.utime(runner, (original_stat.st_atime, original_stat.st_mtime))

        execution = value["flight_execution"]
        self.assertIn(execution["status"], {"UNKNOWN", "SUCCESS"})
        self.assertEqual(execution["stages"]["generated"]["status"], "GENERATED")
        self.assertEqual(execution["stages"]["submitted"]["status"], "SUBMITTED")
        if execution["status"] == "SUCCESS":
            self.assertEqual(execution["stages"]["completed"]["status"], "COMPLETED")
        else:
            self.assertEqual(execution["stages"]["completed"]["status"], "NOT_REACHED")
            self.assertEqual(execution["stages"]["unknown"]["status"], "UNKNOWN")

    def test_server_rebuilds_stale_runner_binary(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            backend_dir = root / "demo" / "backend"
            backend_dir.mkdir(parents=True)
            runner = backend_dir / "mission_runner"
            runner_source = backend_dir / "mission_runner.cpp"
            build_script = backend_dir / "build_runner.sh"
            runner.write_text("stale binary")
            runner_source.write_text("int main() { return 0; }")
            build_script.write_text("#!/usr/bin/env bash\nexit 0\n")
            now = time.time()
            os.utime(runner, (now - 3600, now - 3600))
            os.utime(runner_source, (now, now))
            os.utime(build_script, (now, now))

            with patch.object(server, "ROOT", root), \
                 patch.object(server, "RUNNER", runner), \
                 patch.object(server, "RUNNER_SOURCE", runner_source), \
                 patch.object(server, "BUILD_SCRIPT", build_script), \
                 patch.object(server.subprocess, "run") as run_mock:
                server.ensure_runner()

            self.assertEqual(run_mock.call_count, 1)
            self.assertEqual(run_mock.call_args[0][0], ["bash", str(build_script)])

    def test_generated_unsupported_altitude_is_not_reported_as_success(self):
        value = run_cfr(cfr("ALTITUDE_CHANGE", {
            "direction": "UP",
            "target_altitude": {"value": 100, "unit": "METERS", "reference_frame": "AGL"},
        }))
        self.assertEqual(value["status"], "FAILED")
        self.assertEqual(value["vmp"]["original_cfr"]["command_id"], "test-altitude_change")
        self.assertEqual(value["mission"]["command_id"], value["tcs"]["command_id"])
        self.assertEqual(value["tcs"]["contract_version"], "2.0")
        self.assertEqual(value["tcs"]["velocity_frame"]["identifier"], "WGS84_LOCAL_NED_FIXED")
        self.assertGreater(len(value["tcs"]["points"]), 0)
        self.assertEqual(set(value["tcs"]["points"][0]["position"]), {"latitude", "longitude"})
        self.assertIn("altitude_reference_frame", value["tcs"]["points"][0])
        self.assertEqual(value["flight_execution"]["status"], "FAILED")
        self.assertEqual(value["flight_execution"]["stages"]["generated"]["status"], "GENERATED")
        self.assertEqual(value["flight_execution"]["stages"]["completed"]["status"], "NOT_REACHED")
        self.assertEqual(value["flight_execution"]["stages"]["failed"]["code"], "UNSUPPORTED_CAPABILITY")

    def test_webots_mode_emits_separate_lifecycle_stages(self):
        value = run_cfr(cfr("WAYPOINT_NAVIGATION", {"target": {"kind": "WAYPOINT", "name": "ALPHA"}}))
        execution = value["flight_execution"]
        self.assertEqual(value["vmp"]["original_cfr"]["command_id"], "test-waypoint_navigation")
        self.assertEqual(value["mission"]["command_id"], value["tcs"]["command_id"])
        self.assertEqual(value["tcs"]["contract_version"], "2.0")
        self.assertGreater(len(value["tcs"]["points"]), 0)
        self.assertEqual(value["adapter_mode"], "webots_simple")
        self.assertEqual(value["mode_label"], "kinematic simulation, no flight dynamics")
        self.assertEqual(execution["mode_label"], value["mode_label"])
        self.assertIn(execution["status"], {"SUCCESS", "UNKNOWN"})
        self.assertEqual(set(execution["stages"]), {
            "generated", "submitted", "acknowledged", "executing", "completed", "failed", "unknown",
        })
        for stage in execution["stages"].values():
            self.assertIn("status", stage)
            self.assertIn("timestamp_ms", stage)
        self.assertEqual(execution["stages"]["generated"]["status"], "GENERATED")
        self.assertEqual(execution["stages"]["submitted"]["status"], "SUBMITTED")
        if execution["status"] == "SUCCESS":
            self.assertEqual(execution["stages"]["acknowledged"]["status"], "ACKNOWLEDGED")
            self.assertEqual(execution["stages"]["completed"]["status"], "COMPLETED")
            self.assertEqual(execution["stages"]["unknown"]["status"], "NOT_REACHED")
            self.assertIsNone(execution["rejection_reason"])
        else:
            self.assertEqual(execution["stages"]["acknowledged"]["status"], "NOT_REACHED")
            self.assertEqual(execution["stages"]["completed"]["status"], "NOT_REACHED")
            self.assertEqual(execution["stages"]["unknown"]["status"], "UNKNOWN")
            self.assertIsNotNone(execution["rejection_reason"])

    def test_ardupilot_mode_rejects_as_unsupported(self):
        value = run_cfr(
            cfr("WAYPOINT_NAVIGATION", {"target": {"kind": "WAYPOINT", "name": "ALPHA"}}),
            adapter_mode="ardupilot_sitl",
        )
        self.assertEqual(value["adapter_mode"], "ardupilot_sitl")
        self.assertEqual(value["flight_execution"]["status"], "FAILED")
        self.assertEqual(value["flight_execution"]["stages"]["failed"]["code"], "UNSUPPORTED_CAPABILITY")
        self.assertEqual(value["flight_execution"]["stages"]["completed"]["status"], "NOT_REACHED")

    def test_layer_2_rejection_short_circuits_layer_3(self):
        value = run_cfr(cfr("ALTITUDE_CHANGE", {
            "direction": "UP",
            "target_altitude": {"value": 100, "unit": "METERS"},
        }))
        self.assertEqual(value["status"], "REJECTED")
        self.assertEqual(value["stage"], "LAYER_2")
        self.assertEqual(value["failure"]["code"], "SCHEMA_FAILURE")

    def test_layer_3_capability_rejection_is_real(self):
        value = run_cfr(cfr("FORMATION_CHANGE", {"formation": {"type": "WEDGE"}}))
        self.assertEqual(value["status"], "REJECTED")
        self.assertEqual(value["stage"], "LAYER_3")
        self.assertEqual(value["failure"]["code"], "UNSUPPORTED_EXECUTION_CAPABILITY")
        self.assertEqual(value["vmp"]["command_id"], "test-formation_change")

    def test_constraints_are_preserved_in_l3_artifacts(self):
        constraints = [{
            "constraint_id": "c1",
            "kind": "MAX_SPEED",
            "operator": "LE",
            "operand": {"value": 20, "unit": "MPS"},
        }]
        value = run_cfr(cfr("ALTITUDE_CHANGE", {
            "direction": "UP",
            "target_altitude": {"value": 100, "unit": "METERS", "reference_frame": "AGL"},
        }, constraints))
        self.assertEqual(value["status"], "FAILED")
        self.assertEqual(value["flight_execution"]["status"], "FAILED")
        self.assertEqual(value["mission"]["constraints"][0]["constraint_id"], "c1")
        self.assertEqual(
            value["tcs"]["constraints"][0]["parameters"]["operand"],
            {"value": 20, "unit": "MPS"},
        )


if __name__ == "__main__":
    unittest.main()
