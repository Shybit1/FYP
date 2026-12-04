#!/usr/bin/env python3
"""Run a small offline demonstration through the existing five-layer harness."""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
import time
import uuid
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
NORMALIZER = ROOT / "CNL-Normalizer-main"
RESULTS = ROOT / "demo" / "results" / "offline_demo_runs"
sys.path.insert(0, str(NORMALIZER))
sys.path.insert(0, str(ROOT / "demo" / "backend"))

from cfr_builder.pipeline import build_cfr_from_command  # noqa: E402
from observability import build_layer_events  # noqa: E402


def run_harness(
    harness: Path,
    cfr: dict[str, Any],
    scenario: str,
    run_id: str,
    signal_id: str = "",
    scenario_id: str | None = None,
) -> dict[str, Any]:
    request = {
        "cfr": cfr,
        "scenario": scenario,
        "signal_id": signal_id,
        "run_id": run_id,
        "scenario_id": scenario_id or scenario,
        "transport": "in_memory",
    }
    started = time.perf_counter()
    result = subprocess.run(
        [str(harness)],
        input=json.dumps(request),
        capture_output=True,
        text=True,
        cwd=ROOT,
        timeout=15,
        check=False,
    )
    try:
        output = json.loads(result.stdout)
    except json.JSONDecodeError as error:
        raise RuntimeError(
            f"Harness returned invalid JSON for {scenario}: {result.stderr}{result.stdout}"
        ) from error
    if result.returncode != 0:
        raise RuntimeError(
            f"Harness failed for {scenario} (exit {result.returncode}): "
            f"{output.get('reason', result.stderr)}"
        )
    output["observed_at_utc"] = datetime.now(timezone.utc).isoformat()
    output["timings"] = {
        **output.get("timings", {}),
        "harness_total_ms": (time.perf_counter() - started) * 1000.0,
    }
    if output.get("run_id") != run_id or output.get("scenario_id") != (scenario_id or scenario):
        raise RuntimeError(f"Harness correlation mismatch for {scenario}")
    return output


def deterministic_projection(output: dict[str, Any]) -> dict[str, Any]:
    assessment = output["layer5"]["enabled"].get("assessment", {})
    return {
        "layer1": output["layer1"]["status"],
        "layer2": output["layer2"]["status"],
        "layer3": {
            "status": output["layer3"]["status"],
            "intent": output["layer3"]["mission_intent"],
            "tcs_contract_version": output["layer3"]["tcs_contract_version"],
            "point_count": output["layer3"]["point_count"],
        },
        "layer4": {
            "status": output["layer4"]["status"],
            "adapter": output["layer4"]["adapter"],
            "transport": output["layer4"]["transport"],
        },
        "layer5": {
            "status": output["layer5"]["enabled"]["status"],
            "state": assessment.get("state"),
            "recovery_established": assessment.get("recovery_established"),
            "signal_statuses": [
                (signal["signal_id"], signal["status"], signal["criticality"])
                for signal in assessment.get("signals", [])
            ],
        },
    }


def scenario_summary(name: str, output: dict[str, Any]) -> dict[str, Any]:
    if name == "invalid_input":
        return {
            "scenario": name,
            "result": output["status"],
            "layer1": output["layer1"]["status"],
            "layer2": output["layer2"]["status"],
            "layer2_reason_code": output["layer2"]["reason_code"],
            "layer3": output["layer3"]["status"],
            "layer4": output["layer4"]["status"],
            "layer5": output["layer5"]["status"],
            "no_actuator_commands_or_flight_control_outputs":
                output["no_actuator_commands_or_flight_control_outputs"],
        }

    assessment = output["layer5"]["scenario_assessment"]
    assessment_data = assessment.get("assessment", {})
    result = {
        "scenario": name,
        "result": output["status"],
        "layer1": output["layer1"]["status"],
        "layer2": output["layer2"]["status"],
        "layer3": output["layer3"]["status"],
        "layer4": output["layer4"]["status"],
        "layer4_adapter": output["layer4"]["adapter"],
        "layer4_transport": output["layer4"]["transport"],
        "canonical_schema": output["layer4"]["canonical_document"]["contract"],
        "layer5": assessment["status"],
        "layer5_state": assessment_data.get("state"),
        "recovery_established": assessment_data.get("recovery_established"),
        "no_actuator_commands_or_flight_control_outputs":
            output["non_interference"]["no_actuator_commands_or_flight_control_outputs"],
    }
    if name == "degraded_telemetry":
        signal = next(
            item for item in assessment_data["signals"]
            if item["signal_id"] == "latitude_deg"
        )
        result["degraded_signal"] = {
            "signal_id": signal["signal_id"],
            "status": signal["status"],
            "criticality": signal["criticality"],
        }
    if name == "layer5_non_interference":
        checks = output["non_interference"]
        result["authoritative_signatures_equal"] = checks["all_signatures_equal"]
        result["enabled_disabled_forced_error_equal"] = (
            checks["enabled_authoritative_signature"]
            == checks["disabled_authoritative_signature"]
            == checks["forced_error_authoritative_signature"]
        )
        result["forced_error_advisory_status"] = output["layer5"]["forced_error"]["status"]
    return result


def verify_external_transport_rejected(
    harness: Path, cfr: dict[str, Any], run_id: str
) -> dict[str, Any]:
    request = {
        "cfr": cfr,
        "scenario": "healthy",
        "run_id": run_id,
        "scenario_id": "external_transport_guard",
        "transport": "udp",
    }
    result = subprocess.run(
        [str(harness)],
        input=json.dumps(request),
        capture_output=True,
        text=True,
        cwd=ROOT,
        timeout=5,
        check=False,
    )
    output = json.loads(result.stdout)
    rejected = (
        result.returncode != 0
        and output.get("status") == "ERROR"
        and "explicit transport=in_memory" in output.get("reason", "")
    )
    if not rejected:
        raise RuntimeError("Harness did not fail closed for an external transport selection")
    return {
        "requested_transport": "udp",
        "result": "REJECTED_BEFORE_ADAPTER_CONSTRUCTION",
        "exit_code": result.returncode,
    }


def render_markdown(
    run_id: str,
    summaries: list[dict[str, Any]],
    transport_check: dict[str, Any],
    telemetry_snapshot: dict[str, Any],
    health_assessment: dict[str, Any],
) -> str:
    lines = [
        "# Offline Five-Layer Demonstration",
        "",
        f"- Run ID: `{run_id}`",
        "- Transport: explicit in-memory fake; no sockets.",
        "- Scope: offline software demonstration; not SITL or flight acceptance.",
        "",
        "| Scenario | Result | Layer 1 | Layer 2 | Layer 3 | Layer 4 | Layer 5 |",
        "|---|---|---|---|---|---|---|",
    ]
    for item in summaries:
        lines.append(
            f"| {item['scenario']} | {item['result']} | {item['layer1']} | "
            f"{item['layer2']} | {item['layer3']} | {item['layer4']} | "
            f"{item['layer5']} |"
        )
    lines.extend([
        "",
        f"External transport selection: `{transport_check['result']}`.",
        f"Canonical state: `{telemetry_snapshot['canonical_schema']}` from "
        f"`{telemetry_snapshot['source']['kind']}`.",
        f"Layer 5 advisory state: `{health_assessment.get('assessment', {}).get('state', 'UNKNOWN')}`; "
        f"recovery established: `{health_assessment.get('assessment', {}).get('recovery_established', False)}`.",
        "",
        "All Layer 4 submissions in successful scenarios terminate in the in-memory fake. "
        "No actuator command, flight-control output, network transport, simulator, or live "
        "telemetry was used.",
        "",
        "Scenario detail is in `summary.json` in this run directory.",
        "",
    ])
    return "\n".join(lines)


def print_detailed(summaries: list[dict[str, Any]], outputs: dict[str, dict[str, Any]]) -> None:
    for item in summaries:
        output = outputs[item["scenario"]]
        print(f"\n[{item['scenario']}]")
        layer1 = output["layer1"]
        cfr = layer1.get("cfr", {})
        print(
            f"  L1 input={cfr.get('intent', 'n/a')} command_id={cfr.get('command_id', 'n/a')} "
            f"status={layer1['status']} constraints={len(cfr.get('constraints', []))}"
        )
        layer2 = output["layer2"]
        print(
            f"  L2 status={layer2['status']} reason={layer2.get('reason_code', 'n/a')} "
            f"command_id={layer2.get('command_id', 'n/a')} "
            f"vmp_id={layer2.get('vmp_id', 'n/a')} "
            f"constraint_results={len(layer2.get('constraint_results', []))}"
        )
        for result in layer2.get("constraint_results", []):
            print(
                f"    {result['constraint_id']}: actual={result.get('actual_value')} "
                f"limit={result.get('limit_value')} margin={result.get('margin')} "
                f"status={result.get('status')}"
            )
        layer3 = output["layer3"]
        points = layer3.get("trajectory_points", [])
        print(
            f"  L3 status={layer3['status']} intent={layer3.get('mission_intent', 'n/a')} "
            f"command_id={layer3.get('command_id', 'n/a')} "
            f"TCS={layer3.get('tcs_contract_version', 'n/a')} "
            f"sequence_id={layer3.get('tcs_sequence_id', 'n/a')} points={len(points)}"
        )
        for index, point in enumerate(points[:8]):
            position = point["position"]
            velocity = point["velocity"]
            print(
                f"    WP{index + 1} t={point['time_from_start_s']}s "
                f"lat={position['latitude']:.7f} lon={position['longitude']:.7f} "
                f"alt={point['altitude']:.2f}m {point['altitude_reference']} "
                f"velocity ENDown=({velocity['east']:.2f},{velocity['north']:.2f},"
                f"{velocity['down']:.2f})m/s"
            )
        layer4 = output["layer4"]
        canonical = layer4.get("canonical_document", {})
        planning = canonical.get("planning_state", {})
        fields = canonical.get("fields", {})
        print(
            f"  L4 status={layer4['status']} adapter={layer4.get('adapter', 'n/a')} "
            f"transport={layer4.get('transport', 'n/a')} "
            f"execution_id={layer4.get('execution_id', 'n/a')} "
            f"canonical={canonical.get('contract', 'n/a')} fields={len(fields)}"
        )
        print(
            f"    sampled_at_epoch_ms={planning.get('sampled_at_epoch_ms', 'n/a')} "
            f"source_identity={planning.get('source', {})}"
        )
        for field_name, evidence in fields.items():
            print(
                f"    {field_name}={evidence.get('value', 'n/a')} {evidence.get('unit', '')} "
                f"status={evidence.get('status')} observed={evidence.get('observed_at_epoch_ms')} "
                f"age_ms={evidence.get('age_ms')} "
                f"freshness_limit_ms={evidence.get('freshness_limit_ms')} "
                f"source={evidence.get('source_id')} "
                f"provenance={evidence.get('provenance', {})}"
            )
        layer5 = output["layer5"]
        assessment = layer5.get("scenario_assessment", {}).get("assessment", {})
        print(
            f"  L5 status={layer5.get('scenario_assessment', {}).get('status', layer5.get('status'))} "
            f"state={assessment.get('state', 'n/a')} "
            f"recovery={assessment.get('recovery_established', 'n/a')} "
            f"mode=ADVISORY_ONLY"
        )
        for signal in assessment.get("signals", []):
            print(
                f"    {signal['signal_id']}={signal.get('value', 'UNAVAILABLE')} "
                f"status={signal['status']} criticality={signal['criticality']} "
                f"required={signal['required']}"
            )
        for fault in assessment.get("faults", []):
            print(
                f"    FAULT {fault.get('category')} severity={fault.get('severity')} "
                f"status={fault.get('status')} reason={fault.get('description')}"
            )
        checks = output.get("non_interference", {})
        if checks:
            print(
                "  Non-interference: "
                f"full_outputs_unchanged={checks.get('full_authoritative_outputs_unchanged')} "
                f"no_physical_outputs={checks.get('no_actuator_commands_or_flight_control_outputs')}"
            )


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--harness", required=True, type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--summary", action="store_true", help="Print concise scenario statuses.")
    mode.add_argument("--detailed", action="store_true", help="Print per-layer engineering evidence (default).")
    args = parser.parse_args()
    harness = args.harness.resolve()
    if not harness.is_file() or not harness.stat().st_mode & 0o111:
        print(f"Offline harness is unavailable or not executable: {harness}", file=sys.stderr)
        return 2

    run_id = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + "-" + uuid.uuid4().hex[:8]
    run_dir = RESULTS / run_id
    run_dir.mkdir(parents=True, exist_ok=False)
    started_at = datetime.now(timezone.utc).isoformat()
    try:
        command = "GO TO WAYPOINT ALPHA"
        layer1_started = time.perf_counter()
        cfr = build_cfr_from_command(command)
        layer1_duration_ms = (time.perf_counter() - layer1_started) * 1000.0
        transport_check = verify_external_transport_rejected(harness, cfr, run_id)

        healthy = run_harness(
            harness, cfr, "healthy", run_id, scenario_id="normal_processing"
        )
        if healthy["status"] != "SUCCESS" or not healthy["layer5_assessment_provenance_matches_layer4"]:
            raise RuntimeError("Normal processing did not preserve the Layer 4 canonical handoff")
        healthy_repeat = run_harness(
            harness, cfr, "healthy", run_id, scenario_id="normal_processing_repeat"
        )
        deterministic = deterministic_projection(healthy) == deterministic_projection(healthy_repeat)
        if not deterministic:
            raise RuntimeError("Repeated normal runs produced different authoritative summaries")

        invalid = run_harness(
            harness, cfr, "invalid_input", run_id, scenario_id="invalid_input"
        )
        if (
            invalid["status"] != "EXPECTED_REJECTION"
            or invalid["layer2"]["status"] != "REJECTED"
            or invalid["layer2"]["reason_code"] != "CONSTRAINT_VIOLATION"
            or invalid["layer3"]["status"] != "NOT_EXECUTED"
            or invalid["layer5"]["status"] != "NOT_ASSESSED"
        ):
            raise RuntimeError("Layer 2 did not reject the deliberately infeasible hard constraint")

        degraded = run_harness(
            harness,
            cfr,
            "critical_missing",
            run_id,
            "latitude_deg",
            "degraded_telemetry",
        )
        degraded_summary = scenario_summary("degraded_telemetry", degraded)
        if (
            degraded_summary["layer5"] != "ASSESSED"
            or degraded_summary["degraded_signal"]["status"] != "MISSING"
            or degraded_summary["degraded_signal"]["criticality"] != "CRITICAL"
            or degraded_summary["layer5_state"] != "CRITICAL"
            or degraded_summary["recovery_established"]
        ):
            raise RuntimeError("Layer 5 did not preserve and critically assess missing evidence")

        non_interference = run_harness(
            harness,
            cfr,
            "non_interference",
            run_id,
            scenario_id="layer5_non_interference",
        )
        checks = non_interference["non_interference"]
        if (
            not checks["all_signatures_equal"]
            or not checks["no_actuator_commands_or_flight_control_outputs"]
            or non_interference["layer5"]["forced_error"]["status"] != "ERROR"
        ):
            raise RuntimeError("Layer 5 non-interference check failed")

        summaries = [
            scenario_summary("normal_processing", healthy),
            scenario_summary("invalid_input", invalid),
            degraded_summary,
            scenario_summary("layer5_non_interference", non_interference),
        ]
        if not deterministic:
            raise RuntimeError("Repeatability check failed")
        outputs = {
            "normal_processing": healthy,
            "invalid_input": invalid,
            "degraded_telemetry": degraded,
            "layer5_non_interference": non_interference,
        }
        telemetry_snapshot = {
            "schema": "offline_canonical_telemetry_snapshot.v1",
            "source": {
                "kind": "offline_in_memory",
                "adapter": "ArduPilotAdapter",
                "transport": "InMemoryArduPilotTransport",
                "external_transport": "DISABLED",
            },
            "canonical_schema": healthy["layer4"]["canonical_document"]["contract"],
            "planning_state": healthy["layer4"]["canonical_document"]["planning_state"],
            "state": healthy["layer4"]["canonical_document"]["state"],
            "fields": healthy["layer4"]["canonical_document"]["fields"],
        }
        health_assessment = healthy["layer5"]["enabled"]
        event_doc = build_layer_events(
            run_id, command, summaries, outputs, layer1_duration_ms
        )
        (run_dir / "scenario_outputs.json").write_text(
            json.dumps({"run_id": run_id, "scenarios": outputs}, indent=2) + "\n",
            encoding="utf-8",
        )
        (run_dir / "layer_events.json").write_text(
            json.dumps(event_doc, indent=2) + "\n", encoding="utf-8"
        )
        (run_dir / "telemetry_snapshot.json").write_text(
            json.dumps(telemetry_snapshot, indent=2) + "\n", encoding="utf-8"
        )
        (run_dir / "health_assessment.json").write_text(
            json.dumps(health_assessment, indent=2) + "\n", encoding="utf-8"
        )
        final = {
            "schema": "offline_five_layer_demo_run.v1",
            "run_id": run_id,
            "command": command,
            "started_at_utc": started_at,
            "completed_at_utc": datetime.now(timezone.utc).isoformat(),
            "result": "PASS",
            "transport": "in_memory",
            "external_transport_rejection": transport_check,
            "repeatability": {
                "result": "PASS",
                "stable_projection_equal": deterministic,
                "runs_compared": 2,
            },
            "evidence_files": {
                "summary": "summary.json",
                "events": "layer_events.json",
                "telemetry_snapshot": "telemetry_snapshot.json",
                "health_assessment": "health_assessment.json",
                "scenario_outputs": "scenario_outputs.json",
            },
            "observability": {
                "schema": event_doc["schema"],
                "event_count": len(event_doc["events"]),
                "truncated": event_doc["truncated"],
            },
            "scenarios": summaries,
            "evidence_limitations": [
                "Layer 4 telemetry is deterministic in-memory test/demo input, not live aircraft or simulator telemetry.",
                "Layer 4 execution submission terminates in an in-memory fake and produces no physical output.",
                "The production canonical handoff omits optional heading_deg; the advisory can be DEGRADED while required evidence is healthy.",
                "This offline run does not establish SITL acceptance or flight readiness.",
            ],
        }
        (run_dir / "summary.json").write_text(json.dumps(final, indent=2) + "\n", encoding="utf-8")
        (run_dir / "summary.md").write_text(
            render_markdown(run_id, summaries, transport_check, telemetry_snapshot, health_assessment),
            encoding="utf-8"
        )
        print(f"Offline five-layer demo: PASS ({run_id})")
        print(f"Evidence: {run_dir}")
        for item in summaries:
            print(
                f"- {item['scenario']}: {item['result']}; "
                f"L1={item['layer1']} L2={item['layer2']} L3={item['layer3']} "
                f"L4={item['layer4']} L5={item['layer5']}"
            )
        print(f"- external transport: {transport_check['result']}")
        print("- repeatability: PASS (stable authoritative summary matched)")
        print("- physical outputs: none")
        print(f"- observability: {len(event_doc['events'])} correlated layer events")
        if not args.summary:
            print_detailed(summaries, outputs)
        return 0
    except Exception as error:
        failure = {
            "schema": "offline_five_layer_demo_run.v1",
            "run_id": run_id,
            "started_at_utc": started_at,
            "completed_at_utc": datetime.now(timezone.utc).isoformat(),
            "result": "FAIL",
            "error": str(error),
        }
        (run_dir / "failure.json").write_text(json.dumps(failure, indent=2) + "\n", encoding="utf-8")
        print(f"Offline five-layer demo: FAIL ({run_id}): {error}", file=sys.stderr)
        print(f"Partial evidence: {run_dir}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
