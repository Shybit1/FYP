# Phase 8.3.1 - Independent Design Audit Report

**Project:** Adaptive Flight Control / Ballistic Mushroom
**Component:** Layer 4 - Flight Controller Adapter
**Audit mode:** Read-only, except this report
**Design reviewed:** `PHASE_8.3_DISPATCH_READINESS_DESIGN.md`
**Repository:** `/home/shreevidya-n/fyp/CFR-Validator-main`
**Branch:** `main` (repository has no commits / no resolvable HEAD)

## 1. Audit Objective and Scope

This audit inspected the complete 316-line Phase 8.3 design, relevant prior phase documents, the current TCS schema, generic Layer 4 API, ArduPilot adapter header and implementation, and relevant adapter tests. It assessed design completeness, classification, contract compatibility, lifecycle/evidence semantics, timeout/recovery, duplicates, capabilities, safety boundaries, and test strategy.

No source, test, contract, existing documentation, or build file was changed. No build or tests were run. No command transmission, SITL operation, or physical-vehicle interaction occurred.

## 2. Repository Baseline and Preservation

Initial `git status --short --branch` recorded:

- Branch: `## No commits yet on main`
- Staged entries: 295
- Modified entries: 75
- Untracked entries: 63

The repository already contained extensive staged, modified, and untracked material, including build artifacts, the Phase 8.3 design, and prior phase documents. No destructive Git operation was used. Final status is recorded after report creation in Section 15.

## 3. Documents and Code Inspected

- `PHASE_8.3_DISPATCH_READINESS_DESIGN.md` (read in full)
- `CFR-Validator-main/PHASE_8_2_5_MAVLINK_TELEMETRY.md`
- `CFR-Validator-main/PHASE_8_2_6_COMMAND_EXECUTION_DESIGN.md`
- `CFR-Validator-main/PHASE_8_2_7_EXECUTION_CONTRACT_HARDENING.md`
- `PHASE_7C_L3_L4_ADAPTER_CONTRACT.md`
- `PHASE_7C_REPOSITORY_VERIFICATION.md`
- `CFR-Validator-main/include/cfr_validator/flight_controller_adapter.hpp`
- `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp`
- `CFR-Validator-main/src/trajectory_generator.cpp`
- `CFR-Validator-main/schemas/tcs.schema.json`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`

## 4. Design Completeness Assessment - PASS WITH LIMITATIONS

All 15 required design topics are present and substantive: architecture/scope, baseline, readiness gate, state ownership/transitions, acknowledgements, timeout matrix, duplicate/retry, cancellation, capabilities/preconditions, reconciliation, threats, future tests, open decisions, acceptance criteria, and implementation boundary.

The design consistently separates local adapter events from controller evidence and reconciled outcomes. Its correlation, authentication, persistence, health/interlock, and protocol-specific semantics are explicitly left open rather than asserted as current guarantees.

The document is suitable as a reviewable safety design, but not yet as an implementation-ready protocol specification. Findings AUD-01 through AUD-03 must be resolved or made explicit implementation gates before dispatch work is authorized.

## 5. Contract and Architecture Consistency - PASS

- **TCS v2.0:** The design retains all TCS fields and Unix-epoch millisecond validity semantics. `schemas/tcs.schema.json` fixes `contract_version` to `2.0` and states expiry at `current_time_ms >= valid_until_ms`.
- **Generic Layer 4 API:** `IFlightControllerAdapter` and its current result types are unchanged. The inspected enum includes the documented execution states, along with local workflow states such as `READY` and `REJECTED`; the design correctly treats some prepared state exposure as an implementation/API interpretation question.
- **Capability vocabulary:** The interface defines `SUPPORTED`, `UNSUPPORTED`, `UNKNOWN`, and `CONDITIONAL`; the design treats `UNKNOWN` as fail-closed and `CONDITIONAL` as requiring explicit evaluation.
- **Identity:** The current adapter uses `(command_id, sequence_id)` and compares canonical payloads. The design preserves this compound key and does not claim exactly-once delivery.
- **Layer separation:** The inspected Layer 3 header/source contain no ArduPilot or MAVLink references. Controller-specific responsibilities remain downstream in Layer 4.

No contract change is proposed as if already approved. Proposed additions remain labeled as proposals or open decisions.

## 6. Lifecycle and Execution-Evidence Assessment - PASS WITH LIMITATIONS

The transition table distinguishes local validation/submission, transport write, controller acceptance, operation start, terminal evidence, cancellation, and reconciliation. It repeatedly states that write success is not receipt, acknowledgement is not execution, and local cancellation is not cessation. Missing, delayed, stale, or conflicting evidence generally preserves `UNKNOWN`.

The current implementation supports the claimed non-dispatch baseline: `MavlinkArduPilotTransport::send_command()` returns false, `supports_intent()` returns false, and tests verify the five real intents are unsupported. Tests such as `ActiveExecutionBecomesUnknownWhenRequiredTelemetryGoesStale`, `ReconnectDoesNotResolveUncertainExecution`, and `TerminalOutcomeRemainsTerminalAfterTelemetryStaleness` cover local adapter behavior. They are not controller evidence.

The design should explicitly preserve one important prior Phase 8.2.6 recommendation: until request/response correlation is proven, allow at most one unresolved operation per controller/command channel. The current same-command-ID block does not prevent concurrent unresolved requests with different command IDs.

## 7. Timeout and Communication-Loss Assessment - PASS

The design covers pre-send failure, ambiguous write failure, write success without acknowledgement, ACK followed by telemetry loss, stale telemetry, controller loss, same/different controller reconnect, delayed responses, and conflicting evidence. It does not equate missing acknowledgement with non-receipt and prohibits automatic retry while delivery/execution remains possible.

Protocol-specific timeout values and terminal evidence are correctly marked open. No MAVLink response semantics are presented as verified facts.

## 8. Duplicate, Retry, and Cancellation Assessment - PASS WITH LIMITATIONS

The compound key, identical/conflicting payload behavior, new sequence behavior, terminal duplicates, restart loss, unresolved outcomes, and no-retry default are discussed. Cancellation is separated into local request, attempted transmission, controller acceptance, cessation, and final outcome.

AUD-01 applies: the document does not define a mandatory single-flight correlation fallback while unique response correlation is unproven. The earlier Phase 8.2.6 design states that MAVLink command ACKs do not echo the local execution ID and recommends at most one unresolved operation per vehicle/command channel until correlation is proven (`PHASE_8_2_6_COMMAND_EXECUTION_DESIGN.md`, sections D and “Command identity, concurrency, and reconnect”). The new document treats token echo, companion protocol, serialization, or refusal as alternatives but does not set the interim fail-closed default.

## 9. Capability and Preconditions Assessment - PASS WITH LIMITATIONS

All four capability values are addressed. The design separates capability from live preconditions and identifies controller identity, telemetry freshness/provenance, mode, armed state, health, and interlocks. It correctly labels missing health/interlock sources, authentication, firmware applicability, and per-intent thresholds as open decisions.

The current telemetry implementation verifies heartbeat identity and freshness, position, altitude, heading, mode, and armed validity; project defaults are heartbeat/mode 5000 ms and position/altitude/heading 3000 ms. These are project defaults, not universal safety limits, as the design notes. No comprehensive vehicle-health model is present in the inspected adapter.

## 10. Recovery and Reconciliation Assessment - PASS WITH LIMITATIONS

The proposed recovery path freezes resubmission, preserves the attempt record, re-identifies the controller, requests correlated evidence, validates identity/session/freshness/order, and remains `UNKNOWN` when evidence is insufficient. The document explicitly says a generic heartbeat or mode is not proof of completion and leaves operator authority/evidence open.

The current registry is in-memory and `status_for()` is not used by the adapter's status lookup. The report therefore treats durable recovery and controller-side reconciliation as proposed future requirements, not current functionality.

## 11. Test-Strategy Coverage Assessment - PASS WITH LIMITATIONS

The design includes 24 future test scenarios and explicitly states that mock tests cannot establish ArduPilot protocol behavior. It covers the required request, timeout, correlation, duplicate, reconnect, restart, cancellation, terminal-evidence, and conflict scenarios. No executable tests were added in this audit.

AUD-02: The test table has no per-case evidence-source/verification-level column. A blanket note says tests should label evidence mock-only or controller-backed, but individual cases do not say whether the response is event-injected, packet-level, or verified against a selected controller protocol. Also not explicit are duplicate-after-terminal behavior, stale capability refresh/applicability changes, and per-mode/armed/health/interlock gate cases. Add those as explicit test rows and identify the evidence source and what the test cannot prove.

## 12. Findings

### AUD-01 - Correlation Concurrency Has No Interim Single-Flight Rule

- **Severity:** High
- **Location:** Design sections 3.1, 5, 7, and 13; especially the open alternatives for application request tokens and same-command blocking.
- **Evidence:** The prior `PHASE_8_2_6_COMMAND_EXECUTION_DESIGN.md` states that MAVLink command ACKs do not echo local execution IDs and recommends at most one unresolved operation per vehicle/command channel until response correlation is proven. The Phase 8.3 design discusses correlation tokens and blocks same-command unknowns, but does not require one unresolved request across distinct command IDs when no unique token is available.
- **Why it matters:** A response to one outstanding operation could be attributed to another, or a delayed response could resolve the wrong execution. Compound TCS identity does not provide protocol correlation.
- **Recommended correction:** Make the default explicit: no more than one unresolved possibly-transmitted operation per validated controller session/channel until a protocol-specific unique correlation mechanism is demonstrated and approved. Specify when the slot is acquired/released, how timeouts retain it, and how reconciliation releases it.
- **Blocks freeze:** Blocks freezing the correlation/concurrency portion and any implementation that permits multiple unresolved requests. The overall design can remain under review with this explicit condition.

### AUD-02 - Future Tests Lack Per-Case Evidence Provenance

- **Severity:** Medium
- **Location:** Design section 12, test matrix.
- **Evidence:** The table provides setup/stimulus, expected behavior, and safety property, but no evidence-source column. The introductory note and final “Mock versus controller evidence” row are global; they do not classify the source for each preceding case. The table also omits explicit rows for terminal duplicate requests, capability freshness/applicability changes, and individual mode/armed/health/interlock failures.
- **Why it matters:** Reviewers cannot distinguish a mock assertion from a protocol-backed claim for each requirement, or tell which missing preconditions have a direct regression case.
- **Recommended correction:** Add evidence source/level to every row (`unit fake`, packet parser test, approved SITL protocol test, or not yet testable), expected observability, and limitations. Add the listed gate and terminal-duplicate cases. Keep protocol/SITL tests behind a separate approved command-execution gate.
- **Blocks freeze:** Blocks freezing the verification plan; does not invalidate the conservative state model.

### AUD-03 - Attempt-Record Atomicity Is Ambiguous

- **Severity:** Medium
- **Location:** Design section 3.1, item 14; section 3.2, “Prior unknown outcome”; section 11, process crash row.
- **Evidence:** The text says to record the attempt “before/atomically with” transport operation and elsewhere proposes a durable write-ahead registry. A local durable write and a remote network send cannot be one atomic transaction under the described architecture.
- **Why it matters:** An implementer needs to know how to classify crashes after journal write but before send, during send, and after send before local result persistence. Ambiguous wording can create false `FAILED` or duplicate-resubmission behavior.
- **Recommended correction:** Specify a write-ahead state transition and durability boundary before invoking transport; treat a crash after the durable attempt marker as potentially transmitted/`UNKNOWN` unless local evidence proves no invocation. Do not imply distributed atomicity. Define how a definite pre-send failure is durably distinguished.
- **Blocks freeze:** Blocks the persistence/crash-recovery portion until the write-ahead protocol and crash cases are explicit.

### AUD-04 - Existing Symbolic MAVLink Mapper Is Not Called Out in Baseline

- **Severity:** Low
- **Location:** Design sections 1, 2.2, and 15.
- **Evidence:** Current `MavlinkArduPilotTransport::map_intent_to_mavlink()` contains symbolic descriptors for four intents, while `supports_intent()` returns false and `send_command()` returns false. `RealMavlinkTransportUsesExplicitSupportedSubset` verifies unsupported capabilities, false send, and no `last_command`. Prior Phase 8.2.6 explicitly says the symbolic mapper entries are not approved mappings.
- **Why it matters:** The non-dispatch claim is correct, but a future reader could mistake dormant descriptors for approved mappings or infer that all intent mappings exist (the mapper returns none for `FORMATION_CHANGE`).
- **Recommended correction:** Add a baseline note that these private symbolic descriptors exist but are unreachable from the current send path, non-authoritative, and not approved mappings. Keep all five intents unsupported.
- **Blocks freeze:** Does not block the safety model; improves traceability and prevents accidental reuse.

**Finding count:** Critical 0; High 1; Medium 2; Low 1; Informational 0.

## 13. Open Decisions That Limit Freeze

The document correctly records the principal unknowns. Before a dispatch implementation is authorized, resolve at least:

1. Selected MAVLink command/mission protocol and verified ACK/progress/terminal/cancellation semantics for each independently approved intent.
2. Unique request-response correlation, including the single-flight default when correlation cannot be established.
3. Durable write-ahead registry, process-crash boundaries, retention, and restart disposition.
4. Same-command/new-sequence blocking and authorized manual release.
5. Per-intent telemetry, mode, armed, health, interlock, identity, and freshness requirements.
6. Wall-clock trust/rollback policy for Unix-epoch TCS expiry.
7. MAVLink authentication/signing and replay threat model.
8. Controller/session and firmware capability provenance.
9. Reconciliation evidence and operator authority when controller evidence is unavailable.
10. Simulator and future command-integration test environment.

These are appropriately marked open rather than silently assumed. The highest-priority freeze condition is correlation/single-flight behavior; the others constrain only the relevant implementation decisions.

## 14. Overall Verdict and Recommended Next Action

**Verdict: PASS WITH LIMITATIONS.** The core design is coherent, conservative, contract-compatible, and explicit about the absence of controller evidence. No unsupported MAVLink behavior is asserted as established. However, the correlation concurrency default, write-ahead crash semantics, and per-case test evidence provenance need focused design clarification before those portions are frozen or implemented.

**Recommended next action:** Create a narrowly scoped Phase 8.3.2 design revision addressing AUD-01 through AUD-03 and the low-severity mapper note. Keep the current design under review until the correlation policy and crash model are explicit. Do not begin command mapping or dispatch implementation solely on the basis of this audit.

## 15. Final Repository Verification

Initial status was `No commits yet on main`, with 295 staged, 75 modified, and 63 untracked entries. After this audit report is created, expected status is the same branch and staged/modified counts, with exactly one additional untracked path: `PHASE_8.3.1_INDEPENDENT_DESIGN_AUDIT_REPORT.md`.

No source, test, contract, build, Phase 8.3 design, or pre-existing workspace file was edited. No file was staged or committed. `git diff --check` passed after report creation; a direct trailing-whitespace check of this untracked report also passed because Git's tracked diff check does not include untracked files.
