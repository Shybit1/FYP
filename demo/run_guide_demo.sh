#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# This archived, offline mock demo never starts the autopilot, simulator or a socket client.
exec python3 -m demo.guide_demo "$@"
