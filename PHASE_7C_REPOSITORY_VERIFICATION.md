# Phase 7C — Repository Verification Findings

**Purpose:** Record repository-backed findings, approved spatial semantics, and final Layer 3 → Layer 4 verification.

**Inspection date:** 2026-10-09

**Project decisions approved:** 2026-10-09, by user response in this task.

## Verification Matrix

| Item | Repository evidence | Finding before implementation |
|---|---|---|
| TCS and trajectory point | `CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp`: `TrajectoryCommandSequence`, `TrajectoryPointCommand` | TCS v2.0 is typed C++; point position is horizontal-only, altitude is a separately referenced value, velocity is ENDown in an explicit fixed frame, heading is absolute vehicle yaw, and elapsed time is integer seconds. |
| Generation path | `src/trajectory_generator.cpp`: `L2ToL3Adapter::adapt`, `TrajectoryGenerator::generate` | VMP → L3 mission mapping → intent-specific generation → constraint checks → TCS construction and validation. `FORMATION_CHANGE` explicitly fails with `UNSUPPORTED_EXECUTION_CAPABILITY`. |
| Command/sequence identity | generator copies `vmp.command_id`; creates `tcs-<command_id>-<now_ms>` sequence ID; acceptance tests check command preservation | `command_id` is preserved. `sequence_id` is separately generated. No adapter changes either value. |
| Time and expiry | `Clock::now_ms()` uses `system_clock` milliseconds since epoch; VMP expiry copied into `valid_until_ms`; generator rejects `now >= expiry` | Timestamp unit/epoch and expiry boundary are explicit in current implementation. TCS validation currently checks only expiry ordering, not freshness at adapter receipt. |
| Intent and parameters | strict intent branches and TCS schema enum; `parameters` is an object and intent-conditioned | Five intent names are established. Root intent, parameters, timestamps, constraints, generation status, and points are required by the current schema. |
| Constraints | `ConstraintSpec {constraint_id, description, type, parameters}`; generator maps canonical `kind`, `operator`, and `operand` into `parameters` and marks inherited constraints HARD | Existing TCS constraint representation is `ConstraintSpec`; identity and canonical constraint payload are carried in `parameters`. Do not replace it with another schema. |
| Coordinates and altitude | TCS v2.0 `HorizontalPosition` contains bounded latitude/longitude; `ReferencedPosition` and point altitude carry an explicit altitude reference | `AGL` and `AMSL` remain separate semantics. No conversion is performed. The legacy unreferenced `Position::altitude` remains only in upstream/runtime types and is removed from the TCS representation. |
| Velocity | `Velocity` fields are `east`, `north`, `down`; `Velocity::ground_speed()` uses east/north; `Simulator::simulate()` applies north to latitude, east to longitude with a latitude cosine correction, and down to position/AGL/AMSL altitude; Layer 3 computes east/north from waypoint deltas | Source behavior supports local, geographic east/north/down ground-velocity components with positive down. It does not define frame origin, Earth model, or whether the basis is fixed or point-local. The exact frame still needs an explicit contract decision. |
| Heading | Before v2.0, `AircraftState::heading` was a finite scalar, simulator copied it, and Layer 3 emitted `0.0` | Approved v2.0 semantics now define absolute vehicle yaw, true-north reference, clockwise-positive, `[0,360)`, reject without normalization, hold the validated initial state heading at all points. This is a new approved contract decision, not historical source behavior. |
| Altitude fields | `Position` has latitude/longitude/altitude without a datum; TCS points also have `altitude` and `altitude_reference`; simulator updates `Position::altitude`, AGL, and AMSL separately; test fixtures use position altitude 100, AGL 50, AMSL 150 | These are not duplicates in current data and no meaning is assigned to `Position::altitude`. TCS generation interpolates both independently. The altitude/reference pair is the only explicitly referenced executable vertical quantity. A generic adapter cannot safely interpret the extra position altitude. |
| Vertical velocity | v2.0 interpolation derives `velocity.down` from the same selected AGL/AMSL start and target altitudes written to each point | Positive down is downward; climbs produce negative down velocity. RTL duration now accounts for both horizontal travel and referenced vertical change so existing speed constraints remain enforceable. |
| Required/optional fields | `schemas/tcs.schema.json` root `required` list and point `required` list; C++ structs have defaults | Schema requires all listed root fields, `generation_status`, and at least one point. Every point field is required. There is no optional point field in the schema. |
| Empty trajectories | TCS schema uses `points.minItems: 1`; `TrajectoryCommandSequence::validate()` rejects empty points; generator rejects empty output | Empty trajectory is invalid for every current intent. |
| Version | v2.0 C++ field and TCS schema both require the string `"2.0"` | Breaking shape/semantics change is explicitly versioned; all other versions reject. |
| VMP status | `VMPBuilder` sets `"VALIDATED"`; Layer 3 gate requires `"VALIDATED"`; `normalizer/vmp_schema.json` allows only `"VALID"` | Confirmed schema/runtime inconsistency. Resolve schema to `"VALIDATED"`, matching the producer, consumer, and existing tests. |
| Controller dependencies | Layer 3 header/source and CMake link only project core types, JSON, and internal validator/audit interfaces; repository search found no controller/simulator API use in Layer 3 production files | No controller-specific dependency currently exists. Add a regression architecture check over production source and CMake dependency declarations, not just runtime behavior. |
| Test invocation | `CFR-Validator-main/README.md` documents configure/build then `make test`; CMake registers `CFRValidatorUnitTests`, `Layer3AcceptanceTests`, and `CanonicalCfrIntegrationTests` | Established invocation is `make test` from the build directory. The current environment does not expose `cmake` or `ctest` on `PATH`; existing built test executables may still be runnable directly. |

## Approved Spatial Decisions

These are approved v2.0 project semantics, not claims about previously implemented behavior:

| Decision | Approved contract | Compatibility consequence |
|---|---|---|
| Heading | Absolute vehicle yaw, 0 degrees true north, clockwise-positive, `[0, 360)`, reject rather than normalize; hold validated initial yaw at each point | v2.0 changes `0.0` placeholder behavior; unsupported prior v1.0 is rejected |
| Altitude | TCS position is horizontal-only; sibling altitude with explicit AGL/AMSL is the sole vertical value. Resolved target geometry carries a required reference; no conversion without terrain/datum data. | Removes unreferenced position-altitude field; breaking TCS shape change |
| Velocity frame | Fixed WGS84 local tangent NED basis anchored at the first trajectory point. Encode origin lat/lon; positive down; no transform without explicit metadata. | Adds required root frame metadata; v1.0 payloads are rejected |
| Contract version | Use v2.0; do not infer v1.0 semantics | Breaking revision is explicit |

## Spatial Evidence Table

| Question | Existing source evidence | Existing status | Approved v2.0 decision |
|---|---|---|---|
| Heading reference | `AircraftState::heading` and `TrajectoryPointCommand::heading` are scalars; no reference metadata | Unresolved in source | True north |
| Heading rotation | No transformation or sign convention; simulator copies state heading | Unresolved in source | Clockwise-positive |
| Heading units | TCS schema description and PRD specify degrees; C++ stores `double` | Degrees are specified; code does not encode units | Degrees |
| Heading range/normalization | State and TCS validation previously checked finiteness only | Unresolved in source | `[0, 360)`; reject, do not normalize |
| Heading absolute/relative | Generator previously emitted constant `0.0`; no relative-angle field | Unresolved in source | Absolute vehicle yaw; preserve initial yaw across generated points |
| Heading requiredness | Every TCS point schema requires heading; generator always emits it | Required by existing point shape | Required for every point and intent |
| Position altitude | `Position::altitude` is propagated/interpolated separately from point altitude; fixtures use position altitude 100, AGL 50, AMSL 150 | Distinct values in current data, but no datum or consumer meaning | Remove altitude from TCS horizontal position; keep typed runtime/L2 `Position` unchanged |
| Vertical reference | `TrajectoryPointCommand::altitude_reference` uses `AGL`/`AMSL`; no terrain conversion in TCS | Explicit on sibling altitude only | Sibling altitude and reference are the sole executable vertical target |
| Target altitude | `TargetResolutionContext` currently stores unreferenced `Position` geometry | Datum unresolved | Resolved target geometry must include altitude value and explicit AGL/AMSL reference |
| Velocity frame | `Simulator::simulate()` applies north to latitude, east to longitude with cosine correction, down to vertical; Layer 3 derives components from coordinate deltas | Geographic ENDown is implied; origin/model/basis motion are not defined | WGS84 local tangent NED basis fixed at first-point origin and encoded in TCS |
| Velocity origin | No frame-origin field exists | Unresolved in source | Root frame metadata carries first-point latitude/longitude |

These decisions were approved before the spatial implementation changes and are implemented in TCS v2.0.

## Implementation and Verification Outcome

- TCS contract version is `2.0`; v1.0 is rejected. Receipt validity is `generated_at_ms <= current_time_ms < valid_until_ms`.
- C++ and JSON Schema agree on horizontal-only point position, explicit referenced altitude, fixed WGS84 local NED root metadata, absolute yaw range, required fields, intent parameter shapes, and existing constraint representation.
- Layer 3 holds validated initial yaw, uses referenced target altitude and computes down velocity from that altitude, computes east/north components in the approved fixed WGS84 tangent basis, and sets frame origin from the first point.
- Mock adapter checks v2.0 contract validity, identity, expiration, intent/altitude/frame capabilities, and produces generic execution-state history and error categories.
- VMP status mismatch remains resolved to `VALIDATED`, matching producer and Layer 3 gate.
- C++ suites: 46 Layer 2 tests, 33 Layer 3 acceptance tests, and 3 canonical integration tests passed through `make -C CFR-Validator-main/build test`.
- Demo backend pipeline: 5 tests passed through `python3 -m pytest /home/shreevidya-n/fyp/demo/tests/test_pipeline.py -q`. The demo backend built against separate Layer 2/Layer 3 libraries, and `node --check /home/shreevidya-n/fyp/demo/frontend/app.js` passed.
- Five existing Layer 1 schema assertions passed via direct invocation. `cd CNL-Normalizer-main && python3 -m pytest tests/test_contract_schema.py -q` still reports 5 collection errors before test execution: pytest imports the hyphenated project root `__init__.py` as top-level `__init__`, so relative imports have no package parent. No Layer 1 import change was retained. Direct Layer 1 normalization smoke test passed.
- Direct v2.0 JSON Schema check accepted a valid sample and rejected heading `360` and an embedded `position.altitude`. Both TCS and VMP schemas parse; a VMP `VALIDATED` sample passes its schema.
- Layer 3 production source contains no controller or simulator dependencies; CMake enforces downstream link direction and a production-surface dependency guard.

### Freeze Assessment

`READY_TO_FREEZE` for generic Layer 3 → Layer 4 TCS v2.0. All approved spatial semantics are explicit and validated, the mock adapter accepts/rejects according to the generic contract, C++ and demo regressions pass, schemas agree, and controller/simulator dependencies remain downstream. The pytest collection issue is isolated and documented; its five schema assertions pass directly. This decision does not implement or authorize any production flight-controller adapter.

### Working-Tree Notes

- The workspace has no resolvable `HEAD`; `git diff HEAD` is unavailable. The index contains the initial repository snapshot, so the reviewed task delta is the unstaged/index diff plus untracked files.
- Existing unrelated unstaged edits in `.vscode/settings.json`, `CFR-Validator-main/src/constraint_engine.cpp`, `CFR-Validator-main/src/validator.cpp`, and `PHASE_7A_HANDOFF.md` were inspected and left unchanged.
- Build/test commands regenerated tracked files under `CFR-Validator-main/build/`; Python test runs generated bytecode caches, and the demo build generated `demo/backend/mission_runner`. These outputs should be excluded from any eventual source commit unless the project intentionally tracks them.
- Untracked phase/audit/demo files predate or accompany this worktree snapshot; no commit was created and no user changes were reverted.
