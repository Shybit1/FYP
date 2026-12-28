# 07 - ML Telemetry Feasibility

Available and observed:

- Three RAW_IMU body-axis gyro channels, approximately 10 Hz.
- ATTITUDE pitchspeed/rollspeed/yawspeed body-rate fields, approximately 10 Hz.
- SERVO_OUTPUT_RAW and ESC_TELEMETRY output/RPM channels, approximately 10 Hz.
- SOURCE timestamps: RAW_IMU time_usec and ATTITUDE/SERVO time_boot_ms/time_usec.

Not established:

- Four distinct actuator command channels: ACTUATOR_CONTROL_TARGET was absent.
- Four independently measured actuator response channels mapped by motor index: servo outputs and ESC telemetry are available, but motor-to-actuator mapping and command-response pairing remain unverified.
- Units/coordinate/frame equivalence for the four classifier channels.
- Timestamp alignment and window construction at the classifier's required semantics.

Protocol XML presence is not evidence of command availability. SERVO_OUTPUT_RAW or ESC telemetry must not be relabeled or substituted for ACTUATOR_CONTROL_TARGET command channels.

Verdict: partial physical telemetry is available, but ML integration remains rejected until four measured motor responses, four genuine command channels or a source-backed mapping, and aligned timestamps/window rules are established.
