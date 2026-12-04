#!/usr/bin/env python3
"""Offline, executable COMPONENT assurance while real harness must be built separately.

Uses actual archived C++ component/unit binaries, including loopback fake-peer tests,
plus archived Layers 1-5 mock runner. It does NOT run or impersonate the new
five_layer_functional_harness; do not count as full end-to-end acceptance.
"""
from __future__ import annotations
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
TEST_DIR = ROOT / "CFR-Validator-main/build/tests/unit"
ARTIFACT = ROOT / "demo/results/component_harness_acceptance.json"
FILTER = ":".join("ArduPilotAdapterTests." + name for name in (
    "ConnectAndDisconnectCycle",
    "PrepareAndExecuteFlowCreatesExecutionRecord",
    "CompletionAndCancellationFollowTheControllerContract",
    "ValidPositionAndAltitudeDecodeWithIndependentReceiptTimes",
    "EarthReferencedGpsYawIsSeparateFromCompassHeading",
    "LoopbackMissionUploadRequiresAckAndMatchingReadback",
    "ArduPilotEkfStatusPassesHealthGateAndIntervalAckIsVerified",
    "MissingPositionOrAltitudeFailsReadinessClosed",
    "UnhealthyEkfFlagsAndEstimatorFaultResetReadiness",
    "StaleEkfStatusFailsWhileOtherTelemetryRemainsFresh",
    "MissionUploadRemainsUnknownWhenReadbackTimesOutAfterAck",
    "MissionUploadRejectsArmedVehicleBeforeSending",
))
# Source-build fixture path baked into original cfr_integration_tests. Change only a
# byte string in a temporary COPY of its archived executable. No global symlinks,
# no original-code change, no external controller endpoints.
COMPILED_FIXTURE_PATH = (
    b"/home/shreevidya-n/fyp/CFR-Validator-main/tests/unit/../../../"
    b"CNL-Normalizer-main/integration/fixtures/cfr"
)


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def command(args: list[str], *, timeout=45, cwd=ROOT) -> dict:
    started = time.perf_counter()
    try:
        p = subprocess.run(args, capture_output=True, text=True, timeout=timeout, cwd=cwd, check=False)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return {"status": "FAIL", "error": str(exc), "duration_s": round(time.perf_counter()-started, 3)}
    return {"status": "PASS" if p.returncode == 0 else "FAIL", "exit_code": p.returncode,
            "duration_s": round(time.perf_counter()-started, 3),
            "stdout_tail": p.stdout[-2800:], "stderr_tail": p.stderr[-1000:]}


def main():
    adapter = TEST_DIR / "ardupilot_adapter_tests"
    cfr = TEST_DIR / "cfr_integration_tests"
    l5 = TEST_DIR / "layer5_aircraft_state_integration_tests"
    inputs = [adapter, cfr, l5, ROOT / "demo/backend/mission_runner"]
    if not all(path.is_file() for path in inputs):
        print("Missing archived executables; this suite cannot certify archived components", file=sys.stderr)
        return 2
    results = {"schema": "fyp.archived_component_acceptance.v1", "scope": "ARCHIVED_SEPARATE_COMPONENT_TESTS_PLUS_MOCK_GUIDE",
               "not_real_five_layer_functional_harness": True, "sitl": False, "flight_authorization": False,
               "binaries_sha256": {str(p.relative_to(ROOT)): digest(p) for p in inputs}}
    results["ardupilot"] = command([str(adapter), "--gtest_color=no", "--gtest_filter=" + FILTER])
    results["layer5"] = command([str(l5), "--gtest_color=no"])
    with tempfile.TemporaryDirectory(prefix="fyp-cfr-integration-") as tmp:
        d = Path(tmp)
        fixture = d / "fixtures"
        fixture.symlink_to(ROOT / "CNL-Normalizer-main/integration/fixtures/cfr", target_is_directory=True)
        original = cfr.read_bytes()
        replacement = str(fixture).encode()
        if original.count(COMPILED_FIXTURE_PATH) != 1 or len(replacement) >= len(COMPILED_FIXTURE_PATH):
            results["canonical"] = {"status": "FAIL", "error": "Archived fixture path not safely patchable"}
        else:
            portable = d / "cfr_integration_tests"
            portable.write_bytes(original.replace(
                COMPILED_FIXTURE_PATH,
                replacement + b"\x00" * (len(COMPILED_FIXTURE_PATH) - len(replacement))))
            portable.chmod(0o700)
            results["canonical"] = command([str(portable), "--gtest_color=no"])
            results["canonical"]["fixture_relocation"] = "temporary copy, string-only relocation, archived source unchanged"
    results["guide_mock"] = command([sys.executable, "-m", "demo.guide_demo", "--check"], timeout=30)
    categories = ["ardupilot", "layer5", "canonical", "guide_mock"]
    results["status"] = "PASS_COMPONENTS_ONLY" if all(results[k]["status"] == "PASS" for k in categories) else "FAIL"
    ARTIFACT.parent.mkdir(parents=True, exist_ok=True)
    ARTIFACT.write_text(json.dumps(results, indent=2, sort_keys=True) + "\n")
    for name in categories:
        r = results[name]
        print(f"{name:>15}: {r['status']} ({r.get('duration_s', 'n/a')} s)")
        if r["status"] != "PASS":
            print(r.get("error", r.get("stderr_tail", "")), file=sys.stderr)
    print(f"overall: {results['status']}")
    print(f"evidence: {ARTIFACT}")
    print("NOTE: archived separate components and mock path; not the rebuilt production-component harness.")
    return 0 if results["status"] == "PASS_COMPONENTS_ONLY" else 1


if __name__ == "__main__":
    sys.exit(main())
