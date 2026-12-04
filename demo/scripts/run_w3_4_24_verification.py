#!/usr/bin/env python3
"""Run safe demo checks and preserve source-identified verification evidence."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import uuid
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RESULTS = ROOT / "demo" / "results"
PIPELINE_EXCLUSION = "test_run_cfr_rebuilds_stale_runner_before_lifecycle_probe"
SOURCE_PATHS = (
    "demo/backend/server.py",
    "demo/backend/planning_state.py",
    "demo/backend/mission_runner.cpp",
    "demo/frontend/app.js",
    "demo/frontend/index.html",
    "demo/tests/test_pipeline.py",
    "demo/tests/frontend_startup.test.js",
    "demo/tests/test_frontend.js",
    "demo/scripts/run_w3_4_24_verification.py",
    "demo/tests/test_verification_evidence.py",
    "CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp",
    "CFR-Validator-main/src/trajectory_generator.cpp",
    "CFR-Validator-main/tests/unit/test_layer3_acceptance.cpp",
    "CFR-Validator-main/src/validator.cpp",
    "CFR-Validator-main/tests/unit/test_layer2_acceptance.cpp",
    "CFR-Validator-main/schemas/tcs.schema.json",
)


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="microseconds")


def git_value(*args: str) -> str:
    completed = subprocess.run(
        ["git", *args], cwd=ROOT, text=True, capture_output=True, check=False
    )
    return completed.stdout.strip() if completed.returncode == 0 else "NO_VALID_REVISION"


def source_manifest() -> dict[str, dict[str, int | str]]:
    manifest = {}
    for relative_path in SOURCE_PATHS:
        path = ROOT / relative_path
        content = path.read_bytes()
        manifest[relative_path] = {
            "size_bytes": len(content),
            "sha256": hashlib.sha256(content).hexdigest(),
        }
    return manifest


def _text_output(value: str | bytes | None) -> str:
    if value is None:
        return ""
    return value.decode("utf-8", errors="replace") if isinstance(value, bytes) else value


def command_result(command: list[str], timeout: int = 180, cwd: Path = ROOT) -> dict:
    started = utc_now()
    try:
        completed = subprocess.run(
            command, cwd=cwd, text=True, capture_output=True, timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired as error:
        stdout = _text_output(error.stdout)
        stderr = _text_output(error.stderr)
        result = {
            "command": command,
            "started_utc": started,
            "completed_utc": utc_now(),
            "exit_code": 124,
            "stdout": stdout,
            "stderr": stderr,
            "timed_out": True,
            "timeout_seconds": timeout,
            "failure_detail": f"Command exceeded its {timeout}s timeout",
        }
    except OSError as error:
        result = {
            "command": command,
            "started_utc": started,
            "completed_utc": utc_now(),
            "exit_code": 127,
            "stdout": "",
            "stderr": str(error),
            "failure_detail": f"Could not start command: {error}",
        }
    else:
        result = {
            "command": command,
            "started_utc": started,
            "completed_utc": utc_now(),
            "exit_code": completed.returncode,
            "stdout": completed.stdout,
            "stderr": completed.stderr,
        }
        if completed.returncode != 0:
            result["failure_detail"] = "Command exited with a non-zero status"
    result.update(test_summary(command, result["stdout"], result["stderr"]))
    return result


def test_summary(command: list[str], stdout: str, stderr: str) -> dict:
    output = f"{stdout}\n{stderr}"
    summary = {
        "tests_discovered": None,
        "passed": None,
        "failures": None,
        "errors": None,
        "skipped": None,
    }

    tap = re.search(r"^# tests (\d+)$", output, re.MULTILINE)
    if tap:
        tests = int(tap.group(1))
        values = {
            name: re.search(rf"^# {label} (\d+)$", output, re.MULTILINE)
            for name, label in (
                ("passed", "pass"),
                ("failures", "fail"),
                ("skipped", "skipped"),
            )
        }
        if all(values.values()):
            summary.update({
                "tests_discovered": tests,
                "passed": int(values["passed"].group(1)),
                "failures": int(values["failures"].group(1)),
                "errors": 0,
                "skipped": int(values["skipped"].group(1)),
            })
        return summary

    unit = re.search(r"^Ran (\d+) tests? in ", output, re.MULTILINE)
    if unit:
        summary["tests_discovered"] = int(unit.group(1))
        outcome = re.search(r"^(FAILED|OK)(?: \(([^)]*)\))?$", output, re.MULTILINE)
        if not outcome:
            return summary
        counts = {
            name: int(value)
            for name, value in re.findall(
                r"\b(failures|errors|skipped)=(\d+)", outcome.group(2) or ""
            )
        }
        failures = counts.get("failures", 0)
        errors = counts.get("errors", 0)
        skipped = counts.get("skipped", 0)
        summary.update({
            "passed": max(0, summary["tests_discovered"] - failures - errors - skipped),
            "failures": failures,
            "errors": errors,
            "skipped": skipped,
        })
        return summary

    ctest = re.search(r"(\d+)% tests passed, (\d+) tests failed out of (\d+)", output)
    if ctest:
        failed, total = int(ctest.group(2)), int(ctest.group(3))
        summary.update({
            "tests_discovered": total,
            "passed": total - failed,
            "failures": failed,
            "errors": 0,
            "skipped": None,
        })
        return summary

    gtest_run = re.search(r"\[\s*==========\]\s+(\d+) tests? from .* ran\.", output)
    if gtest_run:
        total = int(gtest_run.group(1))
        passed_match = re.search(r"\[\s*PASSED\s+\]\s+(\d+) tests?\.", output)
        failed_match = re.search(r"\[\s*FAILED\s+\]\s+(\d+) tests?", output)
        if passed_match or failed_match:
            failures = int(failed_match.group(1)) if failed_match else 0
            summary.update({
                "tests_discovered": total,
                "passed": int(passed_match.group(1)) if passed_match else 0,
                "failures": failures,
                "errors": 0,
                "skipped": 0,
            })
    return summary


def selected_python() -> str:
    candidates = [
        str(Path("/home/shreevidya-n/venv-ardupilot/bin/python3")),
        sys.executable,
        "python3",
    ]
    seen = set()
    for candidate in candidates:
        if candidate in seen:
            continue
        seen.add(candidate)
        if not Path(candidate).exists() and candidate != "python3":
            continue
        try:
            probe = subprocess.run(
                [candidate, "-c", "import jsonschema"], cwd=ROOT,
                capture_output=True, check=False,
            )
        except OSError:
            continue
        if probe.returncode == 0:
            return candidate
    raise RuntimeError("No Python interpreter with jsonschema is available")


def reserve_evidence_path(requested: str | None = None, results: Path = RESULTS) -> Path:
    if requested:
        output = Path(requested)
        if not output.is_absolute():
            output = ROOT / output
        candidates = [output]
    else:
        candidates = []
        for _ in range(10):
            stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
            candidates.append(results / f"W3.4.28_verification_evidence_{stamp}_{uuid.uuid4().hex}.json")

    for output in candidates:
        try:
            descriptor = os.open(output, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        except FileExistsError:
            continue
        os.close(descriptor)
        return output
    raise FileExistsError("Could not reserve a unique verification evidence path")


def persist_evidence(output: Path, evidence: dict) -> None:
    with output.open("w", encoding="utf-8") as stream:
        json.dump(evidence, stream, indent=2)
        stream.write("\n")
        stream.flush()
        os.fsync(stream.fileno())


def not_run_record(check: str, reason: str, tests: list[dict] | None = None) -> dict:
    record = {"check": check, "reason": reason}
    if tests:
        record["tests"] = tests
    return record


def add_check(evidence: dict, output: Path, command: list[str], timeout: int = 180,
              cwd: Path = ROOT) -> dict:
    check = command_result(command, timeout=timeout, cwd=cwd)
    evidence["checks"].append(check)
    persist_evidence(output, evidence)
    return check


def run_layer3_isolated(evidence: dict, output: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="w3-4-28-layer3-") as build_dir:
        build_path = Path(build_dir)
        commands = (
            (["cmake", "-S", str(ROOT / "CFR-Validator-main"), "-B", str(build_path),
              "-DBUILD_TESTS=ON", "-DBUILD_INTEGRATION_TESTS=OFF"], 180),
            (["cmake", "--build", str(build_path), "--target",
              "layer3_acceptance_tests", "mission_runner", "-j2"], 300),
            ([str(build_path / "tests" / "unit" / "layer3_acceptance_tests"),
              "--gtest_filter=Layer3Acceptance.HoldDurationIsRequiredPositiveAndBoundedByConfiguredHorizon:"
              "Layer3Acceptance.ConfiguredAndGeneratedHorizonsNeverExceedThreeHundredSeconds:"
              "Layer3Acceptance.EquivalentSupportedDurationUnitsProduceEquivalentSeconds:"
              "Layer3Acceptance.NonRepresentableDurationsAreRejectedWithoutRounding"], 60),
        )
        for command, timeout in commands:
            check = add_check(evidence, output, command, timeout=timeout)
            if check["exit_code"] != 0:
                break


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", help="Reserve this new evidence path; existing files are never overwritten.")
    parser.add_argument("--include-ctest", action="store_true",
                        help="Run CTest explicitly; this updates its build-directory test log.")
    parser.add_argument("--skip-ctest", action="store_true",
                        help="Compatibility option; CTest is skipped unless --include-ctest is set.")
    parser.add_argument("--skip-pipeline", action="store_true",
                        help="Compatibility option; the pipeline suite is always skipped by this driver.")
    parser.add_argument("--include-layer3", action="store_true",
                        help="Build and run focused Layer 3 tests in a unique temporary build directory.")
    args = parser.parse_args()

    RESULTS.mkdir(parents=True, exist_ok=True)
    output = reserve_evidence_path(args.output)
    evidence = {
        "milestone": "W3.4.28",
        "repository": str(ROOT),
        "revision": git_value("rev-parse", "--verify", "HEAD"),
        "git_status_porcelain": git_value("status", "--porcelain=v1"),
        "started_utc": utc_now(),
        "source_hashes_before": source_manifest(),
        "checks": [],
        "not_run": [],
        "evidence_semantics": (
            "This run identifies current source bytes by SHA-256. It does not establish "
            "historical authorship, staging, or a valid Git revision."
        ),
    }
    persist_evidence(output, evidence)
    try:
        python = selected_python()
        commands = [
            ["node", "--test", "demo/tests/frontend_startup.test.js"],
            ["node", "--test", "demo/tests/test_frontend.js"],
            [python, "-m", "unittest", "demo.tests.test_planning_state",
             "demo.tests.test_webots_diagnostic", "-v"],
            [python, "-m", "unittest", "demo.tests.test_verification_evidence", "-v"],
            [python, "-m", "unittest",
             "demo.tests.test_pipeline.DemoPipelineTests.test_available_telemetry_without_planning_config_rejects_before_runner",
             "demo.tests.test_pipeline.DemoPipelineTests.test_available_telemetry_with_invalid_canonical_metadata_rejects_before_runner",
             "demo.tests.test_pipeline.DemoPipelineTests.test_valid_live_snapshot_is_converted_once_before_runner", "-v"],
        ]
        for command in commands:
            add_check(evidence, output, command)

        if args.include_layer3:
            run_layer3_isolated(evidence, output)
        else:
            evidence["not_run"].append(not_run_record(
                "Layer 3 focused C++ tests",
                "Not requested; use --include-layer3 to build the focused target in a temporary directory.",
            ))
            persist_evidence(output, evidence)

        if args.include_ctest:
            add_check(evidence, output, [
                "ctest", "--test-dir", "CFR-Validator-main/build", "--output-on-failure",
            ])
        else:
            evidence["not_run"].append(not_run_record(
                "CTest",
                "Skipped by default to preserve CFR-Validator-main/build/Testing/Temporary/LastTest.log. Use --include-ctest only after reviewing that side effect.",
            ))
            persist_evidence(output, evidence)

        evidence["not_run"].append(not_run_record(
            "Full pipeline suite",
            "Not run by this driver: tests can invoke ensure_runner, and the stale-runner regression explicitly rebuilds the existing mission_runner binary.",
            [{"name": PIPELINE_EXCLUSION,
              "reason": "The test intentionally rebuilds/overwrites the existing mission_runner binary."}],
        ))
        persist_evidence(output, evidence)
        evidence["source_hashes_after"] = source_manifest()
        evidence["source_state_unchanged"] = (
            evidence["source_hashes_before"] == evidence["source_hashes_after"]
        )
        evidence["completed_utc"] = utc_now()
        persist_evidence(output, evidence)
    except (RuntimeError, OSError, ValueError) as error:
        evidence["run_failure"] = {
            "time_utc": utc_now(),
            "detail": str(error),
        }
        evidence["source_hashes_after"] = source_manifest()
        evidence["source_state_unchanged"] = (
            evidence["source_hashes_before"] == evidence["source_hashes_after"]
        )
        evidence["completed_utc"] = utc_now()
        persist_evidence(output, evidence)
        print(output)
        return 1

    print(output)
    return 1 if any(check["exit_code"] != 0 for check in evidence["checks"]) else 0


if __name__ == "__main__":
    raise SystemExit(main())
