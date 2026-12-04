# Phase 8.3 - Dispatch-Readiness Design

**Project:** Adaptive Flight Control / Ballistic Mushroom
**Component:** Layer 4 - Flight Controller Adapter
**Phase:** 8.3 / revision 8.3.2
**Type:** Design-only; no implementation
**Target:** ArduPilot SITL as a future integration target
**Transport:** MAVLink; simulator pluggable, Gazebo preferred for later integration
**Status:** Proposed for independent review
**Baseline:** Phase 8.2.7.6 non-dispatch adapter, independently verified with limitations

## Revision History

- **Phase 8.3:** Initial dispatch-readiness design; no implementation authorized.
- **Phase 8.3.2:** Adds requirement IDs and glossary, conservative single-flight behavior, non-atomic attempt-record/crash semantics, per-test evidence provenance, and explicit implementation status for each gate. This remains a proposed design; it does not enable dispatch.

## Classification Key

Every requirement or decision in this document is marked as one of:

- **Existing contract** - established by the current TCS, generic Layer 4 API, or inspected adapter behavior.
- **Proposed design** - recommended future behavior; not implemented or authorized by this document.
- **Open decision** - evidence or approval is insufficient to finalize the requirement.

A proposal in this document is not a capability claim, an implementation guarantee, or authorization to transmit a command.

## Requirement IDs and Glossary

| ID | Requirement |
|---|---|
| `DRG-001` | Apply the complete fail-closed dispatch-readiness gate and recheck volatile prerequisites before any future transport invocation. |
| `COR-001` | Associate controller evidence only with an unambiguous controller/session/request; otherwise preserve uncertainty. |
| `SFL-001` | Until correlation is proven, allow at most one possibly-transmitted attempt without an approved terminal disposition per defined vehicle/control scope. |
| `PER-001` | Treat durable local recording and network transmission as separate non-atomic events; preserve ambiguity across crashes. |
| `ACK-001` | Distinguish local acceptance, transport write, controller acknowledgement, execution evidence, and terminal outcome. |
| `DUP-001` | Preserve local `(command_id, sequence_id)` and canonical payload conflict checks without claiming controller-side deduplication. |
| `CAN-001` | Do not treat cancellation request or acknowledgement as proof of cessation. |
| `CAP-001` | Fail closed for `UNSUPPORTED`/`UNKNOWN`; evaluate all `CONDITIONAL` requirements explicitly. |
| `REC-001` | Keep unresolved outcomes blocked until sufficient, correlated evidence or an approved recovery disposition exists. |
| `TST-001` | Give each future test a unique ID, requirement link, evidence provenance/strength, expected behavior, safety property, level, and proposed status. |
| `SAF-001` | Keep all five real intents unsupported and the current implementation non-dispatching unless a separate implementation phase is approved. |

| Term | Definition for this design |
|---|---|
| Dispatch attempt | A local operation crosses the final eligibility gate and begins the transport invocation boundary. It does not imply that bytes were sent or received. |
| Submission | Avoid using this term without qualification. `Local submission attempt` means the adapter invoked its transport API; `controller acceptance` requires correlated controller evidence. |
| Acknowledgement | A protocol response whose source, session, request association, and semantics have been validated. A local boolean or mock event is not a controller acknowledgement. |
| Execution evidence | Correlated controller evidence that the requested operation began or progressed; it is distinct from acceptance and completion. |
| Terminal outcome | Correlated evidence satisfying an approved command-specific success, failure, or cessation criterion. A local terminal label is not automatically controller proof. |
| Reconciliation | Conservative evaluation of recorded local and controller evidence for one unresolved attempt; it never resends the original command. |
| Unresolved attempt | A possibly-transmitted attempt without sufficient evidence to establish whether it was accepted, active, or terminal. Includes `UNKNOWN` and crash-recovered ambiguity. |
| Single-flight slot | The scope exclusion held from durable `MAY_TRANSMIT` intent until verified proof of non-invocation or approved correlated terminal evidence. It remains held for known active states as well as `UNKNOWN`. |
| Controller identity | The validated controller/vehicle identity plus a session generation or equivalent continuity evidence. MAVLink system/component IDs alone do not prove session continuity. |
| Safe to retry | Not a default state. It may be concluded only when approved evidence proves the original attempt could not have been accepted/executed, or a separately approved idempotency protocol makes repetition safe. |
| Supported capability | A current, applicable capability declaration; it does not by itself establish runtime preconditions or authorize transmission. |

## 1. Architecture and Scope

**Existing contract:** Layer 3 emits a controller-independent TCS v2.0. Layer 4 owns controller-specific eligibility, protocol translation, transport, and execution evidence. The generic `cfr_validator::layer4::IFlightControllerAdapter` is the current API boundary.

**Proposed design:** Keep the future dispatch path inside Layer 4. Internally separate request validation, identity/duplicate registry, dispatch authorization, transport-write outcome, controller-evidence collection, and reconciliation. These can be private components; this design does not require a new public API or architectural layer.

**Existing contract:** The current ArduPilot transport is non-dispatching. All five real intents report `UNSUPPORTED`; its `send_command()` returns false. A private symbolic descriptor mapper exists but is unreachable from the current send path and is not an approved mapping. The local fake transport exists for tests and is not controller evidence.

**Proposed design:** Treat the future path as a sequence of evidence gates. No single local method return, UDP write, heartbeat, or mode observation may be described as proof of controller acceptance or operation completion.

**Open decision:** The MAVLink message/profile, command-specific response behavior, authentication configuration, and selected simulator transport have not been approved for a dispatch implementation. Gazebo is a preference, not a verified integration contract.

**Scope boundary:** This is a design artifact only. It does not implement command mapping, outbound command transmission, retries, cancellation commands, SITL flight operations, or physical-vehicle interaction.

## 2. Current Baseline and Inherited Invariants

### 2.1 TCS and API

- **Existing contract:** TCS `contract_version` is `2.0`; `command_id` and `sequence_id` are separate identity fields.
- **Existing contract:** TCS includes `generated_at_ms`, `valid_until_ms`, `intent`, `parameters`, `velocity_frame`, `constraints`, `generation_status`, and ordered trajectory `points`.
- **Existing contract:** The TCS timestamp semantics are Unix epoch milliseconds. Validity is inclusive at generation and exclusive at expiry: `generated_at_ms <= current_time_ms < valid_until_ms`.
- **Existing contract:** The current local identity key is `(command_id, sequence_id)`. A new sequence ID is a different key; local key behavior alone is not a controller-side deduplication guarantee.
- **Existing contract:** The generic Layer 4 interface remains unchanged. It exposes connection, capability, vehicle state, prepare, execute, status, cancellation, and disconnect operations. It does not itself provide a protocol-specific correlation ID or durable registry contract.
- **Existing contract:** The generic lifecycle vocabulary includes `RECEIVED`, `VALIDATING`, `CHECKING_CAPABILITIES`, `READY`, `REJECTED`, `SUBMITTED`, `ACKNOWLEDGED`, `EXECUTING`, `COMPLETED`, `FAILED`, `CANCELLED`, and `UNKNOWN`. This design does not redefine or add public states.
- **Existing contract:** Layer 3 remains independent of ArduPilot and MAVLink.

### 2.2 Safety Invariants

- **Existing contract:** Invalid TCS, unsupported contract version, unsupported capability, expired requests, and unavailable prerequisites fail closed in the current adapter path.
- **Existing contract:** All five real ArduPilot intents remain `UNSUPPORTED`: `ALTITUDE_CHANGE`, `WAYPOINT_NAVIGATION`, `FORMATION_CHANGE`, `HOLD_LOITER`, and `ABORT_RTL`.
- **Existing contract:** Active execution state can become `UNKNOWN` when required communication evidence is stale; uncertainty persists across telemetry recovery/reconnect. Local terminal outcomes are not overwritten merely by telemetry loss. This does not make every current local terminal label controller-confirmed evidence.
- **Proposed design (`SFL-001`):** No dispatch eligibility for any potentially conflicting request while an earlier possibly-transmitted attempt remains unresolved in the same logical vehicle/control scope. This is stronger than the local identity key and does not redefine `(command_id, sequence_id)`.
- **Existing contract:** No exactly-once delivery, controller receipt, controller execution, or durable across-restart guarantee is established by the current local registry.

## 3. Dispatch-Readiness Gate

### 3.1 Gate Ordering

**Proposed design (`DRG-001`, `DUP-001`, `SFL-001`):** Evaluate and record checks in this order. The order ensures a known identity conflict is not hidden by transient telemetry or readiness failures, while no new request bypasses fail-closed validation.

1. Take a stable value snapshot of caller input; reject if snapshotting cannot be completed safely.
2. Canonicalize the complete TCS v2.0 payload and compute/retain its local identity association.
3. Resolve existing identity: identical payload returns the existing local record without retransmission; conflicting payload is rejected; unresolved prior outcome blocks dispatch.
4. Validate TCS structure, version, finite/range/order rules, generation status, and all execution-relevant fields.
5. Evaluate expiry against a single explicitly selected effective-time source.
6. Validate constraints and intent-specific semantics using the current contract and approved Layer 4 validators.
7. Evaluate capability support and conditional capability predicates.
8. Verify active connection and expected controller identity/session.
9. Verify required telemetry availability, provenance, and freshness.
10. Verify current mode, armed state, health, and other operation preconditions.
11. Verify no local shutdown, disconnect, cancellation, or safety interlock blocks dispatch.
12. Verify no unresolved possibly-transmitted attempt holds the logical vehicle/control scope under `SFL-001`.
13. Recheck volatile preconditions immediately before transport invocation; bind the check to the selected controller session.
14. Apply `PER-001`: persist a durable attempt-intent record before invoking the transport if future dispatch is approved. Persistence and network transmission are separate, non-atomic events; use the crash rules in Section 6.2.

**Proposed default (`SFL-001`):** The execution scope is one validated controller identity/session as owned by one adapter authority. Until request-response correlation and restart recovery are proven, permit at most one possibly-transmitted attempt without approved terminal disposition in that scope, regardless of `command_id`. A second request is blocked, even when it has a different command ID. An identical duplicate may return the existing local record but must not invoke transport again. A conflicting duplicate is rejected without changing the existing record.

**Proposed default (`SFL-001`, `REC-001`):** `UNKNOWN`, timeout after possible transmission, or controller disconnect retains the single-flight restriction. Reconnection, including to the same system/component IDs, does not clear it. A local terminal label, local cancellation request, or cancellation acknowledgement alone does not release it. Release requires protocol/session-correlated evidence establishing a terminal disposition under an approved profile, or an explicitly approved recovery disposition that cannot be mistaken for controller evidence. If neither exists, retain the unresolved record and block further dispatch in that scope.

**Proposed default (`SFL-001`, `PER-001`):** After restart, if durable history is missing, corrupt, or cannot establish that no unresolved attempt existed for the controller scope, treat the scope as unresolved and prohibit dispatch. The design does not claim that an in-memory registry or a new process can reconstruct the missing outcome.

**Open decision:** Define how the controller execution scope survives process restart and how the application discovers that a prior adapter authority may have issued an attempt. Until a durable cross-restart authority/lock design is approved, a fresh adapter instance must not assume an empty journal means a clean controller scope.

### 3.2 Gate Evidence and Failure Behavior

| ID / check | Classification and status | Required evidence and validation rule | Failure behavior / recoverability | Existing record effect |
|---|---|---|---|---|
| `DRG-002` Stable TCS snapshot | **Existing contract:** current adapter copies caller input before validating/storing; **proposed:** future dispatch reuses that immutable prepared snapshot | Complete value snapshot before canonicalization | Reject if validation/snapshot cannot complete; corrected input may be resubmitted as a new request | Do not mutate another record |
| `DRG-003` TCS version and structure | **Existing contract** | Full TCS v2.0 validation; never guess unknown versions | Reject; corrected request may be submitted under valid identity | Preserve existing record |
| `DUP-001` Identity and canonical payload | **Existing contract** | `(command_id, sequence_id)` plus complete canonical payload equality | Same-key conflict rejects; same payload returns local record without transport call | Existing record unchanged |
| `DRG-004` Expiry | **Existing contract** | Unix epoch milliseconds; reject at `now >= valid_until_ms` | Expired request is not re-evaluable; new TCS required | Existing record unchanged |
| `DRG-005` Generation status | **Existing contract** | `GENERATED` only | Reject; same TCS cannot be repaired in place | Existing record unchanged |
| `DRG-006` Constraint validity and enforcement | **Existing contract:** schema/TCS validation checks constraint representation and structure; **proposed:** selected adapter must prove it can enforce/preserve all applicable constraints; **open:** current Layer 4 source does not establish full constraint-versus-points enforcement for arbitrary caller TCS | Validate encoded constraint contract and demonstrate operation-specific enforcement; do not claim representation alone means enforcement | Reject if malformed or any required constraint cannot be enforced; may be recoverable only by a newly valid plan | Preserve existing record |
| `CAP-001` Intent capability | **Existing contract:** five real intents are `UNSUPPORTED`; **proposed:** `SUPPORTED` evidence must be current/applicable | Approved controller/vehicle/firmware capability evidence plus current applicability | Reject unsupported/unknown; potentially re-evaluate after verified capability refresh | Preserve prior execution outcome |
| `CAP-002` Conditional capability | **Existing contract:** enum permits `CONDITIONAL`; **proposed:** evaluate every declared condition explicitly | Current evidence for every condition | Reject if false, unavailable, stale, or ambiguous; potentially re-evaluate | Preserve prior execution outcome |
| `DRG-007` Controller connection and identity | **Proposed design** | Validated expected system/component identity and bound session; IDs alone do not prove session continuity | Reject before transmission; re-evaluate after re-identification | Preserve prior execution outcome |
| `DRG-008` Required telemetry | **Proposed design** | Per-operation field list, freshness, provenance, and identity checks | Reject if missing, stale, malformed, or untrusted; recoverable after new valid evidence | Preserve prior execution outcome |
| `DRG-009` Mode, armed, health | **Proposed design; health model open** | Operation-specific mode/armed evidence and approved health evidence; heartbeat alone is insufficient | Reject if invalid/stale/unknown; re-evaluate only with new evidence | Preserve prior execution outcome |
| `DRG-010` Shutdown/interlocks | **Proposed design; authoritative source open** | Local lifecycle plus approved operator/safety interlock evidence | Reject or remain blocked; recovery requires authorized reset | Do not clear existing record |
| `SFL-001` Unresolved-attempt exclusion | **Proposed design; not implemented** | Single-flight scope state and correlated recovery evidence | Block while unresolved; only approved evidence/recovery can release | Keep existing record `UNKNOWN` where outcome is uncertain |
| `DRG-011` Final pre-send recheck | **Proposed design** | Same controller session and still-valid volatile prerequisites immediately before transport invocation | Do not invoke transport; re-evaluate after a complete new gate pass | Do not create a possibly-transmitted attempt |

**Open decision:** The current TCS has no explicit safety-interlock, health-status, controller-session, or application-level controller-correlation fields. Their sources, freshness, ownership, and future API/private metadata representation require design approval. Do not add them to TCS v2.0 in this phase.

### 3.3 Time Source

**Existing contract:** TCS generation and expiry timestamps are Unix epoch milliseconds; the exact expiry instant is invalid.

**Proposed design (`DRG-004`):** At admission, use a trusted synchronized wall clock to validate TCS epoch timestamps. Convert remaining TCS validity into a local `steady_clock` deadline for subsequent local timeout measurement; do not compare controller boot time or local monotonic values directly with TCS epoch values. If wall-clock trust/synchronization is unavailable, fail closed. This is a proposed clock policy, not a new TCS semantic or implemented clock service.

**Open decision:** Select wall-clock trust/rollback bounds and behavior for a clock correction after admission. The generic interface currently accepts caller-supplied `current_time_ms`; this design does not silently replace that API.

## 4. Status Ownership and Transition Table

### 4.1 Evidence Domains

- **Existing contract - local adapter state:** The adapter's own validation, preparation, transport invocation/result, lifecycle record, and observed time. Local state proves only what the adapter did or observed locally.
- **Proposed design - controller-reported state:** A protocol response or telemetry report accepted only after source identity, session, message integrity, request correlation, and freshness checks. Exact message semantics remain protocol-profile-specific.
- **Proposed design - reconciled execution state:** A conservative conclusion from local events plus sufficiently correlated controller evidence. Reconciliation must preserve `UNKNOWN` when evidence cannot distinguish not-received, accepted, running, or terminal outcomes.

### 4.2 Transitions (`ACK-001`, `REC-001`)

| Current state | Event/evidence | Proposed next state | Evidence source and conditions |
|---|---|---|---|
| No record | Local request passes validation and preparation | Prepared local result; no execution claim | **Existing contract:** local validation only. The public API returns `PrepareResult`; preparation does not itself create a `READY` execution record. |
| Prepared | Dispatch gate passes; durable intent record is committed; transport invocation begins | `SUBMITTED` | **Proposed design:** local attempt began. It does not prove successful write, controller receipt, acceptance, or execution. |
| `SUBMITTED` | Local transport reports write success | Remain local `SUBMITTED` | **Proposed design:** write success is local transport evidence only; not controller receipt. |
| `SUBMITTED` | Correlated controller acceptance response | `ACKNOWLEDGED` | **Proposed design:** response must match target controller/session and request correlation; exact MAVLink message and accepted result semantics are **Open decision**. Acceptance is not operation start. |
| `ACKNOWLEDGED` | Correlated evidence that operation began | `EXECUTING` | **Proposed design:** command-specific execution evidence required; ACK alone is insufficient. Exact protocol evidence is **Open decision**. |
| Active (`SUBMITTED`, `ACKNOWLEDGED`, `EXECUTING`) | Communication timeout, controller loss, stale required telemetry, identity/session uncertainty | `UNKNOWN` | **Proposed design:** do not infer `FAILED` or non-receipt. Preserve the original attempt and prohibit retry by default. |
| Active | Correlated authoritative terminal-success evidence | `COMPLETED` | **Proposed design:** require command-specific terminal evidence, correct session/request correlation, valid source, and approved completion criterion. Details are **Open decision**. |
| Active | Correlated authoritative terminal-failure evidence | `FAILED` | **Proposed design:** require explicit terminal failure evidence; transport loss alone is not failure. A provable local failure before transport invocation may be represented as a local pre-send failure, not controller rejection. |
| Active | Local cancellation requested | Remain active or become `UNKNOWN` if outcome becomes uncertain | **Proposed design:** request is not cancellation confirmation or cessation evidence. |
| Active | Correlated controller cancellation acceptance | Remain active/`UNKNOWN` pending cessation | **Proposed design:** acknowledgement of cancellation request is not proof the operation stopped. |
| Active | Correlated evidence of cessation and final cancellation outcome | `CANCELLED` or other terminal state | **Proposed design:** exact criteria and race with natural completion are **Open decision**. A local cancellation label without such evidence does not release the single-flight restriction. |
| `UNKNOWN` | Fresh heartbeat or generic telemetry returns | Remain `UNKNOWN` | **Proposed design:** communication recovery alone does not reconcile command outcome. |
| `UNKNOWN` | Sufficient correlated terminal evidence | Reconciled terminal state | **Proposed design:** apply only after approved evidence and reconciliation rules; otherwise remain `UNKNOWN`. |
| Any | Conflicting, delayed, uncorrelated, or insufficient evidence | Preserve conservative current state; generally `UNKNOWN` for unresolved operation | **Proposed design:** do not let arrival order alone overwrite stronger or terminal evidence. |
| Terminal | Unrelated stale telemetry or reconnect | Preserve terminal state | **Existing contract:** terminal local state is not overwritten by telemetry loss. Whether local terminal state has controller proof depends on the transition evidence recorded. |

**Existing contract:** The generic enum includes `READY`, but `prepare()` returns a separate `PrepareResult`; do not imply the current adapter creates a public `READY` execution record.

**Open decision:** The current generic enum has no separate `TRANSPORT_WRITE_SUCCEEDED`, `CANCEL_REQUESTED`, `RECONCILING`, or `CONTROLLER_UNKNOWN` values. The internal evidence model may distinguish these without changing the public API; whether upstream consumers need new public states requires a separate contract review.

### 4.3 Controller Correlation and Single-Flight Policy (`COR-001`, `SFL-001`)

**Proposed design - required default until correlation is proven:** Permit at most one possibly-transmitted attempt without an approved terminal disposition in an execution scope. The slot is held for `SUBMITTED`, `ACKNOWLEDGED`, `EXECUTING`, and `UNKNOWN` whenever the attempt may have been transmitted; it is released only by the conditions below. Do not overlap or initiate a conflicting dispatch while the slot is held. The scope is the logical vehicle/control authority, not merely a UDP socket or a TCS `command_id`. It is associated with configured deployment/vehicle identity, validated MAVLink system/component identity, and the current adapter/controller session. If continuity between identities or sessions cannot be established, conservatively treat them as the same potentially affected vehicle scope.

| Condition | Required behavior |
|---|---|
| A request is being validated/prepared but has not crossed the future durable-attempt/transport boundary | It does not occupy the possibly-transmitted slot. Normal validation and identity rules still apply. |
| One request has a durable attempt marker and transport may have been invoked | Hold the scope slot through `SUBMITTED`, `ACKNOWLEDGED`, `EXECUTING`, or `UNKNOWN` until definite no-send evidence or approved correlated reconciliation establishes a terminal disposition. |
| Earlier attempt becomes `UNKNOWN` | Block all new potentially conflicting attempts in the scope, including different command IDs and new sequence IDs. Do not infer non-receipt from timeout. |
| Controller disconnects | Retain the slot and unresolved record. Disconnect does not prove the command stopped or was not received. |
| Reconnect to the same apparent controller | Retain the slot. Matching system/component IDs or a new heartbeat alone is not reconciliation. |
| Reconnect to a different or unverified identity | Retain the old slot. Do not treat a changed ID as a new safe vehicle scope without approved identity/physical-target evidence and operator authorization. |
| Local `COMPLETED`, `FAILED`, or `CANCELLED` label | Does not release the slot unless the recorded evidence qualifies under the approved transition rules. A proof that the transport was never invoked may establish a definite pre-send failure and release it. |
| Correlated controller terminal evidence | May release the slot only if the operation-specific profile says the evidence is terminal, attributable to the request, and consistent with prior evidence. |
| Identical duplicate | Return/reference the existing record; never invoke transport again. It does not acquire another slot. |
| Same key with changed payload | Reject `IDENTITY_CONFLICT`; do not change or release the original slot. |
| Same `command_id`, changed `sequence_id` | Treat as a distinct local key but block while the scope slot is unresolved. New sequence does not bypass single-flight. |
| Adapter restart with durable unresolved record | Restore the slot as unresolved; require reconciliation before release. |
| Adapter restart with missing, corrupt, or unavailable history | Fail closed for the affected scope. Missing history is not proof no transmission occurred. Block until an approved recovery procedure establishes safe disposition. |

**Proposed design:** The only ordinary release conditions are (a) verified proof that the transport was never invoked for this attempt, or (b) approved, correctly correlated controller evidence establishing a terminal outcome. A manual disposition may release the slot only under a separately approved role/evidence procedure; it must be auditable and must not be represented as controller confirmation.

**Open decision:** A process-local mutex cannot enforce single-flight across multiple adapter processes or hosts. Before implementation, define one durable authority/lease or other exclusive ownership mechanism for each logical vehicle scope, its crash behavior, and how stale ownership is recovered. Until then, dispatch across multiple authorities is prohibited by this proposed policy.

## 5. Acknowledgement and Execution-Evidence Model (`ACK-001`, `COR-001`)

| Event | Classification | What it proves | What it does not prove |
|---|---|---|---|
| Adapter accepts request locally | **Existing contract** | Local request passed the adapter's acceptance path | Transport invocation, controller receipt, or flight behavior |
| Request prepared locally | **Existing contract** | A local validated preparation/identity record exists | Dispatch authorization or controller knowledge |
| Transport method invoked | **Proposed design** | Local code attempted submission | Successful network write or controller receipt |
| UDP write reports success | **Proposed design** | Local operating system accepted the datagram for sending | Delivery, controller receipt, acknowledgement, or execution |
| Correlated controller acknowledgement | **Proposed design** | Controller reported a protocol-level response for a correlated request, subject to verified semantics | Operation began, completed, or aircraft followed the request |
| Execution-start evidence | **Proposed design** | Command-specific evidence supports that operation began | Completion or safe result |
| Terminal execution evidence | **Proposed design** | Correlated controller evidence reports terminal outcome under approved semantics | Broader aircraft safety or mission success beyond that command's defined scope |
| Local timeout | **Existing contract principle** | Expected evidence did not arrive within a local interval | That the controller never received or executed the request |

**Proposed design:** Correlation must identify the intended controller and the exact request. Candidate data includes validated system/component IDs, connection/session generation, local identity pair, local execution ID, protocol command identifier, and a protocol-level request token echoed by the controller. The correlation record must be persisted before a possibly transmitting operation.

**Open decision:** The selected MAVLink command/mission protocol and ArduPilot firmware behavior must be examined to determine what responses carry a command identifier, target identity, progress, and terminal meaning. Standard transport/message sequence numbers must not be assumed to equal the TCS identity or provide durable deduplication. If the selected protocol cannot echo a unique application request token, decide whether a private companion protocol, serialized command channel plus durable session ledger, or refusal to dispatch is required.

## 6. Dispatch-Intent Recording, Transmission, and Crash Recovery (`PER-001`)

**Proposed design, not implemented:** A future dispatch-capable adapter must use a durable, crash-consistent attempt journal before it can be authorized to transmit. The journal and network are separate systems. This design makes no claim that local persistence and network transmission can be one atomic transaction.

### 6.1 Ordered Events and Evidence

| Event | Status | What it establishes | What it does not establish |
|---|---|---|---|
| 1. Request validated locally | **Existing contract:** validation exists for current non-dispatch flow | Local TCS checks passed at that point in time | Dispatch eligibility, transport call, or controller receipt |
| 2. Dispatch eligibility evaluated | **Proposed design (`DRG-001`)** | Gate inputs passed at the evaluated instant for the selected scope | That volatile prerequisites remain true later or that transmission occurred |
| 3. Local attempt record prepared | **Proposed design (`PER-001`)** | An in-memory record is ready to persist, including identity, payload digest, scope, session, and evidence metadata | Durability or transport invocation |
| 4. Attempt-intent record durably persisted | **Proposed design (`PER-001`)** | A recoverable record exists before transport may be invoked | That the transport was invoked or any packet left the host |
| 5. Transport invocation begins | **Proposed design (`PER-001`)** | Local code crossed the possible-transmission boundary; the single-flight slot is held | That a datagram was emitted or controller received it |
| 6. Transport write result observed | **Proposed design (`ACK-001`)** | Local transport reported a result; successful write is local handoff evidence | Delivery, controller receipt, acceptance, or execution |
| 7. Correlated controller acknowledgement observed | **Proposed design (`COR-001`)** | A response matched the approved controller/session/request correlation and its verified protocol meaning | Execution start or completion unless the command-specific protocol explicitly proves it |
| 8. Correlated execution evidence observed | **Proposed design (`ACK-001`)** | Evidence supports operation start/progress under the approved profile | Successful completion or safe result |
| 9. Terminal outcome reconciled | **Proposed design (`REC-001`)** | Sufficient correlated evidence supports a specific terminal outcome | Broader vehicle safety beyond that operation's defined evidence |
| 10. Final outcome durably persisted | **Proposed design (`PER-001`)** | Restart recovery can retrieve the recorded reconciled outcome, subject to journal integrity | That a prior outcome was persisted if the durable write did not complete |

### 6.2 Crash Windows and Recovery

| Crash window | Restart interpretation | Required behavior |
|---|---|---|
| Before a durable attempt-intent record exists | Under the proposed strict ordering, transport must not be invoked before this durable record. Absence proves no attempt only if the journal is complete, trusted, and owned by the sole authority for the scope. | If journal completeness/authority cannot be established, treat the scope as unresolved; absence alone is not proof of no transmission. |
| After durable attempt-intent record, before/during transport invocation | The record says the attempt may proceed, but cannot prove whether invocation occurred. | Restore as unresolved/`UNKNOWN`, hold the single-flight slot, and do not resend. |
| After possible transmission, before write result or ACK is durably recorded | Controller receipt/acceptance is unknown. | Restore as `UNKNOWN`; no automatic retry or resubmission. |
| After ACK or execution evidence is observed but before it is durably persisted | The controller evidence may have existed but was lost in the crash. | Restore the last durable state as unresolved unless the journal proves a sufficient earlier terminal fact; reconcile without resending. |
| After terminal evidence is received but before final outcome persistence | The controller may have completed, but restart cannot rely on volatile evidence. | Restore as `UNKNOWN` and reacquire correlated evidence if the protocol permits; otherwise keep the scope blocked. |
| Journal missing, corrupt, incompatible, or unavailable after restart | Prior attempt history is not trustworthy. | Fail closed for the affected execution scope. Do not infer that no request was sent. Require approved recovery/manual disposition before releasing the slot. |

**Proposed design:** Persist a conservative `MAY_TRANSMIT`/attempt-intent marker before invoking transport. A crash after that marker is treated as possibly transmitted even if it may have occurred just before the function call. No state update after the network call can be atomic with the remote controller. A definitely-not-invoked failure may release the slot only when the current process can prove the invocation boundary was never crossed and durably records that result; a crash with an incomplete marker remains uncertain.

**Open decision:** Specify storage durability/fsync guarantees, schema/version migration, exclusive authority across processes/hosts, corruption handling, retention, and operator recovery. No journal implementation exists in the current adapter; this is a proposed future requirement, not an implemented guarantee.

### 6.3 Timeout and Communication-Loss Matrix

Default retry rule for every row: **Proposed design - no automatic retry or resubmission while receipt/execution is possible or outcome is `UNKNOWN`.**

| Scenario | Classification | Outcome/status | New command/retry | Reconciliation evidence |
|---|---|---|---|---|
| Connection fails before transport invocation | **Proposed design** | Known not attempted only if implementation proves invocation did not occur; local request rejected/failed-before-submit | A later new attempt may be considered after full gate recheck; no hidden retry | Local call sequencing and durable attempt record |
| Failure while invoking/writing transport | **Proposed design** | `UNKNOWN` if any bytes/datagram may have left process; local failure is not proof of non-delivery | Prohibit automatic retry | Correlated controller query/evidence or approved protocol guarantee of non-transmission |
| Write reports success, no controller acknowledgement | **Proposed design** | `UNKNOWN` after response deadline; write success is not receipt | Prohibit resubmission | Correlated controller record/operation evidence; otherwise remain blocked |
| ACK followed by telemetry loss | **Proposed design** | Preserve ACK as evidence of acceptance; execution outcome becomes `UNKNOWN` if required active evidence is lost | No duplicate request | Correlated execution or terminal evidence |
| Required telemetry becomes stale while possibly active | **Existing contract:** active state projects to persistent `UNKNOWN`. **Proposed design:** include explicit provenance/freshness per required field. | `UNKNOWN`, not `FAILED` | Block all potentially conflicting dispatch attempts in the logical vehicle/control scope | Reconciliation evidence for original request |
| Controller disconnects during execution | **Proposed design** | `UNKNOWN` unless terminal evidence was already established | No automatic retry | Reidentify same controller/session and retrieve correlated operation state |
| Reconnect to same controller identity | **Proposed design** | Existing unresolved record remains `UNKNOWN` | Do not resubmit | Fresh authenticated identity plus correlated controller-side status for original request |
| Reconnect to different controller identity | **Proposed design** | Original remains `UNKNOWN`; new controller is a different evidence source | Block potentially conflicting action until reviewed | Explicit identity/session match to original controller or operator-approved disposition |
| Delayed ACK after timeout | **Proposed design** | Accept only if still correlatable to exact request/session; otherwise preserve `UNKNOWN` | No retry due to late ACK | Protocol correlation token, ordering/session checks, verified semantics |
| Conflicting response/telemetry | **Proposed design** | `UNKNOWN` or preserve already authoritative terminal record according to approved precedence | No retry | Independent correlated authoritative evidence; otherwise operator/recovery process |

**Open decision:** Timeout durations, transport error classification, response windows, and the authoritative evidence source for each supported operation must be set from verified protocol/controller behavior and operational risk review. No universal timeout is specified here.

## 7. Duplicate and Retry Policy (`DUP-001`, `SFL-001`)

- **Existing contract (`DUP-001`):** Local identity is `(command_id, sequence_id)` and canonical payload equality determines whether a repeated local identity is equivalent.
- **Proposed design (`DUP-001`, `SFL-001`):** Same identity and identical payload returns/references the existing record and never implicitly invokes transport a second time. During an unresolved scope slot, this is a lookup only, not a new dispatch.
- **Existing contract:** Same identity with different canonical payload is `IDENTITY_CONFLICT`; existing state is unchanged.
- **Existing contract:** Same `command_id` with a different `sequence_id` is a distinct compound key in the current local implementation.
- **Proposed design (`SFL-001`):** While an attempt may have been transmitted, block every new potentially conflicting attempt in the same logical vehicle/control scope, including different command IDs. A new sequence must not bypass the scope restriction.
- **Proposed design:** Same identity after a terminal outcome returns that terminal record; it does not resubmit. A deliberate new sequence is a new request and must pass the whole gate and acquire the free scope slot.
- **Proposed design:** After a correlated terminal result releases the scope slot, a new sequence may be considered only as a new request and must pass the whole gate. **Open decision:** Product/producer semantics must define when reuse of a `command_id` after terminal completion is appropriate; the compound key does not establish intent-level equivalence.
- **Proposed design (`PER-001`, `SFL-001`):** Adapter restart does not clear the scope slot. Missing, corrupt, incompatible, or unowned history blocks dispatch. No cross-restart deduplication guarantee exists until a durable registry and exclusive scope authority are designed and tested.
- **Proposed design:** No exactly-once guarantee. If controller-side deduplication/correlation cannot be established, ambiguous attempts stay `UNKNOWN` and resubmission stays prohibited by default.
- **Proposed design:** No automatic retry for validation rejection, transport ambiguity, missing ACK, unknown execution, or cancellation uncertainty. A new deliberate attempt requires a distinct reviewed decision and cannot be hidden inside transport retries.

## 8. Cancellation Semantics (`CAN-001`)

| Stage | Classification | Meaning |
|---|---|---|
| Cancellation requested locally | **Proposed design** | Local intent to cancel was recorded. The operation may still be active. |
| Cancellation request prepared | **Proposed design** | Request is locally formed and validated; no transmission is implied. |
| Cancellation request transmitted/write success | **Proposed design** | Transport attempt/write only; no proof controller received it. |
| Controller acknowledges cancellation request | **Proposed design** | Controller reports request acceptance under verified protocol semantics; cessation is not yet proven. |
| Controller-confirmed cessation | **Proposed design** | Correlated command-specific evidence establishes operation stopped. Natural completion/failure races must be resolved. |
| Final cancellation result | **Proposed design** | Mark `CANCELLED` only if approved evidence establishes cessation and cancellation as the final outcome; otherwise retain active/`UNKNOWN` or report another terminal result. |

- **Proposed design:** During communication loss, cancellation cannot be treated as confirmed. The execution remains `UNKNOWN` if its outcome cannot be established.
- **Proposed design:** An `UNKNOWN` execution cannot be assumed cancellable; first reconcile whether it is active and which controller/session owns it.
- **Open decision:** Define protocol-level cancellation behavior and race precedence when cancellation overlaps natural completion or failure.
- **Existing contract:** No cancellation command is implemented or authorized by this design.

## 9. Capabilities and Preconditions (`CAP-001`, `DRG-007` through `DRG-010`)

| Capability | Classification | Future gate rule |
|---|---|---|
| `SUPPORTED` | **Existing contract:** capability enum value. **Proposed design:** | Require evidence current, applicable to the selected controller/firmware/vehicle type, and sufficient for this exact operation. It is not a substitute for runtime preconditions. |
| `UNSUPPORTED` | **Existing contract:** capability enum value. **Proposed design:** | Reject; do not map or infer another command. |
| `UNKNOWN` | **Existing contract:** capability enum value. **Proposed design:** | Fail closed and reject dispatch. |
| `CONDITIONAL` | **Existing contract:** capability enum value. **Proposed design:** | Evaluate every named condition from current evidence; reject if a condition is false, unavailable, stale, or ambiguous. |

### Required Precondition Families

- **TCS validity, expiry, generation status, intent parameters, constraints, and duplicate state:** **Existing contract** for fields and current checks; **Proposed design** to rerun volatile checks immediately before dispatch.
- **Controller identity/session:** **Proposed design** to bind all evidence to the expected system/component and connection generation. **Open decision:** authentication, signing, key lifecycle, and anti-spoofing requirements for the selected MAVLink configuration.
- **Heartbeat and telemetry freshness:** **Existing contract:** current adapter checks heartbeat, position, altitude, heading, mode, armed validity, and vehicle identity; existing thresholds are configured (default heartbeat/mode 5000 ms, position/altitude/heading 3000 ms). **Proposed design:** derive per-operation required-field sets and document source timestamps/clock domain. These values are implementation defaults, not universal safety limits.
- **Mode and armed state:** **Existing contract:** current transport decodes mode/armed evidence from validated heartbeat; unknown mode is not readiness. **Proposed design:** exact allowed states are operation- and vehicle-specific. **Open decision:** approved mode/armed policy for every future supported intent.
- **Vehicle health:** **Open decision:** the current adapter does not establish a comprehensive vehicle-health model. Identify required health messages, validity, freshness, and failure behavior before implementation.
- **Interlocks and shutdown:** **Proposed design:** an active shutdown, operator inhibit, emergency interlock, or adapter lifecycle transition blocks a new dispatch. **Open decision:** define authoritative interlock source and reset authorization.
- **Simulator/controller capability applicability:** **Proposed design:** capability cache is invalidated when controller identity, firmware, vehicle type, or session changes. **Open decision:** how those characteristics are discovered and cryptographically/trustworthily validated.

**Safety restriction:** Until an approved capability and precondition profile exists, each of the five real intents remains `UNSUPPORTED`.

## 10. Unknown-Outcome Reconciliation (`REC-001`)

**Proposed design:** Reconcile without sending or repeating the original flight command.

1. Freeze every potentially conflicting dispatch attempt in the logical vehicle/control scope, regardless of request identity, command ID, or sequence.
2. Preserve the local attempt record, canonical payload digest, timestamps, transport result, controller identity/session, and all received evidence.
3. Establish whether the currently connected controller is the original controller. A new heartbeat alone does not prove same session or current operation state.
4. Obtain fresh evidence from an approved controller query/report that can be correlated to the original request and whose semantics distinguish accepted, active, completed, failed, or cancelled.
5. Validate response identity, session, correlation token, ordering, freshness, and consistency with previously recorded evidence.
6. Reconcile to a terminal state only when approved authoritative evidence is sufficient. A generic heartbeat, position, mode, or armed state is not by itself proof that the request completed or never executed.
7. If evidence indicates active execution, retain an active state only if the protocol profile establishes that state. If evidence conflicts or is insufficient, remain `UNKNOWN`.
8. If the original controller cannot provide adequate evidence, keep the scope blocked. Any manual disposition requires an approved role/evidence procedure and does not become controller confirmation. Do not automatically resubmit.

**Open decision:** Whether ArduPilot exposes a queryable, durable record for each relevant command; whether it can correlate such a record to a TCS identity; and whether the selected command interface has sufficient terminal evidence must be established for every proposed intent. If it cannot, the safe disposition may be permanent `UNKNOWN` plus a blocked scope, not automatic recovery.

**Open decision:** Define authorized human roles, evidence needed for manual resolution, audit logging, retention, and whether manual disposition may unblock a new request. This document does not authorize an operator to declare success without evidence.

## 11. Threats, Failure Modes, and Mitigations

| Threat/failure | Classification | Mitigation or required decision |
|---|---|---|
| Datagram lost after local write reports success | **Proposed design** | Keep controller receipt unproven; timeout becomes `UNKNOWN`; no retry. |
| Datagram delivered but ACK lost/delayed | **Proposed design** | Correlate late evidence; never infer non-receipt from timeout; block duplicate. |
| Duplicate or replayed response | **Proposed design** | Validate controller/session, request token, ordering, and replay window; exact protocol controls are **Open decision**. |
| Response from unexpected controller/component | **Existing contract:** identity validation exists for telemetry. **Proposed design:** | Reject as evidence for the request; do not update its state. |
| Telemetry stale but UDP socket remains open | **Existing contract** | Freshness and socket state are separate; active outcome becomes `UNKNOWN` when required evidence is lost. |
| Different controller on reconnect | **Proposed design** | Do not apply its evidence to the old request; keep original outcome uncertain. |
| Process crash around write-ahead record and network invocation | **Proposed design (`PER-001`)** | Local persistence and network send are non-atomic. Persist a `MAY_TRANSMIT` intent first; on crash after that marker, restore `UNKNOWN` and hold the scope even if invocation may not have occurred. Current in-memory registry is insufficient. |
| Caller mutates a TCS after preparation | **Existing contract:** prepared snapshot is used by the current adapter. **Proposed design:** | Preserve immutable snapshot and canonical digest across all internal dispatch stages. |
| Command ID reused with new sequence | **Existing contract:** compound local identity makes it distinct. **Proposed design (`SFL-001`):** | A distinct key does not bypass an unresolved vehicle-scope slot; after terminal release, apply the separately approved producer policy. |
| Spoofed/unauthenticated MAVLink traffic | **Open decision** | Review MAVLink signing/authentication, key provisioning, trust boundary, and threat model. Do not assume UDP source address is authentication. |
| Conflicting local and controller state | **Proposed design** | Record both evidence streams; apply approved evidence precedence; unresolved conflict remains `UNKNOWN`. |
| Concurrent authorities/disconnect during dispatch | **Existing contract:** current adapter serializes calls only within one process. **Proposed design (`SFL-001`, `PER-001`):** | Require one exclusive durable authority per logical vehicle scope; local mutex is insufficient cross-process. Disconnect does not release a held slot. |

## 12. Test Strategy (Design Only, `TST-001`)

No executable tests are added in Phase 8.3.2. Every row below is a **proposed future test**, not an implemented or passing test. Evidence categories are not interchangeable:

- **Local adapter state:** verifies local validation/state handling only.
- **Deterministic mock transport:** injects simulated results; does not prove protocol behavior or controller receipt.
- **Transport-layer observation:** verifies local socket/API behavior; does not prove remote delivery.
- **Controller protocol response:** requires a verified protocol profile and response correlation.
- **Controller telemetry:** proves only the fields and semantics verified for the selected source; generic heartbeat is not execution evidence.
- **Persisted recovery record:** verifies durable local journal behavior; does not prove controller state.
- **Independently reconciled controller evidence:** requires an approved controller query/report with request attribution and verified semantics.

| Test ID | Requirement | Scenario and setup | Stimulus | Evidence source | Evidence strength / limitation | Expected result | Safety property | Level / status |
|---|---|---|---|---|---|---|---|---|
| `TST-001` | `DRG-003` | Malformed TCS, unsupported version, or failed generation status | Submit new request | Local adapter state | Proves validation/rejection only | Reject before future transport invocation | Invalid data cannot dispatch | Unit; proposed |
| `TST-002` | `DRG-004` | TCS expiry equals effective time | Submit at exact `valid_until_ms` | Local clock injection | Proves boundary logic only | Reject as expired | Expired plan cannot dispatch | Unit; proposed |
| `TST-003` | `CAP-001` | Requested capability is `UNKNOWN` | Evaluate gate | Capability fixture/local adapter state | Does not prove controller capability | Reject/fail closed | Unknown is not support | Unit; proposed |
| `TST-004` | `DRG-008` | Required telemetry field stale while UDP socket remains open | Evaluate new request and an active record | Controller telemetry fixture or packet-level test | Packet receipt tests do not prove safe operation semantics | Reject new request; active possibly-executing request becomes `UNKNOWN` | Socket connectivity is not readiness | Unit plus packet test; proposed |
| `TST-005` | `COR-001`, `ACK-001` | One pending request with known controller/session and correlation token | Deliver matching response | Controller protocol response | Requires protocol/firmware behavior to be independently verified | Advance only to the state justified by that response | Evidence cannot be attributed beyond its meaning | Protocol integration; proposed, blocked on profile |
| `TST-006` | `COR-001` | Pending request A; response has B's token/session/identity | Deliver mismatched response | Controller protocol response fixture | Fixture validates adapter logic, not real controller response behavior | Reject as evidence for A; retain A uncertainty | No cross-request attribution | Unit mock plus protocol test; proposed |
| `TST-007` | `ACK-001`, `PER-001` | Transport reports successful local write | Withhold controller response through response window | Transport-layer observation plus absence of correlated controller response | Write observation proves local handoff only; silence does not prove non-receipt | Keep receipt unproven; move to `UNKNOWN` at approved timeout; no retry | Write success is not receipt | Integration; proposed, requires protocol test |
| `TST-008` | `ACK-001` | Controller acceptance response is correlated; no operation-start evidence exists | Receive ACK only | Controller protocol response | Establishes only verified acceptance semantics | `ACKNOWLEDGED`, not `EXECUTING` or `COMPLETED` | Acceptance is not execution | Protocol integration; proposed, blocked on profile |
| `TST-009` | `REC-001`, `SFL-001` | Attempt may have reached controller | Expire response timer | Local timeout plus transport observation | Timeout cannot prove whether remote receipt occurred | `UNKNOWN`; hold scope slot; no retry | Timeout is not non-delivery proof | Unit mock plus integration; proposed |
| `TST-010` | `COR-001`, `REC-001` | Request A timed out and remains unresolved | Deliver delayed response for A | Controller protocol response | Must match original session and request; old/ambiguous response is insufficient | Reconcile only if still unambiguous; otherwise retain `UNKNOWN` | Late response cannot update wrong record | Protocol integration; proposed, blocked on profile |
| `TST-011` | `REC-001` | Conflicting correlated response records are observed | Deliver accepted and terminal/conflicting responses with ambiguous ordering | Controller protocol responses plus durable evidence log | Evidence semantics and ordering require protocol approval | Preserve uncertainty unless approved precedence establishes result | Conflict cannot create false success | Integration; proposed, blocked on profile |
| `TST-012` | `DUP-001`, `SFL-001` | Same compound identity and complete canonical payload already has an active record | Repeat request | Local adapter state / deterministic mock transport | Proves local deduplication only | Return existing record; no second transport invocation | No local duplicate submission | Unit; proposed |
| `TST-013` | `DUP-001` | Same compound identity, changed canonical payload | Submit conflict | Local canonical payload record | Proves local identity policy only | `IDENTITY_CONFLICT`; preserve prior record and slot | Identity cannot be repurposed | Unit; proposed |
| `TST-014` | `DUP-001`, `SFL-001` | Same `command_id`, different `sequence_id`, first request unresolved | Submit new sequence | Local adapter state and scope registry | Does not establish controller deduplication | Block new attempt while scope slot is held | Sequence change cannot bypass uncertainty | Unit; proposed |
| `TST-015` | `SFL-001` | Two callers compete for one free execution scope | Concurrently request two distinct dispatches | Local adapter state plus exclusive-scope coordinator | Proves local serialization only; multi-process test requires shared authority | Exactly one can acquire the slot; second makes no transport call | No overlapping possibly-transmitted attempts | Concurrency/unit plus multi-process integration; proposed |
| `TST-016` | `SFL-001`, `REC-001` | Scope contains `UNKNOWN` attempt | Submit request with different command ID and sequence | Local unresolved-attempt registry | No controller evidence is implied | Block all potentially conflicting dispatch in that scope | Unknown blocks overlap | Unit; proposed |
| `TST-017` | `PER-001` | Complete trusted journal; no attempt marker exists; strict persist-before-invoke ordering is enforced | Crash before attempt record persistence | Persisted recovery record and controlled crash injection | Absence is meaningful only if journal completeness and sole authority are proven | No attempt may have been invoked under the proposed ordering; otherwise fail closed | No unrecorded attempt | Crash-consistency integration; proposed, blocked on journal design |
| `TST-018` | `PER-001`, `SFL-001` | Durable `MAY_TRANSMIT` marker is written | Crash after marker but before invocation | Persisted recovery record | Cannot distinguish pre-call crash from crash during/after call | Restore as unresolved; do not resubmit | Marker is conservative write-ahead boundary | Crash-consistency integration; proposed |
| `TST-019` | `PER-001`, `REC-001` | Transport invocation may have happened; ACK not durably recorded | Crash after possible transmission | Persisted journal plus no/partial controller evidence | Missing ACK does not prove no receipt | Restore `UNKNOWN`; hold slot; no retry | Crash cannot erase ambiguity | Crash-consistency integration; proposed |
| `TST-020` | `PER-001`, `REC-001` | Restart with unresolved durable record | Reopen adapter authority | Persisted recovery record | Proves journal recovery only, not remote operation state | Restore unresolved status/slot; reconcile before release | Restart does not reset single flight | Recovery integration; proposed |
| `TST-021` | `SFL-001`, `REC-001` | Controller link drops while a request may be active | Disconnect then reconnect to same validated identity | Controller identity/session evidence plus correlated query response | Same IDs/heartbeat alone are insufficient | Retain slot until correlated outcome evidence | Reconnect is not reconciliation | Protocol integration; proposed, blocked on profile |
| `TST-022` | `SFL-001`, `COR-001` | Controller identity changes after disconnect | Reconnect with different/unverified identity | Controller identity evidence and deployment vehicle mapping | System/component IDs alone may not identify the physical vehicle | Keep prior scope unresolved; do not transfer evidence or release slot | Identity change cannot erase risk | Integration; proposed, blocked on identity design |
| `TST-023` | `CAN-001`, `SFL-001` | Operation may remain active and communication is lost | Issue local cancellation request | Local adapter state; no controller response | Proves only local request | Do not report cessation/`CANCELLED`; keep scope blocked | Cancellation request is not stop evidence | Unit mock plus protocol test; proposed |
| `TST-024` | `REC-001` | Local timeout has occurred; later terminal report arrives | Deliver correlated terminal evidence | Controller protocol response/query | Only sufficient if source, session, correlation, and command semantics are approved | Reconcile terminal result if valid; otherwise keep `UNKNOWN` | Timeout does not erase valid evidence or prove outcome | Protocol integration; proposed, blocked on profile |
| `TST-025` | `DRG-008`, `REC-001` | Possibly active operation; one required telemetry field becomes stale | Age telemetry while other fields remain fresh | Controller telemetry | Proves only fields whose protocol semantics are verified | Mark outcome `UNKNOWN`; retain single-flight slot | Stale evidence cannot assert active state | Packet/integration test; proposed |
| `TST-026` | `REC-001` | Correlated command response conflicts with telemetry | Deliver conflicting evidence | Controller response plus controller telemetry | Each source's exact authority must be approved | Keep `UNKNOWN` unless defined evidence precedence resolves it | Conflict does not imply success/failure | Protocol integration; proposed, blocked on profile |
| `TST-027` | `SFL-001`, `DUP-001` | Same request duplicated after terminal evidence | Repeat same identity/payload | Local durable record plus prior correlated terminal evidence | Local return does not imply new controller action | Return existing terminal record; no transport call | Terminal duplicate is not resubmitted | Unit plus recovery integration; proposed |
| `TST-028` | `CAP-001`, `CAP-002` | Capability cache is stale, identity/firmware applicability changes, or conditional evidence is absent | Re-evaluate eligibility | Capability source and controller identity evidence | Mock can test logic only; actual applicability requires controller profile | Reject/fail closed until current applicable evidence exists | Stale capability cannot authorize dispatch | Unit plus protocol integration; proposed |
| `TST-029` | `DRG-009`, `DRG-010` | Mode, armed, health, or interlock evidence is individually missing/stale/false | Evaluate each gate condition | Controller telemetry/approved interlock source | Current adapter does not expose comprehensive health/interlock evidence | Reject or remain blocked; preserve existing execution records | Missing preconditions cannot be inferred safe | Unit fixtures plus integration; proposed, source open |
| `TST-030` | `PER-001`, `SFL-001` | Two adapter processes attempt to acquire same logical vehicle scope | Compete for scope ownership | Shared durable authority/lease record | Process-local mutex is insufficient | Only one authority may hold the slot; fail closed if ownership uncertain | No cross-process overlap | Multi-process integration; proposed, blocked on authority design |

Each test row is classified as a **Proposed future test** by this section; none is implemented or claimed to pass. `Local adapter state`, `Deterministic mock transport`, and `Transport-layer observation` establish only local behavior. Any `Controller protocol response`, `Controller telemetry`, or `Independently reconciled controller evidence` row requires a selected/verified protocol profile and an approved integration environment. If that evidence source is unavailable, the test remains blocked/not executable and cannot be replaced by a mock assertion.

## 13. Phase 8.3.1 Finding Disposition

| Audit finding | Disposition in this revision | Remaining limit |
|---|---|---|
| **H-01 - Correlation concurrency** | **Proposed design (`COR-001`, `SFL-001`):** at most one possibly-transmitted attempt without approved terminal disposition per logical vehicle/control scope; `SUBMITTED`, `ACKNOWLEDGED`, `EXECUTING`, `UNKNOWN`, disconnect, reconnect, changed sequence, and local cancellation do not release it. Different command IDs also compete for the same slot. New tests `TST-014` through `TST-016`, `TST-020` through `TST-023`, and `TST-030` cover conflict, restart, reconnect, and authority cases. | **Open decision:** unique protocol correlation, logical-vehicle mapping across controller IDs, and exclusive authority across processes/hosts need implementation-specific evidence and approval. Not implemented. |
| **M-01 - Attempt record/crash atomicity** | **Proposed design (`PER-001`):** persistence and network invocation are separate, non-atomic events. A durable `MAY_TRANSMIT` marker precedes invocation; crash after marker restores unresolved state. Crash windows are enumerated in Section 6.2. Tests `TST-017` through `TST-020` cover the planned crash boundaries. | **Open decision:** storage durability, journal ownership, and crash-recovery mechanism are unspecified. No journal exists in the current adapter. Not implemented. |
| **M-02 - Evidence provenance/test traceability** | **Proposed design (`TST-001` through `TST-030`):** every row has a stable ID, requirement link, evidence source, evidence strength/limitation, expected result, safety property, test level, and proposed status. | Controller-backed cases remain blocked until the protocol profile and safe integration environment are approved. No executable tests were added. |
| **L-01 - Terminology/traceability** | **Proposed design:** glossary and stable requirement IDs are added; the dormant symbolic mapper is explicitly identified as unreachable and not an approved mapping. | IDs and definitions are design vocabulary only; they do not create public API states or implementation guarantees. |

## 14. Unresolved Decisions

1. **Open decision:** Which MAVLink command/mission protocol will be used for each future operation, and what exactly constitutes acceptance, progress, terminal success, terminal failure, and cancellation cessation for the selected ArduPilot version?
2. **Open decision:** Can the controller echo a unique application request token bound to TCS identity? If not, is a companion protocol or refusal to dispatch required?
3. **Open decision:** What durable journal, storage durability, schema migration, authority/lease, retention, corruption handling, and recovery mechanism will own the scope slot across process/host restarts?
4. **Open decision:** How is a logical vehicle/control scope mapped across controller IDs, system/component changes, and deployment aliases so a changed identity cannot accidentally create a second slot for the same vehicle?
5. **Open decision:** What are the approved per-intent telemetry fields, validity/freshness thresholds, mode/armed states, health criteria, and interlocks?
6. **Open decision:** Which time source is authoritative for expiry at the dispatch boundary, how is clock rollback detected, and what happens when wall-clock confidence is lost?
7. **Open decision:** What authentication/signing, key management, replay protection, and network threat model apply to MAVLink/UDP?
8. **Open decision:** How are cancellation, natural completion, and terminal failure ordered when reports race or disagree?
9. **Open decision:** What controller identity/session fields and firmware/capability provenance are trusted and persisted?
10. **Open decision:** Does the current generic API expose enough status ownership/evidence to consumers? Any public interface revision requires a separately approved contract change.
11. **Open decision:** What role, audit trail, and evidence standard governs manual disposition of an unreconcilable `UNKNOWN` scope, and what authority may release it?
12. **Open decision:** Which simulator version/world, transport topology, and controller configuration will be selected for later integration tests? Gazebo remains preferred but unapproved.
13. **Open decision:** Which future intents, if any, should be considered first for a separately authorized dispatch implementation? This document does not rank or enable them.

## 15. Acceptance Criteria for This Design

- **Proposed design (`DRG-001`):** Dispatch eligibility is an explicit fail-closed gate, including identity, expiry, capability, telemetry, controller identity, lifecycle, and unresolved-outcome checks.
- **Proposed design:** Local adapter processing, transport-write result, controller acknowledgement, execution evidence, and reconciled outcome are distinct concepts.
- **Proposed design:** Every state transition requires evidence or is explicitly marked an open decision.
- **Proposed design (`SFL-001`):** One possibly-transmitted attempt without approved terminal disposition blocks new attempts in the logical vehicle/control scope; active states, `UNKNOWN`, reconnect, local terminal labels without qualifying evidence, and restart without history do not silently release it.
- **Proposed design (`PER-001`):** Persistence and transmission are explicitly non-atomic; crashes after the possible-transmission marker recover as unresolved unless sufficient evidence proves otherwise.
- **Proposed design (`TST-001`):** Every future test has traceable requirements, evidence source/strength, expected result, level, and proposed status.
- **Proposed design:** Timeout, communication loss, delayed evidence, reconnect, duplicates, retries, cancellation, and unknown-outcome recovery have conservative policies.
- **Existing contract:** TCS v2.0, the generic Layer 4 interface, and Layer 3 separation remain unchanged in this design.
- **Existing contract:** All five real ArduPilot intents remain `UNSUPPORTED` until a separate implementation authorization and review.
- **Proposed design:** The test plan distinguishes mock-only from controller-backed evidence and covers the failure cases in Section 12.
- **Open decision:** Protocol-specific meanings, authentication, durable authority/recovery, exact operational thresholds, and human disposition remain open and must be decided before implementation.
- **Existing contract:** This phase creates no executable tests and implements no dispatch behavior.

## 16. Explicit Implementation Boundary

**Existing contract:** The current real ArduPilot adapter remains non-dispatching, and all five intents remain unsupported.

**Proposed design:** A later implementation phase may begin only after open decisions affecting its selected intent/protocol are resolved, reviewed, and approved; protocol evidence and durable duplicate/recovery semantics are demonstrated; and the future test plan is authorized.

**Open decision:** Authorization to implement any dispatch path, command mapping, cancellation command, retry behavior, or simulator operation is outside Phase 8.3. It requires a separate PRD and approval.

Completing this design does not mean that real flight-control execution is implemented, approved, or ready for SITL or a physical aircraft.
