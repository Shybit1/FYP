#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${FYP_OFFLINE_HARNESS_BUILD_DIR:-$ROOT/CFR-Validator-main/build/harness_offline}"
HARNESS="${FIVE_LAYER_HARNESS:-$BUILD_DIR/tests/unit/five_layer_functional_harness}"
HARNESS_DRIVER="$ROOT/demo/scripts/offline_five_layer_demo.py"

if [[ -z "${FIVE_LAYER_HARNESS:-}" && ! -x "$HARNESS" ]]; then
  if ! "$ROOT/demo/build_offline_harness.sh"; then
    echo 'The real in-memory Layer 4→5 harness was not built.' >&2
    echo 'For explicitly labelled component evidence: ./demo/verify_archived_components.py' >&2
    exit 2
  fi
fi
if [[ ! -x "$HARNESS" ]]; then
  echo "In-memory production-component harness unavailable: $HARNESS" >&2
  echo 'No mock has been silently substituted.' >&2
  exit 2
fi

PYTHON="${FYP_DEMO_PYTHON:-python3}"
if [[ -x "$ROOT/.venv/bin/python" ]]; then PYTHON="$ROOT/.venv/bin/python"; fi
exec "$PYTHON" "$HARNESS_DRIVER" \
  --harness "$HARNESS" \
  "$@"
