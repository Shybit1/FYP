#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CORE="$ROOT/CFR-Validator-main"
OUT="$ROOT/demo/backend/mission_runner"
CMAKE="$ROOT/.venv/bin/cmake"
BUILD_DIR="${CFR_BUILD_DIR:-${TMPDIR:-/tmp}/fyp-mission-console-build}"

if [[ ! -x "$CMAKE" ]]; then
  echo "CMake executable not found at $CMAKE" >&2
  exit 1
fi

"$CMAKE" -S "$CORE" -B "$BUILD_DIR" -DBUILD_TESTS=ON
"$CMAKE" --build "$BUILD_DIR" --target mission_runner --parallel 1
cp "$BUILD_DIR/mission_runner" "$OUT"

echo "Built $OUT"
