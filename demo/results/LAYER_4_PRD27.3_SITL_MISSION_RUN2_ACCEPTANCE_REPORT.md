# PRD27.3 Isolated SITL Mission Upload/Read-Back - RUN2

## Overall verdict: NOT READY

The isolated production-path upload received `MAV_MISSION_ACCEPTED`, and a separate production read-back completed. All three intended TCS waypoint items matched, allowing the documented `GLOBAL_INT` to `GLOBAL` normalization and the documented floating-point tolerances. The production result remains **UNKNOWN**, not VERIFIED: the ArduPilot sequence-0 home item has no independent reference, and MAVLink does not identify a response transaction. Therefore mission verification acceptance is not established.

This result is limited to one isolated SITL mission upload and read-back. It is not flight acceptance.

The earlier failed-attempt report and evidence were preserved unchanged. The PRD24 verifier hash correction is in [LAYER_4_PRD27.3_VERIFIER_IDENTITY_ADDENDUM.md](./LAYER_4_PRD27.3_VERIFIER_IDENTITY_ADDENDUM.md).

## Gate results

| Gate | Result | Evidence |
|---|---|---|
| Approved PRD24 verifier identity | PASS | SHA-256 `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959` matched before launch and use |
| Fresh namespace isolation | PASS | Namespace `net:[4026533322]`; only `lo`; no IPv4 routes, no usable external route or endpoint |
| Actual SITL identity | PASS | PID `385889`, approved executable path and SHA-256, same namespace as the runner |
| Parameter configuration | PASS | Startup confirmed generic `@ROMFS/default_params/copter.parm` plus the hash-verified GPS-yaw defaults file |
| PRD24 before mission traffic | PASS | The unchanged verifier passed against the actual SITL process before telemetry and mission traffic |
| Telemetry readiness | PASS | Probe `PASS` / `READY`, stable for 5,027 ms with 678 samples |
| Production canonical handoff and CFR validation | PASS | The production runner parsed the canonical state, validated the authorized CFR, generated a fresh TCS v2.0, and rejected the no-PID dry run at isolation before transport connection |
| Upload protocol acknowledgement | PASS | One upload; source system/component 1/1; mission type 0; `MAV_MISSION_ACCEPTED` type 0 |
| Distinct stored-mission read-back | PASS | One separate production read-back completed; identity and safety gates passed; expected and returned count were both 4 |
| TCS waypoint comparison | PASS | All three expected route items matched; see the full comparison artifact |
| Home-item comparison and provenance | UNKNOWN | Sequence 0 has no independent home reference; MAVLink response transaction provenance is unavailable |
| PRD24 after transactions | PASS | The unchanged verifier passed against the actual SITL process after upload and read-back |
| Shutdown | PASS | SITL and packet capture stopped; no `arducopter` or `tcpdump` process remained |
| Regression | PASS | Selected CTest targets: 3/3 passed. Layer 1-4 Python tests: 41 passed and 10 subtests passed |

## Isolation, identity, and startup

A new user/network namespace was created for the run. It had only the loopback interface, no IPv4 routes, no usable external IPv6 route, and no non-loopback endpoint. The approved SITL connected only between `127.0.0.1:58778` and `127.0.0.1:14540`. The PRD24 verifier passed first against the namespace preflight process and then against the actual SITL PID before mission traffic. It also passed against the actual PID after the transactions.

The approved ArduCopter SHA-256 was `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`. The GPS-yaw parameter file SHA-256 was `2f4b0be29b87e6d722b57eb11ea693838ac3c339f43d3d4a57116179fb8f35ff`. Startup explicitly logged both the generic Copter defaults and `copter-gps-for-yaw.parm`.

The exact command, startup log, process identity, namespace evidence, hashes, and before/after PRD24 results are preserved in the accompanying RUN2 artifacts.

## Telemetry and canonical validation

The production probe reported `PASS` / `READY`, with fresh identity system/component 1/1, ArduPilot quadrotor type 2, valid GPS fix, estimator health, global position, and home position. The serialized `canonical_aircraft_state.v2` was then read by the production mission runner; Layer 2 CFR validation and Layer 3 generation succeeded before the no-PID isolation rejection. No transport connection or mission operation occurred in that dry run.

The canonical heading was available at true-north 0 degrees, observed 34 ms before serialization, with provenance `GPS2_RAW`. In the raw capture, GPS1 had valid fixes but no valid yaw; GPS2 had valid fixes and valid yaw (`yaw=36000`, representing 0 degrees). Thus GPS2 supplied the eligible heading in this run. GPS1-eligible preference was not exercised because GPS1 yaw was unavailable.

The decoded raw capture contains `GPS_RAW_INT`, `GPS2_RAW`, `EKF_STATUS_REPORT`, `GLOBAL_POSITION_INT`, `HOME_POSITION`, and `COMMAND_ACK`. Its `COMMAND_LONG` commands were limited to `MAV_CMD_SET_MESSAGE_INTERVAL` (511) and `MAV_CMD_GET_HOME_POSITION` (410); no arming, mode, navigation, or actuator command was observed. The home-position request received result 4; streamed home telemetry was available and readiness passed.

## Mission input, upload, and read-back

The mission input was the existing PRD2 evidence's exact Layer 1 CFR: `WAYPOINT_NAVIGATION` targeting `ALPHA`. Its expired historical TCS was not reused. The production runner generated a fresh three-point TCS v2.0 from the accepted canonical state.

The single production upload sent one mission. Its ACK was `MAV_MISSION_ACCEPTED` from system/component 1/1. This ACK is protocol acknowledgement only; it is not treated as proof of storage.

A separate production read-only verification transaction requested the stored mission count and items. It completed with count 4: the three TCS waypoints plus ArduPilot's sequence-0 home item. Identity and safety checks passed. All three TCS waypoints matched item by item:

- Sequence numbers, coordinates, command, mission type, current flag, and autocontinue matched.
- Returned frame `GLOBAL` was accepted as the documented equivalent normalization of submitted `GLOBAL_INT`.
- The second waypoint's altitude difference was approximately `0.00000763 m`, within the existing `0.01 m` tolerance.
- Existing comparison tolerances remain: altitude 0.01 m, parameters 1-3 0.001, heading parameter 4 0.01; coordinates and discrete fields are exact.

The additional sequence-0 home item had no independent expected home reference (`matched: null`). The adapter also cannot establish transaction provenance from MAVLink responses. Consistent with PRD26.1, the upload/read-back result remains **UNKNOWN**; it is not promoted to VERIFIED based on the ACK, count, matching waypoint values, or a second request.

## Safety and shutdown

No mission clear, arming, disarming, mode change, mission activation, flight, navigation command, or actuator command occurred. The production probe reported no flight or mode command. The packet capture showed only the permitted telemetry requests and the authorized mission upload/read-back protocol messages. SITL was stopped, its process exited, and no ArduCopter or packet-capture process remained.

## Regression results

Using the temporary build tree, the established CTest selection passed:

```text
ctest --test-dir /tmp/prd273-sitl-build.o2fQDn --output-on-failure \
  -R '^(CanonicalCfrIntegrationTests|Layer4AdapterTests|ArduPilotAdapterTests)$'
100% tests passed, 0 tests failed out of 3
```

The established Layer 1-4 Python integration selection passed:

```text
python3 -m pytest -q demo/tests/test_layer1_to_layer4.py demo/tests/test_pipeline.py
41 passed, 10 subtests passed
```

## Worktree preservation

The initial status captured staged, unstaged, and untracked paths: 1,100 entries, snapshot SHA-256 `6f3cc6f506b477938375f9f3b6033816fa1f6f2b1a660f97baf354c4696bc204`. That snapshot was unchanged throughout the live run and regression tests. Final status contains 1,129 entries: the 1,100 initial path/status entries remain unchanged and 29 new report/evidence paths were added. No pre-existing path was removed or altered. The final status snapshot is `/tmp/prd273-continuation-final-status.txt`, SHA-256 `8a48f4e64f2e2139d3c840c63ea70a8320fb1a0f3864d1ba0b240d83f47edc5d`. No existing file was overwritten; no file was staged or committed; no reset, restore, clean, checkout, or delete operation was used.

## Evidence index

- Structured verdict and gate evidence: [LAYER_4_PRD27.3_SITL_MISSION_RUN2_EVIDENCE.json](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_EVIDENCE.json)
- Raw loopback MAVLink pcap: [LAYER_4_PRD27.3_SITL_MISSION_RUN2_RAW_MAVLINK.pcap](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_RAW_MAVLINK.pcap)
- Decoded raw MAVLink JSONL: [LAYER_4_PRD27.3_SITL_MISSION_RUN2_RAW_MAVLINK.jsonl](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_RAW_MAVLINK.jsonl)
- Production telemetry raw capture and readiness samples: [LAYER_4_PRD27.3_SITL_MISSION_RUN2_RAW_PROBE.jsonl](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_RAW_PROBE.jsonl), [LAYER_4_PRD27.3_SITL_MISSION_RUN2_READINESS_SAMPLES.jsonl](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_READINESS_SAMPLES.jsonl)
- Canonical state: [LAYER_4_PRD27.3_SITL_MISSION_RUN2_CANONICAL_STATE.json](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_CANONICAL_STATE.json)
- Upload and distinct read-back results: [LAYER_4_PRD27.3_SITL_MISSION_RUN2_UPLOAD.json](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_UPLOAD.json), [LAYER_4_PRD27.3_SITL_MISSION_RUN2_READBACK.json](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_READBACK.json)
- Item-by-item comparison: [LAYER_4_PRD27.3_SITL_MISSION_RUN2_COMPARISON.json](./LAYER_4_PRD27.3_SITL_MISSION_RUN2_COMPARISON.json)
- Process, namespace, startup, launch, hashes, pre-upload validation, PRD24, and regression evidence are preserved in the matching RUN2 files in this directory.
