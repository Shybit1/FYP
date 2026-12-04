# PRD27.2.7 — Readiness and Mission Validation Report

## Verdict

**Telemetry-ready, mission-blocked.**

The production UDP transport path achieved valid telemetry readiness for more than 60 continuous seconds and satisfied the existing five-second stability condition. The read-only readiness gate was not weakened. However, the system did not produce a valid canonical planning state because the live SITL session never supplied a fresh true-north heading (`GPS_RAW_INT.yaw` remained `0` across the observed telemetry). The mission upload/read-back path was therefore not attempted. This is a valid evidence-based stop condition, not a mission-success result.

## Objective and scope

This report closes the remaining validation gap from the earlier PRD27.2.5/27.2.6 investigation: whether the production `MavlinkArduPilotTransport` can acquire and maintain the required telemetry and whether the mission path may proceed only when the established readiness gate and canonical planning-state contract are both satisfied.

The investigation remained limited to telemetry-only observation and did not send mission protocol traffic. No flight command, mission upload, or mission activation was allowed.

## Implementation status

The minimal production-transport/readiness correction already in place remained in effect:

- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/integration/ardupilot_sitl_probe.cpp`

The key semantic fix is that the home request ACK is recorded as request diagnostics and is not treated as required readiness evidence when valid `HOME_POSITION` telemetry is available. A rejected home request does not invalidate separate, valid home telemetry. The existing readiness requirements and masks were preserved.

## Build and regression evidence

The build tree used for the final validation was:

- `/tmp/fyp-prd277-build`

Targets built successfully:

- `ardupilot_adapter_tests`
- `mission_runner`
- `ardupilot_sitl_probe`
- `layer4_adapter_tests`

Validation results:

- Full adapter test suite: 113 passed, 1 skipped, 0 failed
- Layer 4 and ArduPilot CTest suites: 2/2 passed
- `git diff --check`: passed

## Live production transport observation

### Configuration

- Approved SITL binary: `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter`
- SHA-256: `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`
- GPS-for-yaw parameter file: `copter-gps-for-yaw.parm`
- SHA-256: `2f4b0be29b87e6d722b57eb11ea693838ac3c339f43d3d4a57116179fb8f35ff`
- Observation window: 90 seconds
- Polling interval: 50 ms
- Namespace: fresh unprivileged user/network namespace with loopback only

### Telemetry observations

The production transport connected successfully and received sustained valid telemetry for the required ready-state path.

Message counts from the live capture:

- `HOME_POSITION`: 332
- `EKF_STATUS_REPORT`: 424
- `GPS_RAW_INT`: 429
- `GLOBAL_POSITION_INT`: 429
- `HEARTBEAT`: 94
- `COMMAND_ACK`: 5
- Parser errors: 0
- Mission protocol frames: 0

Readiness summary:

- `readiness_status`: `READY`
- `readiness_sample_count`: 1793
- `stable_duration_ms`: 60040
- Longest continuous readiness interval: approximately 60,009 ms
- Final status: `READY`

Telemetry validity checks that passed:

- Vehicle identity validation passed (`1/1`, ArduCopter, loopback endpoint)
- GPS fix type 6 passed (`>= 3`)
- Valid global position and home position were received and fresh
- EKF health reached 831, which includes the required mask 55
- GPS/global-position consistency remained within the thresholds
- No parser errors occurred

Notable diagnostics:

- The generic home-request command `MAV_CMD_GET_HOME_POSITION` returned `MAV_RESULT_FAILED` (`4`) even though `HOME_POSITION` frames were later received.
- This confirmed that a request ACK is not evidence of telemetry availability and must not gate readiness.
- The implementation therefore treated the request ACK as diagnostic-only while continuing to require actual `HOME_POSITION` telemetry for readiness.

## Canonical planning-state blocker

The production transport satisfied the telemetry readiness gate, but the run still did not permit mission-upload readiness because the canonical v2 planning contract requires a valid fresh true-north heading.

Observed fact from the live run:

- All observed `GPS_RAW_INT.yaw` values were `0`
- `GPS_RAW_INT.yaw` was therefore not available as a valid true-north heading
- The canonical state writer refused to invent heading data and returned:
  `canonical state is missing required planning telemetry`

This is the correct fail-closed behavior. The project contract requires fresh heading data, and the probe did not generate a canonical planning state as a result.

## Safety and mission-protocol evidence

No mission traffic was sent or received:

- `MISSION_COUNT`: 0
- `MISSION_REQUEST`: 0
- `MISSION_REQUEST_INT`: 0
- `MISSION_ITEM`: 0
- `MISSION_ITEM_INT`: 0
- `MISSION_ACK`: 0

No flight or mode commands were issued:

- Arm/disarm: no
- Mode changes: no
- Takeoff/landing: no
- Mission start: no
- Actuator commands: no

The run therefore remained telemetry-only and safe under the stated protocol boundaries.

## Limitations and evidence caveats

1. The live run provided strong evidence for telemetry readiness and continuous 5-second stability, but the standalone PRD24 live-process verifier was not re-run against the SITL process in this final attempt. The prior focused helper check and namespace evidence show loopback-only isolation, but this does not fully satisfy the exact “unchanged standalone verifier on the live process” wording of the earlier PRD requirement.
2. The canonical v2 planning contract requires fresh true-north heading. Because the SITL session never supplied that value, mission upload/read-back remained blocked even though the readiness gate itself passed.
3. No claim is made that mission upload, mission read-back, or autonomous flight correctness has been established.

## Final outcome

- Telemetry readiness achieved: Yes
- Production UDP transport exercised successfully: Yes
- Five-second continuous readiness achieved: Yes
- Canonical planning state available: No
- Mission upload attempted: No
- Mission read-back attempted: No
- Mission/flight activity: No

This result is best summarized as:

**PASS for production transport telemetry readiness; BLOCKED for mission execution because the canonical true-north heading required by the planning contract was not available.**
