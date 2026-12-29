import json
import os
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NORMALIZER = ROOT / "CNL-Normalizer-main"
sys.path.insert(0, str(NORMALIZER))
from cfr_builder.pipeline import build_cfr_from_command

HARNESS_BUILD_DIR = Path(os.environ.get(
    "FYP_OFFLINE_HARNESS_BUILD_DIR",
    str(ROOT / "CFR-Validator-main" / "build" / "harness_offline"),
))
HARNESS = Path(os.environ.get(
    "FIVE_LAYER_HARNESS",
    str(HARNESS_BUILD_DIR / "tests" / "unit" / "five_layer_functional_harness"),
)).resolve()

CRITICAL = (
    "latitude_deg",
    "longitude_deg",
    "altitude_amsl_m",
    "velocity_north_mps",
    "velocity_east_mps",
    "velocity_down_mps",
    "heading_deg_true_north",
)
WARNING = (
    "heading_deg",
    "pitch_deg",
    "roll_deg",
    "altitude_agl_m",
    "airspeed_mps",
    "fuel_remaining_percent",
    "energy_state",
)


class FiveLayerFunctionalIntegrationTests(unittest.TestCase):
    def run_scenario(self, cfr, scenario, signal_id=""):
        request = {
            "cfr": cfr,
            "scenario": scenario,
            "signal_id": signal_id,
            "transport": "in_memory",
        }
        result = subprocess.run(
            [str(HARNESS)],
            input=json.dumps(request),
            capture_output=True,
            text=True,
            cwd=ROOT,
            timeout=10,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        output = json.loads(result.stdout)
        self.assertEqual(output["status"], "SUCCESS")
        self.assertEqual(output["integration_scenario"], scenario)
        return output

    @staticmethod
    def signal(output, signal_id):
        return next(
            signal
            for signal in output["layer5"]["scenario_assessment"]["assessment"]["signals"]
            if signal["signal_id"] == signal_id
        )

    def assert_non_interference(self, output):
        checks = output["non_interference"]
        self.assertEqual(
            checks["enabled_authoritative_signature"],
            checks["disabled_authoritative_signature"],
        )
        self.assertEqual(
            checks["enabled_authoritative_signature"],
            checks["forced_error_authoritative_signature"],
        )
        self.assertTrue(checks["all_signatures_equal"])
        self.assertTrue(checks["no_actuator_commands_or_flight_control_outputs"])
        self.assertEqual(output["layer5"]["disabled"]["status"], "NOT_ASSESSED")
        self.assertEqual(output["layer5"]["forced_error"]["status"], "ERROR")
        self.assertEqual(output["status"], "SUCCESS")

    def test_complete_pipeline_quality_recovery_and_non_interference(self):
        self.assertTrue(HARNESS.is_file(), f"Integration harness not built: {HARNESS}")
        cfr = build_cfr_from_command("GO TO WAYPOINT ALPHA")
        runs = 0

        healthy = self.run_scenario(cfr, "healthy")
        runs += 1
        self.assertEqual(healthy["layer1"]["status"], "SUCCESS")
        self.assertEqual(healthy["layer2"]["status"], "VALIDATED")
        self.assertEqual(healthy["layer3"]["status"], "GENERATED")
        self.assertEqual(healthy["layer4"]["status"], "COMPLETED")
        self.assertEqual(healthy["layer4"]["adapter"], "ArduPilotAdapter")
        self.assertIn("in-memory fake", healthy["layer4"]["transport"])
        self.assertEqual(healthy["layer3"]["tcs_contract_version"], "2.0")
        self.assertEqual(healthy["layer1"]["cfr"]["command_id"], cfr["command_id"])
        self.assertEqual(healthy["layer2"]["command_id"], cfr["command_id"])
        self.assertEqual(healthy["layer3"]["command_id"], cfr["command_id"])
        self.assertEqual(healthy["layer3"]["tcs_command_id"], cfr["command_id"])
        self.assertTrue(healthy["layer5_assessment_provenance_matches_layer4"])
        canonical = healthy["layer4"]["canonical_document"]
        reported_source = healthy["layer5"]["enabled"]["observed_source"]
        self.assertEqual(reported_source["identity"]["system_id"], 1)
        self.assertEqual(reported_source["identity"]["component_id"], 1)
        self.assertEqual(reported_source["identity"]["source_host"], "127.0.0.1")
        self.assertEqual(reported_source["fields"], canonical["fields"])
        self.assertEqual(canonical["contract"], "canonical_aircraft_state.v2")
        self.assertEqual(
            canonical["planning_state"]["contract"],
            "planning_aircraft_state.v2",
        )
        self.assertEqual(canonical["planning_state"]["source"]["system_id"], 1)
        self.assertEqual(
            canonical["planning_state"]["sampled_at_epoch_ms"],
            canonical["state"]["timestamp_ms"],
        )
        for field in (
            "latitude_deg",
            "longitude_deg",
            "altitude_amsl_m",
            "velocity_north_mps",
            "velocity_east_mps",
            "velocity_down_mps",
            "heading_deg_true_north",
        ):
            evidence = canonical["fields"][field]
            self.assertEqual(evidence["status"], "AVAILABLE", field)
            self.assertEqual(evidence["source_id"], "1:1", field)
            self.assertLessEqual(evidence["freshness_limit_ms"], 3000, field)
            self.assertGreater(evidence["observed_at_epoch_ms"], 0, field)
            self.assertTrue(evidence["provenance"]["protocol"], field)
            self.assertTrue(evidence["provenance"]["message"], field)
            self.assertTrue(evidence["provenance"]["field"], field)
        alpha_target = next(
            target
            for target in healthy["layer3"]["resolved_targets"]
            if target["kind"] == "WAYPOINT" and target["name"] == "ALPHA"
        )
        self.assertEqual(
            alpha_target["geometry"],
            {
                "altitude": 56.0,
                "altitude_reference": "AGL",
                "latitude": 37.0001,
                "longitude": -121.9999,
            },
        )
        self.assertEqual(healthy["registry_signal_count"], 14)
        self.assert_non_interference(healthy)

        for condition, expected_status in (
            ("missing", "MISSING"),
            ("unavailable", "UNAVAILABLE"),
            ("stale", "STALE"),
        ):
            for signal_id in CRITICAL:
                output = self.run_scenario(cfr, f"critical_{condition}", signal_id)
                runs += 1
                assessed = output["layer5"]["scenario_assessment"]
                self.assertEqual(assessed["status"], "ASSESSED")
                signal = self.signal(output, signal_id)
                self.assertEqual(signal["status"], expected_status, signal_id)
                self.assertEqual(signal["criticality"], "CRITICAL", signal_id)
                self.assertFalse(assessed["assessment"]["recovery_established"])
                self.assertEqual(assessed["assessment"]["state"], "CRITICAL")
                self.assert_non_interference(output)

        for signal_id in CRITICAL:
            output = self.run_scenario(cfr, "critical_invalid", signal_id)
            runs += 1
            assessed = output["layer5"]["scenario_assessment"]
            self.assertEqual(assessed["status"], "INVALID_INPUT")
            self.assertFalse(assessed["assessment"]["recovery_established"])
            self.assert_non_interference(output)

        for signal_id, invalid_value in (
            ("latitude_deg", 91.0),
            ("longitude_deg", 181.0),
            ("heading_deg_true_north", 361.0),
        ):
            output = self.run_scenario(cfr, "critical_invalid_value", signal_id)
            runs += 1
            assessed = output["layer5"]["scenario_assessment"]
            self.assertEqual(assessed["status"], "INVALID_INPUT")
            self.assertFalse(assessed["assessment"]["recovery_established"])
            self.assert_non_interference(output)

        for condition, expected_status in (
            ("missing", "MISSING"),
            ("unavailable", "UNAVAILABLE"),
            ("stale", "STALE"),
        ):
            for signal_id in WARNING:
                output = self.run_scenario(cfr, f"warning_{condition}", signal_id)
                runs += 1
                assessed = output["layer5"]["scenario_assessment"]
                self.assertEqual(assessed["status"], "ASSESSED")
                signal = self.signal(output, signal_id)
                self.assertEqual(signal["status"], expected_status, signal_id)
                self.assertEqual(signal["criticality"], "WARNING", signal_id)
                self.assertFalse(signal["required"], signal_id)
                self.assertEqual(assessed["assessment"]["state"], "DEGRADED")
                self.assert_non_interference(output)

        for signal_id in WARNING:
            output = self.run_scenario(cfr, "warning_invalid", signal_id)
            runs += 1
            self.assertEqual(
                output["layer5"]["scenario_assessment"]["status"],
                "INVALID_INPUT",
            )
            self.assert_non_interference(output)

        for signal_id in WARNING:
            output = self.run_scenario(cfr, "warning_valid", signal_id)
            runs += 1
            signal = self.signal(output, signal_id)
            self.assertEqual(signal["status"], "OBSERVED", signal_id)
            self.assertEqual(signal["criticality"], "WARNING", signal_id)
            self.assertFalse(signal["required"], signal_id)
            self.assert_non_interference(output)

        layer4_warning_signals_supported_by_layer3 = tuple(
            signal_id for signal_id in WARNING if signal_id != "altitude_agl_m"
        )
        for condition, reason in (
            ("missing", "SOURCE_FIELD_NOT_PUBLISHED"),
            ("stale", "STALE_AT_SNAPSHOT"),
        ):
            for signal_id in layer4_warning_signals_supported_by_layer3:
                output = self.run_scenario(
                    cfr, f"layer4_warning_{condition}", signal_id
                )
                runs += 1
                canonical_fields = output["layer4"]["canonical_document"]["fields"]
                self.assertEqual(
                    output["layer4_input_quality"]["quality"],
                    condition.upper(),
                )
                self.assertTrue(
                    output["layer4_input_quality"]["canonical_state_produced"]
                )
                if signal_id == "heading_deg":
                    self.assertNotIn(signal_id, canonical_fields)
                    self.assertFalse(
                        output["layer4_input_quality"]["canonical_field_emitted"]
                    )
                else:
                    canonical_field = canonical_fields[signal_id]
                    self.assertEqual(canonical_field["status"], "UNAVAILABLE", signal_id)
                    self.assertEqual(canonical_field["reason"], reason, signal_id)
                    self.assertTrue(
                        output["layer4_input_quality"]["canonical_field_emitted"]
                    )
                self.assertEqual(
                        output["layer5"]["enabled"]["observed_source"]["fields"].get(signal_id),
                    canonical_fields.get(signal_id),
                )
                assessment = output["layer5"]["scenario_assessment"]
                self.assertEqual(assessment["status"], "ASSESSED")
                signal = self.signal(output, signal_id)
                self.assertEqual(signal["criticality"], "WARNING", signal_id)
                self.assertFalse(signal["required"], signal_id)
                if signal_id == "heading_deg":
                    self.assertEqual(signal["status"], "MISSING")
                self.assert_non_interference(output)

        for condition in ("missing", "stale"):
            result = subprocess.run(
                [str(HARNESS)],
                input=json.dumps({
                    "cfr": cfr,
                    "scenario": f"layer4_warning_{condition}",
                    "signal_id": "altitude_agl_m",
                    "transport": "in_memory",
                }),
                capture_output=True,
                text=True,
                cwd=ROOT,
                timeout=10,
                check=False,
            )
            runs += 1
            self.assertEqual(result.returncode, 1)
            failure = json.loads(result.stdout)
            self.assertEqual(failure["status"], "ERROR")
            self.assertIn(
                "AGL altitude is required by this waypoint",
                failure["reason"],
            )

        for signal_id in WARNING:
            request = {
                "cfr": cfr,
                "scenario": "layer4_warning_invalid_value",
                "signal_id": signal_id,
                "transport": "in_memory",
            }
            result = subprocess.run(
                [str(HARNESS)],
                input=json.dumps(request),
                capture_output=True,
                text=True,
                cwd=ROOT,
                timeout=10,
                check=False,
            )
            runs += 1
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            rejected = json.loads(result.stdout)
            if signal_id == "heading_deg":
                self.assertEqual(rejected["status"], "SUCCESS")
                self.assertTrue(
                    rejected["layer4_input_quality"]["canonical_state_produced"]
                )
                self.assertFalse(
                    rejected["layer4_input_quality"]["canonical_field_emitted"]
                )
                self.assertNotIn(
                    signal_id, rejected["layer4"]["canonical_document"]["fields"]
                )
                self.assertEqual(
                    self.signal(rejected, signal_id)["status"],
                    "MISSING",
                )
            else:
                self.assertEqual(rejected["status"], "EXPECTED_REJECTION")
                self.assertEqual(rejected["layer4"]["status"], "CANONICAL_REJECTED")
                self.assertEqual(
                    rejected["layer4_input_quality"]["signal_id"], signal_id
                )
                self.assertEqual(rejected["layer4_input_quality"]["quality"], "INVALID")
                self.assertFalse(
                    rejected["layer4_input_quality"]["canonical_state_produced"]
                )
                self.assertEqual(rejected["layer5"]["status"], "NOT_ASSESSED")
                self.assertTrue(
                    rejected["no_actuator_commands_or_flight_control_outputs"]
                )

        mixed = self.run_scenario(cfr, "mixed")
        runs += 1
        mixed_assessment = mixed["layer5"]["scenario_assessment"]["assessment"]
        self.assertEqual(mixed_assessment["state"], "CRITICAL")
        self.assertFalse(mixed_assessment["recovery_established"])
        for signal_id, expected_status in (
            ("latitude_deg", "MISSING"),
            ("longitude_deg", "STALE"),
            ("velocity_east_mps", "UNAVAILABLE"),
            ("altitude_agl_m", "OUT_OF_RANGE"),
        ):
            self.assertEqual(
                self.signal(mixed, signal_id)["status"],
                expected_status,
                signal_id,
            )
        self.assert_non_interference(mixed)

        recovery = self.run_scenario(cfr, "recovery")
        runs += 1
        recovery_sequence = recovery["layer5"]["scenario_assessment"]
        self.assertTrue(recovery_sequence["healthy"]["assessment"]["recovery_established"])
        self.assertFalse(recovery_sequence["degraded"]["assessment"]["recovery_established"])
        self.assertFalse(
            recovery_sequence["continued_degraded"]["assessment"]["recovery_established"]
        )
        self.assertTrue(recovery_sequence["restored"]["assessment"]["recovery_established"])
        self.assertFalse(recovery_sequence["history"]["truncated"])
        self.assert_non_interference(recovery)

        self.assertEqual(runs, 90)

    def test_scenario_laboratory_constraint_rejection_and_trajectory_adaptation(self):
        self.assertTrue(HARNESS.is_file(), f"Integration harness not built: {HARNESS}")
        cfr = build_cfr_from_command("GO TO WAYPOINT ALPHA")

        rejected = subprocess.run(
            [str(HARNESS)],
            input=json.dumps({
                "cfr": cfr,
                "scenario": "constraint_violation",
                "transport": "in_memory",
            }),
            capture_output=True,
            text=True,
            cwd=ROOT,
            timeout=10,
            check=False,
        )
        self.assertEqual(rejected.returncode, 0, rejected.stderr + rejected.stdout)
        violation = json.loads(rejected.stdout)
        self.assertEqual(violation["status"], "EXPECTED_REJECTION")
        self.assertEqual(violation["layer2"]["status"], "REJECTED")
        self.assertEqual(
            violation["layer2"]["test_constraint_id"],
            "offline-demo-impossible-min-speed",
        )
        self.assertEqual(violation["layer3"]["status"], "NOT_EXECUTED")
        self.assertEqual(
            violation["layer4"]["status"],
            "CANONICAL_READY_EXECUTION_NOT_SUBMITTED",
        )
        self.assertEqual(violation["layer5"]["status"], "NOT_ASSESSED")
        self.assertTrue(
            violation["no_actuator_commands_or_flight_control_outputs"]
        )

        trajectory = self.run_scenario(cfr, "trajectory_adaptation")
        self.assertEqual(trajectory["layer2"]["status"], "VALIDATED")
        self.assertEqual(trajectory["layer3"]["status"], "GENERATED")
        self.assertEqual(trajectory["layer3"]["tcs_contract_version"], "2.0")
        self.assertGreater(trajectory["layer3"]["point_count"], 0)
        self.assertEqual(trajectory["layer4"]["status"], "COMPLETED")
        self.assertEqual(trajectory["layer5"]["enabled"]["status"], "ASSESSED")
        self.assertTrue(
            trajectory["layer5_assessment_provenance_matches_layer4"]
        )
        self.assert_non_interference(trajectory)


if __name__ == "__main__":
    unittest.main()
