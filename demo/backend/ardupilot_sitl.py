"""Read-only process boundary for the isolated loopback SITL telemetry probe."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path
from typing import Any

if __package__:
    from .planning_state import PlanningStateRejected
else:
    from planning_state import PlanningStateRejected


def read_sitl_telemetry_snapshot() -> dict[str, Any]:
    executable_value = os.environ.get("MISSION_CONSOLE_SITL_TELEMETRY_PROBE")
    if not executable_value:
        raise PlanningStateRejected(
            "MISSION_CONSOLE_SITL_TELEMETRY_PROBE is not configured",
            reason_code="SITL_PROVIDER_UNAVAILABLE",
        )
    executable = Path(executable_value)
    if not executable.is_absolute() or not executable.is_file() or not os.access(executable, os.X_OK):
        raise PlanningStateRejected(
            "Configured SITL telemetry probe must be an absolute executable path",
            reason_code="SITL_PROVIDER_UNAVAILABLE",
        )

    try:
        result = subprocess.run(
            [str(executable)],
            capture_output=True,
            check=False,
            text=True,
            timeout=18,
        )
    except subprocess.TimeoutExpired as error:
        raise PlanningStateRejected(
            "SITL telemetry probe timed out before producing a consistent snapshot",
            reason_code="SITL_TELEMETRY_TIMEOUT",
        ) from error
    except OSError as error:
        raise PlanningStateRejected(
            f"Could not start SITL telemetry probe: {error}",
            reason_code="SITL_PROVIDER_UNAVAILABLE",
        ) from error

    if result.returncode != 0:
        detail = result.stderr.strip() or f"probe exited with status {result.returncode}"
        raise PlanningStateRejected(
            f"SITL telemetry probe failed: {detail}",
            reason_code="SITL_TELEMETRY_UNAVAILABLE",
        )
    try:
        snapshot = json.loads(result.stdout)
    except json.JSONDecodeError as error:
        raise PlanningStateRejected(
            f"SITL telemetry probe returned invalid JSON: {error}",
            reason_code="SITL_TELEMETRY_INVALID",
        ) from error
    if not isinstance(snapshot, dict):
        raise PlanningStateRejected(
            "SITL telemetry probe must return a JSON object",
            reason_code="SITL_TELEMETRY_INVALID",
        )
    return snapshot