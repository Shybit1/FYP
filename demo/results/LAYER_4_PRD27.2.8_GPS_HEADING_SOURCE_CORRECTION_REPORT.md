# PRD27.2.8 GPS Heading Source Correction Report

## Objective

Complete and validate the deterministic true-north heading source-selection fix for the ArduPilot adapter, without authorizing live SITL or mission operations. This work continues the existing PRD27.2.8 engineering path and preserves the repository's pre-existing dirty state.

## Root cause

The production adapter was already implementing the central source-selection policy in the adapter transport: prefer `GPS_RAW_INT` and fall back to `GPS2_RAW` only when the primary source is invalid, unavailable, stale, or ineligible. The remaining defect was a stale unit-test expectation that still assumed only four required stream-interval requests were expected, even though the production transport includes `GPS2_RAW` in the required interval set.

This mismatch caused the final readiness assertion to fail even though the production path had correctly included the fallback GPS source in the interval request set. The fix was to align the regression expectation with the actual production configuration and preserve the fail-closed behavior.

## Files modified

- [CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp](../CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp)

No unrelated modules were changed.

## Implementation decisions

- Preserved the decisive source policy:
  - `GPS_RAW_INT` remains the preferred true-north heading source.
  - `GPS2_RAW` is the fallback source when the primary source is unavailable, stale, invalid, or ineligible.
  - Valid GPS yaw remains the inclusive range `1..36000`, with `36000` converted to `0.0` degrees.
  - `0`, `UINT16_MAX`, and values greater than `36000` remain invalid/unavailable.
- Kept GPS heading and compass heading separate; `GLOBAL_POSITION_INT.hdg` and GPS course-over-ground remain non-substitutes for true-north heading.
- Retained independent per-source timestamps and only refreshed a source when that source's packet is valid and eligible.
- Kept the configured heading staleness policy (`heading_max_age_ms`) in effect.
- Kept the readiness fail-closed semantics: when no valid fresh true-north heading is available, canonical readiness remains false.
- Confirmed that `GPS2_RAW` is supported through the existing `MAV_CMD_SET_MESSAGE_INTERVAL` request mechanism and is included in the required transport request set.

## Regression coverage

The adapter regression suite continues to cover the relevant deterministic behaviors, including:

- primary invalid-yaw fallback to secondary source
- primary source priority restoration when it becomes valid again
- invalid packets not refreshing prior valid timestamps
- staleness expiry semantics
- GPS=true-north source provenance tracking
- compass-heading independence from true-north heading
- fail-closed readiness when neither source provides a valid fresh heading

## Build and validation results

### Build

Command run:

```bash
cd /home/shreevidya-n/fyp/CFR-Validator-main && cmake --build build --target ardupilot_adapter_tests layer4_adapter_tests mission_runner -j2
```

Result: exit code `0`.

### Adapter unit suite

Command run:

```bash
cd /home/shreevidya-n/fyp/CFR-Validator-main && ./build/tests/unit/ardupilot_adapter_tests --gtest_color=no
```

Result: 116 tests ran; 115 passed, 1 skipped, 0 failed.

### CTest suites

Command run:

```bash
cd /home/shreevidya-n/fyp/CFR-Validator-main && ctest --test-dir build --output-on-failure -R '^(CanonicalCfrIntegrationTests|Layer4AdapterTests|ArduPilotAdapterTests)$'
```

Result: 3/3 tests passed.

### Diff check

Command run:

```bash
cd /home/shreevidya-n/fyp && git --no-pager diff --check -- CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp
```

Result: `DIFF_CHECK_OK`.

## Safety and scope

- Offline engineering only.
- No SITL was launched.
- No MAVLink traffic was sent.
- No mission upload, read-back, clear, activate, or flight command operations were performed.
- The repository's pre-existing dirty worktree was preserved without reset, restore, clean, stage, or commit operations.

## Known limitations

- This validation is offline and does not prove full live Layer 4 acceptance under ArduPilot SITL.
- The work confirms the deterministic source-selection and interval-request semantics in the production adapter and its unit coverage, but not the live UDP telemetry path or mission upload/read-back path under a running vehicle.
- The repository contains substantial unrelated pre-existing staged and untracked changes; this work did not modify or disturb those files.

## Final verdict

The deterministic GPS true-north heading source-selection and fallback logic remains valid and the stale production-request expectation has been corrected. Offline validation is green for the adapter and the relevant canonical/Layer 4 CTest suites. This does not constitute live SITL acceptance or mission-protocol validation; it confirms the offline source-selection logic and the production transport request compatibility expected by the PRD.
