#!/usr/bin/env python3
"""Bounded, passive SITL/backend/dashboard benchmark; invoke inside unshare --net."""

from __future__ import annotations

import argparse
import collections
import json
import math
import os
import statistics
import subprocess
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

import psutil
from pymavlink import mavutil

ROOT = Path(__file__).resolve().parents[3]
PACKAGE = Path(__file__).resolve().parent
RAW = PACKAGE / "raw"
SITL = RAW / "arducopter_sitl"
DASHBOARD = ROOT / "demo/backend/dashboard_server.py"


def json_safe(value):
    if isinstance(value, float) and not math.isfinite(value):
        return None
    if isinstance(value, dict):
        return {str(key): json_safe(item) for key, item in value.items()}
    if isinstance(value, (list, tuple)):
        return [json_safe(item) for item in value]
    if isinstance(value, (bytes, bytearray)):
        return value.hex()
    return value


def percentile(values: list[float], fraction: float):
    if not values:
        return None
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, math.ceil(fraction * len(ordered)) - 1)]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--duration-seconds", type=float, default=20.0)
    parser.add_argument("--dashboard-port", type=int, default=18101)
    args = parser.parse_args()
    if not 5.0 <= args.duration_seconds <= 60.0:
        raise SystemExit("duration must be bounded between 5 and 60 seconds")
    if not SITL.is_file() or not os.access(SITL, os.X_OK):
        raise SystemExit(f"SITL binary missing or not executable: {SITL}")

    subprocess.run(["ip", "link", "set", "lo", "up"], check=True)
    interface_names = {name for _, name in __import__("socket").if_nameindex()}
    routes = subprocess.run(["ip", "route"], check=True, capture_output=True, text=True).stdout.strip()
    if interface_names - {"lo"} or routes:
        raise SystemExit(f"network namespace is not loopback-only: interfaces={interface_names}, routes={routes!r}")

    RAW.mkdir(parents=True, exist_ok=True)
    capture_path = RAW / "runtime_observed_mavlink.jsonl"
    sitl_log_path = RAW / "runtime_sitl.log"
    dashboard_log_path = RAW / "runtime_dashboard.log"
    metrics_path = PACKAGE / "runtime_metrics.json"
    counts: collections.Counter[str] = collections.Counter()
    stamps: dict[str, list[float]] = collections.defaultdict(list)
    sim_clocks: dict[str, list[int]] = collections.defaultdict(list)
    backend_processing_ms: list[float] = []
    dashboard_latency_ms: list[float] = []
    dashboard_errors = 0
    dashboard_responses = 0
    resources: dict[str, list[dict[str, float]]] = collections.defaultdict(list)
    stop_dashboard_probe = threading.Event()
    started_processes: list[subprocess.Popen] = []
    connection = None

    with tempfile.TemporaryDirectory(prefix="level3-packageC-sitl-") as temp_dir:
        try:
            with open(sitl_log_path, "w", encoding="utf-8") as sitl_log, open(
                dashboard_log_path, "w", encoding="utf-8"
            ) as dashboard_log:
                sitl = subprocess.Popen(
                    [str(SITL), "-w", "-S", "-I0", "--model", "quad", "--speedup", "1",
                     "--home", "51.5,-2.5,584,0"],
                    cwd=temp_dir,
                    stdout=sitl_log,
                    stderr=subprocess.STDOUT,
                    start_new_session=True,
                )
                started_processes.append(sitl)
                dashboard_env = os.environ.copy()
                dashboard = subprocess.Popen(
                    [os.environ.get("PYTHON", "python3"), str(DASHBOARD), "--port",
                     str(args.dashboard_port), "--telemetry-source", "disabled"],
                    cwd=ROOT,
                    stdout=dashboard_log,
                    stderr=subprocess.STDOUT,
                    env=dashboard_env,
                    start_new_session=True,
                )
                started_processes.append(dashboard)

                probe_url = f"http://127.0.0.1:{args.dashboard_port}/api/health"

                def probe_dashboard() -> None:
                    nonlocal dashboard_errors, dashboard_responses
                    while not stop_dashboard_probe.is_set():
                        started = time.perf_counter()
                        try:
                            with urllib.request.urlopen(probe_url, timeout=1.0) as response:
                                response.read()
                                dashboard_responses += 1
                        except (OSError, urllib.error.URLError):
                            dashboard_errors += 1
                        else:
                            dashboard_latency_ms.append((time.perf_counter() - started) * 1000)
                        stop_dashboard_probe.wait(0.25)

                probe_thread = threading.Thread(target=probe_dashboard, daemon=True)
                probe_thread.start()
                connection = mavutil.mavlink_connection(
                    "tcp:127.0.0.1:5760", autoreconnect=False, timeout=0.25
                )
                run_started_mono = time.monotonic()
                run_started_epoch = time.time()
                deadline = run_started_mono + args.duration_seconds
                first_heartbeat = False
                proc_objects = {
                    "simulator": psutil.Process(sitl.pid),
                    "observational_backend": psutil.Process(os.getpid()),
                    "dashboard": psutil.Process(dashboard.pid),
                }
                for process in proc_objects.values():
                    process.cpu_percent(None)
                host_cpu = psutil.cpu_percent(None)
                next_resource_sample = run_started_mono

                with open(capture_path, "w", encoding="utf-8") as capture:
                    while time.monotonic() < deadline:
                        if sitl.poll() is not None:
                            raise RuntimeError(f"SITL exited early with status {sitl.returncode}")
                        if dashboard.poll() is not None:
                            raise RuntimeError(f"dashboard exited early with status {dashboard.returncode}")
                        message = connection.recv_match(blocking=True, timeout=0.1)
                        if message is not None:
                            received_epoch = time.time()
                            received_mono = time.monotonic()
                            message_type = message.get_type()
                            fields = json_safe(message.to_dict())
                            counts[message_type] += 1
                            stamps[message_type].append(received_mono - run_started_mono)
                            if message_type == "SYSTEM_TIME" and isinstance(fields.get("time_boot_ms"), int):
                                sim_clocks["time_boot_ms"].append(fields["time_boot_ms"])
                            if message_type in {"GLOBAL_POSITION_INT", "ATTITUDE"} and isinstance(fields.get("time_boot_ms"), int):
                                sim_clocks["time_boot_ms"].append(fields["time_boot_ms"])
                            if message_type == "HEARTBEAT" and not first_heartbeat:
                                connection.mav.request_data_stream_send(
                                    message.get_srcSystem(), message.get_srcComponent(), 0, 10, 1
                                )
                                first_heartbeat = True
                            processing_started = time.perf_counter()
                            row = {
                                "receive_epoch_s": received_epoch,
                                "receive_monotonic_s": received_mono - run_started_mono,
                                "message_type": message_type,
                                "source_system": message.get_srcSystem(),
                                "source_component": message.get_srcComponent(),
                                "fields": fields,
                            }
                            capture.write(json.dumps(row, sort_keys=True, allow_nan=False) + "\n")
                            backend_processing_ms.append((time.perf_counter() - processing_started) * 1000)

                        now = time.monotonic()
                        if now >= next_resource_sample:
                            for name, process in proc_objects.items():
                                if process.is_running():
                                    try:
                                        resources[name].append({
                                            "cpu_percent": process.cpu_percent(None),
                                            "rss_bytes": float(process.memory_info().rss),
                                        })
                                    except psutil.Error:
                                        pass
                            host_cpu = psutil.cpu_percent(None)
                            next_resource_sample = now + 0.5

                run_finished_mono = time.monotonic()
                run_finished_epoch = time.time()
                stop_dashboard_probe.set()
                probe_thread.join(timeout=2)
                connection.close()
                connection = None

            duration = run_finished_mono - run_started_mono
            expected_streams = [
                "HEARTBEAT", "ATTITUDE", "GLOBAL_POSITION_INT", "GPS_RAW_INT",
                "EKF_STATUS_REPORT", "ESC_TELEMETRY_1_TO_4", "SERVO_OUTPUT_RAW",
            ]
            inter_arrival = {}
            for name in expected_streams:
                values = stamps[name]
                gaps = [right - left for left, right in zip(values, values[1:])]
                inter_arrival[name] = {
                    "count": len(values),
                    "frequency_hz": (len(gaps) / sum(gaps)) if gaps and sum(gaps) > 0 else None,
                    "mean_seconds": statistics.mean(gaps) if gaps else None,
                    "stddev_seconds": statistics.pstdev(gaps) if len(gaps) > 1 else None,
                    "min_seconds": min(gaps) if gaps else None,
                    "max_seconds": max(gaps) if gaps else None,
                }
            process_metrics = {}
            for name, samples in resources.items():
                process_metrics[name] = {
                    "mean_cpu_percent_one_core": statistics.mean(s["cpu_percent"] for s in samples) if samples else None,
                    "peak_cpu_percent_one_core": max((s["cpu_percent"] for s in samples), default=None),
                    "peak_rss_bytes": max((s["rss_bytes"] for s in samples), default=None),
                    "sample_count": len(samples),
                }
            clock_values = sim_clocks["time_boot_ms"]
            output = {
                "duration_seconds_requested": args.duration_seconds,
                "wall_clock_progression_seconds": run_finished_epoch - run_started_epoch,
                "monotonic_progression_seconds": duration,
                "simulator_clock_progression_ms": clock_values[-1] - clock_values[0] if len(clock_values) > 1 else None,
                "simulator_clock_samples": len(clock_values),
                "host_cpu_percent_at_last_sample": host_cpu,
                "process_resources": process_metrics,
                "telemetry_message_counts": dict(sorted(counts.items())),
                "telemetry_inter_arrival": inter_arrival,
                "missing_expected_streams": [name for name in expected_streams if counts[name] == 0],
                "observational_backend_processing_ms": {
                    "count": len(backend_processing_ms),
                    "mean": statistics.mean(backend_processing_ms) if backend_processing_ms else None,
                    "p95": percentile(backend_processing_ms, 0.95),
                    "max": max(backend_processing_ms) if backend_processing_ms else None,
                },
                "dashboard_health_probes": {
                    "successful": dashboard_responses,
                    "errors": dashboard_errors,
                    "availability_ratio": dashboard_responses / max(1, dashboard_responses + dashboard_errors),
                    "latency_ms_mean": statistics.mean(dashboard_latency_ms) if dashboard_latency_ms else None,
                    "latency_ms_p95": percentile(dashboard_latency_ms, 0.95),
                    "latency_ms_max": max(dashboard_latency_ms) if dashboard_latency_ms else None,
                },
                "network_isolation": {
                    "namespace_interfaces": sorted(interface_names),
                    "routes": routes,
                    "simulator_endpoint": "127.0.0.1:5760 inside isolated network namespace",
                    "physical_aircraft": False,
                    "flight_or_mode_commands": False,
                    "mission_upload": False,
                },
                "timestamp_method": "receive wall and monotonic timestamps sampled immediately after recv_match returned",
                "instrumentation_limits": [
                    "CPU and RSS are sampled at 2 Hz; short peaks can be missed.",
                    "Dashboard probes target the documented read-only health endpoint; dashboard telemetry source is disabled.",
                    "Simulator and backend run in a Linux user/network namespace; results are host/container-specific.",
                    "This bounded observational run is not an embedded hard real-time guarantee.",
                ],
            }
            metrics_path.write_text(json.dumps(output, indent=2, sort_keys=True) + "\n", encoding="utf-8")
            print(json.dumps(output, indent=2, sort_keys=True))
            return 0
        finally:
            stop_dashboard_probe.set()
            if connection is not None:
                connection.close()
            for process in reversed(started_processes):
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait(timeout=3)


if __name__ == "__main__":
    raise SystemExit(main())
