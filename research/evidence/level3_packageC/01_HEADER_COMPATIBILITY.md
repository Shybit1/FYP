# 01 - Header Compatibility

The failure at `test_ardupilot_adapter.cpp:458` was an arity mismatch in test code, not adapter behavior. The previous positional `mavlink_msg_sys_status_pack` call supplied extended sensor fields that are present in the archived headers but absent from the pinned ArduPilot MAVLink submodule's generated signature.

The fixture now initializes only the fields it uses (`voltage_battery`, `current_battery`, and `battery_remaining`) in `mavlink_sys_status_t`, then calls `mavlink_msg_sys_status_encode`. This is the minimal portable fixture correction; no production telemetry decoding changed.

Both header paths were verified from disposable build directories:

- Pinned: MAVLink commit `bb87bc7390af7f21d9ad33a45c8be02997fecd24`, nested pymavlink commit `8ba67079211a4315681bc84a44c37b383448d664`; generated 295 message types from 8 XML files. Full build and all 8 registered CTest suites passed; replay integration was separately enabled only in the archived/offline build.
- Offline: explicit `USE_ARCHIVED_MAVLINK_HEADERS=ON`; full build and the same 9 CTest suites passed.

No additional header-signature incompatibilities were found. Existing compiler warnings include generated MAVLink packed-member/anonymous-struct warnings and existing unused-parameter warnings; they did not prevent either build. The pinned generator required the frozen `future==1.0.0` dependency in the clean container.

Full configure/build/test logs and the implementation diff are included under `raw/`.