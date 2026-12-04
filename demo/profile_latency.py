#!/usr/bin/env python3
"""Collect per-execution latency measurements from the demo HTTP API."""

from __future__ import annotations

import argparse
import http.client
import json
import math
import statistics
import time
import uuid
from datetime import datetime, timezone
from typing import Any


def request_json(host: str, port: int, path: str, payload: dict[str, Any] | None = None) -> dict[str, Any]:
    connection = http.client.HTTPConnection(host, port, timeout=35)
    body = None if payload is None else json.dumps(payload)
    headers = {} if body is None else {"Content-Type": "application/json"}
    connection.request("GET" if body is None else "POST", path, body=body, headers=headers)
    response = connection.getresponse()
    data = response.read()
    connection.close()
    value = json.loads(data)
    if response.status >= 400:
        raise RuntimeError(f"HTTP {response.status}: {value}")
    if not isinstance(value, dict):
        raise RuntimeError("API response must be a JSON object")
    return value


def stage_samples(result: dict[str, Any]) -> dict[str, dict[str, Any]]:
    latency = result.get("latency", {})
    stages: dict[str, dict[str, Any]] = {}
    end_to_end = latency.get("end_to_end")
    if isinstance(end_to_end, dict):
        stages["end_to_end"] = end_to_end
    for group in ("python_stages", "runner_timings"):
        details = latency.get(group, {})
        if group == "runner_timings":
            details = details.get("stages", {})
        if isinstance(details, dict):
            for name, measurement in details.items():
                if isinstance(measurement, dict):
                    stages[name] = measurement
    return stages


def summarize(samples: list[dict[str, Any]]) -> dict[str, dict[str, Any]]:
    values: dict[str, list[float]] = {}
    status_counts: dict[str, dict[str, int]] = {}
    missing_duration_counts: dict[str, int] = {}
    invalid_duration_counts: dict[str, int] = {}
    for sample in samples:
        for name, measurement in sample["stages"].items():
            status = measurement.get("status", "UNKNOWN")
            statuses = status_counts.setdefault(name, {})
            statuses[status] = statuses.get(status, 0) + 1
            duration = measurement.get("duration_ms")
            if duration is None:
                missing_duration_counts[name] = missing_duration_counts.get(name, 0) + 1
                continue
            if not isinstance(duration, (int, float)) or isinstance(duration, bool):
                invalid_duration_counts[name] = invalid_duration_counts.get(name, 0) + 1
                continue
            try:
                duration_ms = float(duration)
            except OverflowError:
                duration_ms = math.inf
            if not math.isfinite(duration_ms) or duration_ms < 0:
                invalid_duration_counts[name] = invalid_duration_counts.get(name, 0) + 1
                continue
            values.setdefault(name, []).append(duration_ms)

    summary = {}
    for name in sorted(status_counts):
        durations = sorted(values.get(name, []))
        p95_index = max(0, math.ceil(0.95 * len(durations)) - 1) if durations else None
        summary[name] = {
            "sample_count": len(durations),
            "median_ms": statistics.median(durations) if durations else None,
            "p95_ms": durations[p95_index] if p95_index is not None else None,
            "minimum_ms": durations[0] if durations else None,
            "maximum_ms": durations[-1] if durations else None,
            "statuses": dict(sorted(status_counts[name].items())),
            "missing_duration_count": missing_duration_counts.get(name, 0),
            "invalid_duration_count": invalid_duration_counts.get(name, 0),
        }
    return summary


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--runs", type=int, default=10)
    parser.add_argument("--command", default="GO TO WAYPOINT ALPHA")
    parser.add_argument("--output", required=True)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be at least 1")

    samples = []
    failures = {"success": 0, "failed": 0, "rejected": 0, "unknown": 0, "error": 0,
                "timeout": 0, "request_error": 0}
    for index in range(args.runs):
        execution_id = f"baseline-{uuid.uuid4().hex}"
        started = time.perf_counter_ns()
        request_error = None
        try:
            result = request_json(args.host, args.port, "/command", {
                "command": args.command,
                "adapter_mode": "webots_simple",
                "execution_id": execution_id,
            })
            outcome = (result.get("flight_execution") or {}).get("status", result.get("status", "ERROR"))
        except (OSError, RuntimeError, ValueError, json.JSONDecodeError) as error:
            result = {}
            outcome = "REQUEST_ERROR"
            request_error = str(error)
        client_duration_ms = (time.perf_counter_ns() - started) / 1_000_000.0
        outcome_key = outcome.lower()
        if outcome_key in failures:
            failures[outcome_key] += 1
        elif outcome == "REQUEST_ERROR":
            failures["request_error"] += 1
        else:
            failures["error"] += 1
        stages = stage_samples(result)
        if any(
            measurement.get("status") == "TIMEOUT" for measurement in stages.values()
        ):
            failures["timeout"] += 1
        stages["client_round_trip"] = {
            "duration_ms": client_duration_ms,
            "clock_domain": "time.perf_counter_ns",
            "category": "http_request_and_response",
            "status": "MEASURED" if not request_error else "REQUEST_ERROR",
        }
        samples.append({
            "index": index + 1,
            "execution_id": result.get("execution_id", execution_id),
            "requested_execution_id": execution_id,
            "execution_correlation": "CONFIRMED" if result.get("execution_id") == execution_id else "REQUEST_ONLY",
            "adapter_execution_id": (result.get("latency") or {}).get("adapter_execution_id"),
            "command_id": ((result.get("layer1") or {}).get("cfr") or {}).get("command_id"),
            "adapter_mode": "webots_simple",
            "outcome": outcome,
            "request_error": request_error,
            "stages": stages,
        })
        print(f"{index + 1}/{args.runs}: {execution_id} {outcome} ({client_duration_ms:.3f} ms)", flush=True)

    report = {
        "schema_version": "1.0",
        "collected_at_utc": datetime.now(timezone.utc).isoformat(),
        "procedure": {
            "command": args.command,
            "adapter_mode": "webots_simple",
            "requested_runs": args.runs,
            "host": args.host,
            "port": args.port,
            "p95_definition": "nearest-rank: sorted[ceil(0.95*n)-1]",
            "clock_domains": {
                "client_round_trip_ms": "time.perf_counter_ns",
                "python_stages": "time.perf_counter",
                "runner_stages": "std::chrono::steady_clock",
                "lifecycle_timestamps": "Unix epoch milliseconds; display only, never subtracted",
                "webots_sim_time_s": "simulator clock; not subtracted from host clocks",
            },
        },
        "sample_count": len(samples),
        "outcomes": failures,
        "stage_summary": summarize(samples),
        "samples": samples,
    }
    with open(args.output, "w", encoding="utf-8") as output:
        json.dump(report, output, indent=2, allow_nan=False)
        output.write("\n")
    print(f"Wrote {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())