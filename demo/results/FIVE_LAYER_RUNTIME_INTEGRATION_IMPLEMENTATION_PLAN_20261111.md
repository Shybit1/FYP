# Five-Layer Runtime Integration Implementation Plan

## Executive summary

This plan describes a gated path from the existing standalone Layer 5 module to a future **advisory-only** Layer 4-to-Layer 5 integration. It is a plan, not implementation authorization. All six project-owner decisions D1-D6 remain `PENDING`; every implementation authorization is `NOT_GRANTED`. No pending decision is implemented by this document.

The confirmed production path is Layer 1 CFR construction → Layer 2 validation → Layer 3 adaptation and TCS v2.0 generation → Layer 4 adapter/readiness/execution. `mission_runner` does not link, instantiate, or call `cfr_layer5`. Layer 5 is a separately built C++ fault-assessment and simulated allocation library with no production input/output contract, no Layer 4 consumer, and no persistent history.

Implementation readiness is **NOT READY**. Planning is complete at the outline level, but execution is blocked on owner approval and separate implementation authorization. TCS v2.0 and Layer 2–4 contracts remain frozen. No Layer 5 output may authorize mission execution, override validation, become an actuator command, or alter flight-control outputs. This plan includes no live mission upload, arming, activation, flight command, or current SITL/MAVLink activity. The future isolated-SITL phase is narrowly read-only and requires separate authorization plus the unchanged PRD24 isolation verifier.

## Scope, evidence, and confirmed current behavior

This plan was checked against the current owner decision register, runtime contract design, integration readiness and Layer 5 implementation reports, and the source/build/test/runner paths named below.

### Current data flow

```text
Current production path
=======================
Layer 1 CFR
    -> Layer 2 validation / validated mission plan
    -> Layer 3 adaptation and trajectory generation
    -> TCS v2.0 (frozen; Layer 3 horizon <= 300 s)
    -> Layer 4 adapter, readiness/safety checks, execution boundary
    -> result

Layer 4 telemetry producer
    -> canonical_aircraft_state.v2 envelope
    -> runner may read the canonical file as planning input

Layer 5 today
    Standalone cfr_layer5 library + direct unit tests
    No production runner link/call; no Layer 4 -> Layer 5 runtime handoff
```

```text
Future, proposed advisory-only side path (requires approvals and authorization)
==============================================================================
Validated Layer 4 telemetry + immutable canonical v2 evidence/envelope
    -> Layer 5 intake and evidence-preserving signal mapping
    -> fault assessment / recovery assessment
    -> scalar allocation recommendation (clearly advisory; evidence limitations attached)
    -> bounded audit history

This side path does not modify or gate the independent Layer 1 -> Layer 4 path.
It has no actuator-command or flight-control-output connection.
```

### Source-verified capabilities and gaps

- The top-level `mission_runner` links Layer 3, Layer 4, Webots, ArduPilot, and canonical-state handoff libraries; it does not link `cfr_layer5`. The runner reads a canonical-state input before Layer 2 validation, then proceeds through Layer 2, Layer 3 adaptation/generation, and Layer 4 execution or separately bounded upload/read-only verification modes.
- `cfr_layer5` is a separate target linked to the aircraft-state core. `HealthInput::from_aircraft_state` validates `AircraftState`; for canonical v2 it copies per-field values, availability, timestamps, freshness, source ID, and provenance. The function does not accept or preserve the complete canonical envelope. Canonical `NOT_APPLICABLE` is collapsed to Layer 5 `UNAVAILABLE`.
- Canonical v2 records source identity, field value/unit/reference, observed epoch time, freshness, provenance, and unavailable reasons. Its documented policy is 3,000 ms per-field freshness and 1,000 ms maximum skew among required fields. Layer 5's `now_ms` does not encode a clock domain.
- Layer 5 currently validates supplied input shape and detects missing, unavailable, invalid, non-finite, stale/future, and out-of-range observations. Empty `HealthInput` is not rejected; default results can remain `NORMAL` and `recovery_established=true`. Sensor severity defaults to warning unless the caller sets `critical`; requiredness and criticality are distinct. A stale-state integration test confirms `DEGRADED` can coexist with `recovery_established=true`.
- Layer 5's caller supplies actuator availability/effectiveness. The inspected ArduPilot telemetry path has no measured actuator feedback/effectiveness acquisition. Allocation is a deterministic scalar simulation over assumptions; the current result includes per-actuator normalized simulated suggestions documented as never sent to a controller. Future production-facing output must not turn these into commands.
- `FaultRecoveryMonitor` holds an in-memory, unbounded `std::vector<RecoveryEvent>`; no persistence, retention, serialization, or history-loss contract exists.
- Existing Layer 5 unit tests cover allocation and signal/actuator fault examples. AircraftState tests use direct legacy state fixtures; they do not prove actual Layer 2 → Layer 3 → Layer 4 → Layer 5 integration.
- Historic test reports are not fully consistent: the integration-readiness report records a full 8/8 CTest pass, while the implementation report records an older full-suite run with 9 ArduPilot adapter failures out of 100. A fresh isolated baseline is therefore an explicit Phase 7 exit requirement; neither report is treated as current acceptance evidence.

### Key inspected paths

- Layer 5 API/implementation: `CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp`, `CFR-Validator-main/src/layer5/fault_recovery.cpp`.
- Canonical handoff: `CFR-Validator-main/include/cfr_validator/ardupilot/canonical_state_handoff.hpp`, `CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp`.
- Canonical contract: `demo/results/CANONICAL_AIRCRAFT_STATE_V2.md`.
- Layer 3/TCS: `CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp`, `CFR-Validator-main/src/trajectory_generator.cpp`, `CFR-Validator-main/schemas/tcs.schema.json`.
- Adapter telemetry: `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`, `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`.
- Runner/build: `demo/backend/mission_runner.cpp`, `CFR-Validator-main/CMakeLists.txt`, `CFR-Validator-main/src/CMakeLists.txt`.
- Tests: `CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp`, `CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp`, their CMake target registrations, and Layer 1–4 test suites.
- Decision/design evidence: `demo/results/FIVE_LAYER_PROJECT_OWNER_DECISIONS_20261111.{md,json}`, `demo/results/FIVE_LAYER_RUNTIME_INTEGRATION_CONTRACT_DESIGN_20261111.{md,json}`, `demo/results/FIVE_LAYER_INTEGRATION_READINESS_REPORT.md`, and `demo/results/LAYER_5_IMPLEMENTATION_REPORT.md`.

## Mandatory architectural restrictions

1. TCS v2.0 remains frozen. The Layer 3-to-Layer 4 contract, Layer 2 contracts, and Layer 4 contracts remain unchanged.
2. Layer 5 remains advisory-only as proposed by D1. Its recommendation cannot authorize a mission, override a validation result, change a mode, arm/activate an aircraft, or influence flight-control output.
3. There is no direct actuator command interface or allocation-to-controller path in this plan.
4. No measured actuator feedback is assumed to exist. Commanded/requested effort is not actuator health evidence.
5. Unknown/unavailable evidence never becomes `HEALTHY` or `VERIFIED` merely because fields are missing, defaults apply, values match, history is absent, or an operation succeeds.
6. The PRD24 isolation verifier is not changed or bypassed. Any separately authorized isolated SITL work must use the unchanged verifier and satisfy its exact current interface.
7. No live mission upload, read-back transaction, clear, arming, activation, mode change, flight, or actuator command is authorized by this plan.
8. No implementation phase starts while its prerequisite owner decisions are pending or implementation authorization is not granted.

## Phase-by-phase implementation plan

### Phase 0 — Owner-decision approval and requirement freeze

- **Scope:** Resolve D1-D6, including D4's exact signal-to-criticality mapping, D5's lack of established measured actuator evidence and advisory allocation boundary, and D6's retention/storage choices. Freeze approved semantics, output authority, missing-data behavior, evidence/provenance needs, and acceptance wording. Obtain separate implementation authorization; decision approval alone is not code authorization.
- **Files/modules likely involved:** Decision register `demo/results/FIVE_LAYER_PROJECT_OWNER_DECISIONS_20261111.{md,json}`; any owner-approved requirements record. No production module in this phase.
- **Dependencies:** None; this phase blocks all implementation phases.
- **Deliverables:** Approved D1-D6 record; versioned requirement freeze; explicit implementation authorization and named reviewers.
- **Acceptance criteria:** Every decision has an explicit owner disposition; no implied approval; D3/D4 signal and state semantics do not conflict; D5 does not claim unobserved feedback; D6 specifies bounded retention and loss semantics without ambiguity; D1 authority remains advisory-only unless explicitly superseded through a separate approved process.
- **Safety restrictions:** No source changes, tests that alter behavior, runtime wiring, SITL, MAVLink, mission traffic, or flight-control action.
- **Exit conditions:** All required decisions approved and implementation authorization granted for the next scoped phase. Otherwise stop with implementation `NOT_AUTHORIZED`.

### Phase 1 — Runtime interface and data-contract design

- **Scope:** Design a Layer 5-only typed boundary for an advisory assessment, immutable input evidence, derived-vs-observed output labeling, scalar allocation recommendation, explicit status/errors, and history record. Define clock domain and identity binding only from approved decisions. Do not edit Layer 2–4 contracts or TCS.
- **Files/modules likely involved:** New Layer 5 header/source and Layer 5 schema/documentation; `CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp` only if an approved extension is required; Layer 5 CMake/test registrations.
- **Dependencies:** Phase 0.
- **Deliverables:** Versioned Layer 5 API/schema specification, mapping rules, error model, serialization plan, and threat/safety review.
- **Acceptance criteria:** Typed distinction between observed telemetry, inferred health, unavailable/unknown evidence, and advisory recommendation; no command-shaped executable output; complete provenance retention rule; no Layer 2–4/TCS contract change; failure cases have non-success-shaped representations.
- **Safety restrictions:** Design only until separately authorized; no mission-runner or actuator path; no assumptions about an actuator telemetry source.
- **Exit conditions:** Owner review accepts contract and independent review confirms authority, provenance, failure semantics, and frozen-boundary compatibility.

### Phase 2 — Canonical aircraft-state handoff

- **Scope:** Build a non-mutating Layer 5 intake that receives validated canonical v2 evidence plus the complete identity envelope needed to bind assessments. Preserve raw per-field availability, value, units/reference, timestamp, freshness, reason, and source provenance. Define handling for `NOT_APPLICABLE` without silently collapsing its meaning in the new Layer 5 boundary.
- **Files/modules likely involved:** New Layer 5 handoff adapter under `CFR-Validator-main/include/cfr_validator/layer5/` and `src/layer5/`; canonical-state handoff code only for read/API reuse if approved; unit tests. Do not change canonical v2 contract or existing Layer 4 contract.
- **Dependencies:** Phases 0 and 1.
- **Deliverables:** Validated immutable Layer 5 input envelope, conversion result with explicit errors, field mapping table, focused fake/input tests.
- **Acceptance criteria:** Correct contract version and source identity association; provenance survives conversion; no field defaulting; required-field and snapshot freshness behavior agrees with canonical v2; unavailable and not-applicable distinctions are retained or explicitly rejected per approved contract; input cannot rewrite canonical state.
- **Safety restrictions:** No telemetry acquisition changes; no Layer 4 contract changes; synthetic fixtures clearly labeled; no runtime effect.
- **Exit conditions:** All mapping and invalid-envelope tests pass; reviewers confirm no identity/provenance loss or canonical-state mutation.

### Phase 3 — Health assessment and fault classification

- **Scope:** Implement the approved signal registry/mapping, explicit per-signal criticality, requiredness separate from criticality, and D3 fail-safe handling for empty, incomplete, stale, invalid, unavailable, mixed-quality, and unknown-provenance evidence. Record rejection reasons while retaining individual signal states.
- **Files/modules likely involved:** `CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp`, `CFR-Validator-main/src/layer5/fault_recovery.cpp`, new Layer 5 signal-policy module if needed, `test_layer5_fault_recovery.cpp`, `test_layer5_aircraft_state_integration.cpp`.
- **Dependencies:** Phases 0-2; exact D4 mapping approval required.
- **Deliverables:** Approved registry/policy implementation; explicit assessment output states; deterministic tests for all evidence-quality combinations.
- **Acceptance criteria:** Empty input cannot produce `NORMAL`; missing required signals are reported; stale data cannot be current healthy evidence; invalid evidence is rejected with a reason; mixed valid/unavailable/stale/invalid inputs remain distinguishable; criticality cannot silently default or be caller-overridden outside approved policy; unknown signals cannot be healthy by default; recovery status is recomputed from current evidence per approved D3 rules.
- **Safety restrictions:** Advisory classification only; no mission gate, flight fallback, or command. Do not infer sensor redundancy/disagreement behavior not approved.
- **Exit conditions:** Approved test matrix passes deterministically; fault severity and recovery transitions match frozen owner policy; no success-shaped fallback on exceptions.

### Phase 4 — Recovery assessment and allocation recommendations

- **Scope:** Define and implement advisory recovery-state semantics and scalar allocation recommendations. Keep recommendations distinguishable from commands and include the evidence limitations/assumptions used. Until a trustworthy measured actuator source is separately approved and exists, unknown actuator feedback cannot be promoted to healthy; simulated effectiveness remains labeled simulation-only.
- **Files/modules likely involved:** Layer 5 assessment/allocation API and implementation; Layer 5 tests; output schema/docs.
- **Dependencies:** Phases 0-3, including D1, D3, D4, and D5 approval.
- **Deliverables:** Advisory recovery assessment and scalar recommendation format with provenance, input coverage, uncertainty/limitations, and feasibility fields.
- **Acceptance criteria:** Recommendations are deterministic for equivalent inputs; caller cannot turn a recommendation into a command through the API; no per-actuator command reaches production; unavailable/stale/invalid evidence is not used as healthy; feasibility is not called physical recovery or aircraft safety.
- **Safety restrictions:** No actuator commands, flight-control output modification, controller integration, or control authority. Do not claim physical actuator feedback exists.
- **Exit conditions:** Tests prove recommendation serialization is non-executable and evidence limits remain attached; independent safety review accepts semantics.

### Phase 5 — Fault-history persistence and auditability

- **Scope:** Implement bounded history under owner-approved retention/storage requirements. Capture timestamped fault assessments, class/severity, available source/signal evidence and provenance, recovery transitions, scalar recommendations, and evidence limitations. Report truncation, loss, or unavailable history explicitly.
- **Files/modules likely involved:** New Layer 5 history interface/serializer/storage adapter; `fault_recovery.hpp/.cpp` integration as approved; Layer 5 persistence tests; no selection of technology or retention duration before owner approval.
- **Dependencies:** Phases 0-4 and D6 approval; output/input schema from Phase 1.
- **Deliverables:** Versioned history records, bounded-retention policy implementation, integrity/error reporting, deterministic persistence tests.
- **Acceptance criteria:** Ordering, persistence/reload, retention, loss/truncation reporting, unavailable-record reporting, and bounded resource use meet approved rules; missing records never imply healthy operation; audit fields retain identity/provenance where available.
- **Safety restrictions:** No unbounded growth or silent storage fallback; persistence failure remains visible. Do not invent storage technology or retention.
- **Exit conditions:** Persistence, retention, ordering, and history-loss tests pass; reviewers verify restart/loss is never success-shaped.

### Phase 6 — Mission-runner integration

- **Scope:** Add an advisory-only, non-mutating observation path to the actual runner after canonical source validation and at a point that cannot bypass or reorder Layer 2, Layer 3, or Layer 4 checks. Emit clearly separated diagnostic/advisory output. The Layer 5 output must not alter pipeline status, TCS, mission payload, adapter readiness, submission, or execution.
- **Files/modules likely involved:** `demo/backend/mission_runner.cpp`; `CFR-Validator-main/CMakeLists.txt` to link Layer 5 only if approved; possibly a dedicated Layer 5 runner adapter/source and result serializer. No changes to Layer 2–4 contract/schema or `tcs.schema.json`.
- **Dependencies:** Phases 0-5; separate integration authorization.
- **Deliverables:** Runner feature with explicit source/evidence identity, opt-in/read-only invocation policy if approved, separate advisory result object, integration tests.
- **Acceptance criteria:** Production-path test demonstrates canonical evidence reaches Layer 5 with identity/provenance; Layer 5 result cannot change existing success/rejection or dispatch; Layer 5 exceptions/unavailability do not become healthy or authorize execution; generated TCS bytes/semantics and Layer 2–4 outputs remain unchanged; no actuator endpoint exists.
- **Safety restrictions:** No automatic mission authorization, mode change, arm, activation, flight, upload, read-back, or actuator command. PRD24 verifier remains unchanged and is not bypassed.
- **Exit conditions:** End-to-end offline tests prove the read-only side path and preserved gates; independent review approves the integration diff before any runtime demonstration.

### Phase 7 — Offline integration and regression testing

- **Scope:** Verify unit, adapter, end-to-end runner, failure propagation, provenance, deterministic behavior, persistence, and unchanged Layer 2–4 contracts. Establish a fresh, isolated build/test baseline and reconcile historical ArduPilot adapter test discrepancy.
- **Files/modules likely involved:** Layer 5 and integration tests; existing `CFR-Validator-main/tests` suites; `demo/tests/test_pipeline.py`, `demo/tests/test_layer1_to_layer4.py`; test fixtures only as authorized.
- **Dependencies:** Phases 1-6.
- **Deliverables:** Reproducible test commands/results, failure-injection matrix, contract compatibility evidence, review-ready acceptance report.
- **Acceptance criteria:** Focused Layer 5 suite, relevant C++ CTest regression, Python pipeline regression, and actual production-runner integration tests pass; all test baselines and known failures are explained; TCS v2.0 schema and Layer 2–4 contract tests pass unchanged; no unavailable/unknown state is promoted to healthy/verified.
- **Safety restrictions:** Offline only. Do not run broad or unrestricted tests just to increase counts; select repository-established targets. No SITL or live MAVLink in this phase.
- **Exit conditions:** All required offline suites pass or a reviewed, documented limitation is accepted; no unexplained regression remains; reviewer signs off before Phase 8.

### Phase 8 — Isolated SITL verification (separate authorization required)

- **Scope:** A future, separately authorized **read-only** isolated SITL observation of the advisory output and telemetry/evidence path only. Verify dedicated namespace/isolation, binary identity, loopback-only endpoints, readiness, telemetry provenance, and PRD24 isolation verification. This plan does not authorize live mission transactions.
- **Files/modules likely involved:** Existing PRD24 isolation verifier unchanged; approved runner invocation; new uniquely named logs/evidence only. No PRD24 verifier edit.
- **Dependencies:** Phases 0-7 exit; independent review; explicit written authorization for the specific isolated SITL run and its binary/network/process envelope.
- **Deliverables:** Separate run manifest, before/after isolation evidence, canonical-state/advisory output, verifier evidence, process shutdown proof.
- **Acceptance criteria:** Approved verifier passes before observation; only approved disposable SITL process runs in the isolated namespace; no external route/endpoint; telemetry identity/provenance is verified; unknown stays unknown; advisory results do not affect mission execution; SITL is shut down and absence verified.
- **Safety restrictions:** No upload, read-back, clear, arm, activation, mode change, flight, or actuator command. Any later mission transaction would require a distinct authorization and plan, and is outside this plan. No live activity is authorized now.
- **Exit conditions:** All read-only evidence is complete, provenance is established or verdict is `UNKNOWN`, verifier passes before/after as required, and no SITL process remains. Any failed gate stops the run.

### Phase 9 — Full-system acceptance

- **Scope:** Independent acceptance of the approved advisory integration and evidence chain across Layers 1-5, with the exact operating scope and non-authority boundary stated. This is not flight acceptance.
- **Files/modules likely involved:** Final acceptance report and traceability package; approved integration and test artifacts from prior phases.
- **Dependencies:** All applicable preceding phases, owner approval, implementation authorization, and independent safety/review sign-off.
- **Deliverables:** Signed requirements-to-test traceability, known-limitations register, reproducible offline test evidence, optional separately authorized read-only SITL report, acceptance decision.
- **Acceptance criteria:** All approved D1-D6 requirements trace to implementation and passing tests; all Layer 2–4/TCS v2.0 gates remain unchanged; advisory output cannot authorize or command; unknown/provenance/history loss limitations are explicit; no open safety-critical issue remains within the accepted scope.
- **Safety restrictions:** No operational flight or mission execution is implied. No flight/actuator behavior is accepted by this plan.
- **Exit conditions:** Formal owner and independent reviewer acceptance for the stated advisory-only scope. Any broader runtime safety or flight-control authority requires a new decision record, safety case, authorization, and acceptance plan.

## Dependency matrix

| Phase | Depends on | Hard blockers |
|---|---|---|
| 0 — Owner decisions | None | D1-D6 pending; separate implementation authorization absent |
| 1 — Interface design | 0 | Approved authority, evidence, error, and output semantics |
| 2 — Canonical handoff | 0-1 | Identity/provenance retention; canonical compatibility |
| 3 — Health/fault assessment | 0-2 | D3 fail-safe semantics; D4 exact signal criticality mapping |
| 4 — Recovery/allocation | 0-3 | D1 advisory boundary; D5 measured-feedback/evidence rules |
| 5 — History/audit | 0-4 | D6 storage/retention/loss semantics and Phase 1 record schema |
| 6 — Runner integration | 0-5 | Separate integration authorization; proof no existing gate is bypassed |
| 7 — Offline verification | 1-6 | Integrated offline path; resolved and documented test baseline |
| 8 — Isolated read-only SITL | 0-7 | Separate explicit authorization; unchanged PRD24 verifier passes |
| 9 — Full-system acceptance | 0-8 as applicable | Owner and independent review acceptance for defined scope |

## Safety and risk register

| Risk | Confirmed evidence | Required mitigation/gate |
|---|---|---|
| Empty input appears healthy | Current `HealthAssessment` defaults to NORMAL/recovery established; `assess()` accepts empty input | D3-approved empty behavior and tests before integration |
| Criticality silently warning | Current signal `critical` defaults false and is caller-controlled | D4 exact owner-reviewed map; prevent arbitrary caller override |
| Provenance/identity loss | Layer 5 conversion takes `AircraftState`, not full canonical envelope | Preserve immutable envelope and source evidence in Layer 5-only handoff |
| Unknown actuator treated healthy | No measured actuator acquisition; effectiveness supplied by caller | Do not assume feedback exists; D5 policy; unknown remains unknown |
| Advisory mistaken for command/authorization | Current allocation has simulated per-actuator command suggestions | Output type/serialization must be non-executable scalar recommendation; no command path |
| Recovery flag overstates safety | Existing stale-state test leaves recovery established under degradation | D3 semantics; distinguish computational feasibility from physical recovery |
| History absence misread as health | Current event history is unbounded process-local memory | D6 bounded audit design reports missing/lost/truncated records explicitly |
| Layer 5 bypasses Layer 2-4 | Runner currently has no Layer 5 path | Integrate side-channel only; assert no gate/result/TCS mutation in tests |
| SITL/network escape or verifier bypass | PRD24 establishes isolation controls; no current SITL authorized | Separate run authorization, unchanged verifier, dedicated namespace, read-only scope |
| Regression baseline ambiguity | Historical reports disagree on full CTest ArduPilot outcomes | Fresh isolated baseline and exact commands in Phase 7; no silent waiver |

## Outstanding owner decisions

As recorded in `FIVE_LAYER_PROJECT_OWNER_DECISIONS_20261111`:

| Decision | Proposed value | Approval | Implementation authorization | Blocking concern |
|---|---|---|---|---|
| D1 Runtime authority | `ADVISORY_ONLY` | `PENDING` | `NOT_GRANTED` | Confirms no gate, mission authorization, actuator command, or flight-control output |
| D2 Observation/assessment split | `LAYER4_OBSERVATION_LAYER5_FAULT_ASSESSMENT` | `PENDING` | `NOT_GRANTED` | Confirms Layer 4 canonical observation and Layer 5 inferred fault assessment boundary |
| D3 Evidence quality | `FAIL_SAFE_HEALTH_ASSESSMENT` | `PENDING` | `NOT_GRANTED` | Empty/incomplete/stale/invalid/mixed-quality/recovery semantics |
| D4 Per-signal criticality | `EXPLICIT_PER_SIGNAL_CRITICALITY` | `PENDING` | `NOT_GRANTED` | Exact signal-to-criticality mapping explicitly requires owner review |
| D5 Actuator evidence/allocation | `MEASURED_FEEDBACK_REQUIRED_ADVISORY_ALLOCATION` | `PENDING` | `NOT_GRANTED` | No measured feedback interface found; scalar recommendation must retain limitations |
| D6 History/audit | `BOUNDED_AUDITABLE_FAULT_HISTORY` | `PENDING` | `NOT_GRANTED` | Retention duration and storage technology remain unspecified pending owner review |

These are proposals, not approved requirements. Their presence does not authorize implementation.

## Cross-phase acceptance criteria

1. Only a separate, owner-approved authorization permits implementation. Pending D1-D6 remain no-go conditions.
2. Canonical v2 identity, timestamp, validity, units/reference, availability, and provenance remain bound to each derived assessment; no silent defaulting or rewrite.
3. Observed telemetry and inferred fault classifications are different data; Layer 5 cannot claim its inference is directly measured.
4. Empty/incomplete/stale/invalid/unavailable/unknown input behavior exactly matches approved D3/D4 policy; no UNKNOWN-to-HEALTHY or UNKNOWN-to-VERIFIED promotion.
5. Fault/recovery status and scalar recommendations are advisory and evidence-limited; they cannot authorize mission execution or become actuator commands.
6. Actuator health is not inferred from requested/commanded effort; no measured-feedback source is assumed without approved evidence.
7. History is bounded and auditable according to the owner-approved D6 policy; lost or absent history never implies healthy operation.
8. Layer 2, Layer 3, Layer 4, TCS v2.0, PRD24 isolation verifier, and existing safety gates remain unchanged and effective.
9. Production-path offline tests prove data flow and gate independence; independent layer tests alone are insufficient.
10. Isolated SITL observation, if separately authorized, is read-only and passes unchanged PRD24 verification. It does not include mission transaction or flight actions.

## Documentation and demonstration requirements

- Keep the owner decision register as the authority for approved/pending decisions; update it only through owner review.
- Maintain a Layer 5 API and serialized schema document that distinguishes observation, inference, unavailable evidence, advisory output, and history records.
- Publish a field-to-signal mapping with units, reference frames, source IDs, timestamps, freshness, validity, provenance, requiredness, and owner-approved criticality.
- Document that the current 3,000 ms freshness and 1,000 ms skew are canonical v2 integration values, not MAVLink guarantees; any reuse must be governed by approved contract.
- Provide offline examples with synthetic fixtures clearly marked as synthetic; show empty, stale, unavailable, invalid, mixed-quality, critical/warning, allocation limitation, and history-loss states.
- Demonstrate that Layer 5 output is separate from TCS v2.0 and does not affect Layer 2–4 status or dispatch.
- Any later isolated SITL evidence must use new evidence filenames, unchanged PRD24 verification, strict provenance, and no prohibited mission/flight operation.

## Overall readiness verdict

**Planning status: `PLAN_COMPLETE`.** The current architecture, confirmed gaps, dependencies, phase gates, safety boundaries, and acceptance strategy are documented.

**Implementation readiness: `NOT_READY`.** D1-D6 remain pending owner approval and implementation authorization is not granted; key mapping, input, actuator evidence, and history semantics remain unresolved. No implementation is authorized by this plan.

**System acceptance: `NOT_ESTABLISHED`.** Layer 5 remains standalone; production integration and end-to-end tests do not exist. No SITL or live MAVLink activity was performed for this planning task.
