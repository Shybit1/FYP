#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../.." && pwd)"
cd "$ROOT"

PINNED_BUILD="/tmp/fyp-level3-packageC-pinned-validation"
OFFLINE_BUILD="/tmp/fyp-level3-packageC-offline-validation"

cmake -S CFR-Validator-main -B "$PINNED_BUILD" \
  -DBUILD_TESTS=ON -DBUILD_OFFLINE_HARNESS=ON -DBUILD_INTEGRATION_TESTS=OFF
cmake --build "$PINNED_BUILD" --target ardupilot_adapter_tests -j2
ctest --test-dir "$PINNED_BUILD" --output-on-failure -R '^ArduPilotAdapterTests$'

cmake -S CFR-Validator-main -B "$OFFLINE_BUILD" \
  -DBUILD_TESTS=ON -DBUILD_OFFLINE_HARNESS=ON -DBUILD_INTEGRATION_TESTS=ON \
  -DUSE_ARCHIVED_MAVLINK_HEADERS=ON
cmake --build "$OFFLINE_BUILD" -j2
ctest --test-dir "$OFFLINE_BUILD" --output-on-failure

PYTHONPATH=/tmp/fyp-level3-packageC-pymavlink \
  unshare --net --map-root-user python3 \
  research/evidence/level3_packageC/run_isolated_runtime_benchmark.py \
  --duration-seconds 15
