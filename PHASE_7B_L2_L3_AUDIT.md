# PHASE 7B — L2 → L3 COMPATIBILITY AUDIT

## 1. Executive Summary

This audit is repository-grounded and audit-only. The authoritative source of truth is the current code under `CFR-Validator-main` and `CNL-Normalizer-main`, not the Phase 7A handoff text alone.

VERIFIED FACT: the canonical CFR contract is defined by `CNL-Normalizer-main/schemas/cfr.schema.json` and requires strict root fields, frozen intents, and canonical constraint structures.

VERIFIED FACT: the actual Layer 3 generator in `CFR-Validator-main/src/trajectory_generator.cpp` does not consume the canonical CFR contract directly. It reads a compatibility-shaped payload that includes historical keys such as `waypoint`, `target_name`, `duration_s`, `spacing_m`, `limit`, `unit`, and `reference_frame` instead of consistently using canonical `target`, `duration`, and `constraint.operator`/`operand` objects.

VERIFIED FACT: command IDs and VMP expiry are preserved correctly in the VMP and TCS gate, but the boundary is still not canonical-safe because the semantic mapping is not uniform and the TCS schema itself encodes legacy L3 shapes.

Conclusion: the current L2 → L3 boundary is not semantically lossless and is not canonical-contract-safe. The correct next-step architecture is a dedicated L2 → L3 adapter/mapping layer, not schema weakening and not a second canonical CFR.

---

## 2. Repository State Verified

Authoritative canonical CFR schema:
- `CNL-Normalizer-main/schemas/cfr.schema.json`

Verified contract fields:
- root required: `schema_version`, `command_id`, `intent`, `parameters`, `constraints`
- `schema_version` must equal `"1.0"`
- intent is one of: `ALTITUDE_CHANGE`, `WAYPOINT_NAVIGATION`, `FORMATION_CHANGE`, `HOLD_LOITER`, `ABORT_RTL`
- altitude quantities require `value`, `unit`, `reference_frame`
- canonical constraints are `MAX_SPEED`, `MIN_SPEED`, `MAX_ALTITUDE`, `MIN_ALTITUDE`, `NO_FLY_ZONE`
- `NO_FLY_ZONE` uses `operand` with `kind: "ZONE"` and `name`

Verified VMP definition:
- `CFR-Validator-main/include/cfr_validator/types.hpp`
- `ValidatedMissionPlan` contains `status`, `vmp_id`, `command_id`, `schema_version`, `original_cfr`, `validated_cfr`, `vmp_created_at_ms`, `vmp_expires_at_ms`, `is_expired(current_time_ms)`.

Verified L3 generator entry:
- `CFR-Validator-main/src/trajectory_generator.cpp`
- `TrajectoryGenerator::generate(const ValidatedMissionPlan&, const AircraftState&, const TargetResolutionContext&)`

Verified TCS schema:
- `CFR-Validator-main/schemas/tcs.schema.json`
- requires `command_id`, `sequence_id`, `generated_at_ms`, `valid_until_ms`, `intent`, `parameters`, `constraints`, `generation_status`, `points`

Important distinction:
- canonical schema is strict and canonical
- Layer 3 test fixtures / TCS schema reflect historical compatibility expectations
- the repository contains both, and they are not the same contract

---

## 3. Current L2 → VMP Data Flow

Verified L2 boundary:
- `CFR-Validator-main/src/json_boundary.cpp`
- `deserialize_canonical_cfr(const json&)`

This function strictly validates root shape and per-intent payloads and then builds a `CommandFlightRepresentation` from canonical JSON.

Verified sequence:
- JSON canonical CFR -> `deserialize_canonical_cfr` -> `CommandFlightRepresentation`
- `CFRValidator::validate(...)` in `CFR-Validator-main/src/validator.cpp`
- `VMPBuilder::build(...)` in `CFR-Validator-main/src/vmp_builder.cpp`

Verified assignments in `VMPBuilder::build`:
- `vmp.command_id = original_cfr.command_id`
- `vmp.schema_version = original_cfr.schema_version`
- `vmp.original_cfr = original_cfr`
- `vmp.validated_cfr = validated_cfr`
- `vmp.aircraft_state_timestamp_ms = state.timestamp_ms`
- `vmp.vmp_created_at_ms = created_at_ms`
- `vmp.vmp_expires_at_ms = created_at_ms + ttl_ms`

This means VMP identity and expiry are preserved at the VMP layer.

However, that does not ensure Layer 3 compatibility. The generator later reads a shape that is not consistently canonical.

---

## 4. Current VMP → L3 Data Flow

Verified consumer:
- `CFR-Validator-main/src/trajectory_generator.cpp`
- `TrajectoryGenerator::generate`

The generator checks:
- `vmp.status == "VALIDATED"`
- `vmp.schema_version == "1.0"`
- `vmp.command_id` not empty
- `vmp.validated_cfr.command_id == command_id`
- `vmp.original_cfr.command_id` if present matches
- `vmp.validated_cfr.intent` not empty
- `vmp.validated_cfr.parameters` is an object
- `now_ms < vmp.vmp_expires_at_ms`

Then it reads actual L3 semantics from `vmp.validated_cfr`: 
- `ALTITUDE_CHANGE`: `target_altitude` with `value`, `unit`, `reference_frame`
- `WAYPOINT_NAVIGATION`: first `waypoint` object, else `target_name`, else symbolic resolution context
- `FORMATION_CHANGE`: `formation.type`
- `HOLD_LOITER`: `duration_s`
- `ABORT_RTL`: `action` == `"RTL"`
- constraints: `kind`, `limit`, `unit`, `reference_frame`, and `target_name` in no-fly logic

Critical mismatch:
- canonical CFR requires `target`, `duration`, and `constraint.operator + operand`
- actual generator expects compatibility fields such as `waypoint`, `duration_s`, `limit`, `unit`, `reference_frame`, and `target_name`

This is not a canonical L2 → L3 mapping.

---

## 5. Five-Intent Semantic Trace

### 5.1 ALTITUDE_CHANGE

Canonical contract:
- `parameters.direction` = `UP` or `DOWN`
- `parameters.target_altitude` = `{ value, unit, reference_frame }`

Verified in `json_boundary.cpp` and schema.

L2/VMP:
- preserved in `ValidatedMissionPlan.original_cfr` and `validated_cfr`

L3 behavior:
- reads `target_altitude` and chooses frame-based altitude source (`AGL` or `AMSL`)
- calculates delta and interpolates route
- uses `direction` only implicitly through delta sign; does not validate it as a first-class semantic operator

Result:
- some semantics are preserved, but not in a fully canonical and explicit L3 contract

### 5.2 WAYPOINT_NAVIGATION

Canonical contract:
- `parameters.target = { kind, name }`

Actual L3 behavior:
- first prefers `waypoint` geometry if present
- otherwise looks for `target_name`
- otherwise resolves via `TargetResolutionContext` using `resolve_symbolic_target()`

Verified `resolve_symbolic_target()` in `trajectory_generator.cpp` supports only:
- `HOME`
- `BASE`
- `RALLY`
- `LANDING`

It does not resolve canonical `WAYPOINT`, `SECTOR`, `ZONE`, or `POINT` symbolic kinds.

Result:
- canonical symbolic target semantics are not uniformly supported
- direct geometry is used as a historical compatibility path

### 5.3 FORMATION_CHANGE

Canonical contract:
- `parameters.formation = { type }`

Actual L3 behavior:
- reads `formation.type`
- then generates a trivial hold-like route with no semantic formation geometry

Historical compatibility in tests includes `spacing_m` and other legacy fields.

Result:
- canonical formation type is copied through, but the generator does not truly model formation semantics

### 5.4 HOLD_LOITER

Canonical contract:
- `parameters.mode`
- `parameters.hold_position = true`
- optional `parameters.duration = { value, unit }`
- optional `parameters.altitude = { value, unit, reference_frame }`

Actual L3 behavior:
- reads `duration_s` directly
- ignores canonical `duration` object

This is a concrete mismatch.

### 5.5 ABORT_RTL

Canonical contract:
- `parameters.action = "RTL"`

Actual L3 behavior:
- checks `action == "RTL"`
- resolves home position from runtime `TargetResolutionContext`

This branch is mostly aligned, but still depends on runtime geometry.

---

## 6. Constraint Trace

Canonical constraints in schema:
- `MAX_SPEED`, `MIN_SPEED`, `MAX_ALTITUDE`, `MIN_ALTITUDE`, `NO_FLY_ZONE`

Canonical structure:
- `{ "constraint_id", "kind", "operator", "operand" }`

Verified canonical deserialization in `json_boundary.cpp`:
- stores canonical `ConstraintSpec.parameters = { {"kind", kind}, {"operator", operator_name}, {"operand", item["operand"]} }`

Actual L3 evaluation in `trajectory_generator.cpp`:
- checks `parameters.contains("limit") && parameters.contains("unit")`
- uses `parameters["limit"]`, `parameters["unit"]`, `parameters["reference_frame"]`
- uses `target_name` for `NO_FLY_ZONE`

Direct mismatch:
- the canonical `operand` object is nested, but L3 expects flattened legacy keys

This breaks the canonical constraint contract and is a major semantic risk.

---

## 7. Target Resolution Audit

Canonical intent `WAYPOINT_NAVIGATION` requires a semantic target object, not coordinates.

Canonical schema supports kinds:
- `WAYPOINT`, `SECTOR`, `ZONE`, `POINT`, `HOME`, `BASE`, `RALLY`, `LANDING`

Verified runtime resolution in `trajectory_generator.cpp`:
- `resolve_symbolic_target()` handles only `HOME`, `BASE`, `RALLY`, `LANDING`
- `TargetResolutionContext` has `home`, `base`, `rally`, `landing` only

This means:
- some canonical target kinds are structurally unsupported
- runtime geometry is mandatory for many cases
- no explicit contract exists for deterministic resolution of all symbolic kinds

This is a concrete canonical boundary defect.

---

## 8. Altitude / Reference Frame Audit

Canonical contract requires explicit altitude frame:
- `AGL` or `AMSL`

Verified in schema and JSON boundary.

Generator behavior:
- `TrajectoryGenerator::generate` reads `reference_frame` and picks between `state.altitude_agl` and `state.altitude_amsl`

This is correct for the direct path it handles, but the canonical contract is not the actual L3 input contract. The generator still uses compatibility-shaped/legacy assumptions in other branches.

Risk:
- AGL/AMSL can be preserved in selective branches, but not as a full canonical cross-layer guarantee

---

## 9. Formation Audit

Canonical contract:
- `parameters.formation.type`

Actual L3 code:
- checks `formation.type`
- then generates a trivial point set

Historical tests additionally use `spacing_m`.

Result:
- canonical formation semantics are not fully modeled in L3
- legacy spacing data is leaking into the test surface and not part of the canonical wire contract

---

## 10. Hold / Loiter Audit

Canonical contract:
- `parameters.duration = { value, unit }`

Actual L3 generator:
- reads `cfr.parameters.at("duration_s")`

This is a direct canonical mismatch.

The generator does not convert canonical duration units from `SECONDS` / `MINUTES` / `HOURS` to an L3 representation; it expects a flattened historical field instead.

This is a concrete boundary defect.

---

## 11. Command ID Audit

Verified VMP creation in `VMPBuilder::build`:
- `vmp.command_id = original_cfr.command_id`

Verified L3 gate in `TrajectoryGenerator::generate`:
- rejects if `vmp.validated_cfr.command_id != command_id`
- rejects if original command ID mismatches

Verified TCS assignment:
- `sequence.command_id = command_id;`

Result:
- command ID is preserved through VMP and into TCS in the current implementation
- no mutation was found on the actual path checked

---

## 12. VMP Expiry / Temporal Audit

Verified in `include/cfr_validator/types.hpp`:
- `ValidatedMissionPlan::is_expired(current_time_ms)` returns `current_time_ms >= vmp_expires_at_ms`

Verified in `trajectory_generator.cpp`:
- `if (now_ms >= vmp.vmp_expires_at_ms) return failure(..., "EXPIRED_VMP", ...)`

Verified TCS assignment:
- `sequence.valid_until_ms = vmp.vmp_expires_at_ms;`

Result:
- expiry is checked and validity is not extended downstream
- this is correct as implemented

---

## 13. TCS Contract Audit

Schema: `CFR-Validator-main/schemas/tcs.schema.json`

It requires a TCS object with:
- `command_id`, `sequence_id`, `generated_at_ms`, `valid_until_ms`, `intent`, `parameters`, `constraints`, `generation_status`, `points`

Critical issue:
- the TCS schema reflects historical L3 expectations, including `waypoint` and `target_name` for waypoint navigation and `duration_s` for hold
- this is not the canonical CFR contract

Therefore the TCS schema is not canonical and cannot be treated as the canonical wire representation from L2 to L3.

---

## 14. Test Coverage Audit

Verified actual Layer 3 tests:
- `CFR-Validator-main/tests/unit/test_layer3_acceptance.cpp`

Those tests heavily use legacy/internal shapes, including:
- `waypoint`
- `target_name`
- `duration_s`
- `spacing_m`
- flattened constraint fields like `limit`, `unit`, `reference_frame`

This means the existing tests validate current implementation behavior, but not the canonical CFR boundary.

Important gap:
- canonical end-to-end L1 → L2 → L3 tests are not present
- canonical target resolution tests are not present for all canonical target kinds
- canonical duration object tests are not present

---

## 15. Complete L2 → L3 Mismatch Matrix

| Area | Canonical Contract | Actual L2/VMP | Actual L3 Expectation | Gap | Severity |
|---|---|---|---|---|---|
| command_id | preserved | preserved | checked and copied | none | NONE |
| schema_version | `"1.0"` | preserved | checked | none | NONE |
| intent | five canonical intents | preserved | branch read | okay | LOW |
| ALTITUDE_CHANGE | `direction + target_altitude` | preserved | reads `target_altitude` and uses frame | partial | MEDIUM |
| WAYPOINT_NAVIGATION | `target.kind + target.name` | preserved | prefers `waypoint`/`target_name` | critical | CRITICAL |
| symbolic target kind | all canonical kinds | preserved | only small subset resolved | critical | CRITICAL |
| FORMATION_CHANGE | `formation.type` | preserved | uses legacy spacing assumptions in tests | medium | MEDIUM |
| HOLD_LOITER | `duration` object | preserved | expects `duration_s` | critical | CRITICAL |
| MAX_SPEED | canonical `operand` quantity | preserved | reads flat `limit`/`unit` | critical | CRITICAL |
| MAX_ALTITUDE | canonical altitude operand with frame | preserved | reads flat `limit` + frame | critical | CRITICAL |
| NO_FLY_ZONE | canonical zone operand | preserved | uses `target_name` and env membership | critical | CRITICAL |
| expiry | `vmp_expires_at_ms` | preserved | checked and enforced | correct | NONE |
| TCS validity | bounded by VMP | set to VMP expiry | bound is consistent | correct | NONE |

---

## 16. Root Causes

1. Layer 3 still contains historical compatibility fields that are not canonical CFR semantics.
2. The L3 generator is not canonical-native; it is a compatibility consumer built around legacy typed structures.
3. The TCS schema mirrors this historical L3 expectation rather than the canonical CFR contract.
4. Runtime target resolution is mandatory for symbolic targets, but the canonical contract deliberately omits geometry.
5. Existing tests exercise compatibility-shaped fixtures more than canonical contract vectors.

---

## 17. Recommended Architecture

RECOMMENDED: B. dedicated L2 → L3 adapter / mapping layer.

Why:
- preserves canonical CFR as the contract
- keeps Layer 2 authoritative
- avoids secondary schema drift
- makes symbolic target resolution explicit and deterministic
- keeps historical L3 expectations out of canonical semantics

This is the sound boundary architecture for the next phase.

---

## 18. Exact Proposed Boundary Mapping

Canonical field mapping should be explicit:

- `schema_version` -> PRESERVE
- `command_id` -> PRESERVE
- `intent` -> PRESERVE
- `parameters` -> PRESERVE / TRANSFORM / RESOLVE FROM RUNTIME CONTEXT
- `constraints[]` -> PRESERVE with explicit adapter mapping to L3 internal representation
- `ALTITUDE_CHANGE.direction` -> PRESERVE
- `ALTITUDE_CHANGE.target_altitude` -> TRANSFORM explicitly to L3 altitude model
- `WAYPOINT_NAVIGATION.target.kind` -> PRESERVE
- `WAYPOINT_NAVIGATION.target.name` -> PRESERVE as lookup key
- runtime geometry -> RESOLVE FROM RUNTIME CONTEXT only, not invented
- `FORMATION_CHANGE.formation.type` -> PRESERVE, no invented spacing
- `HOLD_LOITER.duration` -> TRANSFORM explicitly from `{value, unit}` to L3 duration representation
- `ABORT_RTL.action` -> PRESERVE
- canonical constraints -> PRESERVE and map explicitly to L3 evaluation inputs

Failure behavior must be explicit and deterministic: if runtime context is missing or stale, reject rather than substitute default geometry.

---

## 19. Next-Phase Acceptance Criteria

- canonical CFR remains unchanged
- no second schema
- all five intents work on canonical forms
- all five canonical constraints survive
- `AGL` and `AMSL` preserved
- symbolic target kind/name preserved
- runtime resolution explicit and deterministic
- no invented geometry
- `command_id` unchanged
- expired VMP rejected
- TCS validity <= VMP validity
- no semantic reinterpretation
- no Layer 2 bypass

---

## 20. Next-Phase File-Level Implementation Plan

Files expected to change in a future phase:
- `CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp`
- `CFR-Validator-main/src/trajectory_generator.cpp`
- `CFR-Validator-main/schemas/tcs.schema.json`
- `CFR-Validator-main/tests/unit/test_layer3_acceptance.cpp`
- `CFR-Validator-main/tests/unit/test_cfr_integration.cpp`

Files that must not be changed to accommodate this boundary:
- `CNL-Normalizer-main/schemas/cfr.schema.json`
- `CNL-Normalizer-main/grammar_parser/*`
- `CNL-Normalizer-main/cfr_builder/*`
- Layer 4 / PX4 / ArduPilot files

---

## 21. Next-Phase Test Plan

UNIT TESTS:
- canonical acute validation for each intent
- command_id and schema_version preservation
- expiry boundary logic

BOUNDARY / ADAPTER TESTS:
- canonical -> L3 adapter mapping
- symbolic target resolution failure semantics
- explicit conversion of duration units

L3 ACCEPTANCE TESTS:
- canonical ALTITUDE_CHANGE
- canonical WAYPOINT_NAVIGATION
- canonical FORMATION_CHANGE
- canonical HOLD_LOITER
- canonical ABORT_RTL

NEGATIVE TESTS:
- expired VMP rejected
- missing geometry rejected
- missing altitude frame rejected
- legacy constraints unsupported

TEMPORAL TESTS:
- `now_ms >= expires_at_ms` fails generation
- TCS validity remains <= VMP validity

DETERMINISM TESTS:
- same VMP + same runtime context => same output

---

## 22. Risks

- historical Layer 3 tests hide canonical contract drift
- TCS schema encodes legacy semantics
- symbolic target resolution is under-specified for some canonical kinds
- canonical duration and constraint structures are not consistently mapped

---

## 23. Rules / Invariants That Must Not Be Violated

The next implementation must not:
- modify canonical CFR to fit historical L3 fields
- create a second canonical CFR schema
- reintroduce `MAX_G_FORCE`, `TIME_LIMIT`, or `TIME`
- invent formation spacing or target geometry
- silently default altitude reference frames
- mutate `command_id`
- weaken constraints
- bypass Layer 2
- extend VMP validity
- accept expired VMPs
- silently ignore semantic fields

---

## 24. Audit Conclusion

The actual repository evidence shows a clear problem: the canonical CFR contract and the current Layer 3 implementation are not aligned. The L2 VMP stores canonical shapes correctly, but the actual L3 generator and TCS schema are built around historical compatibility fields and runtime assumptions rather than the canonical contract.

This is a boundary defect, not a schema defect and not a Layer 1 defect.

The correct future fix is an explicit L2 → L3 adapter/mapping contract that preserves canonical semantics, resolves symbolic targets only from explicit runtime context, and enforces no silent reinterpretation or defaulting.

AUDIT ONLY: no production code, schema, test, or build files were modified.
