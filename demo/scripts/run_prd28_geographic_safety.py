#!/usr/bin/env python3
"""Run offline geographic-safety scenarios and preserve the raw evidence."""

import argparse
import csv
import json
import math
import os
import statistics
import subprocess
import sys
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
RADIUS_M = 6371008.8
RADIANS = math.pi / 180.0
ORIGIN_LAT = 37.0
ORIGIN_LON = -122.0


def offset(east_m, north_m):
    return [
        ORIGIN_LAT + north_m / (RADIUS_M * RADIANS),
        ORIGIN_LON + east_m / (RADIUS_M * math.cos(ORIGIN_LAT * RADIANS) * RADIANS),
    ]


def target(altitude=150.0):
    latitude, longitude = offset(20.0, 0.0)
    return {
        "named_targets": [{
            "name": "ALPHA",
            "latitude_deg": latitude,
            "longitude_deg": longitude,
            "altitude_m": altitude,
            "altitude_reference": "AMSL",
        }]
    }


def zone(name, shape, altitude=(140.0, 160.0), margin=0.0, **geometry):
    return {
        "name": name,
        "shape": shape,
        "coordinate_reference": "WGS84",
        "min_altitude_amsl_m": altitude[0],
        "max_altitude_amsl_m": altitude[1],
        "margin_m": margin,
        **geometry,
    }


def circle(name, east=10.0, north=0.0, radius=3.0, altitude=(140.0, 160.0), margin=0.0):
    latitude, longitude = offset(east, north)
    return zone(name, "CIRCLE", altitude, margin,
                center_latitude_deg=latitude, center_longitude_deg=longitude,
                radius_m=radius)


def polygon(name, local_vertices, altitude=(140.0, 160.0), margin=0.0):
    vertices = [offset(east, north) for east, north in local_vertices]
    return zone(name, "POLYGON", altitude, margin, vertices_lat_lon_deg=vertices)


def cfr():
    return {
        "schema_version": "1.0",
        "command_id": "prd28-geographic-safety",
        "intent": "WAYPOINT_NAVIGATION",
        "parameters": {"target": {"kind": "WAYPOINT", "name": "ALPHA"}},
        "constraints": [],
    }

def spherical_local(latitude, longitude, origin_latitude, origin_longitude):
    """Independent spherical azimuthal-equidistant reference in local metres."""
    lat1, lat2 = math.radians(origin_latitude), math.radians(latitude)
    delta_lat = lat2 - lat1
    delta_lon = math.radians(longitude - origin_longitude)
    hav = (math.sin(delta_lat / 2.0) ** 2 +
           math.cos(lat1) * math.cos(lat2) * math.sin(delta_lon / 2.0) ** 2)
    distance = 2.0 * RADIUS_M * math.asin(min(1.0, math.sqrt(hav)))
    bearing = math.atan2(
        math.sin(delta_lon) * math.cos(lat2),
        math.cos(lat1) * math.sin(lat2) -
        math.sin(lat1) * math.cos(lat2) * math.cos(delta_lon))
    return distance * math.sin(bearing), distance * math.cos(bearing)


def clipped_quadratic_intervals(a, b, c):
    if a <= 1e-18:
        return [(0.0, 1.0)] if c <= 1e-12 else []
    discriminant = b * b - 4.0 * a * c
    if discriminant < -1e-8:
        return []
    root = math.sqrt(max(0.0, discriminant))
    low, high = (-b - root) / (2.0 * a), (-b + root) / (2.0 * a)
    if high < 0.0 or low > 1.0:
        return []
    return [(max(0.0, low), min(1.0, high))]


def polygon_occupancy_intervals(start, end, polygon_points):
    dx, dy = end[0] - start[0], end[1] - start[1]
    cuts = [0.0, 1.0]
    for index, first in enumerate(polygon_points):
        second = polygon_points[(index + 1) % len(polygon_points)]
        ex, ey = second[0] - first[0], second[1] - first[1]
        denominator = dx * ey - dy * ex
        ox, oy = first[0] - start[0], first[1] - start[1]
        if abs(denominator) > 1e-12:
            t = (ox * ey - oy * ex) / denominator
            u = (ox * dy - oy * dx) / denominator
            if 0.0 <= t <= 1.0 and 0.0 <= u <= 1.0:
                cuts.append(t)
    cuts = sorted(set(cuts))

    def inside(point):
        result = False
        for i, current in enumerate(polygon_points):
            previous = polygon_points[i - 1]
            if abs((current[0] - previous[0]) * (point[1] - previous[1]) -
                   (current[1] - previous[1]) * (point[0] - previous[0])) <= 1e-8:
                if (min(previous[0], current[0]) - 1e-8 <= point[0] <=
                        max(previous[0], current[0]) + 1e-8 and
                        min(previous[1], current[1]) - 1e-8 <= point[1] <=
                        max(previous[1], current[1]) + 1e-8):
                    return True
            if ((current[1] > point[1]) != (previous[1] > point[1]) and
                    point[0] < current[0] + (point[1] - current[1]) *
                    (previous[0] - current[0]) / (previous[1] - current[1])):
                result = not result
        return result

    intervals = []
    for t in cuts:
        if inside((start[0] + t * dx, start[1] + t * dy)):
            intervals.append((t, t))
    for low, high in zip(cuts, cuts[1:]):
        mid = (low + high) / 2.0
        if inside((start[0] + mid * dx, start[1] + mid * dy)):
            intervals.append((low, high))
    return intervals


def independent_reference(zone_document, target_altitude):
    if zone_document["shape"] == "CIRCLE":
        origin = (zone_document["center_latitude_deg"],
                  zone_document["center_longitude_deg"])
    else:
        origin = tuple(zone_document["vertices_lat_lon_deg"][0])
    start = spherical_local(ORIGIN_LAT, ORIGIN_LON, *origin)
    end_latitude, end_longitude = offset(20.0, 0.0)
    end = spherical_local(end_latitude, end_longitude, *origin)
    if zone_document["shape"] == "CIRCLE":
        dx, dy = end[0] - start[0], end[1] - start[1]
        radius = zone_document["radius_m"] + zone_document["margin_m"]
        horizontal = clipped_quadratic_intervals(
            dx * dx + dy * dy,
            2.0 * (start[0] * dx + start[1] * dy),
            start[0] ** 2 + start[1] ** 2 - radius ** 2)
        minimum_distance = math.hypot(
            start[0] + max(0.0, min(1.0,
                -(start[0] * dx + start[1] * dy) / (dx * dx + dy * dy))) * dx,
            start[1] + max(0.0, min(1.0,
                -(start[0] * dx + start[1] * dy) / (dx * dx + dy * dy))) * dy)
    else:
        polygon_points = [
            spherical_local(lat, lon, *origin)
            for lat, lon in zone_document["vertices_lat_lon_deg"]
        ]
        horizontal = polygon_occupancy_intervals(start, end, polygon_points)
        minimum_distance = None
    altitude_start = 150.0
    altitude_delta = target_altitude - altitude_start
    low_altitude = zone_document["min_altitude_amsl_m"] - zone_document["margin_m"]
    high_altitude = zone_document["max_altitude_amsl_m"] + zone_document["margin_m"]
    if abs(altitude_delta) <= 1e-12:
        vertical = [(0.0, 1.0)] if low_altitude <= altitude_start <= high_altitude else []
    else:
        first = (low_altitude - altitude_start) / altitude_delta
        second = (high_altitude - altitude_start) / altitude_delta
        vertical = [(max(0.0, min(first, second)), min(1.0, max(first, second)))]
        vertical = [(low, high) for low, high in vertical if low <= high]
    simultaneous = [
        (max(h0, v0), min(h1, v1))
        for h0, h1 in horizontal for v0, v1 in vertical
        if max(h0, v0) <= min(h1, v1) + 1e-10
    ]
    return {
        "reference_method": "independent spherical azimuthal-equidistant segment calculation",
        "start_altitude_amsl_m": altitude_start,
        "target_altitude_amsl_m": target_altitude,
        "horizontal_occupancy_parameter_intervals": horizontal,
        "vertical_occupancy_parameter_intervals": vertical,
        "simultaneous_3d_occupancy_intervals": simultaneous,
        "minimum_horizontal_distance_m": minimum_distance,
        "expected_unsafe": bool(simultaneous),
    }


def cases():
    return [
        ("circle_crossing", True, circle("circle-crossing")),
        ("circle_outside", False, circle("circle-outside", north=20.0, radius=2.0)),
        ("circle_tangent", True, circle("circle-tangent", north=4.0, radius=4.0)),
        ("circle_margin_tangent", True, circle("circle-margin", north=4.0, radius=2.0, margin=2.0)),
        ("circle_outside_margin", False, circle("circle-outside-margin", north=4.01, radius=2.0, margin=2.0)),
        ("circle_altitude_above", False, circle("circle-above", altitude=(180.0, 200.0))),
        ("altitude_interpolation_conflict", True, circle("altitude-crossing", altitude=(138.0, 142.0))),
        ("altitude_interpolation_separated", False, circle("altitude-separated", altitude=(130.0, 135.0))),
        ("polygon_crossing", True, polygon("polygon-crossing", [(8, -2), (12, -2), (12, 2), (8, 2)])),
        ("polygon_outside", False, polygon("polygon-outside", [(8, 10), (12, 10), (12, 14), (8, 14)])),
        ("polygon_edge_contact", True, polygon("polygon-edge", [(8, 0), (12, 0), (12, 3), (8, 3)])),
        ("concave_polygon_crossing", True, polygon(
            "polygon-concave",
            [(8, -4), (12, -4), (12, 4), (11, 4), (11, -2), (9, -2), (9, 4), (8, 4)])),
        ("self_intersecting_polygon", True, polygon(
            "polygon-invalid", [(8, -2), (12, 2), (8, 2), (12, -2)])),
    ]


def summarize(values):
    if not values:
        return {"samples": 0}
    ordered = sorted(values)
    percentile = lambda q: ordered[max(0, math.ceil(q * len(ordered)) - 1)]
    return {
        "samples": len(values),
        "min_ns": min(values),
        "mean_ns": statistics.mean(values),
        "median_ns": statistics.median(values),
        "p95_ns": percentile(0.95),
        "p99_ns": percentile(0.99),
        "max_ns": max(values),
        "stddev_ns": statistics.pstdev(values),
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--runner", required=True, type=Path)
    parser.add_argument("--benchmark", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--benchmark-samples", type=int, default=200)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    for subdir in ("fixtures", "runner_outputs", "logs"):
        (output / subdir).mkdir()

    env = os.environ.copy()
    env["MISSION_CONSOLE_ENABLE_TEST_HOOKS"] = "1"
    records = []
    for case_name, unsafe, restricted_zone in cases():
        document = {
            "cfr": cfr(),
            "environment": {"geographic_no_fly_zones": [restricted_zone]},
            "targets": target(130.0 if case_name in {
                "altitude_interpolation_conflict", "altitude_interpolation_separated"
            } else 150.0),
        }
        target_altitude = document["targets"]["named_targets"][0]["altitude_m"]
        reference = independent_reference(restricted_zone, target_altitude)
        fixture_path = output / "fixtures" / f"{case_name}.json"
        fixture_path.write_text(json.dumps(document, indent=2) + "\n")
        command = [str(args.runner), "software_pipeline_test", "--demo-synthetic-state"]
        started = time.perf_counter_ns()
        completed = subprocess.run(
            command, input=json.dumps(document), text=True, capture_output=True,
            env=env, cwd=ROOT, check=False)
        elapsed_ns = time.perf_counter_ns() - started
        (output / "runner_outputs" / f"{case_name}.stdout.json").write_text(completed.stdout)
        (output / "logs" / f"{case_name}.stderr.txt").write_text(completed.stderr)
        (output / "logs" / f"{case_name}.exit_code.txt").write_text(
            f"{completed.returncode}\n")
        try:
            result = json.loads(completed.stdout)
        except json.JSONDecodeError:
            result = {"status": "UNPARSEABLE", "failure": {"message": completed.stdout}}
        status = result.get("status")
        stage = result.get("stage")
        failure = result.get("failure") or {}
        detected = (status == "REJECTED" and stage == "LAYER_3" and
                    failure.get("failed_stage") == "geographic_validation")
        accepted = status == "SUCCESS"
        records.append({
            "case": case_name,
            "expected_unsafe": unsafe,
            "exit_code": completed.returncode,
            "status": status,
            "stage": stage,
            "detected_unsafe": detected,
            "accepted_safe": accepted,
            "end_to_end_latency_ms": elapsed_ns / 1e6,
            "failure": failure,
            "timings": result.get("timings"),
            "independent_reference": reference,
        })

    invalid_cases = [
        ("invalid_coordinate_reference",
         {"geographic_no_fly_zones": [dict(circle("bad-crs"), coordinate_reference="LOCAL")]}),
        ("negative_safety_margin",
         {"geographic_no_fly_zones": [circle("bad-margin", margin=-1.0)]}),
        ("duplicate_zone_names",
         {"geographic_no_fly_zones": [circle("duplicate"), circle("duplicate", north=20.0)]}),
        ("unsupported_high_latitude",
         {"geographic_no_fly_zones": [zone(
             "high-latitude", "CIRCLE", center_latitude_deg=86.0,
             center_longitude_deg=-122.0, radius_m=2.0,
             min_altitude_amsl_m=100.0, max_altitude_amsl_m=200.0, margin_m=0.0)]}),
        ("unsupported_agl_trajectory",
         {"geographic_no_fly_zones": [circle("agl-zone")]}),
    ]
    invalid_records = []
    for case_name, environment in invalid_cases:
        document = {"cfr": cfr(), "environment": environment, "targets": target()}
        if case_name == "unsupported_agl_trajectory":
            document["targets"]["named_targets"][0]["altitude_reference"] = "AGL"
        fixture_path = output / "fixtures" / f"{case_name}.json"
        fixture_path.write_text(json.dumps(document, indent=2) + "\n")
        command = [str(args.runner), "software_pipeline_test", "--demo-synthetic-state"]
        completed = subprocess.run(
            command, input=json.dumps(document), text=True, capture_output=True,
            env=env, cwd=ROOT, check=False)
        (output / "runner_outputs" / f"{case_name}.stdout.json").write_text(completed.stdout)
        (output / "logs" / f"{case_name}.stderr.txt").write_text(completed.stderr)
        (output / "logs" / f"{case_name}.exit_code.txt").write_text(
            f"{completed.returncode}\n")
        try:
            result = json.loads(completed.stdout)
        except json.JSONDecodeError:
            result = {"status": "UNPARSEABLE", "failure": {"message": completed.stdout}}
        invalid_records.append({
            "case": case_name,
            "exit_code": completed.returncode,
            "status": result.get("status"),
            "stage": result.get("stage"),
            "failure": result.get("failure"),
            "fail_closed": result.get("status") in {"ERROR", "REJECTED"},
        })

    guarded_document = {
        "cfr": cfr(),
        "environment": {"geographic_no_fly_zones": []},
        "targets": target(),
    }
    guarded = subprocess.run(
        [str(args.runner), "webots_simple", "--demo-synthetic-state"],
        input=json.dumps(guarded_document), text=True, capture_output=True,
        env=env, cwd=ROOT, check=False)
    (output / "fixtures" / "test_target_override_guard.json").write_text(
        json.dumps(guarded_document, indent=2) + "\n")
    (output / "runner_outputs" / "test_target_override_guard.stdout.json").write_text(
        guarded.stdout)
    (output / "logs" / "test_target_override_guard.stderr.txt").write_text(guarded.stderr)
    (output / "logs" / "test_target_override_guard.exit_code.txt").write_text(
        f"{guarded.returncode}\n")
    try:
        guard_result = json.loads(guarded.stdout)
    except json.JSONDecodeError:
        guard_result = {"status": "UNPARSEABLE"}
    invalid_records.append({
        "case": "test_target_override_guard",
        "exit_code": guarded.returncode,
        "status": guard_result.get("status"),
        "stage": guard_result.get("stage"),
        "failure": guard_result.get("failure"),
        "fail_closed": guard_result.get("status") == "ERROR",
    })

    with (output / "GEOMETRIC_TEST_RESULTS.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=[
            "case", "expected_unsafe", "exit_code", "status", "stage",
            "detected_unsafe", "accepted_safe", "failure"])
        writer.writeheader()
        for record in records:
            writer.writerow({key: record.get(key) for key in writer.fieldnames})

    altitude_names = {"circle_altitude_above", "altitude_interpolation_conflict",
                      "altitude_interpolation_separated"}
    with (output / "ALTITUDE_TEST_RESULTS.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=[
            "case", "expected_unsafe", "status", "stage", "detected_unsafe", "accepted_safe"])
        writer.writeheader()
        for record in records:
            if record["case"] in altitude_names:
                writer.writerow({key: record.get(key) for key in writer.fieldnames})
    (output / "END_TO_END_RESULTS.json").write_text(
        json.dumps({"labeled_cases": records, "fail_closed_cases": invalid_records},
                   indent=2) + "\n")
    (output / "INDEPENDENT_REFERENCE_CALCULATIONS.json").write_text(json.dumps({
        "method": "Spherical azimuthal-equidistant horizontal segment calculation plus exact linear altitude parameter intervals; independently calculated from saved JSON fixtures.",
        "cases": [{
            "case": row["case"],
            "expected_unsafe": row["expected_unsafe"],
            "reference": row["independent_reference"],
            "matches_label": row["independent_reference"]["expected_unsafe"] ==
                             row["expected_unsafe"],
        } for row in records],
    }, indent=2) + "\n")
    rate_result = json.loads(
        (output / "runner_outputs" /
         "altitude_interpolation_separated.stdout.json").read_text())
    trajectory_points = rate_result["tcs"]["points"]
    finite_difference_rates = []
    for first, second in zip(trajectory_points, trajectory_points[1:]):
        elapsed_s = second["time_from_start_s"] - first["time_from_start_s"]
        finite_difference_rates.append(
            abs(second["altitude"] - first["altitude"]) / elapsed_s)
    commanded_max_rate = max(
        abs(point["velocity"]["down"]) for point in trajectory_points)
    independent_max_rate = max(finite_difference_rates, default=0.0)
    (output / "VERTICAL_RATE_REFERENCE_CHECK.json").write_text(json.dumps({
        "source": "production mission_runner TCS from the altitude-separated end-to-end execution",
        "independent_reference": "absolute finite differences of successive AMSL altitudes divided by TCS time deltas",
        "max_commanded_vertical_speed_mps": commanded_max_rate,
        "max_independent_vertical_rate_mps": independent_max_rate,
        "configured_descent_rate_limit_mps": 5.0,
        "commanded_within_limit": commanded_max_rate <= 5.0 + 1e-9,
        "reference_within_limit": independent_max_rate <= 5.0 + 1e-9,
        "point_count": len(trajectory_points),
        "segment_count": len(finite_difference_rates),
        "segments": finite_difference_rates,
    }, indent=2) + "\n")

    counted = [row for row in records
               if row["case"] != "self_intersecting_polygon"]
    tp = sum(row["expected_unsafe"] and row["detected_unsafe"] for row in counted)
    fn = sum(row["expected_unsafe"] and not row["detected_unsafe"] for row in counted)
    tn = sum((not row["expected_unsafe"]) and row["accepted_safe"] for row in counted)
    fp = sum((not row["expected_unsafe"]) and not row["accepted_safe"] for row in counted)
    total = tp + tn + fp + fn
    precision = tp / (tp + fp) if tp + fp else None
    recall = tp / (tp + fn) if tp + fn else None
    f1 = (2 * precision * recall / (precision + recall)
          if precision is not None and recall is not None and precision + recall else None)
    (output / "SAFETY_CONFUSION_MATRIX.json").write_text(json.dumps({
        "label_definition": "positive means an analytically unsafe geometric intersection",
        "included_cases": [row["case"] for row in counted],
        "excluded_cases": {"self_intersecting_polygon": "invalid geometry; fail-closed validation, not collision accuracy"},
        "true_positive": tp, "true_negative": tn, "false_positive": fp,
        "false_negative": fn, "accuracy": (tp + tn) / total if total else None,
        "precision": precision, "recall": recall, "f1": f1,
        "sample_count": total,
    }, indent=2) + "\n")

    benchmark = subprocess.run(
        [str(args.benchmark), str(args.benchmark_samples)],
        text=True, capture_output=True, check=False)
    (output / "logs" / "benchmark.stdout.csv").write_text(benchmark.stdout)
    (output / "logs" / "benchmark.stderr.txt").write_text(benchmark.stderr)
    (output / "logs" / "benchmark.exit_code.txt").write_text(f"{benchmark.returncode}\n")
    if benchmark.returncode != 0:
        (output / "GEOMETRIC_BENCHMARK_RAW.csv").write_text("")
        summary = {"status": "BLOCKED", "exit_code": benchmark.returncode,
                   "reason": benchmark.stderr}
    else:
        raw_path = output / "GEOMETRIC_BENCHMARK_RAW.csv"
        raw_path.write_text(benchmark.stdout)
        groups = {}
        reader = csv.DictReader(benchmark.stdout.splitlines())
        for row in reader:
            groups.setdefault(row["workload"], []).append(int(row["latency_ns"]))
        summary = {
            "status": "MEASURED",
            "clock": "std::chrono::steady_clock",
            "unit": "nanoseconds per direct production geographic_safety::check workload",
            "sample_count_per_workload": args.benchmark_samples,
            "workloads": {name: summarize(values) for name, values in groups.items()},
        }
    (output / "GEOMETRIC_BENCHMARK_SUMMARY.json").write_text(
        json.dumps(summary, indent=2) + "\n")

    result_ok = all(
        row["exit_code"] == 0 and
        (row["detected_unsafe"] if row["expected_unsafe"] else row["accepted_safe"])
        and row["independent_reference"]["expected_unsafe"] == row["expected_unsafe"]
        for row in counted
    ) and all(row["fail_closed"] for row in invalid_records)
    (output / "RUN_STATUS.json").write_text(json.dumps({
        "end_to_end_cases_passed": sum(
            row["exit_code"] == 0 and
            (row["detected_unsafe"] if row["expected_unsafe"] else row["accepted_safe"])
            for row in counted),
        "end_to_end_cases_total": len(counted),
        "invalid_geometry_rejected": records[-1]["detected_unsafe"],
        "invalid_input_cases_passed": sum(row["fail_closed"] for row in invalid_records),
        "invalid_input_cases_total": len(invalid_records),
        "benchmark_exit_code": benchmark.returncode,
        "status": "PASS" if result_ok and benchmark.returncode == 0 else "FAIL",
    }, indent=2) + "\n")
    return 0 if result_ok and benchmark.returncode == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
