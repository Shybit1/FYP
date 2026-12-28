# 01 - Environment Reproducibility

## Pinned firmware

- Repository: ArduPilot/ardupilot
- Tag: Copter-4.6.3
- Commit: `92b0cd788ec29406f26c6f9c31d5ceedbd1cc538`
- MAVLink submodule: `bb87bc7390af7f21d9ad33a45c8be02997fecd24`

## Clean build

- Configure: `./waf configure --board sitl`
- Target: `./waf copter --targets=bin/arducopter -j4`
- Result: successful
- Wall: 357.69 s
- User: 1122.60 s
- System: 170.59 s
- Aggregate CPU: 361%
- Peak RSS: 305648 KiB
- Checkout: 1.3 GiB
- Venv: 139 MiB

## Python inventory

Python 3.12.3 with: dronecan 1.0.27, empy 3.3.4, fastcrc 0.5.0, future 1.0.0, lxml 6.2.1, packaging 26.4, pexpect 4.9.0, psutil 7.2.2, ptyprocess 0.7.0, pymavlink 2.4.50, pyserial 3.5, setuptools 80.10.2, wheel 0.48.0.

Setuptools `80.10.2` reconciles the successful environment. Package A's 21.89-second target result was incremental/cached and is not a clean-build measurement.
