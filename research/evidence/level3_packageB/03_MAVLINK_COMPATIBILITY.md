# 03 - MAVLink Compatibility

## Generated headers

Pinned source generated 295 MAVLink message types using the pinned XML and mavgen under MAVLink 2.0 C. Candidate headers include HEARTBEAT, ATTITUDE, RAW_IMU, SCALED_IMU, ACTUATOR_CONTROL_TARGET and SERVO_OUTPUT_RAW.

## FYP build

A clean FYP build generated pinned headers successfully, then failed in `test_ardupilot_adapter.cpp` because SYS_STATUS packing had too many arguments for the pinned generated signature.

## Provenance rule

Archived headers were not used as simulator compatibility evidence. They remain in the offline build pathway and require explicit opt-in.
