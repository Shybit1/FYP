# Five-Layer Implementation Plan Readiness Audit

## Executive summary and verdict

**Overall verdict: `READY_WITH_BLOCKERS`.**

The implementation plan is a useful, conservative phase outline and is broadly consistent with the verified Layer 1–4 production path and standalone Layer 5 implementation. Its advisory-only, no-actuator-command, frozen-contract, and separate-authorization boundaries are appropriate. It does not authorize implementation or establish five-layer acceptance.

The plan is **not ready to be treated as an executable implementation baseline without correction**. The principal blockers are:

1. All six owner decisions remain `PENDING`; all six implementation authorizations remain `NOT_GRANTED`.
2. The current canonical-to-Layer 5 API loses the complete canonical source envelope, and `CanonicalAircraftStateInput` itself exposes only part of that identity. Phase 2 must name the exact immutable evidence object and how identity is bound without changing Layer 4 contracts.
3. Current Layer 5 assessment/allocation semantics are not the proposed D3–D5 semantics. In particular, empty input can appear `NORMAL`; required sensor faults may leave recovery established; criticality is caller-controlled; actuator feedback is not measured; and current allocation output contains per-actuator simulated command suggestions. A scalar-only advisory wrapper/output contract is needed before runner use.
4. Phase 6 needs a sharper non-interference rule: errors or unavailable Layer 5 output must not change the existing runner’s Layer 2–4 outcome, dispatch, or result status. The plan does not specify the exact call point or a differential test harness.
5. Phase 7 and Phase 8 acceptance criteria lack exact reproducible commands, fixtures, and evidence/oracle definitions. Phase 8 is future read-only SITL observation but necessarily involves a running SITL process and telemetry traffic; it remains separately unauthorized and must not be conflated with this offline audit.
6. Markdown says Phase 9 depends on Phase 8 “as applicable,” but the JSON dependency matrix requires Phase 8 unconditionally.
7. Historical CTest claims conflict and cannot be reconciled by execution under the present prohibition on network activity. Only safe Layer 5 tests were rebuilt and rerun.

**Planning completeness:** substantial, with corrections needed before it is a frozen execution plan.
**Implementation authorization:** `NOT_GRANTED`; this audit does not grant it.
**Five-layer system acceptance:** `NOT_ESTABLISHED`.

## Scope and evidence

This audit read the current implementation plan and JSON, owner decision register and JSON, runtime integration contract design and JSON, Layer 5 integration-readiness report, Layer 5 implementation report, and current Layer 5/canonical-state/runner/CMake/test sources.

Source verification confirms:

- The top-level `mission_runner` links Layers 3 and 4, Webots, ArduPilot, and canonical-state handoff; it does not link `cfr_layer5`. The runner reads a canonical-state file before Layer 2 validation, then continues through Layer 2, Layer 3 adaptation/generation, and Layer 4 execution or separately bounded upload/read-only verification branches.
- `cfr_layer5` is a separate library linked to the aircraft-state core. `HealthInput::from_aircraft_state` accepts `AircraftState`, not the complete canonical envelope. Canonical field-level provenance is copied, but source endpoint/autopilot/system/component identity is not retained as a complete Layer 5 input object. `CanonicalAircraftStateInput` exposes `vehicle_type`, `source_host`, and `source_port`; the full serialized source identity also includes autopilot/system/component fields.
- Canonical v2 documents per-field freshness of 3,000 ms and required-field maximum skew of 1,000 ms, with timestamps in epoch milliseconds and source identity/provenance. Layer 5 `now_ms` has no declared clock domain. Rechecking freshness at the assessment time and binding it to the same immutable snapshot must be explicit.
- Layer 5 currently accepts empty health input and its defaults permit a `NORMAL`/`recovery_established=true` result. Sensor severity uses caller-provided `critical`, default false; a warning-level stale sensor can leave `recovery_established=true`. Existing stale-state test asserts `DEGRADED` and recovery still established.
- Layer 5 actuator availability/effectiveness is caller supplied. No measured actuator feedback/effectiveness acquisition path was found in the inspected ArduPilot telemetry adapter. Existing `AllocationResult` contains per-actuator `ActuatorCommand` suggestions, explicitly simulated and not sent to a controller.
- Fault history is an unbounded in-memory vector with event type, timestamp, and detail string. There is no durable persistence, retention, structured provenance, or loss/truncation report.
- Existing Layer 5 AircraftState tests use direct legacy fixtures; they do not exercise an actual Layer 2 → Layer 3 → Layer 4 → Layer 5 production path.

Relevant source/evidence references:

- [Layer 5 public API](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp)
- [Layer 5 implementation](/home/shreevidya-n/fyp/CFR-Validator-main/src/layer5/fault_recovery.cpp)
- [Canonical handoff interface](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/ardupilot/canonical_state_handoff.hpp)
- [Canonical handoff implementation](/home/shreevidya-n/fyp/CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp)
- [Canonical state v2 contract](/home/shreevidya-n/fyp/demo/results/CANONICAL_AIRCRAFT_STATE_V2.md)
- [ArduPilot telemetry snapshot](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp)
- [Layer 3/TCS declarations](/home/shreevidya-n/fyp/CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp)
- [TCS v2.0 schema](/home/shreevidya-n/fyp/CFR-Validator-main/schemas/tcs.schema.json)
- [mission_runner target wiring](/home/shreevidya-n/fyp/CFR-Validator-main/CMakeLists.txt)
- [Layer library targets](/home/shreevidya-n/fyp/CFR-Validator-main/src/CMakeLists.txt)
- [mission_runner](/home/shreevidya-n/fyp/demo/backend/mission_runner.cpp)
- [Layer 5 unit tests](/home/shreevidya-n/fyp/CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp)
- [Layer 5 AircraftState tests](/home/shreevidya-n/fyp/CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp)
- [Owner decision register](/home/shreevidya-n/fyp/demo/results/FIVE_LAYER_PROJECT_OWNER_DECISIONS_20261111.md)
- [Runtime contract design](/home/shreevidya-n/fyp/demo/results/FIVE_LAYER_RUNTIME_INTEGRATION_CONTRACT_DESIGN_20261111.md)
- [Five-layer integration readiness report](/home/shreevidya-n/fyp/demo/results/FIVE_LAYER_INTEGRATION_READINESS_REPORT.md)
- [Layer 5 implementation report](/home/shreevidya-n/fyp/demo/results/LAYER_5_IMPLEMENTATION_REPORT.md)

No contradictions were found between current source and the plan's key claims that Layer 5 is unintegrated, has no measured actuator feedback path, and has process-local history. The plan correctly labels future behavior as proposed, but not every proposed boundary is yet represented by a complete data contract or testable integration harness.

## Phase-by-phase readiness matrix

“Readiness” rates the plan as a safe and executable phase definition, not the software implementation. Every phase remains blocked from implementation by pending decisions/authorization.

| Phase | Audit readiness | Architecture fit and feasibility | Main blocker / required clarification |
|---|---|---|---|
| 0 — Owner-decision approval and requirement freeze | **BLOCKED** | Correct top-level gate. D1–D6 register has proposals, not approvals. | Require explicit disposition for every decision and separately scoped implementation authorization. Preserve `PENDING`/`NOT_GRANTED` until actual owner action. |
| 1 — Runtime interface and data-contract design | **CONDITIONAL** | Appropriate to design a Layer 5-only typed contract before wiring. | Specify the Layer 5 envelope fields, identity linkage, clock domain, typed unavailable/unknown/invalid states, output versioning, and failure semantics. Phase 0 should freeze policy-level decisions; Phase 1 must be allowed to resolve technical contract details without circularly presuming approval. |
| 2 — Canonical aircraft-state handoff | **BLOCKED** | Canonical v2 contains the needed per-field evidence, but existing Layer 5 conversion loses the complete envelope. A new Layer 5-only wrapper can preserve it without changing Layer 4 contracts. | State exactly whether the wrapper carries parsed immutable canonical JSON/source identity alongside `AircraftState`; ensure it binds autopilot/system/component/vehicle type/endpoint and the field records to the same snapshot. Define assessment-time freshness using a declared clock domain. Handle `NOT_APPLICABLE` without silent collapse. |
| 3 — Health assessment and fault classification | **BLOCKED** | Required behavior is implementable with explicit signal registry and status/error types. | D3 and D4 pending. Empty-input behavior, completeness registry, exact signal-criticality mapping, caller override prevention, state transition semantics, unknown signal handling, and recorded invalid reasons are not yet approved. |
| 4 — Recovery assessment and allocation recommendations | **BLOCKED** | Scalar advisory recommendations are feasible as a separate output. Current allocator is only a deterministic scalar simulation over caller assumptions. | D5 pending and no measured feedback path exists. Current API returns per-actuator simulated command suggestions; Phase 4 must explicitly prohibit serializing/passing them to the production runner and define the scalar recommendation’s inputs and limitation labels. Do not claim physical actuator health or recovery. |
| 5 — Fault-history persistence and auditability | **BLOCKED** | Persistence can be added as an isolated Layer 5 component after schema decisions. | D6 pending. Storage technology, retention duration, integrity, identity/provenance, failure/loss/truncation reporting, restart semantics, and resource bounds remain unspecified. No arbitrary retention or storage choice can be implemented. |
| 6 — Mission-runner integration | **BLOCKED** | Runner is a real integration point, but currently Layer 5 is not linked/called. | Define a sidecar/diagnostic-only call point and guarantee Layer 5 cannot alter primary return status, Layer 2–4 success/rejection, TCS, adapter readiness, submission, or execution. Define behavior for Layer 5 exception/storage failure and prove it with differential end-to-end tests. Separate read-only analysis mode may be safer than inserting into normal execution; owner review required. |
| 7 — Offline integration and regression testing | **CONDITIONAL** | Correctly follows implementation and requires actual production-path coverage. | Specify a clean isolated build directory, exact configure/build/CTest/Python commands, test fixture set, expected CTest names/counts, and failure triage rules. Reconcile history through evidence; do not run network-based adapter tests under an offline-no-network restriction. |
| 8 — Isolated SITL verification | **BLOCKED / separately authorized** | It is explicitly separate from offline testing and disallows mission transactions. | This is not an offline phase: it requires starting SITL and telemetry exchange. Require a distinct authorization, exact verifier invocation/process identity/interface, endpoint/network proof, before/after verifier evidence, and output-provenance criteria. “Read-only” does not mean no MAVLink traffic. No activity is authorized here. |
| 9 — Full-system acceptance | **CONDITIONAL** | Independent acceptance for a scoped advisory system is appropriate and does not imply flight acceptance. | Define a signed traceability package, exact acceptance scope, owner/reviewer roles, dispositions for known limitations, and whether Phase 8 evidence is actually required. Markdown and JSON currently disagree on whether Phase 8 is conditional. |

## Architecture, contracts, and safety assessment

### Layer 4 → Layer 5 handoff

The plan correctly requires canonical v2 evidence and full identity/provenance preservation, but that cannot be achieved by passing only `AircraftState` through the existing `HealthInput::from_aircraft_state` function. The source `CanonicalAircraftStateInput` contains state, `vehicle_type`, `source_host`, and `source_port`, while canonical JSON identity includes additional autopilot/system/component values. The plan should specify a Layer 5 envelope that binds the exact canonical document/source identity to derived signals, without editing Layer 4 contracts.

Validity/freshness checks also occur at distinct times: canonical v2 has a snapshot freshness/skew policy, whereas Layer 5 assesses at a later `now_ms`. The Layer 5 clock domain must be declared and the canonical field age must be rechecked at assessment time. The plan notices the clock ambiguity but does not yet state the concrete test oracle for elapsed age, future timestamps, or identity mismatch.

### Advisory output and gate independence

The plan’s prohibition on command paths and Layer 2–4 overrides is correct. However, the existing Layer 5 result has per-actuator `commands`, so “scalar allocation recommendation” must be a new, non-executable output contract, not simply a renamed or serialized existing `AllocationResult`. Tests should inspect actual runner output and prove there is no command field/actuator endpoint and no change in TCS or primary status.

The runner currently loads canonical state before Layer 2 and later proceeds to actual Layer 4 execution (or explicit upload/read-only modes). A Layer 5 exception thrown into the existing outer `catch` would change the current runner result to `ERROR`, violating non-interference even if it did not authorize execution. The plan must require isolation of the advisory side path and a regression oracle comparing primary behavior with Layer 5 disabled/enabled and faulted. It should define whether the feature is a separate diagnostic invocation or a sidecar appended only after primary outcome is fixed.

### Health, criticality, actuator evidence, history

- D3/D4 requirements are testable only after owner-approved completeness and criticality registries exist. No exact signal list or criticality map may be inferred by the plan.
- D5 cannot be demonstrated with existing live telemetry: the adapter has no measured actuator feedback acquisition. Synthetic measured-feedback fixtures can test the API shape but cannot establish production availability or trustworthiness.
- The proposed allocation must remain a scalar advisory recommendation with evidence limitations. Current per-actuator suggestions should stay internal to an explicitly simulated/test calculation unless separately redesigned and approved.
- D6 requires a record format that preserves fault category/severity, source evidence where available, recovery transitions, allocation limitations, and explicit history-loss/unavailable markers. Current `RecoveryEvent` only has type/time/detail. Storage technology and retention duration remain owner decisions; this audit selects neither.
- Missing historical records must not be converted to healthy state; persistence errors must not be success-shaped. Tests need deterministic restart/reload, truncation, retention, ordering, and unavailable-store cases once D6 is approved.

## Dependency and sequencing audit

Phases 0→1→2→3→4→5→6→7 are a conservative valid sequence. Phase 5 has a real dependency on the agreed record/input/output schema and allocation limitation fields if those are to be audited. Phase 6 must follow all contract and persistence work if runner output includes the full advisory/history interface.

Two corrections are required:

1. **Phase 0/1 boundary:** Keep Phase 0 as approval of authority and policy-level requirements; Phase 1 can then turn approved policy into technical interface details. Do not require owners to approve a fully designed technical contract before Phase 1, which would create a circular gate. Conversely, Phase 1 must not decide owner-policy values that remain pending.
2. **Phase 8/9 dependency:** Phase 8 is optional and separately authorized. Markdown says Phase 9 depends on “all applicable preceding phases”; the JSON matrix currently lists Phase 8 as an unconditional dependency. Make both artifacts state that Phase 9 depends on Phase 8 only when the accepted system scope explicitly includes authorized SITL evidence. SITL must never be implied as a prerequisite for offline advisory-scope acceptance.

The D1–D6 dependency ordering (D1 authority, D2 ownership, D3 evidence policy, D4 criticality, D5 actuator evidence/allocation, D6 audit) is reasonable. D4 exact mapping and D6 retention/storage cannot be inferred. Owner approval is a hard prerequisite for implementation, not merely a review sign-off after implementation.

## Acceptance-criteria audit and proposed plan corrections

Every phase in the current Markdown has acceptance criteria and an exit condition. The criteria are generally directional and many are testable, but not all are independently reproducible as written. The plan should be corrected separately (not silently edited in this audit) to include:

1. A phase acceptance evidence template: command, build directory/configuration, test target/case, deterministic fixture/input, expected output/assertion, produced evidence artifact, and reviewer/owner sign-off where non-automatable.
2. Phase 2 exact tests for wrong/missing identity components, source-envelope/document mismatch, unknown field, missing field record, unavailable reason, `NOT_APPLICABLE`, unit/reference mismatch, old/future timestamps, 3,000 ms field freshness, and 1,000 ms required-field skew—without changing canonical v2 semantics.
3. Phase 3 exact table-driven cases for empty, incomplete, valid, unavailable, stale, future, invalid, non-finite, out-of-range, mixed-quality, unknown signal, and provenance mismatch; expected status/fault/severity/recovery outputs must come from approved D3/D4 policy.
4. Phase 4 schema-level assertion that production advisory output contains no actuator IDs paired with executable command values, no controller operation, and explicit input/measurement limitations.
5. Phase 5 persistence harness and test oracles after D6 chooses storage/retention. Include failure, truncation, ordering, reload, and unavailable-history cases.
6. Phase 6 offline differential tests for the same runner input with the advisory path absent, healthy, invalid, stale, unavailable, and throwing. Assert unchanged Layer 2–4 result/TCS/dispatch and separate advisory status. Specify exactly where the side path runs so an exception cannot escape into the main pipeline catch.
7. Phase 7 exact commands and named test targets; record `ArduPilotAdapterTests` as not run when network activity is disallowed, not as passing. Keep the clean build tree outside the dirty repository and preserve all current artifacts.
8. Phase 8 exact PRD24 verifier entry point/interface and evidence gates, and explicit statement that live telemetry requires network traffic and separate authorization. A failed gate stops before SITL or traffic.
9. Phase 9 consistent conditional Phase 8 dependency and a formal acceptance signature/evidence checklist.

These are proposed corrections to the plan only. This audit did not edit the existing plan or implement any pending decision.

## Test-baseline reconciliation

### Current safe baseline run

The current audit rebuilt and ran only the Layer 5 tests in an existing external build directory. These tests are local unit/fixture tests; no ArduPilot adapter test, SITL, MAVLink, or network activity was run.

| Exact command | Result |
|---|---|
| `cmake --build /tmp/five-layer-acceptance-20261111 --target layer5_fault_recovery_tests layer5_aircraft_state_integration_tests -j2` | **PASS**; both targets built from the current configured tree. |
| `ctest --test-dir /tmp/five-layer-acceptance-20261111 -R '^Layer5(FaultRecovery|AircraftStateIntegration)Tests$' --output-on-failure` | **PASS, 2/2 CTest targets** (`Layer5FaultRecoveryTests`, `Layer5AircraftStateIntegrationTests`). |

This verifies the current focused Layer 5 test targets only. It does not establish pipeline integration, physical actuator feedback, persistence, full regression status, or system acceptance.

### Historical conflicting CTest evidence

- `FIVE_LAYER_INTEGRATION_READINESS_REPORT.md` records `ctest --test-dir /tmp/five-layer-acceptance-20261111 --output-on-failure` passing **8/8 CTest suites**, including `ArduPilotAdapterTests`.
- `LAYER_5_IMPLEMENTATION_REPORT.md` records full CTest in `/tmp/fyp-layer5-build` with **9 of 100 ArduPilotAdapterTests failing**, while the other six suites passed; it also records **7/7** when excluding `ArduPilotAdapterTests`.
- These are different build directories and historical executions; reports do not establish that they used identical source revisions/configurations or binaries. The contradictory outcomes therefore remain **unreconciled**.
- The inspected ArduPilot adapter test source uses POSIX sockets, polling, threads, and fake-peer transport tests. Running it would cause network activity, which is expressly prohibited for this audit. It was not run to resolve the conflict.
- The plan should not claim either historical outcome as the current baseline. Phase 7 must run a freshly built approved regression suite when its environment permits it; until then the ArduPilot suite status is unknown for this audit.

## Owner-decision and authorization status

The current project-owner decision register was checked:

| Decision | Proposed value | Approval | Implementation authorization |
|---|---|---|---|
| D1 | `ADVISORY_ONLY` | `PENDING` | `NOT_GRANTED` |
| D2 | `LAYER4_OBSERVATION_LAYER5_FAULT_ASSESSMENT` | `PENDING` | `NOT_GRANTED` |
| D3 | `FAIL_SAFE_HEALTH_ASSESSMENT` | `PENDING` | `NOT_GRANTED` |
| D4 | `EXPLICIT_PER_SIGNAL_CRITICALITY` | `PENDING` | `NOT_GRANTED` |
| D5 | `MEASURED_FEEDBACK_REQUIRED_ADVISORY_ALLOCATION` | `PENDING` | `NOT_GRANTED` |
| D6 | `BOUNDED_AUDITABLE_FAULT_HISTORY` | `PENDING` | `NOT_GRANTED` |

No decision was approved, and no implementation authorization was granted by this audit.

## Worktree preservation and audit activity

- Initial `git status --porcelain=v1 -uall`: **1,141 entries**, SHA-256 `45bc5bc8b930c78e521d93b607d5055108ae5fd2c89b863d9205fc6cfeac1261`.
- This audit created only the two new deliverables named below; no existing plan, report, production source, test, contract, schema, build configuration, or PRD24 verifier was edited.
- Final status is recorded in the accompanying JSON. Removing exactly the two new audit deliverable entries reproduces the initial 1,141-entry status byte-for-byte/hash-for-hash.
- No files were staged or committed. No reset, restore, clean, checkout, or delete operation was performed.
- The audit performed no SITL startup, MAVLink traffic, mission upload/read-back, network operation, arming, activation, flight, or actuator command. Only Layer 5 local tests were rebuilt/run.
- JSON syntax and trailing whitespace for the two audit deliverables were checked after creation.

## Final disposition

**`READY_WITH_BLOCKERS`** — the plan’s high-level architecture and safety intent are suitable for continued owner review, but it needs the documented contract, acceptance-oracle, Phase 6 non-interference, Phase 8 authorization/interface, and Phase 9 dependency corrections before it should be used as an executable implementation baseline.

This verdict means only that the plan can continue through owner review with corrections. It is not implementation authorization, does not change any D1-D6 approval status, and is not five-layer system acceptance.
