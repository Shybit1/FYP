# Five-Layer Runtime Integration Contract Design

## Scope and verdict

This is an offline, evidence-backed design review of a possible Layer 4 to Layer 5 handoff. It does not integrate Layer 5, authorize recovery control, or change any production contract or behavior. The current repository state is authoritative; prior reports are used only as corroborating context.

**Verdict: `BLOCKED_BY_REQUIREMENTS`.** The current code supports a descriptive candidate handoff, but it does not define whether Layer 5 is advisory or safety-authoritative, which source is authoritative for aircraft health, or what stale/unavailable health means for recovery. Those are approval decisions, not implementation details that can safely be inferred. Layer 5 is not connected to the production runner; the existing interface also has fail-open/completeness limitations that prevent treating its outputs as a runtime safety decision.

## Inspected components

- Canonical aircraft state v2 producer/parser and field validation: `CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp`, `CFR-Validator-main/include/cfr_validator/types.hpp`, and `demo/results/CANONICAL_AIRCRAFT_STATE_V2.md`.
- Layer 4 telemetry snapshot and ArduPilot transport: `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`, `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`.
- Layer 3 trajectory/TCS implementation and contracts: `CFR-Validator-main/include/cfr_validator/trajectory_generator.hpp`, `CFR-Validator-main/src/trajectory_generator.cpp`, and `demo/results/TCS_V2.0_SCHEMA.md`.
- Layer 5 API and implementation: `CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp`, `CFR-Validator-main/src/layer5/fault_recovery.cpp`.
- Layer 5 tests: `CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp`, `CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp`.
- Production integration boundary: `demo/backend/mission_runner.cpp`, `CFR-Validator-main/CMakeLists.txt`, and `CFR-Validator-main/src/CMakeLists.txt`.
- Existing scope documentation: `demo/results/LAYER_5_IMPLEMENTATION_REPORT.md` and `demo/results/FIVE_LAYER_INTEGRATION_READINESS_REPORT.md`.

## Current architecture and handoff findings

The production pipeline produces/validates Layer 1 CFR output, validates it in Layer 2, constructs the Layer 3 trajectory/TCS, and invokes Layer 4 adapter/safety behavior. The top-level `mission_runner` does not link, instantiate, or call `cfr_layer5`. The Layer 5 library is built separately and depends on the Layer 2 core, not on the production Layer 4 adapter. No Layer 4-to-Layer 5 runtime message, call, schema, lifecycle, or failure gate exists.

The canonical v2 handoff is richer than the `AircraftState` value alone. Its envelope validates the expected loopback ArduCopter identity, including source host/port, system/component, vehicle type, and autopilot. Per-field records preserve availability, value, units/reference, source ID, observed epoch milliseconds, a 3,000 ms freshness limit, provenance, and an unavailable reason. Required values are fresh WGS84 position, AMSL altitude, NED velocity, and true-north heading; the canonical snapshot also limits skew among required fields to 1,000 ms. Optional quantities such as AGL altitude, attitude, airspeed, fuel, and energy may be unavailable.

`HealthInput::from_aircraft_state` accepts only `AircraftState`. It maps field evidence to Layer 5 signal observations and copies per-field source/time/freshness/provenance, but the wider canonical envelope (endpoint, autopilot, vehicle type, and its identity decision) is not part of that function's input/output contract. Therefore, a future handoff must retain and bind the validated envelope rather than rely on `AircraftState` alone if identity provenance is required downstream.

Layer 4 telemetry has observed MAVLink state and timestamps, but the inspected adapter does not acquire measured servo/actuator position, actuator health, or actuator effectiveness. Layer 5 actuator observations/effectiveness are caller-supplied simulation inputs, not measured feedback inferred from commanded effort.

## Layer 4 to Layer 5 input contract analysis

### Existing behavior

- Canonical state v2 rejects a wrong/unidentified vehicle and requires fresh, valid required navigation fields. Unsupported optional quantities are represented as unavailable rather than replaced with healthy-looking defaults.
- `AircraftState::validate()` validates canonical field evidence. The Layer 5 conversion calls this validation and creates observations from the state and evidence. The conversion carries field timestamp and provenance as strings, but does not carry the full source envelope.
- The Layer 5 monitor checks signal identity uniqueness, bounds, availability, validity, finite values, age/future timestamps, ranges, and actuator/request numeric constraints. Invalid structural inputs throw `std::invalid_argument`; they do not return a typed invalid assessment.
- The monitor does not require a nonempty `expected_signals` set or a nonempty observation set. With an empty `HealthInput` and no requests, its default assessment can remain `NORMAL` with recovery established. This is a confirmed completeness/fail-open limitation for any runtime safety interpretation.
- Missing, stale, invalid, and out-of-range required signals are marked `WARNING` unless their caller sets `SignalObservation::critical`. The canonical-state conversion does not establish a criticality policy. A required signal fault may therefore coexist with `recovery_established == true` when no requested control function is infeasible. Neither `NORMAL` nor `recovery_established` is evidence that the aircraft is safe or physically recovered.
- Canonical field timestamps are epoch milliseconds; the Layer 5 API accepts an unqualified `now_ms`. A consumer must use the same time domain, but the Layer 5 API does not encode or validate the clock domain.
- The canonical evidence type includes `NOT_APPLICABLE`; the Layer 5 conversion currently maps non-available fields to unavailable observations, so it does not preserve the distinction between unavailable and not applicable.

### Candidate input contract (not approved)

The smallest plausible future input is an immutable `canonical_aircraft_state.v2` snapshot plus its complete validated source envelope, captured time, Layer 4 identity/readiness evidence, and an explicit upstream validation outcome. Any derived Layer 5 observation must retain the exact source-field key, units/reference, availability, validity, observed timestamp, freshness limit, source identity, provenance, and unavailable reason. It must not synthesize a healthy value, omit an expected signal, or infer actuator health from requested/commanded effort.

Before any runtime use, the project must approve a fixed signal-completeness policy, criticality/severity policy, accepted clock domain, behavior for unavailable/stale inputs, and whether a failed input produces a diagnostic-only result or blocks an operation. These rules are not established by the current Layer 5 or Layer 4 contracts.

## Layer 5 output contract analysis

The actual C++ API returns an in-memory `HealthAssessment`, not a versioned serialized output contract. It includes:

- Per-sensor health statuses and fault categories, including missing, invalid, stale, and out-of-range observations; severity is influenced by caller-supplied `critical`.
- Overall status/operating state, a `recovery_established` flag, fault/event history, and recovery-state transitions.
- Allocation results for caller-provided control requests using caller-provided actuator availability/effectiveness and command limits.
- A `simulation_only` marker (true by default) and simulated `ActuatorCommand` suggestions. These are not measured actuator results or commands sent to a controller.
- Process-local event history; the inspected module does not define persistence, an output schema, retention bounds, or an audit export.

The output can be diagnostic or advisory in the current standalone use. Allocation values are potentially control-relevant if consumed downstream, but no current integration grants them authority. An allocation suggestion must not automatically become actuator output: it is computed from assumptions supplied to the monitor, not a closed-loop controller, actuator feedback path, or approved safety case. A future adapter must reject/withhold runtime authorization on invalid, incomplete, stale, identity-mismatched, or contradictory inputs according to an approved policy; the current code does not define that policy.

## Runtime safety boundary

1. **Current status:** Layer 5 is a standalone simulation-oriented library, not runtime-integrated.
2. **Influence on mission execution:** No direct influence exists in `mission_runner`; no Layer 5 output is consumed by mission upload or execution.
3. **Invalid/stale/unavailable/unknown input:** Layer 5 reports signal conditions, but current API semantics do not universally prevent a recovery decision (`recovery_established` can remain true). A blocking policy is unresolved and must be approved before runtime use.
4. **Existing authoritative gates:** Layer 2 validation, Layer 3 contract/TCS validation, and Layer 4 telemetry/identity/readiness/safety checks remain authoritative. Layer 5 must not replace, bypass, mutate, or downgrade them.
5. **Future integration boundary:** Treat Layer 5 as a read-only side-channel until its authority is explicitly approved. Pass validated immutable evidence; preserve the complete envelope and upstream outcomes; prohibit Layer 5 from changing TCS v2.0 or Layer 3→4 payloads. A Layer 5 failure must not turn a rejected upstream artifact into an accepted one.
6. **Allocation boundary:** Allocation is an optimization over simulated availability/effectiveness and requested effort. It is not actuator feedback, a validated command, or proof of aircraft response. No output-to-actuator path is defined or authorized.

## Traceability table

`Implemented` describes the existing source behavior only. `Proposed` means a candidate contract rule that requires owner approval; it is not an existing requirement.

| Item / behavior | Required evidence or requirement source | Producer | Proposed consumer | Availability | Exact semantics and units | Validity / freshness | Safety implication / missing-data consequence | Testable acceptance criterion | Status |
|---|---|---|---|---|---|---|---|---|---|
| Contract/version and snapshot envelope | Canonical v2 documentation and parser | Layer 4 canonical handoff | Layer 5 admission adapter | Implemented at Layer 4; absent from Layer 5 input | Contract ID `canonical_aircraft_state.v2`; vehicle identity, endpoint, snapshot time and fields | Canonical parser validates supported version and pinned identity; required-field skew <= 1,000 ms | Without envelope, Layer 5 cannot independently bind evidence to endpoint/autopilot/type; reject or mark unknown under a future approved contract | Wrong contract/identity, missing envelope, or altered provenance never yields runtime authorization | Partial |
| Position | Canonical v2 | Layer 4 from GPS telemetry | `HealthInput` position-related observations | Required and available for accepted canonical snapshot | Latitude/longitude in degrees, WGS84 | Required, fresh within 3,000 ms; canonical range/frame validation | Missing or stale must not imply healthy position | Absent/stale/invalid position is explicitly represented and cannot authorize recovery | Implemented source; policy unresolved |
| AMSL altitude | Canonical v2 | Layer 4 GPS altitude | `HealthInput` altitude observation | Required and available for accepted canonical snapshot | Meters AMSL | Required, fresh within 3,000 ms; datum must remain explicit | Do not substitute AGL or zero when absent | Wrong/missing datum is rejected or unknown, never defaulted | Implemented source; policy unresolved |
| Velocity | Canonical v2 | Layer 4 telemetry | `HealthInput` velocity observations | Required and available for accepted canonical snapshot | NED components in m/s | Required, fresh within 3,000 ms; snapshot skew <= 1,000 ms | Missing components cannot be treated as zero/healthy | Missing, stale, non-finite, or frame-mismatched component blocks approved recovery use | Implemented source; policy unresolved |
| True-north heading | Canonical v2 and heading-source checks | Layer 4 GPS_RAW_INT/GPS2_RAW yaw | `HealthInput` heading observation | Required and available for accepted canonical snapshot | Degrees, absolute vehicle yaw, clockwise from true north | Required; source and timestamp checked; fresh within 3,000 ms | Magnetic/relative heading must not be substituted silently | Wrong source/reference or stale heading cannot authorize recovery | Implemented source; policy unresolved |
| Optional AGL, pitch, roll, airspeed, fuel, energy | Canonical v2 | Layer 4 where published | Future signal mapping, only if approved | May be unavailable | Field units/reference are field-specific; unavailable remains null/reasoned | Per-field freshness and provenance; do not infer | Must remain unavailable/unknown; not healthy by absence | Each absent optional measurement remains unavailable with reason through conversion | Partial |
| Per-field availability/value/unit/reference | Canonical v2 schema | Layer 4 handoff | Layer 5 signal admission | Available in v2; partially mapped | AVAILABLE/UNAVAILABLE/NOT_APPLICABLE plus optional value and declared units/reference | Canonical validation; Layer 5 currently collapses non-available states | Loss of NOT_APPLICABLE versus UNAVAILABLE is ambiguous | Round-trip preserves each availability state or rejects unsupported state | Partial |
| Field timestamp/freshness | Canonical v2 and Layer 5 `SignalObservation` | Layer 4 field record | Layer 5 | Available; copied to observations | Epoch ms observed time and maximum age ms | Required for freshness; Layer 5 `now_ms` must share epoch clock domain | Unqualified clock domain can cause incorrect stale/fresh judgment | Mismatched domain, future timestamp, or stale value cannot yield authorization | Partial |
| Field source/provenance | Canonical v2 | Layer 4 field record | Layer 5 diagnostic record | Per-field provenance copied; full endpoint envelope dropped | MAVLink message/field, source system:component, source identity envelope | Must match pinned vehicle and evidence timestamp | Lost endpoint/autopilot/type prevents independent identity association | Full immutable envelope remains available in assessment and audit record | Partial |
| Upstream validation outcomes | Layer 2–4 contracts and mission-runner flow | Layers 2/3/4 | Layer 5 admission boundary | No explicit Layer 5 input | Accepted/rejected result and reason for each upstream gate | Must correspond to the same immutable snapshot/mission | No downstream component may override a failed upstream gate | Fault injection at each upstream gate yields no Layer 5 runtime authorization | Missing |
| Required signal set and criticality | Layer 5 API; no project-approved policy found | Currently caller-configured | Layer 5 monitor | `expected_signals` and `critical` are optional caller inputs | Signal IDs and severity criticality; no canonical policy | Completeness must be fixed and versioned before runtime use | Empty input can appear NORMAL; required faults default to warnings when not critical | Empty/incomplete inputs and every required-signal failure fail closed under approved policy | Missing |
| Actuator measured feedback/health | No such Layer 4 field or acquisition found in inspected adapter | None in current pipeline | Future Layer 5 actuator observation | Missing | Must distinguish measured state/effectiveness from commanded/requested effort | Source, units, freshness, and vehicle association require definition | Never infer healthy actuator from an absent observation or desired command | Missing feedback cannot produce an assumed-healthy actuator in runtime allocation | Missing |
| Control requests and actuator assumptions | Layer 5 API only | Caller/test fixture | Layer 5 allocator | Available only when caller supplies | Requested effort; actuator min/max and optional effectiveness in normalized command range [-1,1] | Numeric validation exists; provenance and freshness do not | Simulation assumptions are not flight measurements or authority | Runtime path cannot source these values from arbitrary/unverified inputs | Implemented simulation API; runtime policy missing |
| Fault/status/recovery output | Layer 5 implementation; no runtime requirement | Layer 5 monitor | Diagnostic/audit consumer (proposed) | In-memory API | Fault category, severity/status, operating state, recovery flag | Inputs checked as implemented; output schema/version absent | `NORMAL` / `recovery_established` are not safety claims | Output is labeled diagnostic and cannot bypass upstream gates | Implemented standalone; meaning unresolved |
| Allocation result / actuator suggestion | Layer 5 implementation | Layer 5 allocator | No current production consumer | Simulation-only result | Allocation over supplied effectiveness, bounds, and requested effort | No physical response evidence | Must never automatically become controller/actuator command | Prove no production command path consumes allocation unless separately approved | Implemented standalone; control authority unresolved |
| Fault/recovery history and audit | Layer 5 implementation | Layer 5 monitor | Future evidence store | Process-local events only | Event sequence/timestamps; no persistence format/retention bound | Persistence and clock/identity linkage unspecified | Restart loses history; boundedness/audit obligations unknown | Approved format, retention, integrity, identity, and restart semantics tested | Partial |
| Handoff failure behavior | No approved runtime policy; Layer 5 throws on structural errors | Future adapter | Mission runner / caller | No production handoff | Typed fail-closed error/result required (proposed) | Must retain cause and source snapshot | Throw propagation and runtime blocking behavior not integrated | Invalid, unavailable, stale, contradictory, or exception path cannot produce success-shaped fallback | Missing |

## Unresolved project-owner decisions

1. Is Layer 5 advisory/diagnostic-only, or may it participate in a runtime safety decision?
2. Which component is authoritative for aircraft-health assessment, and what is the authority relationship between Layer 4 validity and Layer 5 health classifications?
3. Which signal set is mandatory, which signals are critical, and how are those policies versioned for each vehicle/configuration?
4. Is measured actuator telemetry available from another approved source? If so, which source, identity, units, validity, freshness, and effectiveness interpretation are trusted?
5. What must happen when health information is stale, unavailable, invalid, contradictory, or from the wrong identity: report-only, inhibit recovery, or inhibit some other operation?
6. May recovery allocation ever influence actual control outputs? If yes, what independent controller, authorization, command validation, feedback, and safety-case boundaries are required? The current design does not answer this.
7. What exactly does `recovery_established` mean, and may it be true while required sensor faults exist?
8. What persistence, retention, integrity, identity binding, and auditability are required for fault/recovery history?
9. Which clock domain is authoritative for `now_ms`, and how are clock discontinuities/restarts handled?
10. Is collapsing `NOT_APPLICABLE` into `UNAVAILABLE` acceptable, or must the Layer 5 API preserve the distinction?

## Proposed implementation sequence

1. Obtain owner decisions above; define a versioned safety authority and required-signal policy before wiring any runtime call.
2. Define a typed immutable handoff envelope carrying the canonical snapshot, complete vehicle/source envelope, capture time/clock domain, and upstream validation results. Preserve evidence and reject identity/schema mismatch.
3. Define typed Layer 5 admission errors and a completeness policy. Ensure empty/incomplete input and required stale/unavailable data cannot yield a safety-success interpretation; keep diagnostic output distinct from authorization.
4. Establish whether trustworthy measured actuator feedback exists. Until established and approved, exclude actuator allocation from runtime control paths.
5. Define output schema, diagnostic/advisory/authorization semantics, and fault-history persistence/retention/integrity.
6. Add production-path tests through the actual runner/adapters: each field failure, stale/future timestamp, wrong identity, envelope loss, upstream rejection, exceptions, empty/incomplete inputs, actuator telemetry missing, deterministic repeatability, and confirmation that no allocation output reaches a control endpoint.
7. Only after independent review and acceptance of those tests, propose a separately authorized runtime integration. Preserve TCS v2.0, Layer 3→4 contracts, and existing Layer 2–4 gates.

## Acceptance criteria for a future integration

- A versioned contract explicitly states authority, required signal set, severity/criticality, freshness, clock domain, identity, and missing/contradictory-data policy.
- Layer 5 receives an immutable, identity-bound canonical v2 snapshot and complete provenance envelope; every input field retains its exact availability and evidence.
- Invalid, stale, unavailable, not-applicable, contradictory, incomplete, and wrong-identity inputs have explicit tested outcomes; none is silently converted to healthy.
- Empty or incomplete observations cannot produce a NORMAL/success-shaped result usable as safety authorization.
- Existing Layer 2 validation, Layer 3/TCS validation, and Layer 4 safety gates remain mandatory and cannot be bypassed by Layer 5 outputs.
- Layer 5 output schema states diagnostic/advisory/authorization status. `recovery_established` has an approved, testable definition.
- No allocation suggestion reaches actuators absent a separately approved control integration and independent safety case; no commanded effort is represented as measured actuator feedback.
- Fault/recovery audit persistence and restart behavior meet approved integrity and retention requirements.
- End-to-end tests exercise the production pipeline, not only direct Layer 5 unit fixtures. Independent Layer 5 tests alone are insufficient.

## Verification and limitations

- Current focused offline Layer 5 tests: `ctest --test-dir /tmp/five-layer-acceptance-20261111 -R '^Layer5(FaultRecovery|AircraftStateIntegration)Tests$' --output-on-failure` — **2/2 passed**.
- This test result verifies the existing Layer 5 unit and AircraftState conversion suites only; it does not establish production Layer 1–5 integration, safety authority, actuator feedback, or runtime acceptance.
- No production files or existing evidence were changed for this design. No SITL, ArduCopter, MAVLink traffic, mission transaction, arming, mode change, flight, or actuator command was performed.

**Final verdict: `BLOCKED_BY_REQUIREMENTS`.** Layer 5 implementation status is standalone/simulation-oriented; offline unit tests pass; five-layer integration is absent; essential safety and authority semantics require project-owner decisions. No claim of Layer 5 integration or full-system acceptance is made.
