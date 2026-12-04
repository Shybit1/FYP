# PRD18 — Read-Only Mission Verification Readiness Implementation

## Result

**PASS — a dedicated read-only mission readiness path now separates fresh heartbeat/identity/endpoint checks from full planning telemetry.** The read-only mission verifier no longer requires fresh position, altitude, or heading. Existing vehicle-state safety checks and the mandatory PRD4 runtime gate remain in place.

No live SITL was started and no physical endpoint was contacted. The mission-protocol tests used the existing local fake MAVLink peer only, as authorized for PRD18. Their read-only cases sent only mission-list/item requests.

## Root cause and implementation

PRD17 found that read-back readiness depended on `is_telemetry_fresh()`, which also requires position, altitude, and heading. Those fields are useful to canonical planning and control, but are not prerequisites for identifying the controller or reading its stored mission.

Added `ReadOnlyMissionReadiness` to the ArduPilot adapter API. It records connection state, whether a validated heartbeat was received and is fresh, observed and expected system/component IDs, observed and expected vehicle type, identity match, the observed and expected endpoint, read-only mission support, and a failure reason. `ready()` is true only when the connection, fresh heartbeat, expected identity, pinned configured loopback endpoint, and read-only mission capability all pass.

`MavlinkArduPilotTransport::verify_stored_mission()` now uses this dedicated readiness result instead of `is_telemetry_fresh()`. It still separately requires positively disarmed state and a known non-`AUTO` mode, and still verifies its local socket is bound to loopback before sending `MISSION_REQUEST_LIST`. Mission item transfer, comparison, and timeout behavior are unchanged. The readiness result is included in mission-verification JSON.

Full canonical-state requirements are unchanged: `is_telemetry_fresh()` still requires fresh position, altitude, heading, mode, and armed evidence for planning/control callers.

## Safety gate preservation

- The mission runner still performs the PRD4 isolation preflight before connecting and rechecks isolation before read-back.
- PRD19 hardening remains in effect: required namespace route tables are inspected, unreviewed/default routes are rejected, and wildcard TCP/UDP binds are rejected.
- Readiness verifies the actual heartbeat source against the configured loopback mission endpoint; a configured endpoint alone cannot establish identity.
- The fake-peer integration test confirms a heartbeat without position, altitude, or heading permits readiness and a successful **read-only** mission read-back.
- The runner regression confirms missing PRD4 process evidence rejects read-back before adapter connection.

No mission upload, mission clear, or flight-control message was added to the readiness path.

## Files changed for PRD18

- `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `demo/backend/mission_runner.cpp`
- `demo/tests/test_pipeline.py`
- `demo/results/LAYER_4_PRD18_READINESS_IMPLEMENTATION_REPORT.md`
- `demo/results/LAYER_4_PRD18_READINESS_EVIDENCE.json`

The separately completed PRD19 changes and deliverables are documented in the PRD19 report; no PRD4 verifier changes were made as part of PRD18.

## Validation results

| Validation | Result |
|---|---|
| Build `ardupilot_adapter_tests` and `mission_runner` | Passed |
| Readiness, read-only mission, and canonical-state regressions | **13/13 passed** |
| PRD19 synthetic PRD4 isolation CTest (filtered to filesystem fixtures) | Passed; 12 GoogleTests |
| `Layer4AdapterTests` CTest | Passed |
| Runner read-only preflight with missing SITL PID | Passed; rejected before adapter connection |
| JSON and whitespace validation | Passed |

The 13 GoogleTests include fresh/missing/stale heartbeat, identity and endpoint rejection, unsupported capability, no-position/altitude/heading read-back, exact-match and normalized read-back, mismatch/rejection/timeout, and existing full-state failure regressions. The exact commands and machine-readable outcomes are in the evidence JSON.

The unfiltered ArduPilot CTest suite was deliberately not run: it includes mission-upload and other peer tests outside PRD18's permitted protocol operations. Only focused read-only mission and synthetic isolation tests were executed. No unrestricted CTest run was performed.

## Remaining limitations

- Fake-peer tests prove software behavior over local test sockets, not compatibility with a live ArduPilot SITL.
- The adapter readiness result verifies endpoint identity; PRD4 remains a separate runner-level isolation prerequisite and is not embedded into `ReadOnlyMissionReadiness`.
- Unexpected system/component heartbeats are ignored by the existing receive filter and therefore appear as no *validated* heartbeat in the readiness result, not as an accepted identity.
- A separate PRD is still required before any live SITL read-back.

## Repository preservation

At the start of PRD18, after PRD19 completion, Git status contained **834 entries**: 295 staged paths, 96 unstaged paths, and 539 untracked files. Several files touched by PRD18 were already untracked and dirty; their existing content was retained and no unrelated paths were cleaned or reverted. Final Git status, diff checks, and exact counts are recorded in the PRD18 evidence JSON. No files were staged or committed.
