# 04 - Passive Telemetry Analysis

## Initial 65.94-second capture

- HEARTBEAT: 68
- TIMESYNC: 6
- GPS_GLOBAL_ORIGIN: 1
- HOME_POSITION: 1
- BAD_DATA: 24

HEARTBEAT was sysid/component 1/1 at approximately 1.032 Hz. TIMESYNC was sysid/component 1/1 at approximately 0.100 Hz.

## Requested-stream capture

A 65.063-second ALL-stream capture observed 627 ATTITUDE, 627 GLOBAL_POSITION_INT, 627 GPS_RAW_INT, 617 EKF_STATUS_REPORT, 627 RAW_IMU, 627 SERVO_OUTPUT_RAW and 591 ESC_TELEMETRY_1_TO_4 records. ATTITUDE, position, GPS, estimator, IMU and servo streams were approximately 10 Hz. ACTUATOR_CONTROL_TARGET was not observed.

Representative observed fields included ATTITUDE pitch/roll/yaw and body rates, RAW_IMU three-axis accelerometer/gyro/magnetometer fields, SERVO_OUTPUT_RAW 16 servo outputs, ESC_TELEMETRY 1-to-4 voltage/current/RPM/temperature/count fields, and GLOBAL_POSITION_INT position/velocity/heading fields.

## Protocol versus observation

- Protocol-defined: MAVLink XML/header support.
- Existing adapter-decoded: heartbeat, position, altitude, velocity, attitude, GPS and estimator paths.
- Actually observed: heartbeat, TIMESYNC, GPS origin and home only.
