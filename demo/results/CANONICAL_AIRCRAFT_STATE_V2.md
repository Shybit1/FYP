# Canonical Aircraft State v2

## Status and scope

`canonical_aircraft_state.v2` is the canonical planning-state envelope for
telemetry-backed requests. This amendment does not change TCS v2.0 or the Layer
3-to-Layer 4 trajectory contract. Synthetic demo state and existing v1 inputs
remain separate compatibility paths; the SITL provider emits v2.

## Field rules

| Field | Requirement | Units and reference | Current MAVLink provenance |
|---|---|---|---|
| Latitude and longitude | Mandatory | degrees, WGS84 | `GLOBAL_POSITION_INT.lat/lon` |
| NED velocity | Mandatory | m/s, north/east/down | `GLOBAL_POSITION_INT.vx/vy/vz`, converted to NED |
| AMSL altitude | Mandatory | m, AMSL | `ALTITUDE.altitude_amsl` or the supported AMSL source |
| AGL altitude | Required only when the mission or a constraint uses AGL | m, AGL | `ALTITUDE.altitude_terrain`; above-home is not AGL |
| True-north heading | Required by current trajectory generation, which emits absolute yaw | degrees, true-north clockwise | `GPS_RAW_INT.yaw`, documented relative to Earth's North; `0` means unavailable and `36000` means north. Compass heading is not promoted |
| Roll and pitch | Optional for current Layer 2/3 operations; a future operation must declare them required before use | degrees, body attitude | `ATTITUDE.roll/pitch`, radians converted to degrees |
| Airspeed | Required when a speed constraint or operation consumes it | m/s, airspeed | `VFR_HUD.airspeed`; groundspeed is never substituted |
| Battery energy | Independent optional telemetry | ratio `[0,1]`, battery energy | `SYS_STATUS.battery_remaining` |
| Fuel remaining | Vehicle-dependent optional field | percent `[0,100]`, fuel | A fuel-specific source only; battery energy is never substituted |

Every `fields` entry records `status`, `unit`, `reference`, `source_id`,
`observed_at_epoch_ms`, `freshness_limit_ms`, `provenance`, and an explicit
reason when no value is available. `AVAILABLE` entries carry a numeric value.
`UNAVAILABLE` and `NOT_APPLICABLE` entries carry `value: null`; not-applicable
requires evidence and a reason. Missing or stale fields are not replaced with
defaults. A request fails closed when any operation-specific required field is
not `AVAILABLE`, invalid, stale, or inconsistent with the snapshot.

Freshness defaults are 3000 ms per measurement and 1000 ms maximum skew among
fields required for one request. These are integration policy values, not
MAVLink guarantees. Timestamps are host UTC epoch milliseconds derived from
monotonic receive times; source identity is the pinned MAVLink system and
component. The source envelope also records autopilot and vehicle type;
planning-model selection may use that identified type but must not infer a
vehicle model from position or speed measurements.

## Bounded SITL mission upload

The separate Layer 4 upload operation accepts only a validated TCS v2.0
`WAYPOINT_NAVIGATION` trajectory whose points are explicitly AMSL-referenced.
It limits the mission to 16 points, a 300-second horizon, and 1000 m horizontal
and altitude bounds. The endpoint must be configured as IPv4 loopback and match
the fresh heartbeat's pinned system/component and source port; the vehicle must
be disarmed and not in AUTO mode.

The adapter records submission after sending `MISSION_COUNT`, acknowledgement
only after `MISSION_ACK` reports acceptance, and verification only after the
mission count and every stored item match a read-back. A verified result means
only that the waypoint route was stored. It does not mean `EXECUTING` or
`COMPLETED`, and it does not represent TCS velocity or timing semantics. The
operation does not arm, take off, change mode, start the mission, send guided
movement, or actuate outputs. A missing acknowledgement, interrupted protocol,
or incomplete read-back is not success; the same upload identity cannot be
retried by that transport instance after submission. This in-memory protection
does not prevent a new process or transport instance from submitting again.

ArduPilot may normalize `MAV_FRAME_GLOBAL_INT` to the equivalent absolute
`MAV_FRAME_GLOBAL` value during storage. Its sequence-zero home item may also
reflect the vehicle's current home position rather than the TCS's initial
trajectory point. Read-back verification accepts either global-absolute frame,
allows at most 1 m horizontal difference and 0.01 m altitude difference for
that initial/home item, and requires later waypoint coordinates to match their
integer encoding exactly. Command, altitude, heading, parameters, and mission
flags are still compared. A mismatch remains rejected with the item and field
identified.

## Migration

Consumers that currently accept `canonical_aircraft_state.v1` may continue
using that legacy shape only when all of its scalar fields are genuinely
available. Consumers of v2 must read `fields` and honor each availability
state; optional measurements may be absent from `state` and must not be
interpreted as zero. A v1 consumer must reject v2 rather than silently
discarding provenance. Migrating a consumer therefore requires updating its
schema check, conditional-field requirements, and serialization before
switching its provider to v2.

## Current limitation

The read-only ArduPilot probe reports compass heading separately from
true-north heading. A valid `GPS_RAW_INT.yaw` sample establishes true-north
heading; a zero value means unavailable and is not converted into north.
Consequently, a snapshot without a valid GPS yaw cannot pass the mandatory
heading requirement. The v2 envelope makes that limitation observable rather
than substituting another measurement. A loopback ArduCopter SITL upload was
acknowledged and its stored route was read back, but the original strict
comparator rejected ArduPilot's global-frame/home-item normalization. The
normalization is now covered by deterministic transport tests; because the
authorized run permitted only one upload, the updated comparator has not been
re-run against a second live upload.
