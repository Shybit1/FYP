# 06 - Regression Results

## C++ build and tests

- Pinned generated MAVLink headers: generated 295 message types; full build succeeded; 8/8 registered CTest suites passed. Replay integration was not enabled in that pinned build.
- Explicit archived/offline headers: full build succeeded; 9/9 CTest suites passed, including `ArduPilotAdapterTests` and `RecordedCanonicalStateReplay`.
- Focused Layer 5 binary: 25/25 tests passed.
- Focused adapter binary: 123 passed, 1 skipped. The skip is the existing namespace check requiring `PRD24_REAL_NAMESPACE_CHECK`; the actual bounded runtime run separately verified namespace isolation.

## Research/demo tests

- `demo/run_guide_acceptance.sh`: 11 unittest passed, 19 pytest passed, Node syntax checks passed, and 38/38 guide samples passed.
- `demo/run_offline_demo.sh --summary`: PASS; four scenarios including `layer5_non_interference` passed; external transport rejected before adapter construction; no physical outputs.

## Baseline preservation

The active branch is `package-c-observability-20261206`. `HEAD` remains the frozen baseline commit `76f052586d107cf8c6e8a433f1678aeef453878c`; `v1.0.0-offline` still resolves to its original release commit. The original Package B JSONL capture is unchanged (SHA-256 recorded in `raw/original_capture.sha256`).

## Implementation changes

1. Replaced the positional SYS_STATUS test pack call with struct initialization and generated encode.
2. Added an opt-in integration replay target and CTest entry for the original recorded capture.
3. Added a Layer 5 fixture-report executable, a bounded isolated runtime benchmark, and Package C evidence/workflow tooling.

No production behavior, ML model, controller-selection logic, or actuator path was changed. The complete Git diff is `raw/implementation.diff`.