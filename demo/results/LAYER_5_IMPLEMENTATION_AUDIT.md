# Layer 5 Implementation Audit

- **Project:** Adaptive Flight Control / Ballistic Mushroom
- **Audit date:** 2026-11-03
- **Scope:** Read-only inspection of current source, interfaces, tests, and directly relevant documentation. The only repository file created for this audit is this report.

## Finding

Layer 5 is **not implemented**. The repository already has useful Layer 1–4 telemetry validation, freshness checks, readiness gates, execution-state handling, and simulator control code. These are building blocks, not a fault-detection-and-recovery layer: there is no fault manager, fault taxonomy/severity model, actuator-health input, effectiveness estimator, fault-conditioned control allocator, or Layer 5 degraded-mode state.

The existing handoff explicitly records Layer 5 as later work ([PHASE_7A_HANDOFF.md](../../PHASE_7A_HANDOFF.md#L18)). Current code adds telemetry-validation behavior since that handoff, but does not close the Layer 5 gap.

## Existing implementation inventory

| Required area | Classification | Evidence and boundary |
|---|---|---|
| 1. Sensor input monitoring | **PARTIALLY IMPLEMENTED** | The Webots bridge samples simulator state and labels fields as `VALID`, `INVALID`, `REUSED`, or `UNAVAILABLE` ([bridge.py](../../webots/controllers/bridge/bridge.py#L527), `publish_state`/field construction). ArduPilot transport collects telemetry snapshots ([ardupilot_adapter.hpp](../../CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp#L54), `TelemetrySnapshot`). This is source ingestion, not a Layer 5 monitor with per-sensor fault state. |
| 2. Sensor validity and freshness checks | **PARTIALLY IMPLEMENTED** | Webots state validation checks finite values, selected ranges, negotiated capability, sequence, and sample time ([webots_diagnostic.py](../backend/webots_diagnostic.py#L417), `DiagnosticProviderClient._accept_state`). Provider receipt expiry produces `STALE` ([webots_diagnostic.py](../backend/webots_diagnostic.py#L130), `snapshot`). SITL canonical conversion rejects missing required fields, stale timestamps, skew, and invalid values ([planning_state.py](../backend/planning_state.py#L257), `build_sitl_canonical_planning_state`). Canonical C++ state also checks evidence age and basic physical ranges ([types.cpp](../../CFR-Validator-main/src/types.cpp#L26), `AircraftState::validate`). These checks reject or mark state; they do not classify a fault or select a degraded mode. |
| 3. Actuator health monitoring | **NOT IMPLEMENTED** | The Layer 4 adapter interface exposes vehicle readiness and execution lifecycle, but no actuator/servo health or measured actuator output ([flight_controller_adapter.hpp](../../CFR-Validator-main/include/cfr_validator/flight_controller_adapter.hpp#L58), `VehicleState`; [flight_controller_adapter.hpp](../../CFR-Validator-main/include/cfr_validator/flight_controller_adapter.hpp#L157), `IFlightControllerAdapter`). No actuator fault input or test is present. |
| 4. Fault detection | **PARTIALLY IMPLEMENTED** | Local conditions such as invalid samples, stale telemetry, missing heartbeat, and failed/unknown execution are detected and surfaced ([webots_diagnostic.py](../backend/webots_diagnostic.py#L130); [webots_adapter.cpp](../../CFR-Validator-main/src/webots/webots_adapter.cpp#L499), `get_vehicle_state`; [ardupilot_adapter.cpp](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp#L1659), `get_vehicle_state_unlocked`). These are input/transport/execution gates, not a coordinated fault detector across sensors and actuators. |
| 5. Fault classification | **NOT IMPLEMENTED** | Existing protocol reason codes and `AdapterErrorCode` values describe telemetry, connection, or execution failures; there is no sensor-vs-actuator fault class or fault event model ([flight_controller_adapter.hpp](../../CFR-Validator-main/include/cfr_validator/flight_controller_adapter.hpp#L80), `AdapterErrorCode`). |
| 6. Fault severity assessment | **NOT IMPLEMENTED** | No severity levels, persistence thresholds, confidence, or single/multiple-fault policy were found. `VehicleReadiness` is a binary readiness result, not a fault severity assessment ([flight_controller_adapter.hpp](../../CFR-Validator-main/include/cfr_validator/flight_controller_adapter.hpp#L52)). |
| 7. Control effectiveness reassessment | **NOT IMPLEMENTED** | No code estimates whether commanded control produced the expected response, nor recalculates remaining control authority from actuator feedback. Existing state/trajectory validation is not control-effectiveness estimation. |
| 8. Control effort redistribution | **NOT IMPLEMENTED** | No fault-conditioned redistribution is demonstrated. Webots has nominal PID/motor mixing (for example, four propeller commands in [mavic2pro.c](../../webots/controllers/mavic2pro/mavic2pro.c#L172)); this is ordinary simulator control, not reallocation after a detected actuator fault. |
| 9. Degraded operating modes | **NOT IMPLEMENTED** | There is no Layer 5 mode/state machine that degrades permitted capability based on fault class or severity. `AVAILABLE`/`UNAVAILABLE`/`UNKNOWN` and execution states are adapter status, not degraded flight modes. |
| 10. Recovery and fallback behavior | **PARTIALLY IMPLEMENTED** | The diagnostic provider reconnects with backoff and invalidates its cache/session; Webots execution becomes `UNKNOWN` on stale heartbeat/disconnect ([webots_diagnostic.py](../backend/webots_diagnostic.py#L167), `_invalidate`; [webots_adapter.cpp](../../CFR-Validator-main/src/webots/webots_adapter.cpp#L742), `mark_active_unknown_unlocked`). This is transport/session recovery and conservative status handling only—there is no recovery from an aircraft fault or flight fallback action. |
| 11. Fault reporting and logging | **PARTIALLY IMPLEMENTED** | Telemetry/API and adapter results expose status, reason, and execution state ([webots_diagnostic.py](../backend/webots_diagnostic.py#L130), `snapshot`; [server.py](../backend/server.py#L637), `GET /api/telemetry`). The C++ audit logger records Layer 2 validation decisions ([audit_logger.cpp](../../CFR-Validator-main/src/audit_logger.cpp#L8), `AuditLogger::record`; [validator.cpp](../../CFR-Validator-main/src/validator.cpp#L629), `log_validation_decision`), not a persistent Layer 5 fault history. Demo execution statuses are documented as in-memory only ([README.md](../README.md#L54)). |
| 12. Integration with Layers 1–4 | **PARTIALLY IMPLEMENTED** | Canonical aircraft state and Layer 2 freshness/validity gates are integrated; Layer 4 adapters expose readiness and execution status. There is no Layer 5 component or integration seam that consumes these signals and returns a fault/degraded-capability decision. The existing synthetic integration test explicitly uses mock Layer 4 ([test_layer1_to_layer4.py](../tests/test_layer1_to_layer4.py#L56). |

## Required fault scenarios

| Scenario | Current handling | Existing test evidence | Layer 5 gap / missing test |
|---|---|---|---|
| Sensor data missing | **Partial:** required canonical fields reject; optional SITL fields can remain explicitly unavailable. | `test_sitl_snapshot_requires_mandatory_position_velocity_and_amsl`, `test_optional_airspeed_is_only_required_by_speed_operations` in [test_planning_state.py](../tests/test_planning_state.py#L210). | No sensor-fault event/classification, degraded capability decision, or missing-sensor recovery test. |
| Sensor data stale | **Partial:** provider and per-field freshness reject/mark stale. | `test_watermark_validity_freshness_and_duplicate_rejection` in [test_webots_diagnostic.py](../tests/test_webots_diagnostic.py#L200); `test_sitl_snapshot_rejects_stale_field_and_inconsistent_capture` in [test_planning_state.py](../tests/test_planning_state.py#L324). | No severity/persistence policy or fault-clear/recovery test. |
| Invalid/out-of-range values | **Partial:** finite checks and selected bounds reject input. | `test_sitl_snapshot_rejects_invalid_values_and_future_timestamps` in [test_planning_state.py](../tests/test_planning_state.py#L364); `test_rejects_malformed_and_out_of_range_commands` in [test_bridge.py](../../webots/tests/test_bridge.py#L44). | No broader sensor-plausibility envelope or fault-response assertions. |
| Sensor disagreement | **Not handled.** C++ canonical-state checks compare state fields with their evidence and source identity, not independent sensors with one another. | No disagreement test found. | Inject disagreeing redundant sources and verify detection, classification, and safe reporting. |
| Actuator degradation | **Not handled.** | No actuator-health/degradation test found. | Inject reduced authority/stuck output and verify detection and capability reassessment. |
| Actuator failure | **Not handled.** Layer 4 execution failure is not evidence of motor/servo failure. | `test_layer4_adapter.cpp` covers mock execution failures/timeouts, not actuator failure ([test_layer4_adapter.cpp](../../CFR-Validator-main/tests/unit/test_layer4_adapter.cpp#L362)). | Inject loss/stuck actuator feedback and verify severity and fallback without real-controller output. |
| Multiple simultaneous faults | **Not handled as a combined condition.** | No combined-fault test found. | Inject sensor plus actuator faults, and multiple sensor faults; assert deterministic aggregation and status. |
| Recovery/intermittent faults | **Partial transport recovery only.** `REUSED` samples preserve the old source reference; provider sessions can reconnect. | `test_reused_reading_keeps_its_original_sample_reference` in [test_diagnostic_protocol.py](../../webots/tests/test_diagnostic_protocol.py#L103); `test_disconnect_invalidates_cache_and_reconnect_establishes_new_session` in [test_webots_diagnostic.py](../tests/test_webots_diagnostic.py#L323). | No fault latch, hysteresis, recovery qualification, or intermittent-fault test. |
| Unrecoverable faults | **Not handled as a Layer 5 condition.** | No unrecoverable-fault test found. | Define and test terminal fault reporting and ensure no automatic recovery/dispatch is implied. |

## Functional flow assessment

| Flow step | Result |
|---|---|
| Sensor and actuator inputs | **Partial:** sensor/simulator and ArduPilot telemetry inputs exist; no actuator-health feedback contract. |
| Health monitoring | **Partial:** validity, age, heartbeat, identity, and connection status checks exist. |
| Fault detection | **Partial:** input/transport anomalies are rejected or marked; no unified detector. |
| Fault classification | **Missing.** |
| Control effectiveness reassessment | **Missing.** |
| Control redistribution or fallback | **Missing for faults.** Nominal simulator PID mixing exists only. |
| Degraded capability reporting | **Missing as a Layer 5 result.** Existing telemetry/readiness status is not a degraded-mode report. |
| Fault logging and status output | **Partial:** status/reasons are surfaced; there is no Layer 5 fault event log. |

Therefore the full requested flow is **not supported end-to-end**.

## Existing test results

Executed existing tests on 2026-11-03; no physical-aircraft command or dispatch was performed.

| Command/suite | Result |
|---|---|
| `PYTHONDONTWRITEBYTECODE=1 pytest -q -p no:cacheprovider demo/tests/test_planning_state.py demo/tests/test_webots_diagnostic.py webots/tests/test_diagnostic_protocol.py webots/tests/test_bridge.py` | **58 passed, 1 warning, 20 subtests passed.** The warning is pytest collecting the `test_config` helper that returns a `DiagnosticConfig`; it is not a Layer 5 failure. |
| `ctest --test-dir CFR-Validator-main/build --output-on-failure` | **6/6 CTest suites passed.** Includes validator, Layer 3, Layer 4, ArduPilot adapter, and Webots adapter suites. |
| `PYTHONDONTWRITEBYTECODE=1 pytest -q -p no:cacheprovider demo/tests/test_pipeline.py demo/tests/test_layer1_to_layer4.py` | **41 passed, 10 subtests passed.** The integration path is explicitly software/mock Layer 4. |

These are passing Layer 1–4 and telemetry-contract tests, **not Layer 5 acceptance tests**. Existing adapter tests for acknowledgement timeout, communication loss, stale heartbeat, and mock execution failure test lifecycle/status behavior only.

## Dependencies and shortest implementation sequence

### Dependencies on Layers 1–4

- **Layer 1 / Layer 2:** use existing canonical state evidence, field validity, provenance, source identity, and freshness rejection as inputs; do not treat rejected/missing data as a diagnosed aircraft fault automatically. Relevant contracts are [types.hpp](../../CFR-Validator-main/include/cfr_validator/types.hpp#L50), [types.cpp](../../CFR-Validator-main/src/types.cpp#L26), and [validator.cpp](../../CFR-Validator-main/src/validator.cpp#L342).
- **Layer 3:** trajectory/desired response can provide a reference for an effectiveness estimator, but the inspected interfaces do not provide actuator telemetry or a fault response.
- **Layer 4:** reuse existing read-only readiness/status results as signals. `IFlightControllerAdapter` has no Layer 5 fault or actuator-health API ([flight_controller_adapter.hpp](../../CFR-Validator-main/include/cfr_validator/flight_controller_adapter.hpp#L157)). Keep existing isolation and mission-upload behavior untouched.
- **Simulation boundary:** the diagnostic Webots provider explicitly reports `planning_ready=false` and `execution_authorized=false` ([webots_diagnostic.py](../backend/webots_diagnostic.py#L130)). The Webots motor mixer uses simulator devices ([mavic2pro.c](../../webots/controllers/mavic2pro/mavic2pro.c#L66)); it must not be presented as real-actuator validation.

### Recommended implementation order

1. **Define the Layer 5 input/output boundary and fault-event record.** Consume timestamped, source-identified canonical sensor evidence plus adapter readiness/status. Explicitly represent unavailable actuator feedback rather than inferring actuator health.
2. **Implement a read-only health monitor.** Track per-input freshness/validity and source continuity; add independent-source comparisons only where redundant measurements actually exist. Emit observations, not flight-controller commands.
3. **Implement detection and classification.** Add typed sensor, telemetry, actuator-feedback, and consistency conditions; specify debounce/latching and clear criteria. Do not classify a Layer 4 timeout as an actuator failure.
4. **Add severity and multi-fault aggregation.** Define deterministic severity and an explicit unrecoverable state; test simultaneous and intermittent faults before connecting it to any capability decision.
5. **Add control-effectiveness reassessment behind a simulation-only interface.** Require command/response and actuator-output evidence. If that evidence is absent, mark effectiveness unknown; do not claim reallocation.
6. **Implement degraded capability and fallback policy in simulation/mock tests.** Initially report the selected policy/status only. Add control redistribution only after fault-conditioned allocation is demonstrated with a simulator model and measured actuator state.
7. **Add structured fault status/logging and a Layer 1–4 integration adapter.** Preserve provenance, timestamps, transitions, and recovery outcomes. Keep Layer 4 isolation/mission-upload code out of scope.
8. **Add scenario acceptance tests** for all nine rows above, including combinations, recovery/clear, and unrecoverable faults; verify fail-closed behavior and that unavailable feedback never produces a success-shaped health result.

## Simulation versus real actuator control

`webots/controllers/mavic2pro/mavic2pro.c` and the Webots Python bridge set **simulated** device motor velocities. This demonstrates nominal simulator control/mixing only. It does not demonstrate a real actuator, actuator telemetry, or fault-tolerant redistribution.

The ArduPilot adapter is a flight-controller execution integration with telemetry/readiness gates; its execution lifecycle must not be interpreted as actuator-health monitoring. The tests run here were local software tests, and this audit did not connect to a flight controller or issue commands. Layer 5 implementation and acceptance should remain simulator/mock-only until separately authorized and reviewed; this audit does not enable physical-aircraft dispatch.

## Implementation checklist (priority order)

- [ ] Establish typed Layer 5 health/fault input and status contracts.
- [ ] Monitor required sensor validity, age, continuity, and actual redundant-source disagreement.
- [ ] Add actuator-feedback contract and simulated degradation/failure injection.
- [ ] Implement fault detection, classification, severity, multi-fault aggregation, and recovery/clear rules.
- [ ] Implement simulation-only effectiveness reassessment; keep unknown when evidence is missing.
- [ ] Demonstrate fault-conditioned control redistribution or explicitly report it unsupported.
- [ ] Add degraded capability, fallback status, and persistent structured fault reporting.
- [ ] Pass the full sensor/actuator scenario test matrix using mock/Webots only; preserve Layer 4 isolation and mission-upload paths.
