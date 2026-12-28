# 03 - Adapter Compatibility

## Source-backed inventory

- Public config/telemetry/MAVLink classes: `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- Transport implementation: `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- Network isolation: `CFR-Validator-main/include/cfr_validator/ardupilot/sitl_network_safety.hpp`, `CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp`
- Passive SITL probe: `CFR-Validator-main/tests/integration/ardupilot_sitl_probe.cpp`
- Canonical handoff: `CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp`
- CMake header generation: `CFR-Validator-main/src/CMakeLists.txt`
- Unit tests: `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`

## Classes and behavior

- `ArduPilotAdapterConfig`: loopback host default `127.0.0.1`, port `14540`, monotonic freshness limits, 5 Hz requested interval in microseconds, vehicle identity fields.
- `MavlinkArduPilotTransport`: UDP receive, MAVLink 2 CRC parsing, heartbeat identity, telemetry snapshot, bounded mission readback and command methods.
- `FakeArduPilotTransport`: deterministic synthetic connected state; synthetic GUIDED mode and synthetic armed state. Its freshness sentinel and values are test doubles, not SITL measurements.
- Passive probe: binds loopback, observes for 90 seconds, has no mission upload/readback or flight/mode command, and writes raw datagrams/readiness JSON.

## Archived MAVLink provenance

CMake prefers an upstream ArduPilot checkout (`modules/mavlink` XML/generator). Otherwise, `USE_ARCHIVED_MAVLINK_HEADERS=ON` copies distributed headers for offline build only. The source explicitly warns that archived headers are not regenerated and are not for SITL/flight deployment.

## Supported telemetry schemas

Confirmed decoded in source: HEARTBEAT, GLOBAL_POSITION_INT, GPS_RAW_INT, GPS2_RAW, HOME_POSITION, ESTIMATOR_STATUS, EKF_STATUS_REPORT, ATTITUDE, VFR_HUD, SYS_STATUS, ALTITUDE, and mission protocol messages/count/item/ack.

## Transport and lifecycle

- One receiver thread owns parsing state.
- CRC-valid frames are accepted only after matching pinned heartbeat identity.
- UDP socket bound to the configured IPv4 endpoint.
- Disconnect stops, joins receiver, closes socket, and clears identity/snapshot.
- Identity and telemetry use monotonic receive timestamps; MAVLink boot/Unix fields are not used as freshness clocks.

## Mission and altitude conventions

- Missions use MAVLink `MISSION_ITEM_INT` WGS84 lat/lon in degrees E7 and AMSL meter routes.
- Sequence 0 is ArduPilot home; waypoint sequences begin at 1.
- Readback is storage-only in the implementation and mission ACK/item count are not sufficient for positive provenance.
- `ALTITUDE.relative_alt` is above-home, never relabeled AGL.
- `GLOBAL_POSITION_INT.relative_alt` is millimeters and preserved separately.
- Compass heading is clockwise true/specified heading converted to degrees; GPS heading is explicitly true north and 36000 means north.

## Compatibility matrix

| Area | State | Finding |
|---|---|---|
| Loopback UDP | Compatible in design | Default 127.0.0.1:14540; network safety evidence exists |
| Heartbeat identity | Compatible | Requires matching sysid/component/autopilot/type |
| Position/altitude | Compatible | WGS84 and AMSL conventions match |
| ATTITUDE/heading | Compatible | Pitch/roll, compass and GPS true heading supported |
| Mission storage/readback | Partial | Implemented, but no transaction provenance |
| Flight command execution | Not certified | Generic transport advertises limited/no capabilities; probe intentionally does not call it |
| Actuator command/response | Missing | No genuine paired channel in adapter snapshots |
| 3-axis angular rates | Missing | No pitch/pitch? No three-axis gyro implementation in source |
| Timestamps | Available differently | Monotonic receive timestamps, not MAVLink sender timestamps |
| Mock vs SITL | Fundamentally different | Fake is synthetic and zero-timestamped; real transport receives, validates and ages packets |
