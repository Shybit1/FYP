#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

if [[ "${1:-}" == "--offline-guide" ]]; then
  shift
  exec bash demo/run_guide_demo.sh "$@"
fi

# Default command-console mode still requires the full C++ development toolchain;
# use --offline-guide for the clearly labelled archived/mock demo.
bash demo/backend/build_runner.sh
export PYTHONPATH="$ROOT/CNL-Normalizer-main${PYTHONPATH:+:$PYTHONPATH}"
exec python3 demo/backend/server.py
