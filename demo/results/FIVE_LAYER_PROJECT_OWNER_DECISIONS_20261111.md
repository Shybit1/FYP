# Layer 5 Project-Owner Decision Register

## Status and scope

This record consolidates the project owner's approval of the six Layer 5 policies for the initial implementation scope. It is based on current source, not an assumption that earlier design reports are automatically current. This approval is offline documentation only and does not authorize implementation.

- **Owner approval:** all decisions `APPROVED` for the initial implementation scope only.
- **Implementation status:** all decisions `NOT_AUTHORIZED`.
- **Implementation authorization:** all decisions `NOT_GRANTED`.
- **Production behavior changed:** no.
- **Layer 5 integration status:** not integrated with the production mission runner; no integration is authorized by this record.
- **Frozen interfaces:** TCS v2.0 and the Layer 3-to-Layer 4 contract remain unchanged. The TCS schema declares version `2.0`; Layer 3 caps its trajectory horizon at 300 seconds.

## Evidence baseline and current-source verification

The current source confirms the preceding integration design's core findings. The checks below refine its wording where useful:

1. `HealthInput::from_aircraft_state` validates its `AircraftState`, maps canonical v2 field evidence and carries field-level source/time/provenance, but accepts no canonical envelope argument. `CanonicalAircraftStateInput` holds `vehicle_type`, `source_host`, and `source_port`; canonical serialization/parser also validates and records autopilot and system/component identity. Those envelope facts are not passed into the Layer 5 conversion.
2. The canonical v2 producer sets 3,000 ms per-field freshness and a 1,000 ms maximum skew among required fields, validates the configured identity and rejects non-finite fields. It preserves unavailable reasons rather than substituting values. `FieldAvailability::NOT_APPLICABLE` exists, but Layer 5 `SignalAvailability` has only `AVAILABLE` and `UNAVAILABLE`; conversion maps every non-available canonical field to `UNAVAILABLE`.
3. `HealthAssessment` defaults to `NORMAL`, `simulation_only=true`, and `recovery_established=true`. `assess()` does not require nonempty expected signals or observations; with an empty `HealthInput` and no requests, it can return those defaults. There is no explicit empty-input test in the inspected Layer 5 suites.
4. Required-signal classification and severity are separate: `required` causes unavailable observations to be faulted, but sensor severity is selected from caller-controlled `critical`. Canonical conversion marks navigation fields required but leaves `critical` at its default `false`. A missing expected signal is also recorded as a warning. Thus a sensor fault can leave `recovery_established=true` when no requested control objective is infeasible. The Layer 5 AircraftState integration test confirms a stale-state assessment is `DEGRADED` while `recovery_established` remains true.
5. In legacy (non-v2) `AircraftState` conversion, standard navigation fields are marked required and their `SignalObservation::critical` remains the default false. In canonical v2 conversion, required navigation fields are based on recognized names. This is caller/conversion policy, not an approved project-wide mandatory-signal policy.
6. Layer 5 actuator observations have caller-supplied availability, effectiveness, command bounds, timestamps and provenance. The inspected ArduPilot telemetry adapter exposes navigation, attitude, airspeed, energy, fuel, home, estimator and vehicle-state data, but no measured servo output, actuator position, actuator health or effectiveness acquisition field/path. The allocator treats supplied effectiveness as an assumption and emits normalized simulated command suggestions; the API comment states they are never sent to a controller.
7. Fault and recovery history is stored in the `FaultRecoveryMonitor` instance's in-memory `std::vector<RecoveryEvent>`. Events are appended during assessment/fault/state/allocation updates, and `history()` returns a const reference. No persistence, retention limit, serialization, or identity-bound audit contract is defined in the inspected Layer 5 module.
8. The `mission_runner` target links Layer 3, Layer 4, Webots, ArduPilot adapter, and canonical-state handoff libraries, but not `cfr_layer5`; the runner source has no Layer 5 include or call. `cfr_layer5` is separately defined as a library.

### Source and test references

- Layer 5 inputs, outputs, defaults, and history API: [fault_recovery.hpp](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp:21), especially `SignalObservation`, `ActuatorObservation`, `HealthInput`, `ActuatorCommand`, `HealthAssessment`, and `FaultRecoveryMonitor`.
- Layer 5 conversion: [fault_recovery.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/layer5/fault_recovery.cpp:125) (`HealthInput::from_aircraft_state`); signal severity and handling are in [fault_recovery.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/layer5/fault_recovery.cpp:307); allocation and status aggregation are in [fault_recovery.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/layer5/fault_recovery.cpp:410); history is appended at [fault_recovery.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/layer5/fault_recovery.cpp:224) and exposed at [fault_recovery.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/layer5/fault_recovery.cpp:488).
- Canonical envelope type: [canonical_state_handoff.hpp](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/ardupilot/canonical_state_handoff.hpp:9). Producer identity/freshness checks are in [canonical_state_handoff.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp:66), field records in [canonical_state_handoff.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp:82), identity serialization in [canonical_state_handoff.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp:190), and parser identity/evidence handling in [canonical_state_handoff.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp:246).
- Canonical state evidence semantics and 3,000/1,000 ms policy: [CANONICAL_AIRCRAFT_STATE_V2.md](/home/shreevidya-n/fyp/demo/results/CANONICAL_AIRCRAFT_STATE_V2.md:8).
- Three-valued canonical evidence availability: [types.hpp](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/types.hpp:72); Layer 5's two-valued signal availability is in [fault_recovery.hpp](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp:13).
- Layer 4 telemetry fields: [ardupilot_adapter.hpp](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp:105).
- TCS schema/version: [tcs.schema.json](/home/shreevidya-n/fyp/CFR-Validator-main/schemas/tcs.schema.json:1); Layer 3 horizon and TCS type declarations: [trajectory_generator.hpp](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp:41).
- Frozen Layer 3-to-Layer 4 contract boundary: [W3.4.10_WEBOTS_TELEMETRY_PROTOCOL_CONTRACT.md](/home/shreevidya-n/fyp/demo/results/W3.4.10_WEBOTS_TELEMETRY_PROTOCOL_CONTRACT.md:54).
- Production runner build/link boundary: [CMakeLists.txt](/home/shreevidya-n/fyp/CFR-Validator-main/CMakeLists.txt:57); standalone Layer 5 library target: [src/CMakeLists.txt](/home/shreevidya-n/fyp/CFR-Validator-main/src/CMakeLists.txt:41); production path source: [mission_runner.cpp](/home/shreevidya-n/fyp/demo/backend/mission_runner.cpp:1).
- Existing fault tests: [test_layer5_fault_recovery.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp:90), including missing/stale/invalid inputs, caller-marked criticality, unavailable actuator assumptions, and history events. No empty-input case was found.
- Existing AircraftState tests: [test_layer5_aircraft_state_integration.cpp](/home/shreevidya-n/fyp/CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp:30), including stale state with `recovery_established == true`.

No material contradiction with the previous integration design was found. The refinements above make explicit that canonical conversion sets `required` for recognized navigation fields but does not set their `critical` flag, and that missing expected entries are separately warning-level. No new mandatory signal list or safety policy is inferred here.

## Decision register

### D1 — Layer 5 runtime authority

| Field | Description |
|---|---|
| **Decision ID** | D1 |
| **Question** | Is Layer 5 strictly diagnostic/advisory, or may it participate in runtime safety decisions? |
| **Existing behavior** | Layer 5 is a separately built library and is not linked or called by `mission_runner`. `HealthAssessment::simulation_only` defaults to true. `ActuatorCommand` is documented as a normalized simulated suggestion never sent to a controller. No current Layer 5 output influences mission execution. |
| **Evidence-backed current implementation** | The monitor emits fault/status/recovery assessments and simulated allocation suggestions, but no production consumer exists. Current Layer 2 validation, Layer 3/TCS validation, and Layer 4 adapter/safety behavior form the production path. |
| **Evidence** | `fault_recovery.hpp`: `HealthAssessment`, `ActuatorCommand`; `mission_runner` target link list in `CFR-Validator-main/CMakeLists.txt`; standalone `cfr_layer5` target in `CFR-Validator-main/src/CMakeLists.txt`; `mission_runner.cpp`. |
| **Safety implications** | Diagnostic-only use limits outputs to observation/reporting. Advisory use could affect operator decisions and requires clear labeling and provenance. Runtime participation could inhibit or permit operations and therefore requires explicit authority, defined input completeness, failure behavior, independent Layer 2–4 gates, and separate review. None of these choices implies authority to command actuators. Layer 2, Layer 3/TCS v2.0, and Layer 4 gates must retain their existing authority unless separately changed through an approved process. |
| **Approved policy** | `ADVISORY_ONLY`. Layer 5 may receive validated aircraft-health information, classify detected faults, calculate recovery assessments, produce recovery-state and scalar allocation recommendations, and report unavailable, invalid, or insufficient health evidence. Outputs remain informational and distinguishable from executable commands. |
| **Approved authority boundary** | Layer 5 shall not issue actuator commands, directly modify flight-control outputs, override Layer 2/3/4 validation, bypass TCS v2.0, authorize mission execution, change flight modes, arm or activate the aircraft, or convert an allocation recommendation into an executable control command. Existing mission validation and execution responsibilities remain unchanged. A fault or recovery recommendation cannot independently authorize a mission or flight-control action. |
| **Approved failure behavior boundary** | Empty, invalid, stale, or insufficient health information must not be presented as an unsubstantiated healthy assessment. Exact handling follows approved D3 and D4 policies plus their unresolved technical specifications; approval does not change current behavior. |
| **Acceptance criteria** | (1) Layer 5 cannot issue actuator commands. (2) It cannot bypass existing mission validation. (3) It cannot modify TCS v2.0. (4) Recommendations remain distinguishable from executable commands. (5) Invalid or unavailable health is not silently interpreted as healthy. (6) Tests prove Layer 5 outputs cannot independently authorize mission execution. (7) Existing Layer 2–4 contracts and safety gates remain unchanged. |
| **Approval scope** | Initial Layer 5 implementation only. |
| **Owner approval** | `APPROVED` |
| **Implementation status** | `NOT_AUTHORIZED` (`NOT_GRANTED`) |

### D2 — Aircraft-health assessment authority

| Field | Description |
|---|---|
| **Decision ID** | D2 |
| **Question** | Which component owns validated aircraft observation, and which component performs fault assessment? |
| **Existing behavior** | Layer 4 collects observed telemetry and canonicalizes selected navigation/vehicle fields with identity, freshness, units/reference, and field provenance. Layer 5 classifies supplied signal observations and caller-supplied actuator assumptions; it does not acquire telemetry itself. |
| **Evidence-backed current implementation** | Canonical telemetry is observed state, not a complete determination of physical aircraft health. Layer 5 classifications are inferences made from supplied observations and thresholds/criticality chosen by the caller. The inspected adapter does not provide actuator-health feedback. Unavailable canonical values carry no numeric value; direct Layer 5 signal provenance is not required to be nonempty by `assess()`. |
| **Evidence** | Canonical v2 contract; canonical producer/parser; `TelemetrySnapshot`; `HealthInput::from_aircraft_state`; `FaultRecoveryMonitor::assess`; absence of provenance validation in signal validation path. |
| **Safety implications** | Layer 4 telemetry validity is not a complete aircraft-health determination. Layer 5 inferred fault classifications must not be presented as directly measured telemetry or overwrite the canonical state. Unknown/unavailable information must remain distinguishable from healthy observations. Missing/discarded source identity or provenance weakens the ability to bind an assessment to its evidence; the current Layer 5 conversion does not carry the full canonical source envelope, a gap to address only after approval. |
| **Approved policy** | `LAYER4_OBSERVATION_LAYER5_FAULT_ASSESSMENT`. Layer 4 remains the authoritative producer of validated aircraft telemetry and canonical aircraft-state information. Layer 5 consumes approved health-related evidence and performs fault assessment. Layer 5 inferred classifications remain distinguishable from directly observed telemetry. |
| **Approved responsibility split** | **Layer 4:** acquire telemetry; validate it; preserve timestamps, validity, and source provenance; produce canonical aircraft-state information. **Layer 5:** evaluate supplied health signals; identify/classify faults; produce recovery assessments and allocation recommendations; report insufficient or unavailable evidence. Layer 5 must not silently rewrite canonical state or claim an inferred classification is directly measured telemetry. |
| **Approved unknown-information boundary** | Unavailable or unknown telemetry remains distinct from healthy observation. Layer 5 must not independently promote unknown health information to healthy status. Detailed treatment of empty, incomplete, stale, and invalid evidence is specified by D3. |
| **Acceptance criteria** | (1) Layer 4 remains the producer of canonical aircraft-state information. (2) Layer 5 assessments retain their identity as derived assessments. (3) Observed telemetry and inferred health are distinguishable. (4) Source identity and telemetry provenance are not silently discarded. (5) Unknown information cannot silently become healthy information. (6) Layer 5 cannot overwrite Layer 4 canonical state. (7) Existing Layer 2–4 contracts remain unchanged. (8) Tests verify separation between observed state and inferred fault assessment. |
| **Approval scope** | Initial Layer 5 implementation only. |
| **Owner approval** | `APPROVED` |
| **Implementation status** | `NOT_AUTHORIZED` (`NOT_GRANTED`) |

### D3 — Empty, incomplete, and stale health input

| Field | Description |
|---|---|
| **Decision ID** | D3 |
| **Question** | What must Layer 5 do when health information is empty, incomplete, invalid, stale, unavailable, or has unknown provenance? |
| **Existing behavior** | `HealthAssessment` defaults to `NORMAL` and `recovery_established=true`. `assess()` does not require a nonempty expected-signal or observation collection. Therefore, an empty `HealthInput` with no requests can return `NORMAL` and `recovery_established=true`. Missing expected signals are reported; unavailable, invalid, non-finite, stale/future-dated, and out-of-range observations are classified. Structural input errors throw. Signal provenance is copied but not required/validated by the monitor. |
| **Evidence-backed current implementation** | Sensor faults do not by themselves set `recovery_established=false`; that flag is cleared for infeasible requested objectives or an active critical fault. For a required sensor fault with warning severity and no infeasible objective, state can be `DEGRADED` while recovery remains established. Existing stale-state integration test asserts this behavior. |
| **Evidence** | `HealthAssessment` defaults; `assess()` initialization/validation/status aggregation; `test_layer5_aircraft_state_integration.cpp` stale-state test; fault tests for missing, stale, invalid, unavailable; no empty-input test. |
| **Safety implications** | Empty input can appear success-shaped; missing expected IDs may be missed if the expected set is incomplete; stale or unknown source evidence can lead to degraded status without blocking recovery. The current result fields must not be interpreted as runtime authorization. |
| **Approved policy** | `FAIL_SAFE_HEALTH_ASSESSMENT`. |
| **Approved requirements** | (1) Empty input must never produce a `NORMAL` health assessment. (2) Incomplete input is assessed only to the extent supported by available evidence, and missing required signals are reported. (3) Stale input is not treated as current healthy evidence. (4) Invalid evidence is rejected and its reason is recorded. (5) Mixed-quality input preserves distinctions between valid, unavailable, stale, and invalid signals. (6) Previously established recovery must not automatically remain established when current evidence no longer supports it. |
| **Acceptance criteria** | Tests verify all six approved requirements: empty input is not `NORMAL`; incomplete input reports missing required signals and does not infer unsupported evidence; stale data is not treated as current healthy evidence; invalid evidence is rejected with a recorded reason; mixed-quality signal states remain distinguishable; and recovery status is re-evaluated when current evidence no longer supports it. |
| **Approval scope** | Initial Layer 5 implementation only. |
| **Owner approval** | `APPROVED` |
| **Implementation status** | `NOT_AUTHORIZED` (`NOT_GRANTED`) |

### D4 — Required-signal criticality

| Field | Description |
|---|---|
| **Decision ID** | D4 |
| **Question** | Which signals are mandatory, and which fault conditions must be classified as critical rather than warnings? |
| **Existing behavior** | `SignalObservation::required` and `SignalObservation::critical` are independent booleans. Missing expected signals and required unavailable observations are faulted. Sensor fault severity is selected by `critical` (`CRITICAL` when true, otherwise `WARNING`). Canonical v2 conversion marks recognized navigation fields required but does not set `critical`; both booleans otherwise retain defaults. The legacy conversion marks its scalar navigation fields required but also leaves `critical=false`. |
| **Evidence-backed current implementation** | An active critical fault clears `recovery_established` and sets `CRITICAL`; warning sensor faults can result in `DEGRADED` while recovery remains established. `required` alone does not elevate sensor faults to critical. No project-approved mandatory-signal/criticality matrix was found in the inspected contracts. |
| **Evidence** | `SignalObservation` in `fault_recovery.hpp`; canonical and legacy conversion in `fault_recovery.cpp`; severity selection and missing-signal logic in `assess()`; `MissingRequiredSensorIsReported` and `CriticalSensorFaultEscalatesOperatingState` tests. |
| **Safety implications** | Caller defaults can understate risk if a signal requiring critical handling is not marked critical. Automatically making every required signal critical would also invent a policy and could overstate the severity of expected outages. No mandatory signal list is established by this record. |
| **Approved policy** | `EXPLICIT_PER_SIGNAL_CRITICALITY`. |
| **Approved requirements** | (1) Every Layer 5 health signal has explicitly defined criticality. (2) Requiredness and criticality are separate properties. (3) Criticality must not silently default to warning. (4) Callers cannot arbitrarily override defined signal criticality. (5) Critical faults produce an appropriately degraded or fault assessment. (6) Warning-level faults remain distinguishable from critical faults. (7) Unclassified signals cannot silently be treated as healthy. (8) Signal definitions and criticality are covered by deterministic tests. |
| **Mapping requiring owner review** | The exact signal-to-criticality mapping remains unapproved and requires explicit project-owner review before implementation. This approval does not establish a signal mapping or mandatory-signal list. |
| **Acceptance criteria** | Deterministic tests verify that every owner-reviewed signal definition has explicit criticality; requiredness remains separate; criticality cannot silently default to warning or be arbitrarily overridden by callers; critical faults yield the approved degraded/fault assessment; warning and critical faults remain distinguishable; unclassified signals are not treated as healthy; and signal definitions/criticality are covered by repeatable tests. |
| **Approval scope** | Initial Layer 5 implementation only. |
| **Owner approval** | `APPROVED` |
| **Implementation status** | `NOT_AUTHORIZED` (`NOT_GRANTED`) |

### D5 — Actuator-health evidence and recovery allocation authority

| Field | Description |
|---|---|
| **Decision ID** | D5 |
| **Question** | What evidence establishes actuator availability and health, and may Layer 5 allocation results ever influence real control outputs? |
| **Existing behavior** | `ActuatorObservation` accepts availability, optional effectiveness, command limits, timestamp, freshness limit, and provenance from its caller. Allocation considers only supplied available, fresh, positive effectiveness and produces simulated normalized command suggestions. Unavailable feedback is recorded and excluded from allocation; tests verify an unavailable actuator is not used. |
| **Evidence-backed current implementation** | The inspected Layer 4 ArduPilot adapter contains vehicle/navigation/environment telemetry but no measured actuator position/output/health/effectiveness acquisition path. Commanded/requested effort is not measured feedback. Layer 5 effectiveness and availability are assumptions supplied to the monitor. The `ActuatorCommand` API comment explicitly says suggestions are never sent to a controller. |
| **Evidence** | `ActuatorObservation`, `ActuatorCommand`, and `AllocationResult` in `fault_recovery.hpp`; allocator and actuator-status handling in `fault_recovery.cpp`; `UnavailableActuatorFeedbackIsNotInvented` test; adapter `TelemetrySnapshot` in `ardupilot_adapter.hpp`; no actuator telemetry fields/path in the inspected adapter. |
| **Safety implications** | An assumed effectiveness value does not establish physical actuator health or response. An allocation suggestion is not a controller command or closed-loop control result. Treating commanded effort as measured health would be a category error. Connecting allocation to real outputs would be a separate safety-critical behavior change and is not authorized here. |
| **Approved policy** | `MEASURED_FEEDBACK_REQUIRED_ADVISORY_ALLOCATION`. |
| **Approved requirements** | (1) Commanded actuator effort alone cannot establish actuator health. (2) Verified healthy actuator status requires trustworthy measured feedback. (3) Unavailable feedback remains `UNKNOWN` or `UNAVAILABLE`. (4) Invalid or stale feedback cannot establish healthy actuator status. (5) Layer 5 may calculate and report scalar allocation recommendations. (6) Layer 5 must not issue actuator commands or directly modify flight-control outputs. (7) Allocation recommendations must communicate evidence limitations. (8) Deterministic tests cover commanded-only, measured, missing, stale, and invalid feedback. |
| **Evidence limitation** | No measured actuator feedback interface or acquisition path was identified in the inspected repository. This decision does not introduce an interface or claim that measured feedback exists. |
| **Acceptance criteria** | Deterministic tests demonstrate that commanded-only information cannot establish healthy status; measured feedback can support that status only when its approved trust criteria are met; missing feedback remains unknown/unavailable; stale and invalid feedback do not establish healthy status; scalar recommendations communicate their evidence limitations; and Layer 5 has no actuator-command or flight-control-output path. |
| **Approval scope** | Initial Layer 5 implementation only. |
| **Owner approval** | `APPROVED` |
| **Implementation status** | `NOT_AUTHORIZED` (`NOT_GRANTED`) |

### D6 — Fault-history persistence and auditability

| Field | Description |
|---|---|
| **Decision ID** | D6 |
| **Question** | What persistence, retention, provenance, and audit requirements apply to fault and recovery history? |
| **Existing behavior** | The monitor stores `RecoveryEvent` records in a process-local vector. Fault detection/update/resolution, assessments, recovery decisions, state transitions, and changed allocations append events. The vector is exposed by const reference. There is no persistence, serialization contract, retention bound, startup recovery, durable provenance binding, or audit export in the inspected module. |
| **Evidence-backed current implementation** | History lifetime is the `FaultRecoveryMonitor` instance lifetime; process restart loses it. The vector is unbounded in the inspected implementation. Event records contain event type, timestamp, and detail string, but no structured snapshot/vehicle identity field. |
| **Evidence** | `RecoveryEvent` and `FaultRecoveryMonitor::history()` in `fault_recovery.hpp`; append sites in `fault_recovery.cpp`; tests that inspect event types in `test_layer5_fault_recovery.cpp`. |
| **Safety implications** | If history is required for safety review, incident reconstruction, or regulatory audit, in-memory-only history is insufficient. Adding persistence without requirements risks retaining unnecessary data or producing incomplete/untrusted records. |
| **Approved policy** | `BOUNDED_AUDITABLE_FAULT_HISTORY`. |
| **Approved requirements** | (1) Record timestamped fault assessments. (2) Preserve fault classification and severity. (3) Preserve source evidence, signal validity, and provenance where available. (4) Record recovery-state transitions. (5) Record allocation recommendations and their evidence limitations. (6) Maintain bounded history with an explicitly defined retention policy. (7) Report history loss, truncation, and unavailable records explicitly. (8) Missing historical records must never be interpreted as proof of healthy operation. (9) Provide deterministic tests for persistence, retention, ordering, and history loss. |
| **Owner review required** | Storage technology, capacity limits, retention duration, persistence, and recovery semantics remain open for owner/technical review. No storage choice or retention period is established. |
| **Acceptance criteria** | Deterministic tests verify timestamped assessments, classification/severity and available source evidence, recovery transitions, allocation recommendations with evidence limitations, bounded retention under the owner-approved policy, explicit reporting of loss/truncation/unavailable records, no healthy inference from missing history, and persistence/ordering behavior. |
| **Approval scope** | Initial Layer 5 implementation only. |
| **Owner approval** | `APPROVED` |
| **Implementation status** | `NOT_AUTHORIZED` (`NOT_GRANTED`) |

## Dependencies and proposed future sequence

Policy approval is complete, but implementation remains unauthorized until unresolved technical prerequisites are addressed and a separate authorization is granted. Dependencies:

- **D1 is the top-level gate:** it defines whether Layer 5 output can have any operational consequence and therefore constrains every later contract.
- **D2 depends on D1:** the authoritative assessor and the difference between observation, inference, and authorization depend on the approved role.
- **D3 depends on D1 and D2:** missing/stale handling must be defined for a known consumer and authority.
- **D4 depends on D2 and D3:** required signals and criticality need an assessor, data meaning, and an approved failure policy.
- **D5 depends on D1 and D2, and interacts with D4:** allocation authority, actuator evidence, and severity cannot be safely specified without the runtime boundary and health authority.
- **D6 depends on D1 and D2:** audit obligations, identity binding, and retention depend on the status and use of assessments.

Proposed sequence, subject to owner approval:

1. Design and review the Layer 4-to-Layer 5 data contract and evidence-preserving handoff (D1-D2).
2. Resolve D4 signal registry and exact signal-to-criticality mapping; approval of D4 does not choose this mapping.
3. Establish a trustworthy measured actuator-feedback interface and trust criteria (D5); none is identified in current source.
4. Resolve D6 storage, capacity, retention, persistence, and recovery semantics.
5. Define deterministic tests and integrate the advisory-only side path without changing Layer 2-4 behavior or frozen contracts.
6. Obtain separate implementation authorization before any production code or test changes.

## Final status

All six decisions are **`APPROVED`** for the initial Layer 5 implementation scope only. All six retain **`NOT_AUTHORIZED`** implementation status and **`NOT_GRANTED`** implementation authorization until remaining technical prerequisites are resolved and implementation is separately authorized. This approval does not alter current Layer 5 behavior, claim five-layer integration, or authorize actuator/control use.

**Final verdict: `OWNER_POLICIES_APPROVED_IMPLEMENTATION_NOT_AUTHORIZED`.**
