# Phase 8.2.5 MAVLink Telemetry

## Message Sources

| Property | MAVLink source and fields | Validation and local receipt time |
| --- | --- | --- |
| Vehicle presence and armed state | `HEARTBEAT.base_mode`; armed is `MAV_MODE_FLAG_SAFETY_ARMED` | CRC-valid packet from the pinned vehicle; monotonic receive time |
| Vehicle identity | `HEARTBEAT.sysid`, `HEARTBEAT.compid`, `HEARTBEAT.autopilot`, `HEARTBEAT.type` | Expected IDs must match (zero config ID pins the first valid identity); autopilot must be `ARDUPILOTMEGA` |
| Flight mode | `HEARTBEAT.custom_mode` with `HEARTBEAT.type` and `base_mode` | Decoded with the local ArduCopter or ArduPlane mode-number table; disabled custom mode or an unmapped value is unknown |
| Position | `GLOBAL_POSITION_INT.lat`, `.lon` | Degrees E7 converted to degrees; latitude and longitude range-checked; monotonic receive time |
| Compass heading | `GLOBAL_POSITION_INT.hdg` | Centidegrees converted to degrees; `UINT16_MAX` and values outside `[0, 36000)` are unavailable; monotonic receive time |
| True-north heading | `GPS_RAW_INT.yaw` or `GPS2_RAW.yaw` | Centidegrees relative to Earth's North; `0` means unavailable, `36000` means north, and values above `36000` are rejected; monotonic receive time; the exact message is retained as provenance |
| Altitude | `GLOBAL_POSITION_INT.alt`, `.relative_alt`; also `ALTITUDE.altitude_amsl`, `.altitude_relative` when received | Global-position integer fields are millimeters and have no protocol-defined invalid sentinel; `ALTITUDE` fields are meters and NaN is unavailable. AMSL is required; above-home is preserved separately and is not relabeled AGL; monotonic receive time |

Only CRC-valid MAVLink frames are considered. Telemetry packets are ignored until a valid ArduPilot heartbeat identifies the vehicle, and subsequent packets must match that system and component identity. Unsupported or invalid fields remain unavailable; no location, altitude, mode, or heading is synthesized.

## Freshness And Readiness

Receipt times use `std::chrono::steady_clock`; MAVLink boot or Unix timestamps are not compared to the local clock. Defaults are project policy, not MAVLink or aviation standards:

| Field | Maximum age | Missing or stale behavior |
| --- | ---: | --- |
| Heartbeat, armed state, and mode | 5000 ms (`heartbeat_timeout_ms`) | Heartbeat freshness becomes false; vehicle identity remains known, but adapter readiness is unknown |
| Position | 3000 ms (`position_max_age_ms`) | Position remains distinguishable as previously received, but freshness is false and readiness is unacceptable |
| AMSL altitude | 3000 ms (`altitude_max_age_ms`) | Altitude remains distinguishable as previously received, but freshness is false and readiness is unacceptable |
| Compass and true-north heading | 3000 ms (`heading_max_age_ms`) | Each heading's freshness is tracked independently; compass heading is never promoted to true-north |

UDP socket connectivity does not imply vehicle identity or fresh heartbeat. Heartbeat freshness does not imply fresh position, altitude, or heading. Before identity/heartbeat, readiness is unknown; after a fresh heartbeat, missing or stale required telemetry yields unacceptable readiness. Required-field freshness is checked independently of the socket state.

## Receiver Lifecycle And Limits

The transport owns one receiver thread and per-instance MAVLink parser state. A mutex protects the telemetry snapshot; readers copy a consistent snapshot and calculate freshness against the monotonic clock. Disconnect sets the stop flag, joins the receiver, closes the socket, and clears identity and telemetry so reconnection starts unknown.

ArduPilot's common stream implementation sends `GLOBAL_POSITION_INT` for global location, altitude, and compass heading; `GPS_RAW_INT.yaw` or `GPS2_RAW.yaw` is the separate true-north source. The transport preserves which GPS message supplied that value. `ALTITUDE` is also decoded if a sender emits it. The generic execution transport advertises no command or cancellation capabilities. The separate bounded mission-upload operation is loopback-only, uploads a waypoint route, and performs semantic read-back without starting or executing the mission. Because MAVLink mission responses have no transaction identifier, even a complete matching read-back remains `UNKNOWN` rather than verified; `MISSION_ACK` and item-count agreement do not establish stored mission provenance. Supported custom-mode decoding is limited to ArduCopter (`MAV_TYPE_QUADROTOR`) and ArduPlane (`MAV_TYPE_FIXED_WING`); unknown vehicle types and mode numbers remain unknown. Packet-level unit tests do not certify SITL command interoperability.