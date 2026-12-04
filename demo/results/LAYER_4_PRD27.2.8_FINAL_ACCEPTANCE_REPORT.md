# PRD27.2.8 Final Isolated Telemetry-Only Acceptance Report

## Current verdict

**PASS — telemetry-only SITL and canonical validation accepted.** In the authorized rerun, the approved binary loaded the hash-verified GPS-yaw defaults, the unchanged PRD24 verifier passed before and after observation, and the production transport received sustained READY telemetry. GPS1 yaw remained unavailable; GPS2 supplied fresh eligible TRUE_NORTH yaw, which the production serializer preserved as GPS2 provenance. The production canonical-state parser and `validate_canonical_cfr_json` accepted the captured state and a waypoint CFR using the snapshot timestamp as the validation clock.

This PASS is limited to the authorized telemetry-only and canonical-validation scope. GPS1 priority when both sources are eligible is established by the adapter regression test, not by this live SITL configuration, where GPS1 is the moving-baseline base and does not provide yaw. No mission protocol transaction, upload/read-back, arming, mode change, activation, flight, or actuator command occurred; none of those are accepted or verified here.

## Authorized telemetry-only rerun

### Preflight and isolation

- Captured complete `git status --short --untracked-files=all` before launch: **1,077 entries**, saved at `/tmp/prd278-rerun-preflight-status.txt`, SHA-256 `b433dbf526b53e6585130c24296f134f5972c9ffcd64baff5bbeff9d49541669`. Staged and unstaged summaries are `/tmp/prd278-rerun-preflight-staged-summary.txt` and `/tmp/prd278-rerun-preflight-unstaged-summary.txt`.
- Approved SITL binary `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter`: expected, pre-run, and post-run SHA-256 all `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`.
- Approved defaults `/home/shreevidya-n/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm`: expected and observed SHA-256 `2f4b0be29b87e6d722b57eb11ea693838ac3c339f43d3d4a57116179fb8f35ff`.
- The unchanged PRD24 verifier `/tmp/fyp-prd272-live-check` had SHA-256 `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959`. It returned exit **0**, `"verified": true` before and after the probe against SITL PID `357619`.
- A fresh `unshare --user --map-root-user --net --fork` namespace had only `lo`, no external IPv4 or IPv6 routes, and the production UDP endpoint `127.0.0.1:14540` was bindable. Runtime namespace was `net:[4026533706]`; PRD24 recorded only `lo`, no IPv4 routes, and the reviewed loopback/reject IPv6 routes. SITL's observed local UDP socket was loopback-only at `127.0.0.1:52200`.
- The exact executable path, SHA-256, PID, and namespace were checked before the probe; they matched the approved binary and runner namespace. SITL was stopped with SIGINT and its absence was confirmed.

### Launch and parameter confirmation

Working directory was `/tmp/prd278-authorized-rerun-20261107T0902`. Exact launch:

```bash
/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter \
  --model quad --speedup 1 \
  --defaults /home/shreevidya-n/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm \
  --serial0=none: \
  --serial1=udpclient:127.0.0.1:14540 \
  --serial2=none:
```

The startup log explicitly confirmed both defaults: `Loaded defaults from @ROMFS/default_params/copter.parm,/home/shreevidya-n/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm`. Parameter loading was therefore unambiguous. Exact command, startup log, process identity, namespace preflight, and PRD24 before/after records are preserved as the `LAYER_4_PRD27.2.8_RERUN_*` files under `demo/results/`.

The unchanged production probe invocation was:

```bash
/tmp/fyp-prd278-final-build/tests/integration/ardupilot_sitl_probe \
  /tmp/prd278-authorized-rerun-20261107T0902/raw-mavlink.jsonl \
  /tmp/prd278-authorized-rerun-20261107T0902/readiness-samples.jsonl \
  /tmp/prd278-authorized-rerun-20261107T0902/canonical-state.json
```

The unchanged verifier was invoked before and after the probe as `/tmp/fyp-prd272-live-check 357619`.

### Telemetry readiness and GPS heading source

- The existing production `ardupilot_sitl_probe` ran for **35,018 ms**, collecting **700** readiness samples. The last **101** samples were READY; stable READY duration was **5,010 ms**, exceeding the five-second criterion. Probe exit code was **0**, result `PASS`.
- Acquisition samples recorded transient failures while telemetry became ready: `estimator_health` 599, `estimator_interval_request` 20, `global_position` 259, `gps` 259, `gps_global_consistency` 275, `home_position` 479, `required_stream_interval_requests` 21, and `vehicle_identity` 19 reason occurrences across sample lists. The final readiness status was READY with no remaining failure reasons.
- Source identity/readiness passed: system/component `1/1`, ArduCopter type `2`, ArduPilot ID `3`, endpoint loopback `127.0.0.1:52200`; GPS fix type `6` against minimum `3`; global position, home position, EKF flags `831` (required mask `55`), and GPS/global-position consistency passed. The home-position request ACK returned result `4`; this remained diagnostic only because HOME_POSITION telemetry was present and readiness passed.
- Independent `pymavlink ardupilotmega` decoding: **784 datagrams**, **0 decode errors**, **778 RX**, **6 TX**. Counts: HEARTBEAT 39, GPS_RAW_INT 154, GPS2_RAW 154, GLOBAL_POSITION_INT 154, EKF_STATUS_REPORT 149, HOME_POSITION 57, COMMAND_ACK 6, PARAM_VALUE 38, STATUSTEXT 23, TIMESYNC 3, GPS_GLOBAL_ORIGIN 1, and COMMAND_LONG TX 6.
- GPS1 emitted yaw `0` in all **154** GPS_RAW_INT frames, so it was not eligible. GPS2 had **112 nonzero yaw** frames (`35300` centidegrees in 111 frames and `35305` in one), while 42 yaw values were `0`. Of the 112 nonzero-yaw frames, **111** had eligible fix type `6`; the remaining frame had fix type `1` and was ineligible. At the canonical heading's exact observation timestamp, the raw GPS2_RAW packet had fix type `6` and yaw `35300`. The canonical snapshot selected GPS2 at **353.0°**, reference `TRUE_NORTH`, provenance `MAVLink / GPS2_RAW / yaw`, source ID `1:1`, source `127.0.0.1:52200`, and observation timestamp `1794022513337` epoch ms. Snapshot state timestamp was `1794022513381`; serialized heading age was **44 ms**, within the 3,000 ms freshness limit.
- The production adapter defines eligible fixes as fix type at least `3` with valid position/altitude (`ardupilot_adapter.cpp:95-110`), yaw as `1..36000` (`:87-89`), and only stores a source heading when both predicates pass (`:1861`, `:1877`). The captured fix-type-1/nonzero-yaw frame therefore cannot qualify; the selected serialized sample correlates exactly to a fix-type-6/yaw-35300 packet.
- GPS1 priority when eligible is covered by `ArduPilotAdapterTests.GpsPrimaryRegainsPriorityWhenItBecomesEligibleAgain` (source `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`, line 2206) and the full adapter suite. This SITL run did not have an eligible GPS1 yaw to test simultaneous-source preference live. No compass or course-over-ground substitution occurred.
- Outbound COMMAND_LONG messages were five `MAV_CMD_SET_MESSAGE_INTERVAL` requests for message IDs 193, 24, 124, 33, and 242, plus one diagnostic `MAV_CMD_GET_HOME_POSITION`. All five stream requests were acknowledged. There were **0 mission-protocol frames** and **0 vehicle-control commands**.

### Serialized handoff and canonical mission validation

- The production probe wrote `canonical_aircraft_state.v2`; the heading field retained value `353.0`, `TRUE_NORTH`, `GPS2_RAW`/`yaw`, source `1:1`, timestamp, and freshness evidence.
- The production `ardupilot::read_canonical_state_file` parsed the captured JSON successfully. A temporary validation helper called that parser and then `validate_canonical_cfr_json` with the existing `waypoint_navigation.json` fixture and a test clock fixed to the captured `state.timestamp_ms`. Both parser and Layer 2 mission validation returned **ACCEPTED**. The state file was not altered or timestamp-refreshed.
- This was canonical CFR validation only. The helper did not instantiate a flight adapter, connect to MAVLink, or submit or activate a mission.

### Regression results

- `ctest --test-dir /tmp/fyp-prd278-final-build --output-on-failure`: exit **0**, **8/8** CTest targets passed, 0 failed.
- `/tmp/fyp-prd278-final-build/tests/unit/ardupilot_adapter_tests --gtest_color=no`: exit **0**, **119 passed**, 0 failed, 1 opt-in namespace test skipped by the suite. The unchanged PRD24 verifier and namespace test were separately run and passed during preflight and before/after observation.
- `/tmp/fyp-prd278-final-build/tests/unit/cfr_integration_tests --gtest_color=no`: exit **0**, **4/4** tests passed, including `CanonicalCfrIntegration.ArduPilotTelemetrySerializedHandoffPreservesGpsHeadingAndFailsClosed`.
- `pytest -q demo/tests/test_layer1_to_layer4.py demo/tests/test_pipeline.py`: exit **0**, **41 passed**, **10 subtests passed**, 0 failed or skipped.

Regression logs are preserved under `/tmp/prd278-rerun-*.log`. No source code or build configuration was changed in this rerun.

### Rerun artifacts and preservation

The new run artifacts use distinct names and do not overwrite the earlier failed capture: raw MAVLink, readiness samples, canonical state, canonical validation result, probe summary, SITL startup log, exact launch command, process identity, namespace preflight, and PRD24 before/after evidence are stored under `demo/results/LAYER_4_PRD27.2.8_RERUN_*`. Their SHA-256 hashes are recorded in the evidence JSON.

Post-run status contained **1,088 entries** (the prior 1,077 paths plus these 11 new evidence artifacts); no pre-existing status path disappeared. The two requested report/evidence files were updated in place; no unrelated file was overwritten. No file was reset, restored, cleaned, checked out, staged, or committed. The status snapshot is `/tmp/prd278-rerun-final-status.txt` (SHA-256 `82de26c096f88759da4129f66a5aa8ccf1e9d8db0bf7f83837b150a88418dd8e`).

Final scoped `git diff --no-index --check /dev/null <file>` checks covered the report, evidence, and all 11 new artifacts: **0 whitespace diagnostics**. Full unstaged `git diff --check` exited **0** with 0 diagnostics. Full staged `git diff --cached --check` exited **2** with **212 pre-existing diagnostics across 49 paths**; staged contents were not changed by this task. The namespace-preflight artifact copy only had terminal column padding trimmed; the untouched raw output remains in `/tmp/prd278-authorized-rerun-20261107T0902/namespace-preflight.txt`.

## Previous telemetry-only attempt (historical)

## Preflight and isolation

- Captured complete `git status --short --untracked-files=all` before startup: **1,075 entries**, saved at `/tmp/prd278-pre-sitl-git-status.txt` (SHA-256 `ee9b587d0305d1e8c08c32e9fa8be7a84e150a849051dac00a5144bb9ab75dd8`).
- Approved SITL binary: `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter`.
  - SHA-256 before and after: `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`, matching PRD27.2.7 evidence.
- The previously approved GPS-yaw parameter file was recovered at `/home/shreevidya-n/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm`. Its SHA-256 is `2f4b0be29b87e6d722b57eb11ea693838ac3c339f43d3d4a57116179fb8f35ff`, exactly matching the historical PRD27.2.7 evidence. It was inspected only; it was not loaded into or used to change the completed PRD27.2.8 run.
- The unchanged standalone PRD24 verifier `/tmp/fyp-prd272-live-check` retained its recorded SHA-256 `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959`.
- Before startup, `unshare --user --map-root-user --net --fork` created a disposable namespace. `ip link set lo up` left exactly `lo`; the unchanged `ArduPilotAdapterTests.SitlNetworkSafetyValidatesFreshNamespaceProcEvidence` passed, and UDP bind to `127.0.0.1:14540` succeeded.
- Runtime namespace: `net:[4026533981]`. The same PRD24 opt-in test passed in the run namespace before SITL startup.
- SITL PID `344985` was verified to have process name `arducopter`, executable path and SHA-256 matching the approved binary, and the same namespace as the probe. The standalone PRD24 verifier passed against this exact PID both before and after telemetry observation. It reported only interface `lo`, no IPv4 routes, and the reviewed IPv6 loopback/reject-route set; the observed SITL UDP binding was non-wildcard loopback `127.0.0.1:36996`.

The preflight failures that would have prevented startup did not occur.

## Run command and configuration

Temporary build configuration:

```bash
cmake -S /home/shreevidya-n/fyp/CFR-Validator-main \
  -B /tmp/fyp-prd278-final-build \
  -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON
cmake --build /tmp/fyp-prd278-final-build \
  --target ardupilot_sitl_probe ardupilot_adapter_tests mission_runner cfr_integration_tests -j2
cmake --build /tmp/fyp-prd278-final-build -j2
```

Isolated SITL command (run from fresh `/tmp/prd278-sitl-use-dir`):

```bash
/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter \
  --model quad --speedup 1 \
  --serial0=none: \
  --serial1=udpclient:127.0.0.1:14540 \
  --serial2=none:
```

Production telemetry probe:

```bash
/tmp/fyp-prd278-final-build/tests/integration/ardupilot_sitl_probe \
  /home/shreevidya-n/fyp/demo/results/LAYER_4_PRD27.2.8_RAW_MAVLINK.jsonl \
  /home/shreevidya-n/fyp/demo/results/LAYER_4_PRD27.2.8_READINESS_SAMPLES.jsonl \
  /tmp/prd278-live-canonical-state.json
```

The probe used `MavlinkArduPilotTransport`, loopback UDP only, a 50 ms readiness polling interval, a five-second required stability interval, and a 90-second maximum observation. Its exit code was **1** because canonical state could not be serialized without a fresh TRUE_NORTH GPS heading. Temporary probe SHA-256: `54fb4db2deae92d17859f12ba5680e2f6ec2f6fb948b8238e09ee1443e8545c9`.

The launch arguments above omitted `--defaults /home/shreevidya-n/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm`. The captured startup log (`/tmp/prd278-arducopter.log`, lines 9 and 14 onward) confirms only `@ROMFS/default_params/copter.parm` was loaded. The approved parameter file was recovered during the subsequent offline diagnosis; this does not retroactively alter the launch or its evidence.

## Live telemetry and readiness

- Probe duration: **90,000 ms**; samples: **1,797**.
- Readiness samples: **866 NOT_READY**, followed by **931 contiguous READY** samples.
- READY interval from timestamped samples: **46,586 ms**; probe-reported stable interval: **46,597 ms**, exceeding the five-second requirement.
- Initial failures while telemetry was acquiring, with counts across sample reason lists: `estimator_health` 866, `estimator_interval_request` 20, `global_position` 235, `gps` 235, `gps_global_consistency` 235, `home_position` 434, `required_stream_interval_requests` 22, and `vehicle_identity` 19. The final readiness sample was `READY` with no failure reasons.
- Heartbeat and identity passed: system/component `1/1`, ArduCopter vehicle type `2`, ArduPilot autopilot ID `3`, peer `127.0.0.1:36996`.
- GPS fix type was `6` (minimum required `3`); global position, home position, estimator health (flags `831`, required mask `55`), and GPS/global-position consistency passed.
- The telemetry-only home-position request ACK was rejected with result `4`, but `HOME_POSITION` telemetry was present and readiness passed. This remained diagnostic only.

Raw datagram capture contained **1,800 datagrams**: **1,794 RX** from source `1/1` and **6 TX** from GCS `255/190`. Independent `pymavlink ardupilotmega` decoding had **0 errors**:

| Message | Direction | Count |
|---|---:|---:|
| `HEARTBEAT` | RX | 94 |
| `GPS_RAW_INT` | RX | 429 |
| `GPS2_RAW` | RX | 0 |
| `GLOBAL_POSITION_INT` | RX | 429 |
| `EKF_STATUS_REPORT` | RX | 424 |
| `HOME_POSITION` | RX | 343 |
| `COMMAND_ACK` | RX | 6 |
| `PARAM_VALUE` | RX | 39 |
| `STATUSTEXT` | RX | 20 |
| `TIMESYNC` | RX | 9 |
| `GPS_GLOBAL_ORIGIN` | RX | 1 |
| `COMMAND_LONG` | TX | 6 |

All **429** received GPS1 yaw values were `0`, which is unavailable under PRD27.2.8. The transport requested the `GPS2_RAW` stream (message ID 124); its `MAV_CMD_SET_MESSAGE_INTERVAL` command was acknowledged as accepted, but no GPS2 frame arrived. An accepted interval request confirms command acceptance, not that a second GPS is configured or producing data. Neither GPS source supplied eligible true-north heading; no GPS source provenance could be selected. Compass/course-over-ground substitution was not used.

## Canonical handoff and validation

The production serializer was invoked against the live telemetry snapshot and returned the explicit error:

```text
canonical state requires a fresh TRUE_NORTH GPS heading
```

`canonical_state_written` was `false`; `/tmp/prd278-live-canonical-state.json` was not created. Therefore live serialization did not succeed, and the production parser and mission validator could not be run on this live snapshot. No live canonical acceptance is claimed.

Offline regression independently verifies the full real-code handoff boundary:

- `CanonicalCfrIntegration.ArduPilotTelemetrySerializedHandoffPreservesGpsHeadingAndFailsClosed` passed **1/1**. It uses the actual transport, production serializer, production parser, and `validate_canonical_cfr_json`; it verifies GPS1/GPS2 serialization, provenance, source identity, timestamps, rejection cases, and mission-validation behavior. This is offline test evidence, not live telemetry acceptance.

## Offline SITL configuration diagnosis

The cause of the missing heading is confirmed as a launch-configuration omission, not a production-validation defect:

- The recovered approved file's contents configure `GPS1_TYPE 17` (moving-baseline base), `GPS2_TYPE 18` (moving-baseline rover), `SIM_GPS2_ENABLE 1`, `SIM_GPS1_HDG 4`, and `SIM_GPS2_HDG 1`. Its hash exactly matches the historical PRD27.2.7 record.
- The PRD27.2.8 launch did not include that file, and the startup log reports only generic `copter.parm` defaults. In the inspected ArduPilot source, `AP_GPS::Params::type` defaults to `0`/None (`libraries/AP_GPS/AP_GPS_Params.cpp:31`); `AP_GPS::send_mavlink_gps2_raw` returns without emitting a frame when GPS2 type is None (`libraries/AP_GPS/AP_GPS.cpp:1432-1437`). SITL simulated GPS `ENABLE` defaults to `0` and `HDG` defaults to disabled (`libraries/SITL/SIM_GPS.cpp:42,122`); its backend constructor auto-enables only GPS1 (`libraries/SITL/SIM_GPS.cpp:189-193`). These defaults explain why the omitted file leaves no configured GPS2/yaw setup.
- ArduPilot documents yaw `0` as “not configured to provide yaw” and `65535` as configured but temporarily unavailable (`libraries/AP_GPS/AP_GPS.cpp:1368-1386`). The production adapter treats zero as unavailable and only selects eligible GPS yaw (`CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp:87,1120-1147,1834-1883`). No course-over-ground or compass substitution was identified.
- The capture contains no `AUTOPILOT_VERSION`; its 39 `PARAM_VALUE` messages do not establish GPS2 or simulated-GPS configuration. The `GPS2_RAW` interval ACK is not evidence that GPS2 was enabled or that the stream emitted frames.
- The prior PRD27.2.7 launch did include the recovered defaults file, but its captured outbound interval requests were for message IDs 193, 24, 33, and 242—not 124 (`GPS2_RAW`). Its GPS1 yaw was still zero, consistent with the configured moving-baseline base/rover roles; that capture did not observe the expected GPS2 heading stream. Do not treat its missing GPS2 frames as evidence that the approved configuration failed.

The diagnosis was checked against the existing adapter and offline tests; no production or test-source change was necessary. Focused offline results from this diagnosis:

- `ArduPilotAdapterTests.EarthReferencedGpsYawIsSeparateFromCompassHeading`
- `ArduPilotAdapterTests.GpsPrimaryInvalidYawFallsBackToSecondarySource`
- `ArduPilotAdapterTests.GpsPrimaryRegainsPriorityWhenItBecomesEligibleAgain`
- `ArduPilotAdapterTests.GpsPrimaryExpiryWithoutFurtherPacketsSelectsEligibleSecondarySource`
- `ArduPilotAdapterTests.GpsSecondaryExpiryWithoutFurtherPacketsFailsClosed`
- `ArduPilotAdapterTests.InvalidGpsPacketsDoNotRefreshStoredHeadingTimestamps`

All six passed (exit **0**) in `/tmp/fyp-prd278-final-build/tests/unit/ardupilot_adapter_tests`. `CanonicalCfrIntegration.ArduPilotTelemetrySerializedHandoffPreservesGpsHeadingAndFailsClosed` also passed (exit **0**, **1/1**) in `/tmp/fyp-prd278-final-build/tests/unit/cfr_integration_tests`, exercising the production serialization/parsing and canonical validation boundary offline.

## Network and protocol safety

Standalone unchanged PRD24 verifier command:

```bash
/tmp/fyp-prd272-live-check 344985
```

It returned `verified: true` before and after the observation, for the same namespace and exact SITL PID. Verifier SHA-256 remained unchanged. No mission-protocol frame was observed or sent (`MISSION_COUNT`, requests, items, or ACK: **0**). Outbound traffic consisted only of five telemetry `MAV_CMD_SET_MESSAGE_INTERVAL` requests (command ID `511`) and one diagnostic `MAV_CMD_GET_HOME_POSITION` request (ID `410`). No upload/read-back, arming, mode, mission activation, actuator, or flight command was issued.

Shutdown was initiated with SIGINT for PID `344985`. The wrapper's immediate five-second check still observed the process; a subsequent independent check found PID `344985` absent and no process named `arducopter`. No SIGTERM or forced kill was used. Eventual process absence is verified; timely graceful exit within the wrapper's initial wait was not.

## Offline regression results

- Temporary C++ build, including the probe, mission runner, adapter tests, and integration tests: **exit 0**.
- First complete CTest attempt was made concurrently with the in-progress build and exited **8** because six test executables had not yet been built; it is not counted as a test pass.
- After completing the temporary build, `ctest --test-dir /tmp/fyp-prd278-final-build --output-on-failure`: **exit 0**, **8/8 CTest targets passed**, 0 failed, 0 skipped.
- Direct `ardupilot_adapter_tests --gtest_color=no`: **exit 0**, **120 run, 119 passed, 1 skipped, 0 failed**. The skipped opt-in test was separately run and passed in the disposable namespace before startup.
- Focused serialized-handoff integration test: **exit 0**, **1 passed**.
- `pytest -q demo/tests/test_layer1_to_layer4.py demo/tests/test_pipeline.py`: **exit 0**, **41 passed, 10 subtests passed, 0 failed**.

## Worktree preservation and artifacts

Final pre/post status comparison showed **1,077** status entries, with the two added entries being the requested new raw and readiness JSONL artifacts. No pre-existing status path disappeared. The complete pre-run status is preserved at `/tmp/prd278-pre-sitl-git-status.txt` (SHA-256 `ee9b587d0305d1e8c08c32e9fa8be7a84e150a849051dac00a5144bb9ab75dd8`); the post-run snapshot is `/tmp/prd278-post-sitl-git-status.txt` (SHA-256 `b433dbf526b53e6585130c24296f134f5972c9ffcd64baff5bbeff9d49541669`). No files were staged, committed, reset, restored, cleaned, checked out, or deleted. Build products and SITL state were kept under `/tmp`.

Whitespace validation of the four PRD27.2.8 deliverables found no diagnostics. The unstaged whole-worktree `git diff --check` passed with exit **0** and no diagnostics. The staged whole-worktree `git diff --cached --check` returned exit **2** with **120** whitespace diagnostics across 49 paths in the pre-existing staged worktree, including generated build files and unrelated README content. No unrelated whitespace changes were made.

- Raw MAVLink JSONL: [LAYER_4_PRD27.2.8_RAW_MAVLINK.jsonl](./LAYER_4_PRD27.2.8_RAW_MAVLINK.jsonl), 1,800 lines, SHA-256 `7d1e43dfd381e92fdaf0727b599bb05c10b3c8d7f1f84e236ba482b094dcb18a`.
- Readiness JSONL: [LAYER_4_PRD27.2.8_READINESS_SAMPLES.jsonl](./LAYER_4_PRD27.2.8_READINESS_SAMPLES.jsonl), 1,797 lines, SHA-256 `d0603afba8bb4aa9cf229a2d79923e12d3d63f7b65d04b303b54989c39ec255e`.
- Structured evidence: [LAYER_4_PRD27.2.8_EVIDENCE.json](./LAYER_4_PRD27.2.8_EVIDENCE.json).

## Historical attempt artifacts and remaining scope

The previous run's [raw MAVLink JSONL](./LAYER_4_PRD27.2.8_RAW_MAVLINK.jsonl) (1,800 lines, SHA-256 `7d1e43dfd381e92fdaf0727b599bb05c10b3c8d7f1f84e236ba482b094dcb18a`) and [readiness JSONL](./LAYER_4_PRD27.2.8_READINESS_SAMPLES.jsonl) (1,797 lines, SHA-256 `d0603afba8bb4aa9cf229a2d79923e12d3d63f7b65d04b303b54989c39ec255e`) remain preserved unchanged. The rerun evidence is separately saved under the `LAYER_4_PRD27.2.8_RERUN_*` names, and the structured [evidence JSON](./LAYER_4_PRD27.2.8_EVIDENCE.json) records both attempts.

The GPS-heading-to-canonical-validation blocker is cleared for this telemetry-only phase. GPS1 priority under simultaneous eligibility was verified by adapter regression, not live because the approved moving-baseline configuration reports yaw from GPS2. Mission upload/read-back acceptance, arming, mode/mission activation, and flight validation were outside the authorization and remain unperformed and unverified.
