#!/usr/bin/env bash
# Offline verification only. No simulator deployment or aircraft connection.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
ROOT="$PWD"
OUT="$(mktemp -d "$ROOT/research/evidence/level1-closure-$(date -u +%Y%m%dT%H%M%SZ)-XXXXXX")"
export USE_ARCHIVED_MAVLINK_HEADERS=ON
export PYTHONDONTWRITEBYTECODE=1
export FYP_DEMO_PYTHON="${FYP_DEMO_PYTHON:-$(command -v python3)}"
export FYP_OFFLINE_HARNESS_BUILD_DIR="$ROOT/CFR-Validator-main/build/harness_offline"
export FIVE_LAYER_HARNESS="$FYP_OFFLINE_HARNESS_BUILD_DIR/tests/unit/five_layer_functional_harness"
export MISSION_CONSOLE_FIVE_LAYER_HARNESS="$FIVE_LAYER_HARNESS"
JOBS="${FYP_BUILD_JOBS:-2}"
FAIL=0
printf 'stage\texit_code\n' > "$OUT/status.tsv"
run() {
  local name="$1"; shift
  local rc=0
  printf '\n=== %s ===\n' "$name"
  "$@" > "$OUT/$name.log" 2>&1 || rc=$?
  printf '%s\t%s\n' "$name" "$rc" >> "$OUT/status.tsv"
  tail -n 8 "$OUT/$name.log"
  if (( rc != 0 )); then FAIL=1; fi
  return "$rc"
}
git rev-parse HEAD > "$OUT/commit.txt"
git diff > "$OUT/working_tree.patch"
# Build failures prevent dependent tests from being mistaken for successful tests.
if run harness_build bash demo/build_offline_harness.sh; then
  if run harness_execution bash demo/run_offline_demo.sh --summary; then
    RUN_DIR="$(sed -n 's/^Evidence: //p' "$OUT/harness_execution.log" | tail -n1)"
    if [[ "$RUN_DIR" == "$ROOT/demo/results/offline_demo_runs/"* && -f "$RUN_DIR/scenario_outputs.json" ]]; then
      cp "$RUN_DIR"/*.json "$OUT/"
      run trajectory "$FYP_DEMO_PYTHON" demo/scripts/audit_offline_trajectory.py "$OUT/scenario_outputs.json" --descent-limit 5 || true
    else
      run trajectory false || true
    fi
  fi
  if run runner_build bash demo/backend/build_runner.sh; then
    run python_regression "$FYP_DEMO_PYTHON" -m pytest demo/tests/ -q --tb=short || true
  fi
  run frontend node --test demo/tests/frontend_startup.test.js demo/tests/test_frontend.js || true
fi
NATIVE="$ROOT/CFR-Validator-main/build/level1_native"
if run native_config cmake -S CFR-Validator-main -B "$NATIVE" -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=OFF -DBUILD_OFFLINE_HARNESS=ON -DUSE_ARCHIVED_MAVLINK_HEADERS=ON -DCMAKE_BUILD_TYPE=Release; then
  if run native_build cmake --build "$NATIVE" --parallel "$JOBS"; then
    run native_tests ctest --test-dir "$NATIVE" --output-on-failure --no-tests=error || true
  fi
fi
# Preserve the full evidence even when a stage fails.
tar -czf "$OUT.tar.gz" -C "$(dirname "$OUT")" "$(basename "$OUT")"
cat "$OUT/status.tsv"
printf '\nEvidence archive: %s.tar.gz\n' "$OUT"
exit "$FAIL"
