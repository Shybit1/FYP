# PRD25 — Final Layer 4 End-to-End Closure

**Final status: PARTIALLY COMPLETE — MISSION READ-BACK MISMATCH**

One authorized isolated SITL attempt reached mission upload and received an
accepted `MISSION_ACK`. Read-back then returned a sequence-zero item that did
not match the TCS generated in this run. The adapter correctly rejected the
mission as `REJECTED`; this is reported as **MISMATCH**, not success. No retry
was made. Layer 4 is not closed.

The complete machine-readable evidence, including the raw namespace snapshots,
fresh telemetry, canonical state, generated CFR/TCS, pre-upload conversion,
ACK, returned read-back item, and test results, is in
[`LAYER_4_PRD25_EVIDENCE.json`](./LAYER_4_PRD25_EVIDENCE.json).

## 1. Preconditions and environment

- PRD24 evidence records **PASS — Eligible for separate PRD22 retry
  authorization**. Its approved isolation verifier was present in the temporary
  runner.
- The approved PRD15 binary
  `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter` matched the authorized SHA-256
  `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`.
- The documented GPS-for-yaw defaults file matched SHA-256
  `2f4b0be29b87e6d722b57eb11ea693838ac3c339f43d3d4a57116179fb8f35ff`.
- PRD2 evidence records a three-point TCS v2.0 `WAYPOINT_NAVIGATION` mission
  for `GO TO WAYPOINT ALPHA`. This run generated a new CFR and used its own
  generated TCS as the upload and comparison source; the historical TCS was
  used only to confirm intent, contract, point count, and expected ArduPilot
  representation.
- SITL ran only in a fresh unprivileged user/network namespace:
  `user:[4026533373]`, `net:[4026533374]`. The only interface was `lo`.
  IPv4 and IPv6 external documentation-prefix route lookups returned
  `Network is unreachable`. The raw IPv6 route table contained the exact PRD24
  reviewed reject-route pair and the `::1/128` loopback row.
- No MAVProxy, physical endpoint, or external network was used. The approved
  SITL process was stopped after this attempt.

## 2. Pipeline results

| Stage | Result | Evidence |
|---|---|---|
| Layer 1 | Generated `GO TO WAYPOINT ALPHA` CFR | Command ID `cmd-7e60604595c34fb5ad06be7ee4d1dd06` |
| Layer 2 | Passed | Runner timing reports `SUCCEEDED` |
| Layer 3 | Passed | Generated TCS v2.0, `WAYPOINT_NAVIGATION`, three points |
| TCS contract | Passed | TCS was recorded before upload in the pre-upload evidence |
| Layer 4 isolation | Passed before upload and read-back | Both PRD24 verifier results have `verified: true` |
| Endpoint identity | Passed | ArduPilot SITL system/component `1/1`, vehicle type `2`, autopilot `3`, loopback peer `127.0.0.1:44099` |
| Fresh telemetry/canonical state | Passed | Fresh WGS84 position, AMSL altitude, NED velocity, true-north heading and vehicle readiness were present |
| Mission upload | Acknowledged | One upload invocation; controller returned `MAV_MISSION_ACCEPTED` |
| Read-back | **Failed** | First returned item mismatched at sequence `0`; remaining two items were not requested |
| Flight execution | Not started | `flight_execution.status` is `NOT_STARTED` |

The canonical state was sourced from fresh telemetry. The SITL was disarmed in
`STABILIZE` both before submission and at submission. A direct GCS heartbeat
and `REQUEST_DATA_STREAM` request were used only to obtain read-only telemetry;
no mode, arming, parameter, or mission-control command was sent before the
single runner upload.

## 3. Exact pre-upload mission representation

Before connecting for upload, the runner saved the exact generated TCS and the
same adapter conversion used for transmission. All three items were
`MAVLink MISSION_ITEM_INT`, `MAV_FRAME_GLOBAL_INT` (frame `5`),
`MAV_CMD_NAV_WAYPOINT` (command `16`), mission type `0`, `current=0`,
`autocontinue=1`, parameters 1–3 equal to `0`, and heading/parameter 4 equal
to `0`.

| Seq | Latitude | Longitude | Altitude AMSL (m) | Wire x / y (1e-7 degrees) |
|---:|---:|---:|---:|---:|
| 0 | 37.0000000 | -122.0000022 | 100.08999633789062 | 370000000 / -1220000022 |
| 1 | 37.0000500 | -121.9999511 | 100.04499816894531 | 370000500 / -1219999511 |
| 2 | 37.0001000 | -121.9999000 | 100.0 | 370001000 / -1219999000 |

The integer coordinates are the exact rounded `MISSION_ITEM_INT` coordinates
represented by the pre-upload conversion's degree values. The generated
TCS's full numeric values and conversion object are preserved in the evidence
JSON.

## 4. ACK and read-back result

The controller's ACK was decoded as:

- Message: `MISSION_ACK`
- Source system/component: `1/1`
- Type: `0` (`MAV_MISSION_ACCEPTED`)
- Mission type: `0`

The read-back mission count was three. The first requested item, sequence `0`,
was:

| Field | Expected from this run's TCS | Actual read-back |
|---|---:|---:|
| Frame | `5` (`GLOBAL_INT`) | `0` (`GLOBAL`) |
| Command | `16` (`NAV_WAYPOINT`) | `16` |
| Latitude | `37.0` | `0.0` |
| Longitude | `-122.0000022` | `0.0` |
| Altitude AMSL | `100.08999633789062` m | `0.0` m |
| Sequence | `0` | `0` |

The comparator returned `matched: false`, `mismatch: "position"`. The
sequence-zero coordinate discrepancy is far outside the documented 1 m home
normalization and the altitude also differs. Because the first item failed,
the adapter stopped read-back immediately; sequence `1` and `2` were not
requested. The returned count and accepted ACK therefore do **not** establish
that the submitted mission was stored correctly.

The adapter emitted a normalization note saying the sequence-zero home
difference was within 1 m, although the actual coordinates were `(0,0)`. That
note is inaccurate for this item; the explicit `matched: false` and
`mismatch: "position"` are authoritative and the item was rejected. No
normalization was treated as successful in this report.

The lifecycle was `SUBMITTED` → `ACKNOWLEDGED` → `FAILED`. The runner's
top-level status and adapter outcome were `REJECTED`, with reason
`Mission read-back item 0 differs in position`. PRD25 outcome is reported as
**MISMATCH**. No second upload, mission clear, or further read-back was
attempted.

## 5. Validation results

| Check | Result |
|---|---|
| Established CTest suites: validator, Layer 3, canonical CFR, Layer 4 adapter, ArduPilot adapter/runtime isolation, Webots adapter | 6/6 passed |
| Demo pipeline tests using `/tmp/fyp-prd24-build/mission_runner` | 38 passed |
| Layer 1→Layer 4 mock integration tests | 2 passed |
| Layer 1 Python suite | 232 passed during PRD25 preflight; Layer 1 source was unchanged afterward |
| Mission conversion and semantic comparison tests | Passed |
| `git diff --check` | Passed before report generation; rechecked after both deliverables |

The single demo test that rebuilds a stale workspace runner was excluded so
that the protected `demo/backend/mission_runner` binary would not be
overwritten. An earlier selection used the wrong exclusion name and failed
that test's runner timestamp assertion while runner rebuilding had been
disabled by the temporary test harness. The final safe selection excluded the
correct test and passed all 38 selected tests.

## 6. Safety and repository preservation

No arming/disarming, mode change, takeoff/landing, mission execution, guided
movement, actuator command, mission clearing, automatic retry, MAVProxy
process, physical-aircraft communication, or external-network communication
occurred. No packet capture was started; protocol-level evidence consists of
the decoded ACK, the exact pre-upload TCS/conversion, the returned read-back
item, and the semantic result.

A previously disclosed passive `tcpdump` process (PID `863698`) remained in
its older loopback-only namespace `net:[4026533703]`. It was not started,
signaled, or used by PRD25, and it was outside this run's namespace
`net:[4026533374]`; its namespace had no TCP/UDP sockets. It is disclosed here
as pre-existing environment state.

All builds used `/tmp/fyp-prd24-build` or a temporary integration-test build.
The workspace mission-runner binary and approved SITL binary were not
overwritten. No files were staged or committed; no reset, clean, checkout, or
stash was performed.

The following implementation/test paths were touched for PRD25:

- `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `demo/backend/mission_runner.cpp`
- `demo/tests/test_pipeline.py`

These paths were already part of the pre-existing dirty/untracked worktree.
Consequently, the exact pre-task contents of every such file cannot be
reconstructed from Git's tracked diff; the pre-existing changes were
preserved. The final status and staged/unstaged diff summaries are included in
the evidence JSON; a difference between earlier status counts and the final
untracked-file enumeration could not be fully attributed in this already-dirty
worktree. The two new PRD25 deliverables are this report and
[`LAYER_4_PRD25_EVIDENCE.json`](./LAYER_4_PRD25_EVIDENCE.json). Final status
counts and path classifications are recorded in that evidence.

## 7. Final decision

**PARTIALLY COMPLETE — MISMATCH.** The pipeline reached Layer 4, passed
isolation and endpoint checks, generated and recorded the mission before
upload, and received an accepted ACK. Read-back did not match sequence `0`,
so Layer 4 is not closed. Stop here; any later SITL attempt requires separate
authorization.
