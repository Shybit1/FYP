# 02 - Canonical State Replay

The immutable Package B `passive_requested_mavlink.jsonl` capture was decoded as JSONL and its latest actual records were mapped into `TelemetrySnapshot`. The replay interface is a separate read-only integration executable; it does not enter mission execution or send commands. One non-standard JSON row containing a `NaN` token was rejected by the parser, not repaired or coerced.

## Observed fields

- Position: `GLOBAL_POSITION_INT` was observed 627 times. The final captured position is 51.5, -2.5 degrees. Adapter units are WGS84 degrees.
- Altitude: `GLOBAL_POSITION_INT.alt` is AMSL millimeters; the final sample is 584.07 m AMSL. `relative_alt` is above-home millimeters; the final sample is -0.018 m. It is not AGL. No `ALTITUDE` message supplied explicit AGL.
- Velocity: `GLOBAL_POSITION_INT.vx/vy/vz` provide north/east/down centimeters per second; all three canonical NED components are available.
- Heading: `GLOBAL_POSITION_INT.hdg` provides a valid compass heading, not the canonical true-north heading. The canonical producer specifically requires a fresh GPS yaw from `GPS_RAW_INT` or `GPS2_RAW`.
- GPS: 627 `GPS_RAW_INT` messages; fix types were 6 (551), 1 (2), and 0 (74). The latest fix is eligible by fix type and coordinates. All 627 GPS yaw values are zero, which `gps_yaw_is_valid` rejects.
- Attitude: `ATTITUDE` Euler roll/pitch are transmitted in radians and converted to degrees. The canonical contract includes optional roll/pitch, not attitude yaw as a replacement for GPS true heading.
- Estimator: 617 `EKF_STATUS_REPORT` records. The latest flags value is 831 and numeric variance fields are finite. The adapter's numeric validity flag is not an assertion that every estimator status bit is healthy.
- Timestamps: the original capture records epoch and monotonic values sampled immediately before blocking `recv_match`, so they are not exact receipt timestamps. Replay rebases those capture-relative monotonic values to the current process only to exercise the existing freshness checks. Latest recorded message ages at capture end are 0-2 ms; this is approximate freshness evidence, not a corrected historical receive time.
- Snapshot freshness/skew: source values are recent and can be evaluated against the current 3000 ms field-age and 1000 ms required-field-skew limits. The replay still cannot produce a canonical snapshot because required true-north heading is unavailable.

Missing for readiness: valid GPS yaw/true-north heading. Missing optional observations: explicit AGL. `ACTUATOR_CONTROL_TARGET` was not present. `canonical_state_ready=false`; rejection reason is preserved in `canonical_state_metrics.json`.