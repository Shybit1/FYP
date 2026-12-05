#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
PYTHON="${PYTHON:-python3}"
OUTPUT="research/evidence/final_release_$(date -u +%Y%m%dT%H%M%SZ)_$$"
"$PYTHON" research/level2/test_final_release.py
"$PYTHON" research/level2/final_release.py --verify-functional --output-dir "$OUTPUT"
printf '\nFinal offline release checks completed. Output directory: %s\n' "$OUTPUT"
