# PRD27.2.2 — Telemetry Readiness Gate Report

## Result

**PASS — Offline telemetry readiness gate implemented and verified.**

Mission upload now remains blocked until required GPS, global position, home,
estimator-health, and consistency checks pass continuously for the configured
readiness window. The production default window is 5,000 ms. No live SITL
session or external vehicle was used; live telemetry behavior remains
unverified.

## Existing implementation inspected

The existing Layer 4 adapter decoded `GLOBAL_POSITION_INT` and enforced
heartbeat, identity, mode, armed-state, and general telemetry-freshness checks
before mission upload. It did not retain or validate GPS fix quality, home
position, or estimator-health telemetry. A fresh but all-zero global position
could therefore pass the existing freshness checks.

The change is confined to the upload readiness path. PRD18's separate
read-only mission readiness behavior and PRD24 network isolation policy were
not changed.

## Readiness conditions implemented

The upload gate returns `READY` only if all of these conditions hold:

1. **GPS:** A fresh primary `GPS_RAW_INT` message has `fix_type >= 3`, valid
   coordinates, and a finite, non-sentinel AMSL altitude. No satellite-count
   minimum is imposed.
2. **Global position:** Fresh latitude and longitude are within geographic
   bounds; `(0, 0)` and the all-zero position/altitude tuple are rejected.
   The `GLOBAL_POSITION_INT` altitude is finite under the existing canonical
   state contract.
3. **Home:** A fresh `HOME_POSITION` has valid coordinates and finite AMSL
   altitude; missing and all-zero home data are rejected.
4. **Estimator:** Fresh `ESTIMATOR_STATUS` reports attitude, horizontal and
   vertical velocity, and absolute horizontal and vertical position flags.
   Missing estimator information is not treated as healthy.
5. **Freshness and consistency:** GPS, global position, home, and estimator
   messages use the existing position freshness limit. GPS and global position
   must be no more than 1,000 ms apart, within 25 m horizontally, and within
   10 m vertically. The 25 m and 10 m bounds reuse the mission runner's
   existing horizontal and altitude tolerances.
6. **Observation window:** All required checks must remain valid for the
   configured observation window (5,000 ms by default). Any failed check
   resets the stability interval.

The result includes overall status, individual check outcomes, failure
reasons, values, timestamps/ages, and observation duration. The demo's upload
result JSON now includes these readiness diagnostics.

## Files changed for PRD27.2.2

- `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `demo/backend/mission_runner.cpp`
- `demo/results/LAYER_4_PRD27.2.2_TELEMETRY_READINESS_GATE_REPORT.md`

The four source/test files were already untracked in the pre-existing worktree
when this work resumed. Their pre-existing contents cannot be attributed to
this PRD solely from Git status. No existing staged, unstaged, or untracked
work was staged, committed, reset, restored, cleaned, or deleted.

## Verification

Build command:

```text
cmake --build /tmp/fyp-prd27-build --target ardupilot_adapter_tests mission_runner -j2
```

**Result:** passed; both `ardupilot_adapter_tests` and `mission_runner` built.
The compiler emitted warnings from generated MAVLink headers; there were no
build errors.

Focused offline readiness tests:

```text
/tmp/fyp-prd27-build/tests/unit/ardupilot_adapter_tests --gtest_filter='ArduPilotAdapterTests.MissionUploadFailsClosedOnUnreadyTelemetry:ArduPilotAdapterTests.MissionUploadRejectsStaleRequiredTelemetry:ArduPilotAdapterTests.MissionUploadRequiresTelemetryToRemainReadyForWindow:ArduPilotAdapterTests.MissionUploadHonorsFiveSecondReadinessWindow:ArduPilotAdapterTests.BriefValidTelemetryCannotSatisfyReadinessWindow'
```

**Result:** 5 tests passed. Cases cover missing GPS, inadequate fix, zero and
out-of-range global positions, missing and invalid home, missing and unhealthy
estimator flags, stale telemetry, horizontal and vertical GPS/position
mismatch, transient validity, stable readiness, and the 5,000 ms production
default. Every rejected case asserts that no `MISSION_COUNT` was sent.

Complete ArduPilot adapter suite:

```text
/tmp/fyp-prd27-build/tests/unit/ardupilot_adapter_tests
```

**Result:** 105 tests ran; 104 passed, 1 skipped, 0 failed. The skipped test is
`SitlNetworkSafetyValidatesFreshNamespaceProcEvidence`, which requires the
explicit `PRD24_REAL_NAMESPACE_CHECK` opt-in.

Registered Layer 4 CTest regressions:

```text
ctest --test-dir /tmp/fyp-prd27-build --output-on-failure -R '^(Layer4AdapterTests|ArduPilotAdapterTests)$'
```

**Result:** 2/2 CTest targets passed; 0 failed.

`git diff --check` completed without errors. A trailing-whitespace scan of the
four changed source/test files found no matches.

## Safety and remaining limitations

- No live SITL process was launched, and no external MAVLink endpoint was
  contacted.
- No live mission upload, mission read-back, mission activation, arming, mode
  change, actuator command, or flight execution occurred.
- Deterministic unit tests use a local fake MAVLink peer. The positive readiness
  tests simulate the upload path; negative readiness cases verify that
  `MISSION_COUNT` is never sent.
- The real-namespace test remained skipped; PRD24 isolation was not re-run or
  modified in this task.
- The configured read-only SITL integration probe was not run because it
  requires a live simulator and live SITL is outside this task's safety scope.
- Mission upload/read-back correctness and live GPS/EKF readiness are not
  established by this report.

The worktree was already substantially dirty before these changes. At final
status capture it contained 295 staged paths, 96 unstaged paths, and 77
untracked paths; the four implementation files listed above were among the
pre-existing untracked paths.
