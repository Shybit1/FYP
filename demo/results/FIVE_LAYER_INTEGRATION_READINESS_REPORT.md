# Five-Layer Integration Readiness Report

**Verdict: `NOT_READY`**

## Executive finding

Layer 5 exists and passes its current independent offline tests as a
simulation-only fault assessment and control-allocation module. It is not
integrated into the production Layer 1–4 pipeline. The existing runner neither
links nor invokes Layer 5, and current end-to-end tests do not exercise a
Layer 4-to-Layer 5 handoff. Thus the available evidence supports Layer 5 module
implementation and offline component regression, not full five-layer
integration or system acceptance.

No production source or historical evidence was modified. One existing unit
test was strengthened to compare repeat runs; no production implementation
change or broad refactor was made. The documents describe Layer 5 as a
standalone module and explicitly leave runtime integration and actuator
evidence as future work; they do not define a safe integration/output policy
that this audit could add without inventing requirements.

## Baseline and documented requirements

The most current Layer 5-specific description is
[`LAYER_5_IMPLEMENTATION_REPORT.md`](LAYER_5_IMPLEMENTATION_REPORT.md), dated
2026-11-04. It defines a standalone API: validated `AircraftState` plus
explicit signal/actuator observations enter `HealthInput`; `FaultRecoveryMonitor`
returns a typed assessment and simulated command suggestions that are never
sent to a controller. It lists event persistence, runtime/mission integration,
real actuator feedback, and flight fallback as limitations/future work.

The earlier
[`LAYER_5_IMPLEMENTATION_AUDIT.md`](LAYER_5_IMPLEMENTATION_AUDIT.md), dated
2026-11-03, predates that implementation and records Layer 5 as absent. Its
implementation checklist also names still-open acceptance areas: sensor
continuity/disagreement, actuator feedback, recovery/clear policy, structured
persistent reporting, and scenario acceptance. The audit is therefore useful
as a gap inventory, not as the current implementation status. The
[`PHASE_7A_HANDOFF.md`](../../PHASE_7A_HANDOFF.md) is older still and describes
Layer 5 as later work.

## Layer 5 independent verification

### Input and output contracts

- The public C++ types in
  [`fault_recovery.hpp`](../../CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp)
  represent signal availability/validity, timestamps, freshness limits,
  numeric bounds, provenance, simulated actuator effectiveness/limits, control
  requests, faults, health results, allocations, and events.
- `HealthInput::from_aircraft_state` calls `AircraftState::validate()`. For
  canonical v2 it copies per-field availability/value/time/freshness/source
  provenance; for legacy state it maps validated scalar fields. Explicitly
  unavailable optional state remains unavailable.
- `FaultRecoveryMonitor::assess` validates nonempty/unique IDs, finite ordered
  signal/command bounds, effectiveness in `[0,1]`, and finite unique control
  requests. Invalid input throws `std::invalid_argument`.
- Output is a typed `HealthAssessment`, not a serialized schema. The inspected
  module provides no separate output serializer/schema validator. Results
  default to `simulation_only=true`; `ActuatorCommand` is documented as a
  simulated suggestion never sent to a controller.

### State, freshness, fail-closed behavior, and determinism

- Missing required, unavailable required, invalid/non-finite, stale/future,
  and out-of-range observations produce health status and typed faults.
  Optional unavailable signals are reported unavailable without inventing a
  value. Canonical field contradictions and mixed source IDs are rejected by
  `AircraftState::validate`; duplicate IDs in direct Layer 5 input are
  rejected.
- Unavailable, missing-effectiveness, stale, and failed actuators are not
  allocated effort. Infeasible requested effort produces
  `RECOVERY_UNAVAILABLE`; critical faults produce `CRITICAL` and do not claim
  recovery. Fault resolution and state-transition events are retained in
  in-memory history.
- The allocator is deterministic for the tested finite scalar inputs and
  respects configured command limits. The deterministic allocation test
  compares independent monitor runs on identical input and asserts equal
  state, effort, and actuator commands. Current history is process-local and
  unbounded; this is not durable fault reporting.
- Unit tests cover normal allocation, missing/stale/invalid/out-of-range
  signals, actuator degradation/failure/unavailable feedback, simultaneous
  faults, redistribution, infeasibility, critical escalation, and fault
  resolution/events. The AircraftState tests check mapping and state aging.
- The two AircraftState integration tests construct a legacy `AircraftState`
  fixture, set its validity fields, and call the Layer 5 adapter. They do not
  run Layer 2 validation to produce that state. No test feeds a real Layer 2
  validated result through Layer 3 and Layer 4 into Layer 5.

These are deterministic demonstration rules and simulated actuator
effectiveness, not a safety-certified health monitor, physical actuator
estimator, coupled aircraft allocator, or flight fallback.

## Layer-to-layer integration findings

| Boundary | Evidence and result |
|---|---|
| Layer 1 → Layer 2 | Existing Python pipeline tests pass. They do not continue through a Layer 5 consumer. |
| Layer 2 → Layer 3 | C++ canonical CFR integration and Layer 3 acceptance suites pass independently. No Layer 5 handoff is in those tests. |
| Layer 3 → Layer 4 | Existing runner and Layer 4 tests exercise trajectory/mission behavior. They contain no Layer 5 assessment. |
| Layer 4 → Layer 5 | **Not implemented.** The Layer 4 interfaces expose readiness/execution state, but no Layer 5 adapter consumes them. No contract maps Layer 4 outcomes to actuator health. |
| Pipeline → Layer 5 | **Not implemented.** `mission_runner.cpp` does not include or call Layer 5; top-level `mission_runner` does not link `cfr_layer5`. The `cfr_layer5` target depends on the Layer 2 core only and is built/tested separately. |
| Fault result → safety gate/dispatch | **Not implemented.** No production caller gates Layer 3/4 or mission submission on `HealthAssessment`; simulated actuator commands have no controller dispatch path. |

Consequently, success at one stage of Layer 1–4 does not prove a Layer 5
assessment occurred, and a Layer 5 fault cannot currently block or modify the
production mission path. This is an integration gap for five-layer system
acceptance, but not a defect in the documented standalone module boundary.

## Offline test results

Build directory: `/tmp/five-layer-acceptance-20261111` (outside the repository).

1. Configure:

   `cmake -S /home/shreevidya-n/fyp/CFR-Validator-main -B /tmp/five-layer-acceptance-20261111 -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON`

   **PASS.**

2. Build the first set of C++ test targets used by the full suite:

   `cmake --build /tmp/five-layer-acceptance-20261111 --target layer5_fault_recovery_tests layer5_aircraft_state_integration_tests cfr_integration_tests layer3_acceptance_tests layer4_adapter_tests ardupilot_adapter_tests -j2`

   **PASS.**

3. Build the remaining registered test targets:

   `cmake --build /tmp/five-layer-acceptance-20261111 --target cfr_validator_tests webots_adapter_tests -j2`

   **PASS.**

4. After strengthening the deterministic allocation test, rebuild the
   affected target and run the full registered C++ offline suite:

   `cmake --build /tmp/five-layer-acceptance-20261111 --target layer5_fault_recovery_tests -j2`

   `ctest --test-dir /tmp/five-layer-acceptance-20261111 --output-on-failure`

   **PASS: 8/8 suites**, including `Layer5FaultRecoveryTests`,
   `Layer5AircraftStateIntegrationTests`, Layer 2, Layer 3, canonical CFR
   integration, generic Layer 4, ArduPilot adapter, and Webots adapter.
   The two Layer 5 executables contain 13 and 2 test cases respectively.

5. Existing Layer 1–4 Python pipeline regressions:

   `PYTHONDONTWRITEBYTECODE=1 python3 -m pytest -q -p no:cacheprovider demo/tests/test_pipeline.py demo/tests/test_layer1_to_layer4.py`

   **PASS: 41 passed, 10 subtests passed.** The test selection ends at Layer 4
   and is not Layer 5 integration evidence.

All testing was offline. No SITL, live MAVLink, mission transaction, flight
operation, or actuator command was performed.

## Changes made during this audit

The only code change was a focused test improvement in
[`test_layer5_fault_recovery.cpp`](../../CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp):
the existing deterministic allocation case now compares two independent
monitor runs given identical inputs. No production code, Layer 1–4 code,
contracts, historical evidence, or PRD24 verifier was changed.

## Remaining work for five-layer acceptance

The project documents future work, but does not define a complete Layer 5
runtime contract. Before claiming integration, acceptance must at minimum
resolve and verify:

1. The authoritative production point where Layer 5 receives state and
   Layer 4 readiness/execution evidence, including identity, freshness, and
   provenance handoff.
2. What Layer 5 state/fault outcomes are allowed to do to the pipeline. No
   transition from a simulated allocation to controller commands is evidenced
   or authorized by this module.
3. The source and semantics of actuator-effectiveness/feedback inputs;
   current values are caller-supplied simulation data.
4. The required output schema, persistence/retention, fault-clear/recovery
   qualification, and handling of sensor disagreement/intermittency.
5. Focused tests that execute the actual production handoff across Layers 1–5,
   prove validation failures remain rejected, and prove critical/unavailable
   health cannot bypass existing Layer 4 gates.
6. The separately specified offline/simulation acceptance matrix and an
   appropriate system-level acceptance process. This offline audit does not
   establish physical-aircraft safety or live system acceptance.

No production integration change was justified without those integration
decisions.
The current result is: **Layer 5 standalone module implemented and its offline
tests passing; five-layer runtime integration not demonstrated; full system
acceptance not established.**

## Worktree preservation

The starting Git status had 1,133 entries and SHA-256
`23ba2b6c9699523403fb76c538be27ca5a9586e64b720e794a7b71132e31d5a5`. The final
status contains 1,135 entries; removing the two new deliverable paths
reproduces the starting status snapshot exactly. The Layer 5 unit-test source
was already untracked at the start, so Git status cannot distinguish its
content change; this audit changed only its deterministic test case. Staged and
unstaged tracked path counts remain 295 and 107. No files were staged or
committed. Unstaged `git diff --check` passes; staged whitespace diagnostics
are pre-existing and untouched.
