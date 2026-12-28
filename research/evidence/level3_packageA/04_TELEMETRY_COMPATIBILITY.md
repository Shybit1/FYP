# 04 - Telemetry Compatibility

## Classification method

Confirmed means a packet or source path was verified. `Not yet established` means protocol support may exist but no passive frequency/source capture validated it in this package.

## Deterministic Layer 5 monitoring

| Signal | Classification | Evidence |
|---|---|---|
| Heartbeat/armed/mode | Available and compatible | HEARTBEAT decoded; heartbeat observed live |
| Latitude/longitude | Available and compatible | GLOBAL_POSITION_INT/GPS_RAW_INT source decoding |
| AMSL altitude | Available and compatible | AMSL fields and ALTITUDE protocol source |
| Above-home altitude | Available with different semantics | Preserved as above-home, not AGL |
| AGL altitude | Unavailable unless explicit source | ALTITUDE relative is above home, not equivalent to terrain AGL |
| North/east/down velocity | Available and compatible | Source fields documented in adapter/hand-off |
| Pitch/roll | Available and compatible | ATTITUDE fields, degrees in canonical handoff |
| True-north heading | Available with different semantics | GPS yaw centidegrees, explicit source and true-north identity |
| Estimator health | Available and compatible | ESTIMATOR_STATUS/EKF_STATUS_REPORT flags |
| Receive timestamp | Available with different semantics | Monotonic local receive time, not MAVLink send time |

## ML actuator-fault classifier

No source-backed evidence establishes the required ML signal set.

| Signal | Classification |
|---|---|
| Commanded actuator 1-N | Unavailable/not established | ACTUATOR_CONTROL_TARGET type exists in archived headers, but adapter does not decode or associate it |
| Measured actuator 1-N response | Unavailable | No SERVO_OUTPUT_RAW/ESC telemetry pair is decoded into actuator observations |
| Commanded vs measured distinctness | Unavailable | Current model inputs do not come from the adapter |
| Three-axis angular velocities | Not yet established | ATTITUDE is angular orientation; gyro-source fields are not decoded by the adapter |
| Angular velocity units/frame | Not yet established | No adapter schema to compare to classifier units/frame |
| Timestamps | Available with different semantics only for common telemetry | No paired actuator and gyro timestamp correlation is implemented |
| Sampling frequency | Insufficient or unverified | No passive stream-frequency capture for actuator/gyro pairs; no requirement can be confirmed |

## Independent controller simulation

| Signal | Classification |
|---|---|
| Vehicle state | Available and compatible | Canonical state handoff has latitude, longitude, altitude, velocity, attitude |
| Gyro/body rates | Unavailable/not established | ATTITUDE alone is insufficient for three-axis angular velocity |
| Control commands | Not yet established | Existing generic execution transport does not expose a validated SITL command state |
| Actuator outputs | Unavailable | No genuine response stream consumed |
| Timebase | Available with different semantics | Wall receipt time versus simulation-time progression must be aligned explicitly |

## Hard warning

Do not fabricate missing actuator or gyro telemetry, and do not substitute servo commands for measured actuator responses.
