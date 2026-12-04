# Five-Layer Functional Integration Report

**Verdict: `PASS_WITH_DOCUMENTED_LIMITATIONS`**

## Summary

An offline integration harness exercised the actual Layer 1 builder, Layer 2 validator, Layer 3 adapter and trajectory generator, Layer 4 `ArduPilotAdapter` and canonical-v2 handoff, and Layer 5 `RuntimeAdvisoryAdapter`. Layer 4 used a deterministic in-memory transport implementing the existing transport interface. The harness started no simulator, socket, network service, or background process.

The happy-path mission preserved its command identity through Layers 1–3, generated TCS v2.0, completed the adapter's software-only execution protocol, and passed the actual Layer 4 canonical-v2 document to Layer 5. Required signals were valid and fresh; Layer 5 marked them healthy and established recovery. The overall assessment was `DEGRADED`, not `HEALTHY`, because the production canonical handoff omits the optional legacy `heading_deg` warning signal. This warning did not become critical and did not block recovery.

All 69 deterministic integration scenario invocations passed, along with the selected offline CTest regressions, mission-runner tests, and six offline planning-state contract tests. Layer 5 enabled, disabled, and forced-error runs produced identical authoritative signatures. No Layer 2–4 contract or execution behavior, TCS v2.0, actuator output, or flight-control output was changed.

This is offline functional evidence only. It is not live five-layer acceptance, flight readiness, or evidence of live Layer 4 execution.

## Production data flow exercised

1. **Layer 1:** `build_cfr_from_command("GO TO WAYPOINT ALPHA")` produced the CFR for each integration scenario.
2. **Layer 2:** `validate_canonical_cfr_json` validated the CFR against the production canonical aircraft state.
3. **Layer 3:** `TrajectoryGenerator::adapt_vmp_to_l3` and the production trajectory generator produced the mission representation and TCS v2.0 points.
4. **Layer 4:** The actual `ArduPilotAdapter` connected to an in-memory implementation of `IArduPilotTransport`; it prepared, submitted, acknowledged, and completed the software-only execution. `canonical_state_from_telemetry` produced the canonical-v2 document, which was parsed through the production handoff.
5. **Layer 5:** The actual `RuntimeAdvisoryAdapter` consumed the parsed canonical state and its envelope. The approved central registry supplied all 14 classifications.

The separate production `mission_runner` offline tests were also rerun using the already-built binary. That runner's established test path uses its software mock for Layer 4; the integration harness above supplies the actual production ArduPilot adapter and canonical-state generation path without external I/O.

## Identity, schema, freshness, and provenance

The integration assertions verified:

- The Layer 1 CFR command identity is preserved by Layers 2 and 3 and in the generated TCS v2.0 representation.
- The Layer 4 envelope identifies `canonical_aircraft_state.v2`; its planning sub-envelope identifies `planning_aircraft_state.v2`.
- The Layer 4 source identity is preserved in Layer 5 output (`system_id=1`, `component_id=1`, loopback source host).
- The planning sample timestamp matches the canonical state timestamp.
- The seven required canonical signals carry available status, source identity, observation time, freshness limits, and non-empty MAVLink message/field provenance.
- Layer 5's observed source evidence equals the Layer 4 canonical evidence for the production happy path.
- Required-signal snapshot skew and freshness constraints remain enforced; malformed provenance and invalid scalar snapshots are rejected.

The test fixtures are deterministic and in memory. Quality mutations are applied only after a genuine Layer 4 canonical baseline has been generated and consumed by the integration harness; they are test-only faults at the Layer 4→5 boundary and are not represented as telemetry actually emitted by the production adapter.

## Scenario results

| Scenario | Result |
|---|---|
| A — Healthy required evidence | Passed. All seven required signals were valid/fresh and recovery was established. Overall advisory state was `DEGRADED` because optional `heading_deg` is absent from production canonical-v2 output. The other six emitted optional signals were `OBSERVED`. |
| B — Each required critical signal missing or unavailable | Passed through controlled Layer 4→5 boundary fault injection: each was identified as `MISSING` or `UNAVAILABLE`, with a `CRITICAL` assessment and no recovery. These cases are not evidence that Layer 4 emits a partial canonical state. |
| C — Each required critical signal stale | Passed through boundary fault injection. Each became `STALE`; the assessment was critical and recovery was not established. Required timestamps were kept within the canonical snapshot-skew contract. |
| D — Each required critical signal with invalid provenance | Passed. All seven malformed-provenance cases were rejected as `INVALID_INPUT`, never healthy. Three explicit numeric-bound cases (latitude, longitude, and true-north heading) were also rejected as `INVALID_INPUT`. The other required signals have no configured numeric range bounds, so their invalidity was exercised through provenance metadata. |
| E — Optional warning signals | Passed for all seven: missing, unavailable, stale, invalid provenance, and valid evidence. Warning classifications remained optional and `WARNING`; valid warning evidence was `OBSERVED`, never `HEALTHY`. `heading_deg` required test-only supplementation because the production canonical handoff does not emit it. |
| F — Mixed-quality telemetry | Passed. The assessment remained `CRITICAL`; asserted evidence included missing latitude, stale longitude, unavailable east velocity, and out-of-range AGL. |
| G — Recovery | Passed. The sequence covered healthy, degraded, continued degraded, and restored evidence. Current critical faults prevented recovery; restored current evidence re-established it. The bounded history was not truncated. |
| H — Layer 5 failure isolation | Passed. A controlled Layer 5 exception was reported as an advisory error; the primary result remained successful and the enabled/disabled/error authoritative signatures matched. No actuator or flight-control output was produced. |

The integration driver executed 69 scenario invocations sequentially in one unittest. It also checked the Layer 1–4 results and non-interference signatures in every invocation.

## Non-interference and safety

- The same authoritative signature was produced with Layer 5 enabled, disabled, and forced to return an advisory error.
- Layer 2 validation, Layer 3 generation, TCS v2.0 output, and the in-memory Layer 4 execution result remained unchanged.
- Layer 5 output was advisory-only; its failure did not change the primary runner result.
- No actuator command or flight-control output was generated.
- TCS v2.0 and public Layer 2–4 contracts were not changed.
- No SITL, network or socket communication, MAVLink runtime communication, mission upload/read-back, arming, mode change, flight, or external endpoint activity occurred.

## Build and regression results

Build directory: `/tmp/l5-hardening-build-20261112` (reused out-of-tree).

Exact selected CTest command:

```sh
ctest --test-dir /tmp/l5-hardening-build-20261112 --output-on-failure -R '^(CFRValidatorUnitTests|Layer3AcceptanceTests|Layer4AdapterTests|Layer5FaultRecoveryTests|Layer5AircraftStateIntegrationTests)$'
```

| Command | Exit | Result |
|---|---:|---|
| `cmake --build /tmp/l5-hardening-build-20261112 --target five_layer_functional_harness layer5_fault_recovery_tests layer5_aircraft_state_integration_tests mission_runner -j2` | 0 | All requested targets built successfully. |
| Selected CTest command above | 0 | 5/5 selected CTest targets passed; sequential execution. |
| `PYTHONDONTWRITEBYTECODE=1 /home/shreevidya-n/fyp/.venv/bin/python -m unittest demo.tests.test_five_layer_functional_integration` | 0 | 1 unittest passed; it ran and asserted 69 integration scenarios sequentially. |
| `MISSION_RUNNER_BINARY=/tmp/l5-hardening-build-20261112/mission_runner PYTHONDONTWRITEBYTECODE=1 /home/shreevidya-n/fyp/.venv/bin/python -m unittest demo.tests.test_layer1_to_layer4` | 0 | 3/3 production mission-runner software-only tests passed. |
| `PYTHONDONTWRITEBYTECODE=1 /home/shreevidya-n/fyp/.venv/bin/python -m unittest demo.tests.test_planning_state.PlanningStateTests.test_sitl_snapshot_maps_only_declared_units_and_references demo.tests.test_planning_state.PlanningStateTests.test_sitl_snapshot_reports_unavailable_fuel_without_substitution demo.tests.test_planning_state.PlanningStateTests.test_sitl_snapshot_requires_mandatory_position_velocity_and_amsl demo.tests.test_planning_state.PlanningStateTests.test_complete_inputs_create_truthful_projection_and_metadata demo.tests.test_planning_state.PlanningStateTests.test_canonical_adapter_maps_only_explicit_complete_values demo.tests.test_planning_state.PlanningStateTests.test_canonical_adapter_rejects_missing_authoritative_fields` | 0 | 6/6 offline planning-state contract tests passed. |

No unrestricted test command was run. Socket-based ArduPilot adapter tests and socket-using canonical integration tests were not run; the actual production ArduPilot adapter path was exercised with the in-memory fake transport instead. No C++ test-case count is inferred from the CTest target count.

## Limitations and unverified capabilities

- The Layer 4 canonical builder fails closed when required telemetry is absent. Thus required-signal missing/unavailable/stale/invalid Layer 5 checks use explicit test-only faults after a genuine canonical baseline; they do not prove that the production Layer 4 adapter can emit partial required evidence.
- The production canonical handoff currently omits optional `heading_deg`. The integration healthy-required-evidence case is therefore advisory `DEGRADED`, although all required signals are healthy and current recovery is established.
- Numeric invalid-value coverage is limited to latitude, longitude, and true-north heading because the other required registry entries have no configured numeric range. Invalid provenance was tested for every required signal.
- The production mission runner's existing Layer 4 path is a software mock. The actual ArduPilot adapter was tested separately in the same offline harness, not by changing the runner architecture.
- **D5:** No trustworthy measured actuator-feedback source is established; commanded effort is not treated as measured feedback.
- **D6:** Fault history is bounded and in-process; durable persistence and crash recovery are not verified.
- Live telemetry, live Layer 4 execution, SITL, and full five-layer acceptance remain unverified.

## Worktree preservation

- Pre-edit status snapshot: `/home/shreevidya-n/.copilot/session-state/94ae5e2b-d931-4fc2-aa53-42802256bed9/files/l5-prd04.initial-status` — 1,163 status entries.
- Before report creation, comparison found 1,165 status entries: all 1,163 original paths remained present with unchanged status codes; the only new paths were the integration harness and its Python driver. The two requested reports account for the final two added paths.
- Paths touched for this milestone:
  - `CFR-Validator-main/src/layer5/runtime_advisory.cpp`
  - `CFR-Validator-main/tests/integration/five_layer_functional_harness.cpp`
  - `CFR-Validator-main/tests/unit/CMakeLists.txt`
  - `demo/tests/test_five_layer_functional_integration.py`
  - `demo/tests/test_layer1_to_layer4.py`
  - `demo/results/FIVE_LAYER_FUNCTIONAL_INTEGRATION_REPORT_20261112.md`
  - `demo/results/FIVE_LAYER_FUNCTIONAL_INTEGRATION_REPORT_20261112.json`
- The runtime adapter and mission-runner test paths were already untracked in the pre-edit snapshot; the unit CMake file already had staged and unstaged changes. Git status therefore cannot distinguish this milestone's edits from prior contents within those existing dirty paths. The two integration source files and two report files are new relative to the snapshot.
- Existing staged changes were not modified; nothing was staged or committed. Builds stayed in the existing `/tmp` build directory. Python bytecode generation was disabled for Python test commands.
- Final status contains 1,167 entries, including the 295 pre-existing staged paths, 108 unstaged tracked paths, and four new untracked paths. The overall unstaged tracked diff summary is 108 files changed, 16,628 insertions, and 573 deletions; the staged summary is 295 files changed and 25,659 insertions.
- Final `git diff --check` on unstaged tracked changes exited 0 with no diagnostics. The four newly added files were also checked for trailing whitespace and had none. `git diff --cached --check` exited 2 on pre-existing staged changes, reporting 118 whitespace diagnostics (90 trailing-whitespace and 28 blank-line-at-EOF diagnostics); no staged changes were made for this milestone.
- The snapshot records paths and status codes, not file contents, so it cannot prove content-level preservation of every pre-existing dirty or untracked file.

Latency measurement and optimization remain deferred to PRD-L5-05. This report does not claim live acceptance or flight readiness.
