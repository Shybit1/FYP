# Layer 5 Approved Criticality Implementation Report

**Verdict: `PASS_WITH_DOCUMENTED_LIMITATIONS`**

## Summary

Activated the owner-approved D4 criticality classification for all 14 registered Layer 5 signals. Requiredness remains separate from criticality; the seven required canonical navigation signals are `CRITICAL`, and the seven optional/legacy signals are `WARNING`. Registry entries record `APPROVED`, and assessment serialization reports the active classification used by the production adapter.

Critical missing, unavailable, stale, and invalid evidence is retained as signal-level evidence and produces a critical assessment. Optional warning evidence that is missing, unavailable, stale, or invalid remains warning-level and produces a degraded assessment; it cannot silently become critical. Fresh valid evidence can contribute to a normal assessment only when the complete required evidence is present and valid. Recovery is recalculated from current evidence, and a later critical fault overrides a previous healthy assessment.

The implementation remains reporting-only. It does not change TCS v2.0, Layer 2–4 contracts or authoritative behavior, mission decisions, actuator outputs, or flight-control outputs. No network, SITL, MAVLink, mission upload/read-back, arming, flight, or live endpoint action was performed.

## Approved signal registry

| Signal | Required | Active criticality | Mapping |
|---|---:|---|---|
| `latitude_deg` | Yes | `CRITICAL` | `APPROVED` |
| `longitude_deg` | Yes | `CRITICAL` | `APPROVED` |
| `altitude_amsl_m` | Yes | `CRITICAL` | `APPROVED` |
| `velocity_north_mps` | Yes | `CRITICAL` | `APPROVED` |
| `velocity_east_mps` | Yes | `CRITICAL` | `APPROVED` |
| `velocity_down_mps` | Yes | `CRITICAL` | `APPROVED` |
| `heading_deg_true_north` | Yes | `CRITICAL` | `APPROVED` |
| `heading_deg` | No | `WARNING` | `APPROVED` |
| `pitch_deg` | No | `WARNING` | `APPROVED` |
| `roll_deg` | No | `WARNING` | `APPROVED` |
| `altitude_agl_m` | No | `WARNING` | `APPROVED` |
| `airspeed_mps` | No | `WARNING` | `APPROVED` |
| `fuel_remaining_percent` | No | `WARNING` | `APPROVED` |
| `energy_state` | No | `WARNING` | `APPROVED` |

All 14 active mappings are enabled in the central registry. The compatibility field `proposed_criticality` now equals the active approved criticality; no mapping remains pending. `SignalObservation` continues to have no caller-controlled criticality override. Canonical and legacy aircraft-state conversion use the same registry.

## Classification and recovery behavior

- Missing required `CRITICAL` signals produce `MISSING`, `SENSOR_MISSING` at `CRITICAL` severity, and a `CRITICAL` assessment.
- Unavailable required critical evidence remains `UNAVAILABLE` and cannot establish recovery.
- Stale required critical evidence remains `STALE`, is reported at `CRITICAL` severity, and cannot establish recovery.
- Invalid required critical evidence remains `INVALID`, is reported at `CRITICAL` severity, and cannot establish recovery.
- Missing optional `WARNING` signals are included in assessment output as `MISSING` with a warning fault and degraded assessment.
- Unavailable, stale, and invalid optional warning evidence remains distinguishable and warning-level.
- A valid and fresh optional warning signal is reported as `OBSERVED`, not `HEALTHY`, to avoid implying additional confidence. Valid required critical evidence is reported as `HEALTHY`.
- An all-required-signals-valid, fresh, classified input with no warning faults can establish `NORMAL`; optional missing or invalid evidence only degrades the advisory assessment.
- Empty input remains non-normal and cannot establish recovery.
- A new critical fault supersedes a prior `NORMAL` assessment. Recovery follows current evidence and transitions are appended to bounded history.

## Test evidence

Focused deterministic C++ tests now assert every approved registry entry and individually remove, stale, invalidate, or mark unavailable each critical signal. The optional warning cases individually test missing evidence and test stale, invalid, and unavailable states without promoting their severity. Valid optional warning evidence is asserted as `OBSERVED`. Recovery tests cover transition from a critical fault to normal using fresh evidence and a new critical fault after a previously normal assessment.

The production mission-runner software-only test checks the complete set of 14 reported signals against the approved registry, including requiredness, active and compatibility criticality fields, and `APPROVED` status. It also checks canonical identity/provenance, advisory output presence, error isolation, Layer 2/3/4 mock outcomes, and forbidden executable-output fields.

## Build and regression results

Build directory: `/tmp/l5-hardening-build-20261112` (outside the repository).

| Command | Exit | Result |
|---|---:|---|
| `cmake --build /tmp/l5-hardening-build-20261112 --target layer5_fault_recovery_tests layer5_aircraft_state_integration_tests cfr_validator_tests layer3_acceptance_tests layer4_adapter_tests mission_runner -j2` | 0 | All requested targets built successfully. |
| `ctest --test-dir /tmp/l5-hardening-build-20261112 --output-on-failure -R '^(CFRValidatorUnitTests\|Layer3AcceptanceTests\|Layer4AdapterTests\|Layer5FaultRecoveryTests\|Layer5AircraftStateIntegrationTests)$'` | 0 | 5/5 selected CTest targets passed. |
| Selected GoogleTest executables (`layer5_fault_recovery_tests`, `layer5_aircraft_state_integration_tests`, `cfr_validator_tests`, `layer3_acceptance_tests`, `layer4_adapter_tests`) | 0 each | 143/143 C++ test cases passed (25 + 11 + 52 + 36 + 19). |
| `PYTHONDONTWRITEBYTECODE=1 /home/shreevidya-n/fyp/.venv/bin/python -m unittest demo.tests.test_layer1_to_layer4` | 0 | 3/3 tests passed, including production runner with controlled canonical v2 input and injected Layer 5 exception. |

An initial run of the five selected CTest targets had 4 failures in the Layer 5 aircraft-state integration suite because its prior assertions expected unclassified behavior and omitted optional warning entries. Those expectations were updated for the approved mappings and full 14-signal report, and the rerun passed 5/5. No broader unrestricted test command was run.

The CMake Tools test runner could not configure this multi-root workspace and returned “Unable to configure the project”; the direct out-of-tree CMake build and selected offline CTest command above succeeded. No live-system test was attempted.

## Advisory-only and non-interference verification

The compiled production `mission_runner` used its constrained `software_pipeline_test` mock path. Normal and forced-Layer-5-error executions both kept the primary runner result, Layer 2 validation, Layer 3 generation, TCS 2.0, and mock Layer 4 execution outcomes unchanged. Layer 5 classifications appear only in advisory reporting. No actuator command, flight-control output, mission authorization, or safety-gate bypass is emitted.

This verifies the software mock integration path only. It does not verify live Layer 4 telemetry acquisition or end-to-end live five-layer acceptance.

## Worktree preservation

- A fresh complete status snapshot was captured before edits at `/home/shreevidya-n/.copilot/session-state/94ae5e2b-d931-4fc2-aa53-42802256bed9/files/l5-prd03.initial-status`: **1,160 status entries / paths**.
- Final path comparison found all **1,160 original paths still status-present** and one new path: `demo/tests/__pycache__/test_layer1_to_layer4.cpython-311.pyc`, generated by the Python test run. It was not removed because the task prohibits deletion and requires preserving worktree contents.
- Final status contained **1,163 entries**: the original 1,160 plus the generated bytecode cache and the two new reports. No stage or commit was performed.
- `git diff --check` passed for unstaged changes. The staged diff still has **120 pre-existing whitespace issues**; no staged content was changed.
- The fresh status snapshot records paths and status codes, not file contents. Therefore, content preservation of all pre-existing dirty or untracked files cannot be conclusively proven from this snapshot alone.
- Both requested report names were confirmed absent before creation; no existing report was overwritten.

## D5 and D6 limitations

- **D5:** No trustworthy measured actuator-feedback source is established by this increment. Actuator health is not inferred from commanded effort; allocation remains advisory/unavailable without suitable measured feedback.
- **D6:** Fault history remains bounded and in-process. No durable storage or crash-recovery guarantee is introduced.

## Acceptance boundary

This PRD's approved criticality activation and specified offline verification passed. Live Layer 4 telemetry handoff and full five-layer system acceptance remain unverified and are not claimed. Latency optimization remains deferred.
