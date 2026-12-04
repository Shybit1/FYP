# PRD27.3 Mission Protocol Verification and Read-Back Acceptance

## Result

Status: OFFLINE PROTOCOL PASS

The current repository state already satisfies the offline mission-protocol verification requirements through the existing production read-back verification path in [CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp) and the runner integration in [demo/backend/mission_runner.cpp](../../demo/backend/mission_runner.cpp).

This pass is limited to offline verification. No live SITL mission upload or read-back, MAVLink mission-protocol transaction, or flight activity was performed or claimed.

## Production path reviewed

The actual read-back verification path is:

- `MavlinkArduPilotTransport::verify_stored_mission()` in [CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp)
- `ArduPilotAdapter::verify_stored_mission()` in the same file
- consumption by the mission runner in [demo/backend/mission_runner.cpp](../../demo/backend/mission_runner.cpp)

The implementation explicitly distinguishes:

- `UNKNOWN` for timeout / missing / uncertain provenance
- `REJECTED` for count mismatch, type mismatch, out-of-order items, rejected ACKs, or endpoint/identity failures
- `VERIFIED` only after item-by-item comparison succeeds and the remaining provenance gate is not ambiguous

The production verifier does not convert `UNKNOWN` into `VERIFIED` from ACKs or sequence matches alone; it requires the read-back path to be independently checked and provenance to remain established.

## Exact offline evidence in the test suite

The authoritative adapter test file is:

- [CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp](../../CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp)

The relevant test names are:

1. `ArduPilotAdapterTests.ReadOnlyMissionVerificationDoesNotRequireCanonicalPositionTelemetry`
   - Proves read-back verification can proceed without canonical position telemetry in the local state.
   - Asserts `outcome == MissionUploadOutcome::UNKNOWN` and `readback_completed == true` for a valid path that remains provenance-constrained.

2. `ArduPilotAdapterTests.ReadOnlyMissionVerificationMatchesExactStoredTcs`
   - Proves exact TCS equality is accepted when the stored mission matches the expected mission items and count.

3. `ArduPilotAdapterTests.ReadOnlyMissionVerificationAcceptsDocumentedArduPilotNormalization`
   - Confirms the project’s documented ArduPilot normalization is accepted without weakening the verdict path.

4. `ArduPilotAdapterTests.ReadOnlyMissionVerificationReportsCoordinateAltitudeAndHeadingMismatches`
   - Confirms coordinate, altitude, and heading mismatches are rejected with `MissionUploadOutcome::REJECTED`.

5. `ArduPilotAdapterTests.ReadOnlyMissionVerificationRejectsWrongTypeOrOutOfOrderItems`
   - Confirms mission-type or ordering failures are rejected and `readback_completed` is false when the read-back cannot be trusted.

6. `ArduPilotAdapterTests.ReadOnlyMissionVerificationDiscardsQueuedPreRequestItems`
   - Confirms stale queued items are ignored and the verification path recovers or fails closed as required.

7. `ArduPilotAdapterTests.ReadOnlyMissionVerificationRejectsUnexpectedCountType`
   - Confirms count-type mismatch is rejected.

8. `ArduPilotAdapterTests.ReadOnlyMissionVerificationRejectsUnexpectedAckType`
   - Confirms mission-ACK type mismatch is rejected.

9. `ArduPilotAdapterTests.ReadOnlyMissionVerificationDropsWrongSourceIdentity`
   - Confirms wrong source identity causes the verdict to stay `UNKNOWN` with no success claim.

10. `ArduPilotAdapterTests.ReadOnlyMissionVerificationRejectsMissingOrAdditionalItems`
    - Confirms missing or extra mission items reject the verification.

11. `ArduPilotAdapterTests.ReadOnlyMissionVerificationReportsReadbackFailureAndUnknownTimeout`
    - Confirms explicit read-back rejection and timeout conditions remain distinct and fail closed.

12. `ArduPilotAdapterTests.ReadOnlyMissionVerificationFailsClosedOnEndpointOrIdentityMismatch`
    - Confirms endpoint and identity mismatches cannot lead to successful verification.

These tests exercise the actual read-back verification path rather than a synthetic imitation. They verify the production mission protocol state machine and the fail-closed semantics required by PRD27.3.

## Offline regression evidence

Commands executed:

```bash
cd /home/shreevidya-n/fyp/CFR-Validator-main && ctest --test-dir build --output-on-failure -R '^(CanonicalCfrIntegrationTests|Layer4AdapterTests|ArduPilotAdapterTests)$'
cd /home/shreevidya-n/fyp/CFR-Validator-main && ./build/tests/unit/ardupilot_adapter_tests --gtest_color=no
cd /home/shreevidya-n/fyp && pytest -q demo/tests/test_layer1_to_layer4.py demo/tests/test_pipeline.py
```

Results:

- CTest target selection: 3/3 passed, 0 failed
- Adapter gtest binary: 120 tests passed, 0 failed
- Python regression: 41 passed, 10 subtests passed, 0 failed

## Repository preservation

- The worktree was left intact.
- No files were staged, committed, reset, restored, cleaned, checked out, or deleted.
- The storage and evidence files for this PRD were added under [demo/results](../../demo/results) without altering the accepted PRD27.2.8 evidence baseline.
- `git diff --check` on the scoped PRD27.3 report/evidence files returned no whitespace or merge-annotation issues.

## Safety and scope

This PRD does not authorize or claim:

- live mission upload
- live mission read-back
- mission clear or retry
- any flight execution
- any mission activation
- any vehicle control

The result is therefore an OFFLINE PROTOCOL PASS only. It is not a SITL mission transaction pass, not a mission verification pass against a live vehicle, and not a flight acceptance.
