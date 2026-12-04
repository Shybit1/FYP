# Layer 5 Runtime Hardening Report

**Verdict: `IMPLEMENTED_WITH_OWNER_APPROVAL_PENDING`**

## Summary

This increment hardens the Layer 4 canonical-v2 to Layer 5 reporting path, expands the centralized signal registry, verifies the advisory boundary through the production mission runner's software-only mock mode, and strengthens bounded-history evidence. It does not activate a proposed signal criticality without owner approval. Layer 2–4 contracts and validation/execution authority remain unchanged.

The test runner consumed a controlled canonical v2 envelope through the production mission-runner parser and Layer 5 adapter, with the actual Layer 4 mock execution path. It did not acquire live Layer 4 telemetry. No SITL, MAVLink runtime, network/socket test, mission upload/read-back, arming, flight, or actuator activity was performed.

### Files modified or created in this hardening increment

- `CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp`
- `CFR-Validator-main/src/layer5/fault_recovery.cpp`
- `CFR-Validator-main/include/cfr_validator/layer5/runtime_advisory.hpp`
- `CFR-Validator-main/src/layer5/runtime_advisory.cpp`
- `CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp`
- `CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp`
- `demo/backend/mission_runner.cpp`
- `demo/tests/test_layer1_to_layer4.py`
- `demo/results/LAYER_5_RUNTIME_HARDENING_REPORT_20261112.md`
- `demo/results/LAYER_5_RUNTIME_HARDENING_REPORT_20261112.json`

## D4 — Central signal registry and owner checkpoint

Every signal emitted by the canonical and legacy `HealthInput::from_aircraft_state` conversions is registered. Requiredness and active criticality are distinct registry properties. No caller-supplied criticality field exists on `SignalObservation`. For every proposed mapping below, active criticality remains `UNCLASSIFIED` and mapping approval remains `PENDING_OWNER_REVIEW`.

| Signal | Required | Proposed criticality | Technical rationale for proposal | Active mapping |
|---|---:|---|---|---|
| `latitude_deg` | Yes | `CRITICAL` | Required WGS84 position coordinate; defines aircraft location. | `UNCLASSIFIED` |
| `longitude_deg` | Yes | `CRITICAL` | Required WGS84 position coordinate; defines aircraft location. | `UNCLASSIFIED` |
| `altitude_amsl_m` | Yes | `CRITICAL` | Required vertical-position coordinate; preserves vertical context. | `UNCLASSIFIED` |
| `velocity_north_mps` | Yes | `CRITICAL` | Required navigation velocity component; preserves motion context. | `UNCLASSIFIED` |
| `velocity_east_mps` | Yes | `CRITICAL` | Required navigation velocity component; preserves motion context. | `UNCLASSIFIED` |
| `velocity_down_mps` | Yes | `CRITICAL` | Required vertical velocity component; preserves vertical motion context. | `UNCLASSIFIED` |
| `heading_deg_true_north` | Yes | `CRITICAL` | Required true-north orientation used as a navigation reference. | `UNCLASSIFIED` |
| `heading_deg` | No | `WARNING` | Legacy heading can lack an explicit reference; lower confidence than canonical true-north heading. | `UNCLASSIFIED` |
| `pitch_deg` | No | `WARNING` | Optional attitude diagnostic, not a required canonical planning field. | `UNCLASSIFIED` |
| `roll_deg` | No | `WARNING` | Optional attitude diagnostic, not a required canonical planning field. | `UNCLASSIFIED` |
| `altitude_agl_m` | No | `WARNING` | Optional context; canonical required altitude is AMSL. | `UNCLASSIFIED` |
| `airspeed_mps` | No | `WARNING` | Optional airspeed evidence; groundspeed is not a substitute. | `UNCLASSIFIED` |
| `fuel_remaining_percent` | No | `WARNING` | Optional fuel-specific resource evidence, not required navigation state. | `UNCLASSIFIED` |
| `energy_state` | No | `WARNING` | Optional energy resource context, not required navigation state. | `UNCLASSIFIED` |

These are engineering proposals, not approved policy. D4's policy approval (`EXPLICIT_PER_SIGNAL_CRITICALITY`) does not approve the exact signal mapping. The required owner checkpoint is to approve, reject, or revise each proposed classification and rationale. Until then, all active mappings remain `UNCLASSIFIED`; no assessment promotes an unclassified signal to healthy or warning-level.

Deterministic tests verify registry uniqueness and coverage of canonical and legacy consumed signals, pending mapping status, requiredness/criticality separation, and compile-time absence of a caller criticality override.

## Production runtime integration and non-interference

The real `mission_runner` source path parses the canonical document into an `AircraftState`, passes that state and the same envelope to `RuntimeAdvisoryAdapter`, and attaches the assessment to output through `layer5_advisory`. Layer 5 exceptions are converted to an explicit advisory `ERROR`, including non-standard exceptions; they do not escape into the main result path.

The strengthened test runs the compiled production runner in `software_pipeline_test` mode with the existing mock Layer 4 adapter and a controlled canonical-v2 document produced by the repository's canonical-state builder. A test-only flag forces a Layer 5 exception. Both normal and forced-error runs are checked for:

- Layer 2 validation and Layer 3 adaptation/generation succeeding.
- The same validated VMP, mission, TCS v2.0 points, and mock Layer 4 execution decision.
- Exact source identity and canonical field evidence/provenance preserved in Layer 5 reporting.
- Layer 5 reporting an advisory assessment; no executable actuator-command or flight-control-output fields.
- Allocation recommendation remaining `UNAVAILABLE` with evidence limitations because measured feedback is absent.
- Main mission-runner status and mock execution stages remaining `SUCCESS` when Layer 5 reports `ERROR`.

The `--test-canonical-state` and `--test-layer5-throw` hooks are restricted to `software_pipeline_test`, require `MISSION_CONSOLE_ENABLE_TEST_HOOKS=1`, and cannot be used with SITL or upload/read-back modes. The runner's actual Layer 4 live acquisition was not exercised; no live telemetry claim is made.

## D5 — Actuator feedback

The relevant ArduPilot telemetry and Layer 5 interfaces still expose no trustworthy measured actuator position, output, or effectiveness acquisition path. No feedback interface was invented. The runtime adapter has no actuator measurement input and reports allocation as unavailable; canonical evidence is not reinterpreted as actuator feedback. Requested/commanded effort is not used as measured health. The output remains reporting-only and exposes no actuator command or flight-control output.

## D6 — Bounded history

The existing 256-record in-process history remains non-durable; no duration-based retention, storage technology, or crash-recovery behavior was added. Runtime records preserve sequence and nondecreasing assessment timestamps, canonical source identity and fields, the full assessment, the allocation recommendation with evidence limitations, and bounded monitor-event history. Capacity loss is reported with dropped-record count and truncation metadata. Empty history is explicitly not healthy-operation evidence. Backward timestamps are rejected before adding a record.

Tests cover capacity and oldest-record eviction, deterministic sequence/timestamp ordering, truncation/loss reporting, evidence and allocation-limit preservation, recovery/fault/state-transition events, and explicit empty-history semantics.

## Regression results

Build was configured outside the repository at `/tmp/l5-hardening-build-20261112` to avoid further mutation of the already-dirty in-repository build tree.

| Command | Result |
|---|---|
| `cmake -S CFR-Validator-main -B /tmp/l5-hardening-build-20261112 -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=OFF` | Passed |
| `cmake --build /tmp/l5-hardening-build-20261112 --target layer5_fault_recovery_tests layer5_aircraft_state_integration_tests cfr_validator_tests layer3_acceptance_tests layer4_adapter_tests mission_runner -j2` | Passed |
| `ctest --test-dir /tmp/l5-hardening-build-20261112 --output-on-failure -R '^(CFRValidatorUnitTests\|Layer3AcceptanceTests\|Layer4AdapterTests\|Layer5FaultRecoveryTests\|Layer5AircraftStateIntegrationTests)$'` | 5/5 passed |
| `python3 -m unittest demo.tests.test_layer1_to_layer4` | 3/3 passed, including canonical production-runner handoff and exception-isolation comparison |

The first integration-test iteration compared generated `valid_until_ms` timestamps across two separate invocations and failed on the expected timing difference. The assertion was corrected to compare mission decisions while excluding that timestamp; the final suite passed. No socket-based CTest target or unrestricted suite was run.

## Worktree preservation findings

The required initial status snapshot records **1,147 paths** (`/home/shreevidya-n/.copilot/session-state/94ae5e2b-d931-4fc2-aa53-42802256bed9/files/l5-architecture-readiness.initial-status`). Comparison against complete status before creation of this report found:

- **1,145** original status paths still present.
- **2 original generated build-dependency paths missing from the filesystem and current status**:
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/ardupilot_adapter_tests.dir/compiler_depend.internal`
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/cfr_integration_tests.dir/compiler_depend.internal`
- **13 paths not present in the initial snapshot**:
  - `CFR-Validator-main/build/src/CMakeFiles/cfr_layer5.dir/compiler_depend.internal`
  - `CFR-Validator-main/build/src/CMakeFiles/cfr_layer5.dir/layer5/runtime_advisory.cpp.o`
  - `CFR-Validator-main/build/src/CMakeFiles/cfr_layer5.dir/layer5/runtime_advisory.cpp.o.d`
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/cfr_validator_tests.dir/compiler_depend.internal`
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/layer3_acceptance_tests.dir/compiler_depend.internal`
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/layer4_adapter_tests.dir/compiler_depend.internal`
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/layer5_aircraft_state_integration_tests.dir/compiler_depend.internal`
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/layer5_fault_recovery_tests.dir/compiler_depend.internal`
  - `CFR-Validator-main/include/cfr_validator/layer5/runtime_advisory.hpp`
  - `CFR-Validator-main/src/layer5/runtime_advisory.cpp`
  - `demo/results/LAYER_5_INITIAL_RUNTIME_IMPLEMENTATION_REPORT_20261112.json`
  - `demo/results/LAYER_5_INITIAL_RUNTIME_IMPLEMENTATION_REPORT_20261112.md`
  - `demo/tests/__pycache__/test_layer1_to_layer4.cpython-314.pyc`
- **3 original generated build-dependency paths changed status**:
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/cfr_integration_tests.dir/compiler_depend.make`: `AM` → `A `
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/cfr_validator_tests.dir/compiler_depend.make`: `A ` → `AM`
  - `CFR-Validator-main/build/tests/unit/CMakeFiles/layer3_acceptance_tests.dir/compiler_depend.make`: `A ` → `AM`

The two missing generated files were not recreated or otherwise touched. An out-of-tree build was used for this task, but cannot establish when earlier status changes occurred. Status codes for the principal pre-existing implementation paths remain unchanged: the Layer 5 files and mock runner/test were already untracked; the CMake files were already `AM`. Their original contents were not independently snapshotted, so content preservation cannot be conclusively proven from this status-only baseline. The status snapshot allows path/status comparison, not content comparison.

Final status after creating this report pair: **1,160 entries**; staged summary unchanged at **295 files, 25,659 insertions**; unstaged summary **108 files, 16,617 insertions, 573 deletions**. Unstaged `git diff --check` is clean. Staged `git diff --check` reports 120 existing whitespace issues; staged files were not changed to remediate them. No files were staged or committed, and no reset, restore, clean, checkout, or deletion command was used.

## Remaining blockers and limits

1. Owner must approve or revise the proposed D4 signal mappings before any proposed classification becomes authoritative.
2. The two missing generated build-dependency paths and three generated-file status changes are unresolved preservation discrepancies; their historical contents cannot be proven from the snapshot.
3. There is no measured actuator-feedback source. Runtime allocation therefore remains unavailable; this does not block the independent advisory implementation.
4. The integration evidence uses controlled canonical-state input and a mock Layer 4 execution adapter. Live Layer 4 acquisition, SITL, and full-system acceptance remain unverified and out of scope.

Latency optimization remains deferred. This report does not claim full five-layer system acceptance.
