#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
python3 -m unittest demo.tests.test_guide_demo
MISSION_RUNNER_BINARY="$ROOT/demo/backend/mission_runner" python3 -m pytest -q demo/tests/test_layer1_to_layer4.py demo/tests/test_dashboard_observability.py demo/tests/test_interactive_console_observability.py demo/tests/test_verification_evidence.py
node --check demo/frontend/guide.js
node --check demo/frontend/app.js
python3 -m demo.scripts.guide_acceptance
