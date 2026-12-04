#!/usr/bin/env bash
# Build the real C++ in-memory ArduPilotAdapter -> canonical -> L5 harness.
# This is NOT the archived mock demo, and never substitutes another binary.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/CFR-Validator-main"
BUILD_DIR="${FYP_OFFLINE_HARNESS_BUILD_DIR:-$SRC/build/harness_offline}"
INCLUDE_ROOT="${FYP_NLOHMANN_JSON_INCLUDE_DIR:-}"
if [[ -z "$INCLUDE_ROOT" ]]; then
  for d in \
    "${VIRTUAL_ENV:-/nonexistent}/lib/python3.11/site-packages/nlohmann_json/include" \
    "${VIRTUAL_ENV:-/nonexistent}/lib/python3.13/site-packages/nlohmann_json/include" \
    "$ROOT/.venv/lib/python3.11/site-packages/nlohmann_json/include" \
    "$ROOT/.venv/lib/python3.13/site-packages/nlohmann_json/include" \
    /usr/include /usr/local/include; do
    if [[ -s "$d/nlohmann/json.hpp" ]]; then INCLUDE_ROOT="$d"; break; fi
  done
fi
if [[ ! -s "${INCLUDE_ROOT:-/nonexistent}/nlohmann/json.hpp" ]]; then
  cat >&2 <<'EOS'
BUILD BLOCKED: missing required nlohmann/json.hpp (not a source-code failure).
Use one of these on your Linux development environment:
  sudo apt-get install nlohmann-json3-dev
  # OR install the project's Python nlohmann_json dependency in its venv
Then rerun ./demo/build_offline_harness.sh.
For a custom header bundle set FYP_NLOHMANN_JSON_INCLUDE_DIR to
its parent include directory (the directory containing nlohmann/json.hpp).
The already-built component acceptance runner is:
  ./demo/verify_archived_components.py
No mock fallback will be labelled as the production-component harness.
EOS
  exit 2
fi
if [[ ! -f "$SRC/build/src/generated/mavlink/ardupilotmega/mavlink.h" ]]; then
  echo 'ERROR: archived MAVLink headers missing; cannot build offline.' >&2; exit 2
fi
cmake -S "$SRC" -B "$BUILD_DIR" \
  -DBUILD_TESTS=OFF \
  -DBUILD_OFFLINE_HARNESS=ON \
  -DUSE_ARCHIVED_MAVLINK_HEADERS=ON \
  -Dnlohmann_json_INCLUDE_DIR="$INCLUDE_ROOT" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --target five_layer_functional_harness --parallel "${FYP_BUILD_JOBS:-2}"
BIN="$BUILD_DIR/tests/unit/five_layer_functional_harness"
[[ -x "$BIN" ]] || { echo "ERROR: harness binary absent after build: $BIN" >&2; exit 3; }
echo "Built real in-memory Layer 4→5 harness: $BIN"
echo 'Run: ./demo/run_offline_demo.sh'
