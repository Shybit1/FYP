# 00 - Executive Summary

## Outcome

**Confirmed feasible:** a pinned native ArduPilot Copter SITL compiled and initialized headlessly in the current Ubuntu 24.04 Codespace. It remained operational for passive observation and produced an ArduPilot MAVLink heartbeat and TIMSYNC traffic over the loopback-facing serial stream.

## Frozen baseline

- Repository: Shybit1/FYP
- Frozen commit: `76f052586d107cf8c6e8a433f1678aeef453878c`
- Tag: `v1.0.0-offline`
- No release commit/tag changes were made.
- Existing controller algorithms and model weights were not changed.

## Selected firmware

- Official stable tag: `Copter-4.6.3`
- Exact commit: `92b0cd788ec29406f26c6f9c31d5ceedbd1cc538`
- Native board: `sitl`
- No Gazebo, Webots, GPU, or graphical GCS was used.

## Key observations

- Native build: successful; explicit target `bin/arducopter` linked 4.16 MB text/5.2 MB binary.
- Fast target build: 21.89 s; 244 MiB maximum RSS reported by GNU time.
- Full temporary checkout/venv footprint: about 1.2 GB + 139 MB at observation time.
- Runtime: approximately 3.7% process CPU and 8.1 MiB RSS in the first live sample.
- Heartbeat observed: `MAV_TYPE_QUADROTOR`, autopilot `ARDUPILOTMEGA`, sys status 3, custom mode 0.
- A second bounded startup also initialized successfully and showed the SITL input and MAVLink serial listeners.

## Compatibility conclusion

The existing adapter's loopback MAVLink transport and read-only probe align with a loopback SITL deployment conceptually. Integration remains incomplete: no current source path consumes genuine actuator commanded/measured pairs or high-rate three-axis angular velocity. Current telemetry support is strongest for heartbeat, position, altitude, attitude, velocity, estimator state, GPS, and mission-related MAVLink data. Flight/arming commands and mission upload are outside this package.

## Main implementation requirements

1. Add explicit, validated loopback SITL transport configuration and evidence capture.
2. Add or request MAVLink streaming for the exact messages needed by Layer 5 and controller infrastructure.
3. Add distinct actuator command/response and angular-rate telemetry handling only if a future interface exposes genuinely measured fields.
4. Preserve monotonic receive timestamps and source provenance; do not substitute simulated commands for measured responses.
5. Establish and document measured stream frequency before ML or real-time claims.
