# 02 - Simulator Verification

## Firmware and environment

- Official tag: `Copter-4.6.3`
- Commit: `92b0cd788ec29406f26c6f9c31d5ceedbd1cc538`
- Board: `sitl`
- Target: `bin/arducopter`
- Python: 3.12.3 isolated venv
- Binary size: 5.2 MB

## Compilation

`./waf configure --board sitl` completed successfully.
The explicit command `./waf copter --targets=bin/arducopter -j4` completed successfully and linked the Copter target.

The first build attempt identified two dependency issues: unsupported configure option usage was corrected, and DroneCAN generation initially lacked `pkg_resources`/`dronecan`. The temporary venv was repaired with `setuptools<81` and `dronecan`; subsequent explicit target linkage completed successfully.

Raw logs:
- `waf_configure.log`
- `waf_build.log`
- `waf_copter_target.log`
- `waf_copter_target.time.txt`

## Build metrics

- Explicit target wall time: 21.89 s
- Explicit target CPU: 325% aggregate; 61.41 s user, 9.95 s system
- Explicit target maximum RSS: 244,144 KiB
- Checkout: approximately 1.2 GiB
- Venv: approximately 139 MiB

## Runtime startup

Two bounded/startup observations initialized:

1. Primary instance `-I0 -S -M quad -O 51.5,-2.5,584,0`:
   - Printed `Starting sketch 'ArduCopter'`
   - Printed `Starting SITL input`
   - Printed home and EKF hints
   - Left `arducopter` operational
   - First live sample: 3.7% CPU, 8.108 MiB RSS
   - Observed listeners included UDP `5501` and TCP `5762`

2. Timeout-bounded instance `-I1`:
   - Initialized successfully
   - Printed `Waiting for internal clock bits to be set`, then received/released an internal serial connection
   - Terminated by timeout with exit 143

## Passive heartbeat

A pymavlink TCP receive from `127.0.0.1:5762` observed:

- HEARTBEAT
- type 2: quadrotor
- autopilot 3: ArduPilot Mega
- base mode 81
- custom mode 0
- system status 3
- TIMESYNC

The 12-second receive window stopped after 2 observed message records because it ended after the first heartbeat, not because the process stopped. The primary process was then shut down.

## Shutdown/cleanup

The primary process was terminated by terminal cleanup. No arming, mode change, mission upload/readback, or flight command was issued. Temporary build artifacts remain in `/tmp/level3_packageA` pending operator cleanup.
