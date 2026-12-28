# 04 - ML Compatibility Verdict

**Verdict: incompatible; inference rejected.** No feature vector was built, inferred, interpolated, or retrained.

The original classifier in `research/layer5/train_layer5.py` is trained on synthetic 100 Hz episodes. Its 1-second windows contain 100 samples with 50-sample stride. Features are command-versus-first-order-lag response residual mean/std/max (4 motors each), command/response correlation (4), response standard deviation (4), centered residual means (4), three-axis gyro mean/std (6), and residual slope (4): 34 values. `u`, `y`, and `g` are generated in the same simulated clock and use synthetic motor indices.

The actual requested-stream capture is about 10 Hz, approximately one tenth of the required observation rate; it cannot provide the model's 100 aligned samples per second without interpolation, which is prohibited. All 591 `ESC_TELEMETRY_1_TO_4` records contain four zero RPM entries (2,364 scalar zeros). All 627 `SERVO_OUTPUT_RAW` records have servo channels 1-4 equal to zero (2,508 zero channel samples). The vehicle is disarmed in all 67 heartbeat records. No `ACTUATOR_CONTROL_TARGET` command stream was observed.

The observations therefore lack usable motor response values and genuine aligned command channels. Motor indexing and command-response semantics are unverified. Servo outputs cannot be substituted for commands, and zero RPM cannot be reinterpreted as a measured motor response. Gyro fields alone do not repair the missing feature semantics or sample rate. The classifier's original training data remain simulated, not real-flight or SITL-trained.

The assessment is limited to this disarmed stationary simulator session. No fault-classification, motor localization, health inference, or actuator-control claim is supported.