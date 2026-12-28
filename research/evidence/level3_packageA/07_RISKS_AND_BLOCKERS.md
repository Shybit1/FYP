# 07 - Risks and Blockers

## Confirmed

- Native Copter SITL 4.6.3 compiled, initialized and emitted heartbeat traffic.
- Python isolation was successful with 3.12.3; default 3.14.2 was unchanged.
- One default listener was observed on `0.0.0.0:5762` and UDP `5501`; strict loopback binding must be enforced in subsequent integration.
- The first build dependency attempt required DroneCAN and compatible setuptools. It was repaired in `/tmp`, not in the repo or system default.
- No actuator command/response pair or genuine 3-axis angular-rate sample was established.
- No stream frequency measurement is yet authoritative.

## Assumptions

- Copter 4.6.3 is a conservative stable revision; official latest 2026 tags exist, but 4.6.3 provides a mature stable target for the initial feasibility study.
- The live TCP stream's heartbeat confirms ArduPilot identity, but does not certify all adapter readiness requirements.
- Container CPU/RSS values do not predict latency or hard real-time behavior.

## Risks

- Public/container listener exposure if default wildcard serial ports are retained.
- MAVLink heartbeat does not imply fresh position, altitude, estimator, actuator or gyro telemetry.
- Synthetic-clock progression can hide wall-clock scheduling defects.
- ML training datasets may not match ArduPilot output semantics even when fields exist.
- Mission/command interoperability can affect flight behavior and must remain separately gated.

## Required subsequent gates

1. Bind all SITL/MAVLink streams to IPv4 loopback and verify with socket/process evidence.
2. Capture at least 60 seconds of passive traffic with message counts and measured Hz.
3. Verify genuine actuator command and response fields independently.
4. Verify three-axis angular-rate units, axes and timestamps.
5. Benchmark backend/dashboard co-residence.
6. Add tests before any mission or flight-command implementation.
