# 06 - Deterministic Health Assessment

The health subsystem has explicit missing-signal reporting and monotonic receive freshness. It did not receive enough telemetry in the initial capture to complete canonical position/velocity/heading health replay.

Units/source semantics:

- Coordinates: degrees WGS84.
- AMSL altitude: meters.
- Velocity: north/east/down m/s.
- Heading: degrees true north.
- Pitch/roll: degrees body attitude if observed.
- Timestamp: local receive monotonic time, with epoch conversion for records.

No health assessment issued a control request.
