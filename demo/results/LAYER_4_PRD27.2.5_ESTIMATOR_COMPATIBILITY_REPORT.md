# PRD27.2.5 — ArduPilot Estimator Telemetry Compatibility Fix

## Result

**PASS — ArduPilot EKF telemetry compatibility is implemented and verified.**

The adapter now decodes both common `ESTIMATOR_STATUS` and ArduPilot
`EKF_STATUS_REPORT` through the ArduPilot Mega dialect. It requests message
ID 193, validates the ArduPilot-specific health flags and variance fields,
retains source identity and receive time, and exposes telemetry-interval
request/ACK outcomes. The fail-closed readiness gate still requires all PRD27.2.2
checks and five continuous seconds of readiness.

The isolated live run received and decoded 222 `EKF_STATUS_REPORT` messages.
It observed unhealthy/uninitialized flags during startup, then valid flags
including the required absolute-position capabilities. The production
readiness helper returned `READY` for a maximum continuous interval of
**6,250 ms**, exceeding the five-second requirement.

This verifies telemetry readiness only. It does not verify mission upload,
mission read-back, mission execution, or flight capability.

## Implementation

Changed implementation and test paths:

- `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/src/CMakeLists.txt`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`

The adapter's generated dialect is now `ardupilotmega.xml`, which retains
common message definitions and adds the ArduPilot message ID 193/CRC
definition. Its parser handles both supported formats without treating their
flags as interchangeable:

- Both formats require the five existing readiness bits: attitude, horizontal
  and vertical velocity, absolute horizontal and vertical position (mask 55).
- `EKF_STATUS_REPORT` additionally rejects `EKF_UNINITIALIZED` (1024) and
  `EKF_GPS_GLITCHING` (32768), along with unknown flag bits.
- `ESTIMATOR_STATUS` rejects `ESTIMATOR_GPS_GLITCH` and
  `ESTIMATOR_ACCEL_ERROR`, along with unknown flag bits.
- Both formats reject non-finite or negative variance/ratio/accuracy values.
- Only messages from the pinned expected system/component and telemetry peer
  are retained. The format, flags, source IDs, validity, and receive timestamp
  are preserved in the telemetry snapshot.

On the first validated ArduPilot heartbeat, the adapter sends a telemetry-only
`MAV_CMD_SET_MESSAGE_INTERVAL` request for `EKF_STATUS_REPORT` (ID 193) to the
pinned loopback peer. It retains send, ACK-received, accepted/rejected result,
and timing diagnostics. A denied or failed request is not reported as
successful; missing, stale, malformed, or unhealthy estimator telemetry
continues to fail readiness. Readiness is based on actual valid telemetry, not
on the request or ACK alone.

The fake-peer tests exercise the production transport/parser, including the
estimator interval request and source-validated `COMMAND_ACK`. The live
telemetry collector used the same production readiness helper and the
ArduPilot Mega dialect to evaluate the captured SITL telemetry; it recorded
each interval request and its corresponding ACK sequentially.

## Offline validation

Build:

```text
cmake --build /tmp/fyp-prd27-build --target ardupilot_adapter_tests mission_runner -j2
```

**Passed.** Both targets built. Generated MAVLink headers emitted compiler
warnings; no build errors occurred.

Focused estimator/readiness tests:

```text
/tmp/fyp-prd27-build/tests/unit/ardupilot_adapter_tests --gtest_filter='ArduPilotAdapterTests.ArduPilotEkfStatusPassesHealthGateAndIntervalAckIsVerified:ArduPilotAdapterTests.CommonEstimatorStatusRemainsSupported:ArduPilotAdapterTests.DeniedEstimatorIntervalRequestIsNotReportedAsSuccessful:ArduPilotAdapterTests.WrongSourceAndMalformedEkfStatusFailClosed:ArduPilotAdapterTests.UnhealthyEkfFlagsAndEstimatorFaultResetReadiness:ArduPilotAdapterTests.StaleEkfStatusFailsWhileOtherTelemetryRemainsFresh:ArduPilotAdapterTests.MissionUploadFailsClosedOnUnreadyTelemetry:ArduPilotAdapterTests.MissionUploadHonorsFiveSecondReadinessWindow:ArduPilotAdapterTests.BriefValidTelemetryCannotSatisfyReadinessWindow'
```

**9/9 passed.** Rejected-readiness cases assert that no `MISSION_COUNT` is
sent. The focused cases cover both formats, missing/stale/malformed/unhealthy
telemetry, denied request ACK, wrong source identity, fault reset, and the
continuous five-second window.

Complete ArduPilot adapter suite:

```text
/tmp/fyp-prd27-build/tests/unit/ardupilot_adapter_tests
```

**111 run, 110 passed, 1 skipped, 0 failed.** The skipped opt-in test is
`ArduPilotAdapterTests.SitlNetworkSafetyValidatesFreshNamespaceProcEvidence`.

Layer 4 and ArduPilot CTest targets:

```text
ctest --test-dir /tmp/fyp-prd27-build --output-on-failure -R '^(Layer4AdapterTests|ArduPilotAdapterTests)$'
```

**2/2 passed, 0 failed.**

## Isolated SITL verification

### Preflight and isolation

- Approved binary:
  `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter`
- SHA-256:
  `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`
- Unchanged PRD24 verifier SHA-256:
  `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959`
- Both hashes were checked immediately before launch and matched.
- No previous `arducopter` process was active; the dedicated user/network
  namespace was recreated.
- The unchanged PRD24 verifier returned **`verified: true`** before telemetry
  collection and again afterward. SITL and collector shared network namespace
  `net:[4026533651]`.
- Only interface: `lo`. IPv4 route table: empty. IPv6 routes matched the
  expected loopback/reject route set. Observed UDP sockets were non-wildcard
  loopback bindings.

### Telemetry and readiness

The collector observed for 50 seconds. Its sole outbound MAVLink message types
were GCS heartbeats and sequential `MAV_CMD_SET_MESSAGE_INTERVAL` requests for
GPS, global position, home, and EKF status. It waited for each command ACK
before issuing the next request, so the recorded outcomes correspond to their
requested message IDs.

| Message | Received |
|---|---:|
| `HEARTBEAT` | 53 |
| `GPS_RAW_INT` | 227 |
| `GLOBAL_POSITION_INT` | 227 |
| `HOME_POSITION` | 141 |
| `EKF_STATUS_REPORT` | 222 |
| `ESTIMATOR_STATUS` | 0 |
| `COMMAND_ACK` | 146 |
| `STATUSTEXT` | 19 |
| Other frames (`MAVLINK_111`, `MAVLINK_22`, `MAVLINK_49`) | 43 |

All 1,078 decoded frames were from source system/component `1/1`. An
independent pymavlink `ardupilotmega` decode confirmed the message counts,
source IDs, and zero parser errors. All captured EKF variance values were
finite and nonnegative.

Interval requests were accepted: ID 24 **37/37**, ID 33 **37/37**, ID 242
**36/36**, and ID 193 **36/36**. All 146 `COMMAND_ACK` results were
`MAV_RESULT_ACCEPTED`. No `No ap_message for mavlink id (193)` status text was
observed.

Readiness observations:

- GPS fix type: **6**, satisfying the minimum 3D-fix requirement.
- Global position and home position: valid and fresh; GPS/global position
  remained within the existing position, altitude, and timestamp tolerances.
- EKF flags included early startup values `1024` (uninitialized), `0`, and
  `167` (missing absolute horizontal-position validity). These did not pass
  the gate. Later `831` flags included all required bits (mask 55) without
  uninitialized or GPS-glitch indicators.
- Final readiness: **`READY`**; all individual checks passed.
- Maximum continuous readiness: **6,250 ms**; required window: **5,000 ms**.

The live helper's diagnostic request subobject is `NOT_REQUESTED` because the
isolated collector evaluates a telemetry snapshot directly rather than
instantiating the UDP transport. Request/ACK outcomes are separately recorded
in the collector summary and independently exercised through the production
transport in fake-peer tests. The production adapter explicitly requests the
estimator stream; the live collector separately requested GPS, global
position, and home streams. Therefore the live run verifies readiness with
those streams available, but does not establish that the production transport
itself requests those three streams or provide a live end-to-end run of that
transport.

### Capture and shutdown

The raw capture is preserved at
[`LAYER_4_PRD27.2.5_RAW_MAVLINK.jsonl`](./LAYER_4_PRD27.2.5_RAW_MAVLINK.jsonl)
(1,078 datagram records, 579,479 bytes; SHA-256
`65fdd8c2585c11831776b24c9acfef32bd81e9af69796f06a85b0f20a93b8fc7`).
Additional process logs, readiness samples, and verifier results remain under
`/tmp/fyp-prd2725-run/`.

The collector exited 0. SITL received SIGINT, its bounded timeout wrapper
returned 2 after that signal, shutdown was confirmed, and no `arducopter`
process remained. The verifier passed both before and after the observation.

Mission protocol frames received: **0**. Mission protocol frames sent:
**0**. No mission upload/read-back/clear/activation, arming, flight-mode
change, actuator command, or flight execution occurred.

## Worktree preservation and remaining scope

No files were staged, committed, reset, restored, or cleaned. The repository
was already heavily dirty, and the adapter header/source/test files were
untracked before this task; their pre-existing contents cannot be separated
from the required implementation edits by Git status alone. The already
modified `CFR-Validator-main/src/CMakeLists.txt` also contained pre-existing
staged and unstaged work; the dialect-generation lines were updated in place
without staging any changes.

`git diff --check` passed for the unstaged diff. The touched CMake file also
passes `git diff --cached --check`; the repository-wide cached check returns
exit code 2 because pre-existing staged additions contain trailing whitespace
and blank-at-EOF issues in unrelated files. The new report and evidence JSON
have no trailing whitespace, and the JSON parses successfully.

Mission upload, read-back, mission execution, and flight capability remain
unverified and outside PRD27.2.5.
