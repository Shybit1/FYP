#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CORE="$ROOT/CFR-Validator-main"
OUT="$ROOT/demo/backend/mission_runner"
if [[ -n "${CMAKE_EXECUTABLE:-}" ]]; then
  CMAKE="$CMAKE_EXECUTABLE"
elif [[ -x "$ROOT/.venv/bin/cmake" ]]; then
  CMAKE="$ROOT/.venv/bin/cmake"
else
  CMAKE="$(command -v cmake || true)"
fi
BUILD_DIR="${CFR_BUILD_DIR:-${TMPDIR:-/tmp}/fyp-mission-console-build}"
BUILD_TESTS="${CFR_BUILD_TESTS:-OFF}"

if [[ -z "$CMAKE" || ! -x "$CMAKE" ]]; then
  echo "CMake executable not found; set CMAKE_EXECUTABLE or add cmake to PATH" >&2
  exit 1
fi
if ! "$CMAKE" --version >/dev/null 2>&1; then
  echo "Selected CMake executable is not runnable: $CMAKE" >&2
  exit 1
fi

"$CMAKE" -S "$CORE" -B "$BUILD_DIR" -DBUILD_TESTS="$BUILD_TESTS"
"$CMAKE" --build "$BUILD_DIR" --target mission_runner --parallel 1
cp "$BUILD_DIR/mission_runner" "$OUT"

echo "Built $OUT"
