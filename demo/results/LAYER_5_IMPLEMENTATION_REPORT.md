# Layer 5 Implementation Report

- **Date:** 2026-11-04
**Scope:** Independent fault assessment and simulated control allocation. No Layer 4 adapter, mission upload, TCS v2.0 contract, binary, or flight-controller command path was changed.

## Implementation

Layer 5 is implemented as a standalone C++ module:

- Public interface and data types: [fault_recovery.hpp](../../CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp)
- Monitor, fault lifecycle, and allocation: [fault_recovery.cpp](../../CFR-Validator-main/src/layer5/fault_recovery.cpp)
- Unit tests: [test_layer5_fault_recovery.cpp](../../CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp)
- Aircraft-state integration tests: [test_layer5_aircraft_state_integration.cpp](../../CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp)
- Build targets: [src/CMakeLists.txt](../../CFR-Validator-main/src/CMakeLists.txt) and [tests/unit/CMakeLists.txt](../../CFR-Validator-main/tests/unit/CMakeLists.txt)

The `cfr_layer5` target depends on the existing aircraft-state core so it can consume validated `AircraftState` values. It has no dependency on Layer 3, Layer 4, simulator transports, or actuator drivers. `HealthInput::from_aircraft_state` copies canonical field availability, values, evidence timestamps, freshness limits, source IDs, and provenance; canonical optional measurements that are unavailable remain explicitly unavailable, while legacy state maps its validated scalar fields.

## Architecture and data flow

```text
Validated AircraftState
  -> HealthInput::from_aircraft_state
      + explicit sensor observations (if needed)
      + explicit simulated actuator-health observations
  -> FaultRecoveryMonitor::assess(input, now, requested control objectives)
      -> sensor/actuator health snapshot
      -> active fault set and transition/event history
      -> remaining simulated effectiveness and bounded allocation
      -> NORMAL / DEGRADED / CRITICAL / RECOVERY_UNAVAILABLE
```

The Layer 5 boundary is callable directly and testable without running the demo server, simulator, SITL, or Layer 4. Actuator observations must be supplied by the caller: unavailable feedback remains unavailable and receives no inferred effectiveness. The allocation result is a normalized simulated command suggestion; it is never sent to a controller.

## Behavior delivered

- Detects absent required signals; explicitly unavailable optional measurements remain reported as unavailable.
- Detects invalid/non-finite values, caller-supplied range violations, stale/future/missing measurement timestamps, stale actuator feedback, and missing actuator-effectiveness data.
- Detects simulated actuator degradation (`0 < effectiveness < 1`), total failure (`effectiveness == 0`), and infeasible requested control effort.
- Each active fault carries an ID, category, affected signal/component, detection time, severity, description, and status. Repeated observations retain the fault ID; cleared conditions generate a resolution event.
- Severity is deterministic: required signal problems are WARNING unless the input marks that signal critical; actuator degradation and unavailable health feedback are WARNING; total simulated actuator failure is CRITICAL; stale feedback for a requested function and infeasible control requests are CRITICAL.
- Operating-state precedence is `RECOVERY_UNAVAILABLE` for an infeasible requested objective, then `CRITICAL` for an active critical fault, then `DEGRADED` for warnings, otherwise `NORMAL`. Critical faults do not claim recovery even if a particular simulated allocation remains feasible.
- The allocator distributes effort deterministically in proportion to actuator effectiveness, clamps to each actuator's `[-1, 1]`-bounded command limits, redistributes residual effort, and leaves failed/unavailable/stale actuators at zero. It reports infeasibility and unresolved conditions rather than claiming success.
- In-memory event history records fault detection/update/resolution, assessments, allocation changes, recovery decisions, and operating-state transitions.

## Tests and results

All builds used `/tmp/fyp-layer5-build`; the repository's existing build outputs were not used or overwritten.

| Validation | Result |
|---|---|
| `cmake --build /tmp/fyp-layer5-build --target layer5_fault_recovery_tests layer5_aircraft_state_integration_tests -j2` | Passed |
| `ctest --test-dir /tmp/fyp-layer5-build -R '^Layer5(FaultRecovery|AircraftStateIntegration)Tests$' --output-on-failure` | **2/2 CTest targets passed:** 13 deterministic unit cases and 2 aircraft-state integration cases |
| `ctest --test-dir /tmp/fyp-layer5-build -E '^ArduPilotAdapterTests$' --output-on-failure` | **7/7 remaining CTest targets passed**, including existing Layer 2, Layer 3, Layer 4 mock, Webots, and both Layer 5 targets |
| Full `ctest --test-dir /tmp/fyp-layer5-build --output-on-failure` | Layer 5 and 5 other suites passed; existing `ArduPilotAdapterTests` failed **9 of 100** tests. A direct rerun reproduced the failures. |

The ArduPilot failures are confined to the untouched existing adapter suite: mission upload/readback expectations fail in several cases, and six read-only mission verification tests throw a JSON “type must be boolean, but is null” exception. No Layer 4 source or mission-upload test was modified to work around these results.

Test cases cover normal allocation, missing/stale/invalid/out-of-range sensors, single degradation, total actuator failure, simultaneous faults, redistribution, command-limit infeasibility, critical escalation, unavailable actuator feedback, fault resolution/logging/state transitions, validated state adaptation, and aging state after validation.

## Remaining limitations

- This is a software/simulation module, **not real-aircraft fault detection or physical actuator control**. No live aircraft, SITL command path, or actuator device was used.
- Actuator effectiveness is supplied simulated input; there is no real actuator telemetry, measured command/response loop, or automatic effectiveness estimator.
- Allocation is independent per named scalar control function. It is not a coupled multi-axis airframe allocator, and its effectiveness values do not encode vehicle dynamics.
- The module reports simulated allocations and recovery feasibility; it does not execute a flight fallback, safe landing, return-to-home, or any Layer 4 command.
- Sensor disagreement is not inferred: callers must provide a consistency result or separate signals/ranges. The module does not fuse redundant sensor models.
- Severity and state-transition rules are deterministic demonstration policy, not safety-certified operational thresholds.
- Event history is in-memory and unbounded; persistence, dashboard/API exposure, and runtime integration into mission execution remain future work.
- INFO severity is defined for consumers but this implementation does not emit informational faults; explicitly unavailable optional signals are represented in health status instead.

The Layer 4 implementation and isolation/mission-upload logic remain unchanged. No physical-aircraft dispatch capability is enabled by this module.
