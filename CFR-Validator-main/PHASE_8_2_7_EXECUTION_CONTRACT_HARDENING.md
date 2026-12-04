# Phase 8.2.7 — Execution Contract Hardening

**Status:** Implemented for local preparation/lifecycle only
**Outbound MAVLink:** Not implemented; no flight-control commands sent
**SITL:** Pending; no SITL build or launch in this phase

## 1. Inspected Contracts and Code Paths

- `include/cfr_validator/trajectory_generator.hpp`: `TrajectoryCommandSequence`, `TrajectoryPointCommand`, frame/reference types, and `validate` entry point.
- `src/trajectory_generator.cpp`: TCS validation, intent-specific parameter validation, point ordering/units, constraint validation, and Layer 3 TCS construction.
- `schemas/tcs.schema.json`: TCS v2.0 schema and all five intent parameter shapes.
- `include/cfr_validator/flight_controller_adapter.hpp`: operative `cfr_validator::layer4::IFlightControllerAdapter`, generic lifecycle states/results/errors/capabilities.
- `include/cfr_validator/mock_flight_controller_adapter.hpp`, `src/mock_flight_controller_adapter.cpp`: deterministic generic mock identity/lifecycle behavior.
- `include/cfr_validator/ardupilot/ardupilot_adapter.hpp`, `src/ardupilot/ardupilot_adapter.cpp`: ArduPilot config, transport, canonical TCS payload, preparation, execution, status, cancellation, connection.
- `tests/unit/test_ardupilot_adapter.cpp`, `tests/unit/test_layer4_adapter.cpp`, `tests/unit/CMakeLists.txt`, `README.md`: existing coverage and documented regression commands.
- `PHASE_8_2_6_COMMAND_EXECUTION_DESIGN.md`: preceding mapping and lifecycle design.

The root-namespace `cfr_validator::FlightControllerAdapter` and `ExecutionState` in the Layer 3 header are legacy. ArduPilot implements `cfr_validator::layer4::IFlightControllerAdapter`; this work changed neither public interface.

TCS v2.0 includes version, command/sequence IDs, Unix-epoch-ms generated/expiry fields, intent, parameters, fixed local NED frame and origin, constraints, generation status, and ordered trajectory points containing horizontal position, altitude/reference, NED velocity, absolute heading, and relative time. `TrajectoryCommandSequence::validate` enforces these fields; expiry is `current_time_ms >= valid_until_ms`.

## 2. Confirmed Defects and Corrections

- **Incomplete canonical identity:** the ArduPilot payload previously omitted constraints, generation status, and velocity-frame origin. It now includes these fields alongside every existing TCS field and point, so changing a valid constraint under the same `(command_id, sequence_id)` is an identity conflict.
- **Validation precedence:** preparation previously checked connection, capability, and freshness before TCS validation. Static TCS validation now runs first; intent and altitude-reference capability checks follow; then connection, telemetry freshness, and vehicle readiness. Semantic invalidity therefore cannot be hidden by a disconnected adapter or stale telemetry. Expiry is checked after static/semantic validation and is reported as `PRECONDITION_FAILED`; future generated time or malformed TCS remains `INVALID_TCS`/`UNSUPPORTED_VERSION`.
- **Execute-path precedence:** a new identity is statically validated and then checked for capability, connection, telemetry, and readiness before the missing-preparation lifecycle error. Existing identities are handled idempotently after static validation and before current readiness checks; this returns their recorded result without resubmitting.
- **Preparation ordering:** canonicalization now happens after validation, avoiding serialization work on invalid input.
- **Disconnect/reconnect lifecycle:** disconnect marks active `SUBMITTED`, `ACKNOWLEDGED`, or `EXECUTING` records `UNKNOWN` with `EXECUTION_UNKNOWN`, preserves terminal outcomes, and clears prepared plans. A status query projects `UNKNOWN` if the transport is lost without an explicit adapter disconnect. Replacing a connection also invalidates preparations and unresolved records. Reconnect does not resubmit commands.
- **Terminal cancellation:** cancellation is rejected unless the execution is active; completed or unknown records cannot be changed to cancelled.

No cryptographic fingerprint was added. The immutable-by-copy canonical JSON payload already supports exact identity comparison without a new dependency. In-memory records do not survive process restart; process restart reconciliation remains out of scope and unresolved.

## 3. Identity and Lifecycle Policy

- Identity key is the existing pair `(command_id, sequence_id)`. A same-pair/same-payload repeated prepare is idempotent; same-pair/different-payload is `IDENTITY_CONFLICT`.
- `sequence_id` is opaque and scoped by `command_id`; it is not lexically ordered or treated as globally unique. Tests confirm the same sequence string with different command IDs forms distinct identities.
- Repeated execute for a known identity returns its existing execution ID/state and does not create another record. After disconnect, an unresolved duplicate returns `UNKNOWN`, not a new execution.
- TCS is revalidated at prepare and execute. Prepared payloads are removed on disconnect/reconnect. Current telemetry/capabilities are rechecked at execute.
- Explicit disconnect changes active outcomes to `UNKNOWN`, not `FAILED` or `CANCELLED`. Previously completed/failed/cancelled terminal outcomes remain terminal.
- Adapter execution records remain in memory only. No persistence or restart reconciliation is claimed.

The public Layer 4 `ExecutionState` and result types were not changed. Real transport capability remains unsupported for every TCS intent and cancellation. The real transport's send/ack/complete/cancel methods remain non-transmitting/rejecting. The fake transport supports deterministic test lifecycle events only; those events are not controller evidence.

## 4. Validation and Capability Outcomes

For a new operation, validation order is:

1. TCS v2.0 structure, metadata, parameters, points, frame, and constraints.
2. Future generation time and expiry.
3. Intent and altitude-reference capability.
4. Connection state.
5. Independent telemetry freshness and generic vehicle readiness.
6. Prepared-plan and lifecycle checks. Existing identities are a no-resubmit path after static TCS validation and return the existing result.

`INVALID_TCS` and `UNSUPPORTED_VERSION` describe static contract failures; `PRECONDITION_FAILED` describes expiry, unavailable/stale state, or missing preparation; `UNSUPPORTED_CAPABILITY` rejects unsupported intent/reference; `IDENTITY_CONFLICT` rejects same identity with changed content; `EXECUTION_UNKNOWN` is used when delivery/outcome cannot be established.

All current real-ArduPilot decisions are explicitly declared `UNSUPPORTED` for `ALTITUDE_CHANGE`, `WAYPOINT_NAVIGATION`, `FORMATION_CHANGE`, `HOLD_LOITER`, and `ABORT_RTL`, including `FORMATION_CHANGE` which was previously absent from the capability declaration list. No symbolic MAVLink mapping was promoted. `FORMATION_CHANGE` is also explicitly rejected by Layer 3 generation.

## 5. Tests Added or Updated

Focused cases now cover:

- Contract/version validation before disconnected-state errors.
- Invalid generation status and expiry between preparation and execution.
- Semantic invalidity before expiry and a distinct expiry precondition error.
- Unsupported intent before unavailable telemetry using the real transport seam.
- Explicit unsupported capability entries for all five TCS intents.
- Constraint mutation under the same identity.
- Sequence ID scoped by command ID.
- Repeated completed/cancelled execution requests returning the existing record.
- Active disconnect to `UNKNOWN`, prepared-plan invalidation, and no resubmission after reconnect.
- Preservation of completed terminal state across disconnect.
- Refusal to cancel `UNKNOWN` or completed records.
- Refusal to complete an execution from `SUBMITTED` without acknowledgement/execution state.
- Unexpected transport loss projects active status as `UNKNOWN`.
- Existing real transport tests continue to assert no command/cancellation capability.

## 6. Contract and Safety Assessment

No generic Layer 4 API or TCS v2.0 schema change was needed. Existing result/error types represent validation failures, identity conflict, active/terminal/unknown state, and cancellation failure. MAVLink-specific details remain inside the ArduPilot adapter. Layers 1–3 were not modified.

No outbound MAVLink command encoding or transmission, retries, arming, takeoff, landing, RTL, or physical-controller operation was added or invoked.

## 7. Verification Record

- Focused validation/identity and lifecycle filters passed during implementation.
- Full project build passed with `/home/shreevidya-n/fyp/.venv/bin/cmake --build build -j2`.
- The documented `make test` command passed all 5/5 registered CTest entries.
- Direct binaries passed: validator 46/46, integration 3/3, Layer 3 33/33, generic Layer 4 19/19, ArduPilot adapter 33/33. Total: 134/134.
- SITL remains **PENDING**. Previous preflight found no compiled SITL executable and constrained disk/memory headroom. No large SITL build was started for this phase.
