# Phase 8.2.6 — TCS-to-MAVLink Command Mapping and Execution Lifecycle

**Status:** Design only; no mapping approved for transmission
**Verification:** SITL pending; no flight-control commands transmitted
**Scope:** Contract audit, mapping analysis, and follow-on plan only

## Decision Summary

- The real ArduPilot transport currently advertises no operation or cancellation support. Keep that fail-closed behavior.
- No current TCS intent has an approved real-ArduPilot mapping. A MAVLink command name is not proof that it preserves the TCS behavior.
- Preserve the generic `cfr_validator::layer4::IFlightControllerAdapter` contract for the first implementation. It has rejection, status, cancellation, error, and `UNKNOWN` representations adequate for conservative outcomes.
- Do not add outbound command transmission in this phase. Live SITL telemetry and command interoperability remain unverified.

## A. Existing-Contract Audit

### Sources inspected

- `schemas/tcs.schema.json`: TCS v2.0 schema, required fields, intent-specific parameter shapes, frames, point values, and constraint shapes.
- `include/cfr_validator/trajectory_generator.hpp`: C++ TCS types, `TrajectoryCommandSequence::validate`, generation status, frame and point semantics.
- `src/trajectory_generator.cpp`: validation, intent adaptation, trajectory generation, inherited constraints, and TCS identity/expiry construction.
- `include/cfr_validator/flight_controller_adapter.hpp`: operative generic Layer 4 interface, state/error enums, and result objects.
- `include/cfr_validator/mock_flight_controller_adapter.hpp`, `src/mock_flight_controller_adapter.cpp`: deterministic event-injected lifecycle and duplicate behavior.
- `include/cfr_validator/ardupilot/ardupilot_adapter.hpp`, `src/ardupilot/ardupilot_adapter.cpp`: ArduPilot contract, telemetry gate, local execution records, and transport behavior.
- `tests/unit/test_layer4_adapter.cpp`, `tests/unit/test_ardupilot_adapter.cpp`: exercised generic/mock and adapter behavior.
- `PHASE_8_2_5_MAVLINK_TELEMETRY.md`: telemetry sources, units, identity, and freshness policy.

### Interface distinction

There are two similarly named surfaces. `cfr_validator::FlightControllerAdapter`, `cfr_validator::ExecutionState`, and `cfr_validator::FlightControllerCapabilities` in `trajectory_generator.hpp` are a legacy Layer 3/root-namespace interface. ArduPilot actually implements `cfr_validator::layer4::IFlightControllerAdapter` from `flight_controller_adapter.hpp`. This design targets the latter and does not propose changing either interface in this phase.

The operative generic Layer 4 state enum is `SUBMITTED`, `ACKNOWLEDGED`, `EXECUTING`, `COMPLETED`, `FAILED`, `CANCELLED`, and `UNKNOWN`; it does not contain `READY`. Preparation has its own `PrepareResult`. `CapabilitySupport` is `SUPPORTED`, `UNSUPPORTED`, `UNKNOWN`, or `CONDITIONAL`. Results include command/sequence identity, an execution ID, an error, and diagnostic context. The mock can inject acknowledgement, start, completion, rejection, failure, timeout, and communication-loss events. Those injected events test software transitions; they are not evidence of real controller behavior.

The current ArduPilot transport rejects every intent, reports cancellation unsupported, and its real `send_command`, acknowledgement, completion, and cancellation functions return false. The symbolic `map_intent_to_mavlink` entries are not approved mappings. `ArduPilotAdapter::execute` creates a local `SUBMITTED` record before calling the transport and converts false into `FAILED`/`COMMAND_REJECTED`; that result is safe only while false means a definite no-send. A future transport must distinguish definite pre-send rejection from possible delivery. `get_execution_status` reads the adapter's local map and does not query `IArduPilotTransport::status_for`. `disconnect` stops the transport but leaves active ArduPilot execution records in their previous states, unlike the generic mock, which changes active records to `UNKNOWN`. `acknowledge_execution` and `complete_execution` are adapter event hooks; the real transport currently returns false for both. Do not interpret local records or mock transitions as SITL/controller evidence.

`validate_for_preparation` currently checks transport intent support and telemetry freshness before calling `TrajectoryCommandSequence::validate`. An unsupported intent or stale telemetry can therefore mask malformed or expired TCS details. Future validation should perform static TCS validation first, then capability and live-state checks, so error category and precedence are deterministic.

### TCS v2.0 fields

| Field | Source definition and validated meaning |
| --- | --- |
| `contract_version` | String constant `2.0`; other versions are rejected. |
| `command_id` | Required nonempty string. Used with `sequence_id` as the local identity key; it is not echoed by MAVLink. |
| `sequence_id` | Required nonempty string. Generated as `tcs-<command_id>-<now_ms>` by Layer 3. It is opaque; no monotonic ordering rule is implemented. |
| `generated_at_ms` | Unix epoch milliseconds. Must not be later than supplied `current_time_ms`. |
| `valid_until_ms` | Unix epoch milliseconds; must be greater than generation time and strictly later than `current_time_ms`. Expiration is at `current_time_ms >= valid_until_ms`. |
| `intent` | Exactly one of `ALTITUDE_CHANGE`, `WAYPOINT_NAVIGATION`, `FORMATION_CHANGE`, `HOLD_LOITER`, `ABORT_RTL`. |
| `parameters` | Intent-specific semantics described in the mapping matrix below. Numeric JSON values must be finite. |
| `velocity_frame` | Identifier must be `WGS84_LOCAL_NED_FIXED`; origin must be finite and exactly equal to the first point's horizontal position. |
| `constraints` | `ConstraintSpec` identity, description, HARD/SOFT type, and canonical kind/operator/operand. Accepted kinds are max/min speed, max/min altitude, and no-fly zone with matching operators. |
| `generation_status` | C++ enum must be `GENERATED`; schema also only accepts `GENERATED`. |
| `points` | At least one point. Finite latitude/longitude, altitude, NED velocity, and heading; altitude frame is AGL or AMSL; heading is absolute yaw clockwise from true north in `[0, 360)`; `time_from_start_s` is nonnegative and strictly increasing. Layer 3 emits a first point at zero, but the validator does not require the first point to be zero. |

Layer 3 carries resolved geometry in points while symbolic target names remain in parameters. Its generated `sequence_id` includes the generation timestamp. It copies inherited constraints into TCS, marking them HARD. The schema permits HARD and SOFT constraints for direct TCS inputs; future Layer 4 mapping must not silently discard either class. The TCS carries no controller command identifier or controller clock value.

## B. Intent-to-Capability Mapping Matrix

**Current real-adapter decision for every row: unsupported.** The candidate column is an investigation direction only, not an approved mapping or permission to transmit.

| TCS intent | Semantic meaning and required TCS data | Required state/capabilities | Candidate operation to investigate | Semantic compatibility, limitations, and decision |
| --- | --- | --- | --- | --- |
| `WAYPOINT_NAVIGATION` | `parameters.target` has a supported kind and nonempty name. Layer 3 resolves it to target geometry and emits a timed series of position, altitude/reference, NED velocity, and held-heading points. | Identified vehicle; fresh position, AMSL/AGL-relevant altitude, heading, and known mode; supported coordinate/velocity/heading/altitude semantics; every hard constraint must remain enforceable. | A mission upload containing all required items, or a guided position-target protocol, may be investigated. The historical `MAV_CMD_NAV_WAYPOINT` proposal is not approved. | One waypoint command does not establish that a multi-point timed TCS, velocity profile, yaw semantics, altitude references, and constraints are preserved. Mission acceptance is not proof of execution. **Deferred; currently unsupported.** |
| `ALTITUDE_CHANGE` | `direction` is UP/DOWN; `target_altitude` contains value, METERS/FEET, and AGL/AMSL. Layer 3 converts to meters and emits an interpolated vertical trajectory at the current horizontal position and heading. | Fresh position and the exact current altitude reference selected by the TCS; known vehicle mode; vertical-control capability that preserves direction, target reference, and any constraints. | A guided vertical-position target may be investigated only after reference-frame and arrival semantics are demonstrated. The historical `MAV_CMD_NAV_WAYPOINT` proposal is rejected as unsupported justification. | A single waypoint command does not establish climb/descent behavior, direction, or AGL/AMSL preservation. AGL needs an actual terrain-relative source, not above-home altitude. **Deferred; currently unsupported.** |
| `FORMATION_CHANGE` | `parameters.formation.type` is a required nonempty string. The current Layer 3 generator explicitly returns `UNSUPPORTED_EXECUTION_CAPABILITY`; it does not produce an executable trajectory for this intent. | Formation coordination, other-vehicle state, and formation-control capabilities are absent from the current generic vehicle telemetry/adapter contract. | None identified in the current single-vehicle adapter. | No semantics or peer coordination are represented by the present TCS point model or single-vehicle telemetry. **Unsupported; reject.** |
| `HOLD_LOITER` | Requires mode HOLD/LOITER, `hold_position=true`, and an explicit positive duration; Layer 3 emits stationary or vertical-transition points over that duration and enforces its configured trajectory horizon (300 seconds by default). No default or indefinite hold is supported. Optional altitude has value/unit/AGL-or-AMSL. | Fresh current position, heading, and altitude in the requested reference; known mode; a mode/operation that preserves finite duration, fixed position, optional altitude, and constraints. | A timed-loiter mission item may be studied for LOITER only. The historical unlimited-loiter command is not equivalent to a finite-duration request or HOLD mode. | Unlimited loiter does not satisfy duration; a loiter command does not prove hold-position, altitude, heading, or completion semantics. No single mapping covers both modes. **Deferred by mode; currently unsupported.** |
| `ABORT_RTL` | Requires exactly `action="RTL"`. Layer 3 resolves HOME and emits a geometric route from the current state to home, with its own interpolated altitude and duration. | Identified vehicle; fresh location and home data; known mode; separately authorized RTL behavior and safety policy. | Controller RTL mode may be investigated only as an explicitly different controller-managed operation after product/safety approval. The historical `MAV_CMD_DO_SET_MODE` proposal is not approved. | Controller RTL may choose its own route, altitude, and termination, so it is not proven equivalent to Layer 3's generated home trajectory. It must not be treated as cancellation or an implicit replacement for that TCS. **Deferred; currently unsupported.** |

No intent is advertised as supported based solely on a known MAVLink command ID. `FORMATION_CHANGE` is also unavailable at Layer 3 today, but it remains in the TCS schema and therefore remains explicitly rejected at Layer 4.

## C. Pre-Execution Validation and Error Policy

Use this deterministic order in a future implementation:

1. Validate TCS v2.0 version, generation status, required IDs, and object/point presence.
2. Validate timestamp ordering and expiry using a UTC/Unix-millisecond clock corresponding to TCS timestamps. Reject future generation time and `now >= valid_until_ms`.
3. Validate finite values, intent-specific parameter shapes/units, supported target resolution, exact fixed-frame identifier/origin, altitude references, point ordering, and all constraint structures.
4. Reject unknown intents and every intent lacking an approved mapping before planning or transmission.
5. Check duplicate `(command_id, sequence_id)` identity against the complete canonical TCS payload. Same identity/same payload returns its existing result; same identity/different payload is an identity conflict. Do not infer order from opaque string sequence IDs.
6. Check operation-specific capabilities, vehicle identity, heartbeat, telemetry field availability/freshness, recognized vehicle type/mode, relevant armed state, and operation/lifecycle conflicts.
7. Confirm every constraint and coordinate/altitude/heading semantic can be preserved by the complete controller plan. Reject unsupported constraints; do not drop them silently.
8. Create a prepared plan without outbound flight-control traffic. Revalidate expiry, capabilities, telemetry, and lifecycle immediately before any later submission.

Existing `AdapterErrorCode` can represent these outcomes: malformed/invalid TCS (`INVALID_TCS`), unsupported version (`UNSUPPORTED_VERSION`), invalid frame/reference (`FRAME_MISMATCH` / `ALTITUDE_REFERENCE_ERROR` where applicable), unsupported or unknown operation capability (`UNSUPPORTED_CAPABILITY` / `CAPABILITY_UNKNOWN`), expired/stale/unavailable prerequisites (`PRECONDITION_FAILED`), identity conflict (`IDENTITY_CONFLICT`), known controller rejection (`COMMAND_REJECTED`), and uncertain delivery/outcome (`EXECUTION_UNKNOWN`, with `ACK_TIMEOUT` for a missing expected acknowledgement). Use `INTERNAL_ERROR` only for adapter faults. Do not map a timeout after possible delivery to definite command failure.

### Clock policy

TCS times are Unix epoch milliseconds. Use a synchronized wall clock only to compare generation/expiry fields. At receipt, compute remaining validity and convert it to a local `steady_clock` deadline; use monotonic time for acknowledgement, execution, cancellation, and telemetry timeouts. Do not compare controller boot timestamps or telemetry timestamps to TCS epoch time without a documented conversion. If local wall-clock trust/synchronization is unavailable, fail closed on TCS expiry validation rather than mixing clock domains.

## D. Execution Lifecycle and Failure Semantics

| State/event | Required meaning and evidence |
| --- | --- |
| `prepare` succeeds | A validated local plan and identity association exist. No flight-control command or mission upload was transmitted. Prepared plans expire with the TCS and are invalidated when required state/capability changes. |
| Local acceptance | `ExecutionResult.accepted` means the adapter has assumed responsibility for a uniquely identified lifecycle record; it does not mean the controller accepted or executed the request. Persist the record before any future transmission. |
| `SUBMITTED` | A specific transport submission attempt was made and its local result is known. A successful UDP write is only local handoff evidence, not controller receipt or acceptance. |
| `ACKNOWLEDGED` | A valid controller-side acknowledgement is correlated to the unique pending operation and accepted. A mission-protocol upload ACK proves upload acceptance only; it does not prove the vehicle started the mission. `COMMAND_ACK` likewise does not prove trajectory execution. |
| `EXECUTING` | Operation-specific telemetry/evidence demonstrates that the requested behavior began. Mode alone is insufficient unless the approved operation contract defines it as adequate. |
| `COMPLETED` | Operation-specific evidence demonstrates completion of all required behavior, with approved tolerances and constraints. No such tolerances/evidence contract currently exists. |
| `FAILED` | A definite local pre-send failure or explicit correlated controller rejection/failure. Do not use this for a timeout or disconnect after a possibly delivered packet. |
| `CANCELLED` | The controller-side cancellation is confirmed and evidence establishes the original operation is no longer active. A cancellation request/ACK alone may not establish this. No current real operation supports cancellation. |
| `UNKNOWN` | Evidence cannot determine whether submission or execution occurred. Preserve the execution ID, last known state, reason, and correlation evidence. No automatic retry. Reconcile only when later evidence is uniquely attributable. |

`get_execution_status` must report evidence-derived state, not local optimism. A disconnect before any send is a definite local failure; a disconnect after possible send/acceptance is `UNKNOWN` until reconciled. An acknowledgement timeout is not proof of rejection. Controller rejection is `FAILED` only when its response is valid and correctly correlated. A delayed response may update an unresolved record only if its operation association is unambiguous; otherwise keep the result unknown.

### Command identity, concurrency, and reconnect

- Current adapter identity is the pair `(command_id, sequence_id)`. The generic and ArduPilot adapters keep identity/preparation/execution maps in memory; they do not persist them across process restart.
- The generic mock returns the existing execution for an identical duplicate and rejects a changed payload. The ArduPilot canonical payload omits TCS constraints, `generation_status`, and velocity-frame origin. A changed constraint payload can therefore evade its identity-conflict check; this is a confirmed implementation defect to fix and test in a subsequent implementation phase. The validator restricts status to GENERATED and frame origin to the first point, so those omitted fields cannot vary independently in a valid TCS; nevertheless, canonical payloads should include every contract field before execution is implemented.
- No sequence ordering or stale-sequence policy exists. Treat `sequence_id` as opaque identity only; do not lexicographically compare it or assume it is a replay-prevention token.
- Start with at most one unresolved operation per vehicle/command channel until MAVLink response correlation and partial-failure behavior are proven. Reject a new conflicting operation rather than queue or supersede it.
- Do not automatically resend after a timeout, disconnect, or restart. Since MAVLink command ACKs do not echo the local execution ID, correlation needs an explicit single-pending-operation policy and operation-specific response matching. If delayed ACK association is ambiguous, preserve `UNKNOWN`.
- Reconnect clears telemetry freshness but does not prove that a prior operation stopped. The first implementation must load/reconcile a durable journal or refuse new execution and require explicit reconciliation when a prior operation is unresolved. The current adapter has no durable journal/controller reconciliation mechanism.

### Cancellation and timeout

Cancellation stays unsupported in the real transport. It must not translate into RTL, landing, mode change, or another substitute operation. A future cancel request must distinguish local request, controller acceptance, and verified stop. On cancellation timeout, retain uncertainty; do not report `CANCELLED`.

No automatic retries are allowed for flight-control operations. For a pre-send failure, reject without creating a potentially submitted result. After possible delivery, keep an unresolved record and do not resubmit until an explicit reconciliation policy establishes the original outcome.

## E. Capability Reporting

- `SUPPORTED` means the adapter has an approved semantic mapping and can preserve the full TCS behavior, current vehicle-type support, required telemetry, and relevant constraints; it does not merely know a command number.
- `CONDITIONAL` must enumerate explicit evidence conditions such as supported vehicle type, recognized mode, fresh reference-specific telemetry, or a defined constraint capability. The current mock requires every listed condition to be satisfied; empty conditional conditions do not establish support.
- `UNKNOWN` is never executable. Missing or duplicate declarations resolve to `UNKNOWN` in `CapabilityReport::support_for`.
- `UNSUPPORTED` is the current real-transport result for every trajectory intent and cancellation. Keep it until mapping, acknowledgement, execution evidence, and controlled integration acceptance are all established.
- Distinguish adapter encoding knowledge, controller/vehicle support, current-mode availability, and end-to-end semantic preservation in implementation records even though the current public capability declaration only has a string value plus conditions.

## F. Generic Contract Change Assessment

**Decision: no generic Layer 4 change is required for the first safe implementation.** It can represent preparation result, accepted/submitted state, acknowledgement, execution, completion, definite failure, cancellation confirmation, unknown status, and the currently defined error categories. `AdapterError::diagnostic_context` can carry controller-specific evidence without leaking MAVLink types into the generic API. MAVLink identity, timestamps, command IDs, parser state, and transport details remain inside the ArduPilot adapter.

Contract interpretation must be documented: `accepted` is local lifecycle acceptance, not controller acceptance; `SUBMITTED` is a transport attempt, not execution; `ACKNOWLEDGED` is not completion; and uncertain delivery uses `UNKNOWN` rather than `FAILED`. Keep any future event-history or multi-operation/progress API proposal separate until a concrete consumer requirement cannot be handled by current status plus diagnostics. Do not modify TCS v2.0 to add controller instructions.

The separate root-namespace legacy adapter API should be treated as migration/deprecation work, not silently conflated with generic Layer 4 or changed in this design phase.

## G. Test Plan

### TCS validation

- Version 2.0 accepted; unsupported/missing versions rejected.
- Empty command/sequence IDs, invalid generation status, future generation time, expired boundary, invalid time ordering, and opaque sequence IDs.
- Every intent's exact parameter schema, missing and unknown fields, non-finite values, unit/range validation, unsupported target resolution, and malformed symbolic target.
- Fixed-frame identifier/origin mismatch; point coordinates, altitude reference, finite NED velocity, heading boundary, empty points, duplicate/decreasing point times, and first-point nonzero-time behavior.
- Every constraint kind/operator/operand, units/reference frame, no-fly-zone identity, unknown constraints, and preservation of HARD/SOFT semantics.

### Capability and preparation

- Real adapter reports every command/cancellation unsupported.
- Unknown/duplicate/conditional-with-unsatisfied conditions fail closed.
- Preparation emits no outbound packet and retains the complete canonical TCS.
- Same identity/same complete payload is idempotent; changed valid constraint or point/parameter payload conflicts. Invalid status/frame-origin changes are rejected by TCS validation; canonical serialization still includes those fields.
- TCS expiry or telemetry/mode/capability change invalidates a prepared plan.
- Vehicle type, mode, armed state, identity, each required telemetry freshness field, and every frame/reference condition are exercised.

### Lifecycle using event injection

- Local pre-send rejection, accepted/submitted distinction, positive/negative correlated ACK, mission upload ACK not implying start, execution evidence, completion evidence, explicit failure, and controller rejection.
- Timeout before possible send versus timeout after possible send; communication loss before/during/after submission; `UNKNOWN` and no retry.
- Duplicate requests, conflicting payload, active-operation conflict, stale sequence replay policy, delayed/ambiguous ACK, cancellation request versus confirmation, disconnect, restart, and reconciliation.
- Mock event injection must be described as simulation of evidence inputs only; it is not proof of MAVLink or SITL behavior.

### MAVLink and future SITL gates

- Deterministic packet tests for byte encoding/decoding and correlation without any outbound flight command.
- A separate, explicitly approved SITL command integration gate must verify target/ACK/rejection, execution evidence, completion, timeout, reconnect, and cancellation semantics. Telemetry-only SITL verification does not satisfy this command-execution gate.
- Do not send flight-control commands as part of this design phase.

## Follow-On Implementation Plan

1. **8.2.6.1 — Preparation and identity hardening:** Fix complete TCS canonicalization, duplicate identity coverage, static/telemetry validation order, prepared-plan expiry/invalidation, and one-active-operation policy. No outbound MAVLink.
2. **8.2.6.2 — Evidence and lifecycle model:** Define operation-independent internal event records, durable unresolved-operation journal, timeout/disconnect transitions (including changing active records to UNKNOWN), transport-backed status reconciliation, and deterministic mock tests. Keep real commands disabled.
3. **8.2.6.3 — Mapping proof per intent:** For each candidate, demonstrate parameter/frame/constraint equivalence from ArduPilot documentation and controlled simulator behavior; approve or reject intents independently. Do not batch semantically different intents under one mapping.
4. **8.2.6.4 — First approved mapping in isolated implementation:** Implement only one approved intent behind the existing transport seam, with correlated responses and no automatic retries; add packet-level and mock-evidence tests. Requires a separate command-transmission approval.
5. **8.2.6.5 — Controlled SITL execution gate:** Verify ACK, execution, completion, rejection, timeout, disconnect, restart/reconciliation, and cancellation only for the approved operation. Physical aircraft and Gazebo remain out of scope.

## Verification Record

- Read-only source inspection and targeted searches covered the files listed in section A, the TCS schema, generated Layer 3 points, constraint propagation, generic/mock transitions, and current ArduPilot adapter behavior.
- No implementation source or tests were modified for Phase 8.2.6. No build or test suite was run for this design-only phase; prior reported regression results are not re-certified here.
- SITL status is **PENDING**. Previous preflight found no compiled SITL executable, and the host had 4.2 GB free disk with low memory/swap headroom. Waf configure succeeded previously, but no SITL compile or launch was performed for this phase.
- No outbound flight-control commands were transmitted.
