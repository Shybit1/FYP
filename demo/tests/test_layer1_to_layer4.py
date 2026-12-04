import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NORMALIZER = ROOT / "CNL-Normalizer-main"
DEMO = ROOT / "demo"
sys.path.insert(0, str(NORMALIZER))
sys.path.insert(0, str(DEMO))

from cfr_builder.pipeline import build_cfr_from_command
from backend.planning_state import build_sitl_canonical_planning_state


def canonical_v2_test_state(now_ms):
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
        "altitude_amsl_m": (300.0, "m", "AMSL"),
        "altitude_agl_m": (200.0, "m", "AGL"),
        "velocity_north_mps": (0.0, "m/s", "NED"),
        "velocity_east_mps": (0.0, "m/s", "NED"),
        "velocity_down_mps": (0.0, "m/s", "NED"),
        "heading_deg_true_north": (90.0, "deg", "TRUE_NORTH"),
        "pitch_deg": (0.0, "deg", "BODY_ATTITUDE"),
        "roll_deg": (0.0, "deg", "BODY_ATTITUDE"),
        "airspeed_mps": (20.0, "m/s", "AIRSPEED"),
        "fuel_remaining_percent": (80.0, "%", "FUEL"),
        "energy_state": (0.9, "ratio", "BATTERY_ENERGY"),
    }
    fields = {
        name: {
            "value": value,
            "unit": unit,
            "reference": reference,
            "validity": "VALID",
            "source_id": "1:1",
            "received_at_epoch_ms": now_ms,
        }
        for name, (value, unit, reference) in values.items()
    }
    fields["heading_deg_true_north"]["provenance"] = {
        "protocol": "MAVLink",
        "message": "GPS_RAW_INT",
        "field": "yaw",
    }
    snapshot = {
        "provider_status": "AVAILABLE_TELEMETRY",
        "source": source,
        "sampled_at_epoch_ms": now_ms,
        "fields": fields,
    }
    return build_sitl_canonical_planning_state(
        snapshot, 1, 1, now_epoch_ms=now_ms
    )


class Layer1ToLayer4IntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        configured_runner = os.environ.get("MISSION_RUNNER_BINARY")
        if configured_runner:
            cls.runner = Path(configured_runner).resolve()
            if not cls.runner.is_file():
                raise RuntimeError(f"Configured mission runner does not exist: {cls.runner}")
            cls._temporary_directory = None
            return

        cls._temporary_directory = tempfile.TemporaryDirectory(prefix="layers1-4-integration-")
        cls.build_directory = Path(cls._temporary_directory.name) / "build"
        archived_headers = os.environ.get("USE_ARCHIVED_MAVLINK_HEADERS", "OFF")
        if archived_headers not in ("ON", "OFF"):
            raise ValueError("USE_ARCHIVED_MAVLINK_HEADERS must be ON or OFF")
        configure = subprocess.run(
            [
                "cmake",
                "-S",
                str(ROOT / "CFR-Validator-main"),
                "-B",
                str(cls.build_directory),
                "-DBUILD_TESTS=ON",
                "-DBUILD_INTEGRATION_TESTS=OFF",
                f"-DUSE_ARCHIVED_MAVLINK_HEADERS={archived_headers}",
            ],
            cwd=ROOT,
            capture_output=True,
            text=True,
            timeout=180,
            check=False,
        )
        if configure.returncode != 0:
            raise RuntimeError(f"Isolated CMake configuration failed:\n{configure.stdout}\n{configure.stderr}")

        build = subprocess.run(
            ["cmake", "--build", str(cls.build_directory), "--target", "mission_runner", "-j2"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            timeout=300,
            check=False,
        )
        if build.returncode != 0:
            raise RuntimeError(f"Isolated mission_runner build failed:\n{build.stdout}\n{build.stderr}")
        cls.runner = cls.build_directory / "mission_runner"

    @classmethod
    def tearDownClass(cls):
        if cls._temporary_directory is not None:
            cls._temporary_directory.cleanup()

    def test_real_layer1_to_layer3_and_generic_layer4_mock_lifecycle(self):
        cfr = build_cfr_from_command("GO TO WAYPOINT ALPHA")
        environment = os.environ.copy()
        environment["MISSION_CONSOLE_ENABLE_TEST_HOOKS"] = "1"
        result = subprocess.run(
            [
                str(self.runner),
                "software_pipeline_test",
                "--demo-synthetic-state",
            ],
            input=json.dumps(cfr),
            capture_output=True,
            text=True,
            cwd=ROOT,
            env=environment,
            timeout=5,
            check=False,
        )

        self.assertEqual(result.returncode, 0, result.stderr)
        output = json.loads(result.stdout)
        self.assertEqual(output["status"], "SUCCESS")
        self.assertEqual(output["vmp"]["status"], "VALIDATED")
        self.assertEqual(output["vmp"]["original_cfr"], cfr)
        self.assertEqual(output["mission"]["command_id"], cfr["command_id"])
        self.assertEqual(output["tcs"]["contract_version"], "2.0")
        self.assertTrue(output["tcs"]["points"])
        self.assertEqual(output["adapter_mode"], "software_pipeline_test")
        self.assertEqual(output["layer5_advisory"]["status"], "NOT_ASSESSED")
        self.assertIn("Synthetic demo state", output["layer5_advisory"]["reason"])

        execution = output["flight_execution"]
        self.assertEqual(execution["mode_label"], "Software-only integration test (mock Layer 4, no simulator I/O)")
        self.assertEqual(execution["status"], "SUCCESS")
        self.assertEqual(execution["stages"]["generated"]["status"], "GENERATED")
        self.assertEqual(execution["stages"]["submitted"]["status"], "SUBMITTED")
        self.assertEqual(execution["stages"]["acknowledged"]["status"], "ACKNOWLEDGED")
        self.assertEqual(execution["stages"]["executing"]["status"], "EXECUTING")
        self.assertEqual(execution["stages"]["completed"]["status"], "COMPLETED")

    def test_software_pipeline_mode_is_disabled_without_test_hooks(self):
        cfr = build_cfr_from_command("GO TO WAYPOINT ALPHA")
        environment = os.environ.copy()
        environment.pop("MISSION_CONSOLE_ENABLE_TEST_HOOKS", None)
        result = subprocess.run(
            [
                str(self.runner),
                "software_pipeline_test",
                "--demo-synthetic-state",
            ],
            input=json.dumps(cfr),
            capture_output=True,
            text=True,
            cwd=ROOT,
            env=environment,
            timeout=5,
            check=False,
        )
        self.assertEqual(result.returncode, 2)
        output = json.loads(result.stdout)
        self.assertEqual(output["failure"]["code"], "PIPELINE_RUNTIME_ERROR")
        self.assertIn("requires test hooks", output["failure"]["message"])

    def test_production_runner_canonical_layer5_is_advisory_and_exception_isolated(self):
        canonical = canonical_v2_test_state(int(time.time() * 1000))
        cfr = build_cfr_from_command("GO TO WAYPOINT ALPHA")
        with tempfile.TemporaryDirectory(prefix="layer5-runner-input-") as tmpdir:
            canonical_path = Path(tmpdir) / "canonical-state.json"
            canonical_path.write_text(json.dumps(canonical))
            environment = os.environ.copy()
            environment["MISSION_CONSOLE_ENABLE_TEST_HOOKS"] = "1"

            def execute(force_layer5_error=False):
                args = [
                    str(self.runner),
                    "software_pipeline_test",
                    f"--canonical-state-file={canonical_path}",
                    "--test-canonical-state",
                ]
                if force_layer5_error:
                    args.append("--test-layer5-throw")
                result = subprocess.run(
                    args,
                    input=json.dumps(cfr),
                    capture_output=True,
                    text=True,
                    cwd=ROOT,
                    env=environment,
                    timeout=5,
                    check=False,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                return json.loads(result.stdout)

            assessed = execute()
            failed_advisory = execute(force_layer5_error=True)

        self.assertEqual(assessed["layer5_advisory"]["status"], "ASSESSED")
        self.assertEqual(failed_advisory["layer5_advisory"]["status"], "ERROR")
        self.assertIn(
            "controlled Layer 5 exception-isolation test",
            failed_advisory["layer5_advisory"]["reason"],
        )
        observed_source = assessed["layer5_advisory"]["observed_source"]
        self.assertEqual(observed_source["identity"]["system_id"], 1)
        self.assertEqual(observed_source["identity"]["component_id"], 1)
        self.assertEqual(observed_source["fields"], canonical["fields"])
        self.assertEqual(assessed["layer5_advisory"]["assessment"]["state"], "DEGRADED")
        approved_criticality = {
            "latitude_deg": (True, "CRITICAL"),
            "longitude_deg": (True, "CRITICAL"),
            "altitude_amsl_m": (True, "CRITICAL"),
            "velocity_north_mps": (True, "CRITICAL"),
            "velocity_east_mps": (True, "CRITICAL"),
            "velocity_down_mps": (True, "CRITICAL"),
            "heading_deg_true_north": (True, "CRITICAL"),
            "heading_deg": (False, "WARNING"),
            "pitch_deg": (False, "WARNING"),
            "roll_deg": (False, "WARNING"),
            "altitude_agl_m": (False, "WARNING"),
            "airspeed_mps": (False, "WARNING"),
            "fuel_remaining_percent": (False, "WARNING"),
            "energy_state": (False, "WARNING"),
        }
        reported_signals = {
            signal["signal_id"]: signal
            for signal in assessed["layer5_advisory"]["assessment"]["signals"]
        }
        self.assertEqual(set(reported_signals), set(approved_criticality))
        for signal_id, (required, criticality) in approved_criticality.items():
            signal = reported_signals[signal_id]
            self.assertEqual(signal["required"], required, signal_id)
            self.assertEqual(signal["criticality"], criticality, signal_id)
            self.assertEqual(signal["proposed_criticality"], criticality, signal_id)
            self.assertEqual(signal["mapping_approval"], "APPROVED", signal_id)
        self.assertEqual(reported_signals["airspeed_mps"]["status"], "OBSERVED")
        self.assertEqual(
            assessed["layer5_advisory"]["allocation_recommendation"]["status"],
            "UNAVAILABLE",
        )
        for forbidden_output in (
            "commands",
            "actuator_commands",
            "flight_control_output",
            "mission_authorization",
        ):
            self.assertNotIn(forbidden_output, assessed["layer5_advisory"])
        self.assertNotIn("commands", assessed["layer5_advisory"]["allocation_recommendation"])

        for result in (assessed, failed_advisory):
            self.assertEqual(result["status"], "SUCCESS")
            self.assertEqual(result["vmp"]["status"], "VALIDATED")
            self.assertEqual(result["timings"]["stages"]["layer2_validation"]["status"], "SUCCEEDED")
            self.assertEqual(result["timings"]["stages"]["layer3_adaptation"]["status"], "SUCCEEDED")
            self.assertEqual(result["timings"]["stages"]["layer3_generation"]["status"], "SUCCEEDED")
            self.assertEqual(result["tcs"]["contract_version"], "2.0")
            self.assertEqual(result["adapter_mode"], "software_pipeline_test")
            execution = result["flight_execution"]
            self.assertEqual(execution["status"], "SUCCESS")
            self.assertEqual(execution["stages"]["submitted"]["status"], "SUBMITTED")
            self.assertEqual(execution["stages"]["completed"]["status"], "COMPLETED")

        self.assertEqual(assessed["vmp"]["original_cfr"], failed_advisory["vmp"]["original_cfr"])
        mission_signature = dict(assessed["mission"])
        failed_mission_signature = dict(failed_advisory["mission"])
        mission_signature.pop("valid_until_ms", None)
        failed_mission_signature.pop("valid_until_ms", None)
        self.assertEqual(mission_signature, failed_mission_signature)
        self.assertEqual(assessed["tcs"]["points"], failed_advisory["tcs"]["points"])
        self.assertEqual(
            assessed["flight_execution"]["status"],
            failed_advisory["flight_execution"]["status"],
        )


if __name__ == "__main__":
    unittest.main()
