# 01 - Environment Feasibility

## Confirmed environment

- Ubuntu 24.04.5 LTS, x86_64
- AMD EPYC 7763, 4 logical CPUs
- 15 GiB RAM
- GCC/G++ 13.3.0
- CMake 3.28.3
- Default `python` in this Codespace: 3.14.2
- `/usr/bin/python3`: 3.12.3
- Persistent `/workspaces`: 17 GiB free
- Temporary `/tmp`: 109 GiB free

## ArduPilot compatibility

The upstream install script explicitly identifies Ubuntu Noble and Python 3 in PEP 668 environments as supported. Official package guidance requires a venv on Noble rather than user/system package installation.

**Selected environment:** Python 3.12.3 in `/tmp/level3_packageA/sitl-venv`. This avoided modifying the Python 3.14 default or existing FYP dependencies.

## Native dependencies confirmed

- `build-essential`, `ccache`, `gawk`, `git`, `make`, `cmake`
- `python3.12-dev`, `python3.12-venv`, `python3-pip`
- `libtool`, `libxml2-dev`, `libxslt1-dev`
- `python3-lxml`, `python3-numpy`, `python3-pexpect`
- venv packages: `empy==3.3.4`, `lxml`, `pymavlink`, `pyserial`, `pexpect`, `future`, `psutil`, `setuptools<81`, `dronecan`

## Build/headless requirements

- Native `sitl` board
- Copter target `bin/arducopter`
- No X server or GCS required
- Synthetic-clock mode (`-S`) for bounded local startup
- No GPU acceleration required
- No Gazebo or Webots dependency

## Storage and compute estimate

The checkout was about 1.2 GiB and the isolated venv about 139 MiB. The successful explicit target build used 21.89 s wall time with 244 MiB peak RSS in the measured link phase. Full compile/link was observed across successive cache builds; the explicit target increment was 21.89 s. Cloud-wall-clock and synthetic-simulation time are not proof of embedded real-time behavior.

## Codespaces/network constraints

Codespaces containers impose process/container networking but provide loopback and local UDP/TCP. All evidence traffic was intended for loopback. The first startup exposed listener ports in the container; one was observed as `0.0.0.0:5762`, so this package documents that listener as a network-hardening concern rather than certifying strict loopback-only binding for every default listener.
