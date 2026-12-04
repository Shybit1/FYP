# Layer 5 Requirements-to-Implementation Traceability Audit

## Verdict

**`TRACEABILITY_COMPLETE_WITH_BLOCKERS`**

All **51** approved requirements across D1–D6 have an individual traceability entry. Current implementation is not equivalent to compliance: **4 EXISTING**, **32 PARTIALLY_IMPLEMENTED**, **2 IMPLEMENTABLE**, and **13 BLOCKED**. D1–D6 are approved for the initial Layer 5 scope, but implementation authorization remains **`NOT_GRANTED`**. Five-layer system acceptance is **`NOT_ESTABLISHED`**.

The audit is offline and documentation-only. It does not modify production behavior, tests, contracts, schemas, CMake, or the PRD24 verifier.

## Architecture verified in source

```text
Current production path:
Layer 1 CFR -> Layer 2 validation -> Layer 3 trajectory/TCS v2.0
             -> Layer 4 adapter/safety/execution -> runner result

Current Layer 4 state path:
Layer 4 telemetry -> canonical_aircraft_state.v2 -> runner can read as input

Current Layer 5:
separate cfr_layer5 library + direct tests; no mission_runner link/call

Approved target (not implemented):
validated immutable Layer 4 evidence -> read-only Layer 5 assessment
                                     -> distinct scalar advisory
                                     -> bounded auditable history
No edge from Layer 5 to validation, mission authorization, dispatch,
actuator commands, flight modes, or flight-control outputs.
```

Source verification: `mission_runner` links Layer 3/4, Webots, ArduPilot, and canonical-state handoff, but not `cfr_layer5`; the runner has no Layer 5 include/call. Layer 5 is a separately defined target. The current runner consumes canonical input before Layer 2 validation, then performs Layer 3 generation and Layer 4 paths. Any future side path must not alter/reorder those decisions.

Prior evidence cross-checked against source: [Layer 5 implementation report](./LAYER_5_IMPLEMENTATION_REPORT.md), [five-layer readiness report](./FIVE_LAYER_INTEGRATION_READINESS_REPORT.md), [runtime integration contract design](./FIVE_LAYER_RUNTIME_INTEGRATION_CONTRACT_DESIGN_20261111.md), [runtime integration implementation plan](./FIVE_LAYER_RUNTIME_INTEGRATION_IMPLEMENTATION_PLAN_20261111.md), and [implementation-plan readiness audit](./FIVE_LAYER_IMPLEMENTATION_PLAN_READINESS_AUDIT_20261111.md). Historical CTest claims remain conflicting; they are not treated as current full-regression evidence.

## Requirement traceability matrix

`H` = [Layer 5 API/implementation](../../CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp), [fault_recovery.cpp](../../CFR-Validator-main/src/layer5/fault_recovery.cpp), and Layer 5 fault tests below. `I` = [Layer 5 AircraftState integration tests](../../CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp). `C` = [canonical handoff interface](../../CFR-Validator-main/include/cfr_validator/ardupilot/canonical_state_handoff.hpp), [producer/parser](../../CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp), and [canonical v2 contract](./CANONICAL_AIRCRAFT_STATE_V2.md). `A` = [ArduPilot adapter telemetry](../../CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp) and its implementation. `R` = [mission_runner](../backend/mission_runner.cpp), [top-level CMake](../../CFR-Validator-main/CMakeLists.txt), and [library CMake](../../CFR-Validator-main/src/CMakeLists.txt). `F` = Layer 5 history API/append sites and tests. All tests named below were found in source; only the two focused targets listed under verification were run for this audit.

| ID | Approved requirement | Existing implementation / tests | Gap and prerequisite | Class | Recommended next action |
|---|---|---|---|---|---|
| D1.1 | Consume validated aircraft-health information. | H validates `AircraftState`; I tests conversion. No production consumer. | Full canonical envelope is omitted; design immutable wrapper. | PARTIALLY_IMPLEMENTED | Design/test Layer 5-only envelope wrapper. |
| D1.2 | Classify faults. | H fault categories/severity; missing, stale, invalid and critical tests. | Runtime criticality mapping remains open under D4. | EXISTING | Preserve capability; bind to approved D4 registry later. |
| D1.3 | Assess recovery conditions. | H produces state/feasibility/recovery result. | Existing stale/warning behavior conflicts with D3.6. | EXISTING | Rework transitions only under approved D3 semantics. |
| D1.4 | Calculate scalar allocation recommendations. | H provides requested/achieved scalars and per-actuator suggestions. | No scalar-only advisory type; output contains command-shaped values. | PARTIALLY_IMPLEMENTED | Define a separate non-executable scalar result. |
| D1.5 | Report insufficient or unreliable evidence. | H status/fault/unavailable/unresolved fields. | No unified typed quality/provenance report. | PARTIALLY_IMPLEMENTED | Define evidence quality states and mixed-quality tests. |
| D1.6 | Never issue actuator commands. | H suggestions are simulation-only; R has no consumer. | Command-shaped API is not structurally excluded; no negative integration test. | PARTIALLY_IMPLEMENTED | Keep `ActuatorCommand` out of production-facing API; test boundary. |
| D1.7 | Never directly modify flight-control outputs. | R/H show no current path. | No integration test for output immutability. | PARTIALLY_IMPLEMENTED | Test identical outputs with advisory absent/successful/faulted. |
| D1.8 | Never override Layers 2, 3 or 4. | R does not link/call Layer 5. | No integrated authority-separation test. | PARTIALLY_IMPLEMENTED | Compare Layer 2–4 outcomes across Layer 5 result states. |
| D1.9 | Never bypass existing validation gates. | R has no Layer 5 branch. | Future-call negative/error cases not tested. | PARTIALLY_IMPLEMENTED | Prove Layer 5 errors cannot reach or skip dispatch gates. |
| D1.10 | Never modify TCS v2.0. | Layer 5 is separate; TCS remains Layer 3-owned. | No integration differential regression. | PARTIALLY_IMPLEMENTED | Compare exact TCS fixture/output before and after advisory path. |
| D1.11 | Never authorize mission execution. | R has no Layer 5 authorization path. | No test proves all advisory states leave authorization unchanged. | PARTIALLY_IMPLEMENTED | Add negative runner authorization tests. |
| D1.12 | Never arm or activate the aircraft. | R/H show no Layer 5 control path. | No dependency/interface prohibition test. | PARTIALLY_IMPLEMENTED | Assert no arm/activation API dependency or call. |
| D1.13 | Never change aircraft flight modes. | No Layer 5 mode-control path found in R/A. | No explicit dependency check. | PARTIALLY_IMPLEMENTED | Test/build-check absence of mode-control interface. |
| D1.14 | Keep recommendations distinguishable from executable commands. | H has `simulation_only`, separate result types and a command comment. | Current suggestions remain command-shaped. | PARTIALLY_IMPLEMENTED | Version a scalar-only advisory schema without command fields. |
| D1.15 | Keep existing Layer 2–4 contracts and safety gates unchanged. | No Layer 5 production integration; current boundaries are separate. | Future integration lacks regression proof. | PARTIALLY_IMPLEMENTED | Keep frozen-contract fixtures and established checks. |
| D2.1 | Layer 4 remains authoritative producer of validated telemetry and canonical state. | C/A producer/parser and telemetry snapshot exist. | No Layer 4-to-Layer 5 runtime handoff test. | PARTIALLY_IMPLEMENTED | Preserve ownership; test only validated input reaches wrapper. |
| D2.2 | Layer 5 consumes that evidence for independent fault/recovery assessment. | H/I assess supplied state/input. | No canonical envelope integration or runner call. | PARTIALLY_IMPLEMENTED | Add read-only side path after canonical validation. |
| D2.3 | Separate directly observed telemetry from inferred health. | H has provenance and derived statuses/faults. | No explicit observed/derived contract bound to full source identity. | PARTIALLY_IMPLEMENTED | Specify and test distinct observed and derived fields. |
| D2.4 | Layer 5 cannot rewrite canonical aircraft state. | H converter takes `const AircraftState&` and creates a separate input. | No integrated mutation test. | PARTIALLY_IMPLEMENTED | Assert canonical snapshot unchanged for every Layer 5 outcome. |
| D2.5 | Unknown/unavailable evidence is not silently healthy. | H represents unavailable; C `NOT_APPLICABLE` collapses to unavailable; empty input can default `NORMAL`. | Empty success-shaped behavior and lossy availability mapping. | PARTIALLY_IMPLEMENTED | Test empty/unknown/unavailable/NOT_APPLICABLE distinctions. |
| D3.1 | Empty input never produces `NORMAL`. | H accepts empty input; no empty-input test; defaults can remain `NORMAL`. | Direct behavior defect; approved policy is sufficient to define outcome. | IMPLEMENTABLE | Return deterministic insufficient/non-NORMAL status; add test. |
| D3.2 | Incomplete input is assessed only as supported and reports missing required signals. | H reports missing expected IDs; `MissingRequiredSensorIsReported`. | Required set is caller-supplied; needs an approved signal registry. | PARTIALLY_IMPLEMENTED | Add registry-driven completeness tests after D4 registry review. |
| D3.3 | Stale input is not current healthy evidence. | H detects stale; I asserts `DEGRADED`. | Stale state can retain `recovery_established=true`; time domain unclear. | PARTIALLY_IMPLEMENTED | Test stale evidence cannot sustain current healthy/recovery result. |
| D3.4 | Reject invalid evidence and record the reason. | H creates invalid faults; structural errors throw. | No consistent typed reason result; branch coverage incomplete. | PARTIALLY_IMPLEMENTED | Test invalid value and structural rejection reason paths. |
| D3.5 | Preserve valid/unavailable/stale/invalid distinctions in mixed-quality input. | H has distinct statuses. | No mixed four-quality mapping/aggregation test. | PARTIALLY_IMPLEMENTED | Add deterministic mixed-quality fixture and provenance assertions. |
| D3.6 | Withdraw prior recovery when current evidence no longer supports it. | I stale test explicitly leaves recovery established. | Existing behavior contradicts approved transition rule. | IMPLEMENTABLE | Implement evidence-based reassessment; test healthy-to-stale/invalid/unavailable. |
| D4.1 | Every health signal has explicit criticality. | H `critical` defaults false; no registry. | Exact mapping has not been owner-reviewed. | BLOCKED | Obtain explicit mapping approval before registry work. |
| D4.2 | Keep requiredness and criticality separate. | H stores independent booleans. | Registry behavior and deterministic separation tests absent. | PARTIALLY_IMPLEMENTED | Preserve distinct properties; add table-driven tests. |
| D4.3 | Criticality never silently defaults to warning. | H defaults `critical=false`; severity falls back to WARNING. | Needs explicit mapping and fail-explicit lookup. | BLOCKED | Require registered criticality for every signal. |
| D4.4 | Callers cannot arbitrarily override criticality. | Caller directly controls `SignalObservation.critical`. | No authoritative immutable signal definition. | BLOCKED | Move severity assignment to approved registry. |
| D4.5 | Critical faults yield an appropriately degraded/fault assessment. | H escalates caller-marked critical fault; critical test exists. | Expected result depends on unresolved mapping. | PARTIALLY_IMPLEMENTED | Verify each owner-approved critical mapping in tests. |
| D4.6 | Keep warning and critical faults distinguishable. | H severity enum/state aggregation; warning and critical tests exist. | Current tests do not cover a full registry. | EXISTING | Retain and expand coverage after mapping approval. |
| D4.7 | Unclassified signals cannot silently be healthy. | H can mark a valid in-range ad hoc signal HEALTHY. | No registry/unknown-signal rejection. | BLOCKED | Approve inventory and define unknown-signal result. |
| D4.8 | Cover signal definitions/criticality in deterministic tests. | Caller-selected criticality test only. | No approved mapping to drive exhaustive tests. | BLOCKED | Add table-driven tests after mapping approval. |
| D5.1 | Commanded effort alone cannot establish actuator health. | H accepts health/effectiveness assumptions, not measured commanded response. | No commanded-only negative test or evidence-kind distinction. | PARTIALLY_IMPLEMENTED | Add commanded-only case after evidence contract design. |
| D5.2 | Verified healthy actuator status requires trustworthy measured feedback. | A exposes no measured actuator feedback path. | Interface, source identity, trust and validation absent. | BLOCKED | Identify/approve real source; do not infer telemetry. |
| D5.3 | Unavailable feedback remains UNKNOWN/UNAVAILABLE. | H returns UNAVAILABLE; `UnavailableActuatorFeedbackIsNotInvented`. | UNKNOWN enum absent; source truth is caller supplied. | EXISTING | Preserve no-inference result; test through handoff. |
| D5.4 | Invalid/stale feedback cannot establish healthy actuator status. | H excludes stale actuator from allocation; invalid effectiveness throws. | No measured source and focused branch tests incomplete. | PARTIALLY_IMPLEMENTED | Test stale, invalid, future-dated, non-finite measured values. |
| D5.5 | Layer 5 may report scalar allocation recommendations. | H reports scalar efforts and per-actuator suggestions. | No scalar-only advisory output. | PARTIALLY_IMPLEMENTED | Define non-command recommendation and evidence fields. |
| D5.6 | No actuator commands or flight-control output changes. | H suggestions are simulated; R has no consumer. | Public API is command-shaped; no integrated negative tests. | PARTIALLY_IMPLEMENTED | Exclude commands from adapter and assert output immutability. |
| D5.7 | Recommendations communicate evidence limitations. | H has feasibility explanations. | No structured evidence-limit/coverage fields. | PARTIALLY_IMPLEMENTED | Attach evidence quality and limitations to each scalar result. |
| D5.8 | Test commanded-only, measured, missing, stale and invalid feedback. | H tests unavailable assumptions; no measured source fixture. | Cannot establish measured case absent a real interface. | BLOCKED | Create matrix after source/interface and trust criteria approved. |
| D6.1 | Record timestamped fault assessments. | F appends timestamped in-memory assessment events. | Not durable or identity-bound. | PARTIALLY_IMPLEMENTED | Add structured persisted records after schema approval. |
| D6.2 | Preserve fault classification and severity. | Fault has category/severity; history uses detail strings. | No structured history serialization/fidelity. | PARTIALLY_IMPLEMENTED | Persist typed fields and test reload fidelity. |
| D6.3 | Preserve source evidence, validity and provenance where available. | H status carries validity/provenance; F event does not. | Canonical envelope is partially lost; no audit record binding. | BLOCKED | Design provenance-bound history record after D2/D6 design. |
| D6.4 | Record recovery-state transitions. | F appends `STATE_TRANSITION`; `FaultsResolveAndTransitionsAreLogged`. | Process-local only; no restart persistence. | PARTIALLY_IMPLEMENTED | Persist transitions and test ordering/reload. |
| D6.5 | Record allocation recommendations and evidence limitations. | F records command-change details; no evidence limitations. | Scalar advisory type and structured history absent. | BLOCKED | Define D5 result then persist recommendation and evidence fields. |
| D6.6 | Maintain bounded history with explicit retention. | F is an unbounded process-local vector. | Duration, capacity and storage unresolved. | BLOCKED | Owner/technical review; do not select policy here. |
| D6.7 | Explicitly report history loss/truncation/unavailability. | No such status found. | No integrity/completeness contract. | BLOCKED | Define loss semantics and deterministic reporting tests. |
| D6.8 | Missing history never means healthy operation. | No history-availability contract exists. | Consumers cannot distinguish no faults from absent records. | BLOCKED | Make missing/incomplete history distinct from health result. |
| D6.9 | Deterministically test persistence, retention, ordering and history loss. | Existing test covers in-memory transitions only. | Storage and recovery semantics unresolved. | BLOCKED | Add storage adapter tests after D6 choices are approved. |

Every matrix entry is also represented with full fields in [the JSON audit](./FIVE_LAYER_REQUIREMENTS_TRACEABILITY_AUDIT_20261112.json), including current implementation, evidence references, gap/prerequisite, classification, authorization, and recommended action.

## Canonical-state handoff audit

The canonical v2 producer/parser validates identity and field evidence, documents 3,000 ms per-field freshness and a 1,000 ms maximum skew among required fields, and retains field timestamps, source IDs, provenance, units/reference, and unavailable reasons. Layer 5's current `HealthInput::from_aircraft_state` accepts only `AircraftState`; it does not receive the full envelope.

`CanonicalAircraftStateInput` retains `state`, `vehicle_type`, `source_host`, and `source_port`. The serialized envelope also has autopilot, system, and component identity, validated by the parser but not retained in that input struct. Field `source_id` partly carries system/component information; autopilot and endpoint identity are not bound to `HealthInput`. Layer 5 conversion also reduces canonical availability to AVAILABLE/UNAVAILABLE, maps NOT_APPLICABLE to UNAVAILABLE, and sets Layer 5 validity to VALID for converted canonical observations. Thus unavailable reason/status fidelity is incomplete. `now_ms` has no declared clock domain; epoch-millisecond evidence and freshness/skew must be bound to the exact snapshot and assessment time.

**Safe design direction:** a new Layer 5-only immutable wrapper should bind the complete already-validated canonical envelope to mapped per-field observations, preserving all source identity, timestamp, validity, availability, provenance, and reason fields. Do not modify or weaken the Layer 4 contract.

## Health and recovery behavior

Current code distinguishes missing, unavailable, invalid, stale, and out-of-range sensor results, but empty input can return default NORMAL and `recovery_established=true`. Incomplete detection depends on caller-provided expected IDs. Structural errors throw `invalid_argument`; observation faults record descriptions. A stale AircraftState test expects DEGRADED while recovery remains established. Mixed-quality input does not have a test covering all approved categories together. D3 therefore has a direct empty-input defect, a recovery-transition defect, and incomplete coverage; requirements are not satisfied by the existence of the relevant enum values alone.

## D4 criticality proposal — `PROPOSED_NOT_APPROVED`

This is a review proposal only, not a decision or implementation mapping. The exact mapping must receive explicit owner review. It adds no thresholds or validity rules.

| Signal group found in source | Proposed criticality | Basis / reservation |
|---|---|---|
| `latitude_deg`, `longitude_deg`, `altitude_amsl_m`, N/E/D velocity, `heading_deg_true_north` | CRITICAL | Canonical v2 required navigation fields; proposal only. |
| `pitch_deg`, `roll_deg`, `altitude_agl_m`, `airspeed_mps`, `fuel_remaining_percent`, `energy_state` | WARNING | Optional/auxiliary mapped evidence; missing optional values remain unavailable, not healthy. Proposal only. |
| Actuator measured feedback/effectiveness | UNASSIGNED | No acquisition interface found; do not invent actuator telemetry. |

Requiredness remains a separate property. The proposal does not claim that every optional input is currently produced or that these severity choices are approved.

## D5 actuator-feedback audit

The adapter exposes navigation, attitude, airspeed, energy, fuel, home, estimator and vehicle-state data, but no independently measured actuator position/output/health/effectiveness acquisition path was found. Layer 5 `ActuatorObservation` is caller-supplied; requested allocation is not measured response, and its command suggestions are simulated. Measured actuator-health verification and the measured-feedback portion of D5 are **BLOCKED**.

Prerequisites: identify an actual acquisition source without inventing fields; define measured-versus-commanded semantics, source identity/provenance, validity, time/freshness, trust criteria and failure behavior; obtain separate interface/safety review; then test commanded-only, measured, missing, stale and invalid cases. Until then, UNKNOWN/UNAVAILABLE must not be promoted to healthy.

## D6 persistence alternatives — no selection made

- **Rotated JSONL:** simple append and inspection; atomic writes, rotation, corruption detection and concurrency require design.
- **SQLite:** transactional structured records and indexed queries; schema migration, locking, integrity and retention need design.
- **Bounded in-memory ring:** predictable resource use; does not survive restart and requires explicit loss reporting.

No storage technology, capacity, retention duration, persistence or recovery policy is selected. Existing `history_` is an unbounded process-local vector.

## Mission-runner boundary and safety

The current runner has no Layer 5 dependency. Future integration must be a read-only side path that cannot change Layer 2/3/4 decisions, TCS, runner primary status, mission dispatch, mode, arming, activation, or flight-control outputs. Layer 5 exceptions/unavailability must not enter a success-shaped fallback or alter the primary result. Required negative tests: advisory disabled/enabled/faulted differential runs; unchanged Layer 2–4 and TCS outputs; no call to authorization/dispatch; no actuator/mode/arm API; canonical snapshot immutability; explicit Layer 5 error and unavailable reporting. No PRD24 verifier bypass or Layer 2–4 contract change is permitted.

## Sequence and prerequisites

1. Freeze the approved policy scope and keep implementation unauthorized.
2. Design a Layer 5-only canonical-envelope wrapper and time/provenance contract (D2).
3. Obtain explicit owner review of D4 signal inventory and mapping.
4. Define D3 fail-safe statuses/transitions using existing evidence semantics; do not invent sensor thresholds.
5. Identify and approve an actual measured-actuator source and trust contract (D5), or keep actuator health UNKNOWN/UNAVAILABLE.
6. Resolve D6 record schema, storage, capacity, retention, restart, and loss reporting.
7. Define the scalar-only recommendation and non-interference interface.
8. Seek separate implementation authorization; only then implement in bounded phases.
9. Run offline component/integration/regression tests first. Any SITL activity requires separate authorization and is outside this audit.

## Offline test baseline and limitations

Commands run:

```text
cmake --build /tmp/five-layer-acceptance-20261111 --target layer5_fault_recovery_tests layer5_aircraft_state_integration_tests -j2
PASS

ctest --test-dir /tmp/five-layer-acceptance-20261111 -R '^Layer5(FaultRecovery|AircraftStateIntegration)Tests$' --output-on-failure
PASS: 2/2 CTest targets
```

Historical reports conflict: one records CTest 8/8, another records 9 failures among 100 ArduPilot adapter tests. This remains unresolved; adapter tests use sockets and were not run because network activity is prohibited. No SITL, MAVLink, UDP/TCP, mission transaction, flight, or actuator activity was performed. The two passing Layer 5 targets do not establish end-to-end integration or system acceptance.

## Decision and authorization state

D1 `ADVISORY_ONLY`, D2 `LAYER4_OBSERVATION_LAYER5_FAULT_ASSESSMENT`, D3 `FAIL_SAFE_HEALTH_ASSESSMENT`, D4 `EXPLICIT_PER_SIGNAL_CRITICALITY`, D5 `MEASURED_FEEDBACK_REQUIRED_ADVISORY_ALLOCATION`, and D6 `BOUNDED_AUDITABLE_FAULT_HISTORY` are all approved for the initial implementation scope. D4's exact mapping, D5's measured-feedback interface, and D6's storage/retention semantics remain unresolved. All six implementation statuses remain `NOT_AUTHORIZED`; all implementation authorizations remain `NOT_GRANTED`. The audit does not establish system acceptance.

## Worktree preservation

Initial complete status snapshot: 1,143 entries, SHA-256 `67bf4ec9702726480acd08e249bbf25f6a97e565ae541971aca9649cd0adea26`. Initial staged summary: 295 tracked files, 25,659 insertions, 0 deletions. Initial unstaged summary: 107 tracked files, 14,521 insertions, 695 deletions; 848 untracked entries. Final status: 1,147 entries, SHA-256 `214f828b52dcc250201b7386882a74385a3297ba9b4797241b55bd0813d28237`. Removing only the four new deliverables reproduces the exact initial status (1,143 entries and hash). The two decision registers were already present in the initial dirty status. No production files or tests were changed. This task did not stage or commit; pre-existing staged changes remain untouched.

**Final verdict: `TRACEABILITY_COMPLETE_WITH_BLOCKERS`.**
**Implementation authorization: `NOT_GRANTED`.**
**System acceptance: `NOT_ESTABLISHED`.**
