import http.client
import importlib.util
import sys
import threading
import time
import unittest
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEMO = ROOT / "demo"
if str(DEMO) not in sys.path:
    sys.path.insert(0, str(DEMO))
import backend.server as server
MODULE = ROOT / "demo" / "backend" / "planning_state.py"
spec = importlib.util.spec_from_file_location("planning_state", MODULE)
planning_state = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = planning_state
spec.loader.exec_module(planning_state)


def field(value, source="simulator_world", validity="VALID"):
    return {
        "value": value,
        "unit": "m",
        "validity": validity,
        "provenance": {"kind": source, "backend": "kinematic", "source_id": "test-source"},
    }


def snapshot(received=None, include_airspeed=False, include_canonical_fields=False):
    now = time.time() if received is None else received
    fields = {
        "north_m": field(1113.2),
        "east_m": field(1113.2),
        "down_m": field(-100.0),
        "velocity_north_mps": field(10.0),
        "velocity_east_mps": field(0.0),
        "velocity_down_mps": field(0.0),
        "heading_deg": field(90.0),
        "world_height_m": field(200.0),
    }
    if include_airspeed:
        fields["airspeed_mps"] = field(10.0, source="sensor_derived")
    if include_canonical_fields:
        fields.update({
            "pitch_deg": field(2.0, source="sensor_derived"),
            "roll_deg": field(-3.0, source="sensor_derived"),
            "fuel_remaining_percent": field(80.0, source="sensor_derived"),
            "energy_state": field(0.9, source="sensor_derived"),
        })
    return {
        "provider_status": "AVAILABLE_TELEMETRY",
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
        "fields": fields,
    }


def config():
    return planning_state.PlanningStateConfig(
        anchor_latitude_deg=37.0,
        anchor_longitude_deg=-122.0,
        north_alignment_deg=5.0,
        terrain_height_m=100.0,
        mean_sea_level_offset_m=30.0,
        deployment_id="dep-1",
        vehicle_id="veh-1",
        bridge_run_id="run-1",
        provider_session_id="session-1",
        origin_id="origin",
        geodetic_anchor_id="anchor-1",
        north_alignment_id="north-1",
        terrain_reference_id="terrain-1",
        vertical_datum_id="datum-1",
    )


def sitl_snapshot(now_ms=1_000_000):
    source = {
        "autopilot_id": 3,
        "system_id": 1,
        "component_id": 1,
        "vehicle_type": 2,
        "source_host": "127.0.0.1",
        "source_port": 14550,
    }
    field_values = {
        "latitude_deg": (37.7749, "deg", "WGS84"),
        "longitude_deg": (-122.4194, "deg", "WGS84"),
        "altitude_amsl_m": (123.0, "m", "AMSL"),
        "altitude_agl_m": (42.0, "m", "AGL"),
        "velocity_north_mps": (1.0, "m/s", "NED"),
        "velocity_east_mps": (2.0, "m/s", "NED"),
        "velocity_down_mps": (0.5, "m/s", "NED"),
        "heading_deg_true_north": (90.0, "deg", "TRUE_NORTH"),
        "pitch_deg": (2.0, "deg", "BODY_ATTITUDE"),
        "roll_deg": (-3.0, "deg", "BODY_ATTITUDE"),
        "airspeed_mps": (12.5, "m/s", "AIRSPEED"),
        "fuel_remaining_percent": (60.0, "%", "FUEL"),
        "energy_state": (0.73, "ratio", "BATTERY_ENERGY"),
    }
    return {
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
            for name, (value, unit, reference) in field_values.items()
        },
    }


class PlanningStateTests(unittest.TestCase):
    def test_sitl_snapshot_maps_only_declared_units_and_references(self):
        state = planning_state.build_sitl_canonical_planning_state(
            sitl_snapshot(), 1, 1, now_epoch_ms=1_000_000)
        canonical = state["state"]
        self.assertEqual(state["contract"], "canonical_aircraft_state.v2")
        self.assertEqual(canonical["position"]["latitude"], 37.7749)
        self.assertEqual(canonical["position"]["altitude"], 123.0)
        self.assertEqual(canonical["altitude_agl"], 42.0)
        self.assertEqual(canonical["velocity"], {"east": 2.0, "north": 1.0, "down": 0.5})
        self.assertEqual(canonical["heading"], 90.0)
        self.assertEqual(canonical["airspeed"], 12.5)
        self.assertEqual(canonical["energy_state"], 0.73)
        self.assertEqual(state["fields"]["latitude_deg"]["status"], "AVAILABLE")
        self.assertEqual(
            state["fields"]["latitude_deg"]["provenance"]["message"],
            "GLOBAL_POSITION_INT",
        )
        self.assertEqual(
            state["fields"]["airspeed_mps"]["provenance"]["message"],
            "VFR_HUD",
        )

    def test_sitl_snapshot_reports_unavailable_fuel_without_substitution(self):
        value = sitl_snapshot()
        del value["fields"]["fuel_remaining_percent"]
        state = planning_state.build_sitl_canonical_planning_state(
            value, 1, 1, now_epoch_ms=1_000_000)
        self.assertEqual(
            state["fields"]["fuel_remaining_percent"]["status"], "UNAVAILABLE")
        self.assertNotIn("fuel_remaining_percent", state["state"])

    def test_sitl_snapshot_preserves_not_applicable_fuel_status(self):
        value = sitl_snapshot()
        value["fields"]["fuel_remaining_percent"] = {
            "validity": "NOT_APPLICABLE",
            "reason": "Vehicle profile has no fuel system",
            "source_id": "1:1",
            "provenance": {
                "kind": "vehicle_profile",
                "profile_id": "test-profile",
                "field": "fuel_system",
            },
        }
        state = planning_state.build_sitl_canonical_planning_state(
            value, 1, 1, now_epoch_ms=1_000_000)
        self.assertEqual(
            state["fields"]["fuel_remaining_percent"]["status"], "NOT_APPLICABLE")
        self.assertNotIn("fuel_remaining_percent", state["state"])

    def test_sitl_snapshot_reports_unavailable_agl_and_true_heading(self):
        value = sitl_snapshot()
        del value["fields"]["altitude_agl_m"]
        state = planning_state.build_sitl_canonical_planning_state(
            value, 1, 1, now_epoch_ms=1_000_000)
        self.assertEqual(state["fields"]["altitude_agl_m"]["status"], "UNAVAILABLE")
        self.assertNotIn("altitude_agl", state["state"])
        with self.assertRaisesRegex(planning_state.PlanningStateRejected,
                                    "REQUIRED_FIELD_MISSING: altitude_agl_m"):
            planning_state.build_sitl_canonical_planning_state(
                value, 1, 1, now_epoch_ms=1_000_000,
                required_fields={"altitude_agl_m"})

        value = sitl_snapshot()
        del value["fields"]["heading_deg_true_north"]
        value["fields"]["heading_compass_deg"] = {
            "value": 90.0,
            "unit": "deg",
            "reference": "COMPASS",
            "validity": "VALID",
            "source_id": "1:1",
            "received_at_epoch_ms": 1_000_000,
        }
        with self.assertRaisesRegex(planning_state.PlanningStateRejected,
                                    "REQUIRED_FIELD_MISSING: heading_deg_true_north"):
            planning_state.build_sitl_canonical_planning_state(value, 1, 1, now_epoch_ms=1_000_000)

    def test_sitl_snapshot_requires_mandatory_position_velocity_and_amsl(self):
        for field_name in (
            "latitude_deg",
            "longitude_deg",
            "velocity_north_mps",
            "velocity_east_mps",
            "velocity_down_mps",
            "altitude_amsl_m",
            "heading_deg_true_north",
        ):
            with self.subTest(field=field_name):
                value = sitl_snapshot()
                del value["fields"][field_name]
                with self.assertRaisesRegex(
                    planning_state.PlanningStateRejected,
                    f"REQUIRED_FIELD_MISSING: {field_name}",
                ):
                    planning_state.build_sitl_canonical_planning_state(
                        value, 1, 1, now_epoch_ms=1_000_000)

    def test_optional_airspeed_is_only_required_by_speed_operations(self):
        value = sitl_snapshot()
        del value["fields"]["airspeed_mps"]
        accepted = planning_state.build_sitl_canonical_planning_state(
            value, 1, 1, now_epoch_ms=1_000_000)
        self.assertEqual(accepted["fields"]["airspeed_mps"]["status"], "UNAVAILABLE")
        with self.assertRaisesRegex(planning_state.PlanningStateRejected,
                                    "REQUIRED_FIELD_MISSING: airspeed_mps"):
            planning_state.build_sitl_canonical_planning_state(
                value, 1, 1, now_epoch_ms=1_000_000,
                required_fields={"airspeed_mps"})

    def test_optional_stale_field_does_not_block_unrelated_operation(self):
        value = sitl_snapshot()
        value["fields"]["fuel_remaining_percent"]["received_at_epoch_ms"] -= 4000
        accepted = planning_state.build_sitl_canonical_planning_state(
            value, 1, 1, now_epoch_ms=1_000_000)
        self.assertEqual(
            accepted["fields"]["fuel_remaining_percent"]["status"], "UNAVAILABLE")
        with self.assertRaisesRegex(planning_state.PlanningStateRejected,
                                    "FIELD_STALE: fuel_remaining_percent"):
            planning_state.build_sitl_canonical_planning_state(
                value, 1, 1, now_epoch_ms=1_000_000,
                required_fields={"fuel_remaining_percent"})

    def test_sitl_mission_requirements_follow_altitude_reference_and_constraints(self):
        waypoint = {
            "intent": "WAYPOINT_NAVIGATION",
            "parameters": {},
            "constraints": [],
        }
        self.assertEqual(
            planning_state.sitl_required_fields_for_mission(waypoint),
            set(),
        )
        waypoint_agl = {
            "intent": "WAYPOINT_NAVIGATION",
            "parameters": {
                "target": {
                    "kind": "WAYPOINT",
                    "name": "ALPHA",
                    "reference_frame": "AGL",
                },
            },
            "constraints": [],
        }
        self.assertEqual(
            planning_state.sitl_required_fields_for_mission(waypoint_agl),
            {"altitude_agl_m"},
        )

        amsl_climb = {
            "intent": "ALTITUDE_CHANGE",
            "parameters": {
                "target_altitude": {"reference_frame": "AMSL"},
            },
            "constraints": [{
                "parameters": {
                    "kind": "MAX_SPEED",
                    "operand": {"limit": 20.0, "unit": "MPS"},
                },
            }],
        }
        self.assertEqual(
            planning_state.sitl_required_fields_for_mission(amsl_climb),
            {"airspeed_mps"},
        )

        agl_climb = {
            "intent": "ALTITUDE_CHANGE",
            "parameters": {
                "target_altitude": {"reference_frame": "AGL"},
            },
            "constraints": [],
        }
        self.assertEqual(
            planning_state.sitl_required_fields_for_mission(agl_climb),
            {"altitude_agl_m"},
        )

    def test_not_applicable_requires_reason_and_provenance(self):
        value = sitl_snapshot()
        value["fields"]["fuel_remaining_percent"] = {
            "validity": "NOT_APPLICABLE",
            "reason": "No fuel subsystem",
            "source_id": "1:1",
        }
        with self.assertRaisesRegex(
            planning_state.PlanningStateRejected,
            "FIELD_PROVENANCE_MISSING: fuel_remaining_percent",
        ):
            planning_state.build_sitl_canonical_planning_state(
                value, 1, 1, now_epoch_ms=1_000_000)

    def test_sitl_snapshot_rejects_stale_field_and_inconsistent_capture(self):
        stale = sitl_snapshot()
        stale["fields"]["airspeed_mps"]["received_at_epoch_ms"] -= 4000
        accepted = planning_state.build_sitl_canonical_planning_state(
            stale, 1, 1, now_epoch_ms=1_000_000)
        self.assertEqual(accepted["fields"]["airspeed_mps"]["status"], "UNAVAILABLE")
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "FIELD_STALE: airspeed_mps"):
            planning_state.build_sitl_canonical_planning_state(
                stale, 1, 1, now_epoch_ms=1_000_000,
                required_fields={"airspeed_mps"})

        inconsistent = sitl_snapshot()
        inconsistent["fields"]["velocity_north_mps"]["received_at_epoch_ms"] -= 1500
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "SITL_SNAPSHOT_INCONSISTENT"):
            planning_state.build_sitl_canonical_planning_state(
                inconsistent, 1, 1, now_epoch_ms=1_000_000)

    def test_sitl_snapshot_rejects_wrong_source_and_coordinate_reference(self):
        wrong_identity = sitl_snapshot()
        wrong_identity["source"]["system_id"] = 2
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "SITL_SYSTEM_ID_MISMATCH"):
            planning_state.build_sitl_canonical_planning_state(
                wrong_identity, 1, 1, now_epoch_ms=1_000_000)

        missing_vehicle_type = sitl_snapshot()
        del missing_vehicle_type["source"]["vehicle_type"]
        with self.assertRaisesRegex(
            planning_state.PlanningStateRejected,
            "SITL_VEHICLE_TYPE_MISSING_OR_INVALID",
        ):
            planning_state.build_sitl_canonical_planning_state(
                missing_vehicle_type, 1, 1, now_epoch_ms=1_000_000)

        wrong_reference = sitl_snapshot()
        wrong_reference["fields"]["altitude_agl_m"]["reference"] = "AMSL"
        with self.assertRaisesRegex(planning_state.PlanningStateRejected,
                                    "FIELD_REFERENCE_INVALID: altitude_agl_m"):
            planning_state.build_sitl_canonical_planning_state(
                wrong_reference, 1, 1, now_epoch_ms=1_000_000)

    def test_sitl_snapshot_rejects_invalid_values_and_future_timestamps(self):
        invalid = sitl_snapshot()
        invalid["fields"]["latitude_deg"]["value"] = 91.0
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "INVALID_SITL_LATITUDE"):
            planning_state.build_sitl_canonical_planning_state(invalid, 1, 1, now_epoch_ms=1_000_000)

        invalid_altitude = sitl_snapshot()
        invalid_altitude["fields"]["altitude_agl_m"]["value"] = -2.0
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "INVALID_SITL_ALTITUDE_AGL"):
            planning_state.build_sitl_canonical_planning_state(
                invalid_altitude, 1, 1, now_epoch_ms=1_000_000)

        future = sitl_snapshot()
        future["fields"]["energy_state"]["value"] = 1.1
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "INVALID_SITL_ENERGY_STATE"):
            planning_state.build_sitl_canonical_planning_state(future, 1, 1, now_epoch_ms=1_000_000)

        future_time = sitl_snapshot()
        future_time["fields"]["roll_deg"]["received_at_epoch_ms"] += 1
        with self.assertRaisesRegex(planning_state.PlanningStateRejected,
                                    "FIELD_TIMESTAMP_IN_FUTURE: roll_deg"):
            planning_state.build_sitl_canonical_planning_state(
                future_time, 1, 1, now_epoch_ms=1_000_000)

    def test_complete_inputs_create_truthful_projection_and_metadata(self):
        now = time.time()
        result = planning_state.build_planning_state(snapshot(now, include_airspeed=True), config(), now)
        self.assertAlmostEqual(result["position"]["latitude_deg"], 37.01, places=6)
        self.assertAlmostEqual(result["position"]["longitude_deg"], -121.987478643, places=6)
        self.assertAlmostEqual(result["heading_deg_true_north"], 95.0)
        self.assertAlmostEqual(result["velocity_ned_mps"]["north"], 9.961946981, places=6)
        self.assertAlmostEqual(result["velocity_ned_mps"]["east"], 0.871557427, places=6)
        self.assertEqual(result["altitude_agl_m"], 100.0)
        self.assertEqual(result["altitude_amsl_m"], 130.0)
        self.assertEqual(result["provenance"]["airspeed"], "sensor_derived")

    def test_canonical_adapter_maps_only_explicit_complete_values(self):
        now = time.time()
        result = planning_state.build_canonical_planning_state(
            snapshot(now, include_airspeed=True, include_canonical_fields=True), config(), now)
        state = result["state"]
        self.assertEqual(result["contract"], "canonical_aircraft_state.v1")
        self.assertTrue(state["is_valid"])
        self.assertTrue(state["position_valid"])
        self.assertTrue(state["airspeed_valid"])
        self.assertEqual(state["heading"], 95.0)
        self.assertEqual(state["airspeed"], 10.0)
        self.assertEqual(state["altitude_amsl"], 130.0)
        self.assertEqual(state["fuel_remaining_percent"], 80.0)
        self.assertEqual(state["energy_state"], 0.9)

    def test_canonical_adapter_rejects_missing_authoritative_fields(self):
        now = time.time()
        with self.assertRaisesRegex(planning_state.PlanningStateRejected,
                                    "REQUIRED_FIELD_MISSING: pitch_deg"):
            planning_state.build_canonical_planning_state(
                snapshot(now, include_airspeed=True), config(), now)

    def test_missing_airspeed_is_rejected_instead_of_using_ground_speed(self):
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "AIRSPEED_UNAVAILABLE"):
            planning_state.build_planning_state(snapshot(include_airspeed=False), config(), time.time())

    def test_invalid_heading_alignment_rejects_north_reference(self):
        value = snapshot(include_airspeed=True)
        value["frame"]["north_alignment_id"] = "WORLD_AXIS_ONLY"
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "NORTH_ALIGNMENT_NOT_CONFIGURED"):
            planning_state.build_planning_state(value, config(), time.time())

    def test_stale_and_future_receipts_are_rejected(self):
        now = time.time()
        stale = snapshot(now - 6)
        stale["fields"]["airspeed_mps"] = field(10.0, source="sensor_derived")
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "STALE_STATE"):
            planning_state.build_planning_state(stale, config(), now)
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "FUTURE_TIMESTAMP"):
            planning_state.build_planning_state(snapshot(now + 1), config(), now)

    def test_identity_mismatch_is_rejected(self):
        value = snapshot(include_airspeed=True)
        value["provider_session_id"] = "different-session"
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "IDENTITY_MISMATCH"):
            planning_state.build_planning_state(value, config(), time.time())

    def test_planning_status_endpoint_reports_missing_required_state(self):
        httpd = ThreadingHTTPServer(("127.0.0.1", 0), server.Handler)
        worker = threading.Thread(target=httpd.serve_forever, daemon=True)
        old_provider = server.DIAGNOSTIC_PROVIDER
        old_status = server.DIAGNOSTIC_CONFIGURATION_STATUS
        old_config = __import__("os").environ.pop("MISSION_CONSOLE_PLANNING_STATE_CONFIG", None)
        server.DIAGNOSTIC_PROVIDER = None
        server.DIAGNOSTIC_CONFIGURATION_STATUS = {
            "provider_status": "AVAILABLE_TELEMETRY",
            "available": True,
            "planning_ready": False,
            "execution_authorized": False,
        }
        worker.start()
        try:
            host, port = httpd.server_address[:2]
            connection = http.client.HTTPConnection(str(host), int(port), timeout=2)
            connection.request("GET", "/api/planning-state")
            response = connection.getresponse()
            payload = __import__("json").loads(response.read())
            connection.close()
            self.assertEqual(response.status, 200)
            self.assertFalse(payload["planning_ready"])
            self.assertEqual(payload["reason_code"], "PLANNING_CONFIGURATION_MISSING")
            self.assertIsNone(payload["planning_state"])
        finally:
            httpd.shutdown()
            httpd.server_close()
            worker.join(timeout=2)
            server.DIAGNOSTIC_PROVIDER = old_provider
            server.DIAGNOSTIC_CONFIGURATION_STATUS = old_status
            if old_config is not None:
                __import__("os").environ["MISSION_CONSOLE_PLANNING_STATE_CONFIG"] = old_config

    def test_unavailable_or_invalid_field_is_rejected(self):
        value = snapshot(include_airspeed=True)
        value["fields"]["north_m"] = field(1.0, source="unavailable", validity="UNAVAILABLE")
        with self.assertRaisesRegex(planning_state.PlanningStateRejected, "FIELD_NOT_VALID"):
            planning_state.build_planning_state(value, config(), time.time())


if __name__ == "__main__":
    unittest.main()
