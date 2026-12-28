# 07 - Final SITL Limitations

- The captured session is disarmed and stationary. It does not establish flight, control response, or safety behavior in flight.
- `GPS_RAW_INT.yaw` is zero throughout the captured trace, so the existing canonical contract rejects the snapshot for lack of fresh GPS true-north heading. Compass heading is not substituted.
- No explicit AGL observation is available; relative-to-home altitude is not relabelled AGL.
- Estimator flags are preserved, but finite report values do not prove every estimator status bit healthy.
- ESC RPM values and the first four servo outputs are all zero in the requested-stream recording. No actuator command stream, motor index mapping, or command-response pairing is established.
- The classifier's 100 Hz, 1-second feature windows cannot be formed from this approximately 10 Hz trace. No inference or interpolation is valid.
- The archived Package B capture's timestamps precede blocking receives; historical freshness/skew is approximate. The new benchmark fixes timestamp placement for future observations.
- The benchmark was short and host/container-specific. Sampling can miss resource peaks; it provides no embedded real-time or flight-deployment guarantee.
- The dashboard run exercised only the read-only health endpoint with telemetry disabled; it does not demonstrate live telemetry visualization.
- Package C added no operational control interface and issued no arm, mode, mission, flight, or actuator command. No physical aircraft was connected.