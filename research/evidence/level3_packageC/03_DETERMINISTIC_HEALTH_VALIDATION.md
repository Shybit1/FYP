# 03 - Deterministic Health Validation

No ready recorded canonical observation exists: canonical replay rejects the capture because GPS true-north heading is missing. Therefore no Package B value is presented as a completed Layer 5 canonical assessment.

The existing `FaultRecoveryMonitor` was evaluated with offline deterministic fixtures for complete, missing, stale, malformed, and incompatible observations. `health_assessment_metrics.json` preserves each complete result, fault, status, reason, and monitor-history entry:

- Complete fixture: `NORMAL`, evidence complete, recovery established.
- Missing required latitude: `CRITICAL`, `SENSOR_MISSING`, reason `Required sensor signal is missing`.
- Stale required AMSL altitude: `CRITICAL`, `TELEMETRY_STALE` with the stale observation retained.
- Duplicate signal identifier: rejected as malformed with `Signal identifiers must be unique and non-empty`.
- Unregistered vendor signal: classified `UNCLASSIFIED`, not silently healthy.

All fixture inputs are labelled `offline_deterministic_fixture_only`; their values are not SITL telemetry. The Layer 5 suite passed 25/25 tests, including invalid, unavailable, out-of-range, stale, history, and simulation-only allocation cases.

The runtime advisory wrapper calls the monitor without control requests and serializes only signal/fault assessment plus a scalar `UNAVAILABLE` advisory recommendation. It exposes no executable actuator-command fields. No mission, mode, arm, flight, or actuator command was issued.