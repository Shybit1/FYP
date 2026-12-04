# PRD 9 — SITL Serial Endpoint Isolation and Controlled UDP Transport Validation

**Assessment timestamp:** 2026-11-01T09:30:35+05:30
**No-MAVLink validation result:** `PASS`
**SERIAL0 UDP-client runtime validation:** `NOT RUN` (out of scope)

## Summary

The PRD8 custom ArduCopter build was reused without modification. In a fresh unprivileged user+network namespace, SITL accepted `--serial0=none:`, `--serial1=none:`, and `--serial2=none:`. The live test process shared the namespace with SITL; only loopback was present, IPv4 and IPv6 route tables were empty, and all four TCP/UDP socket tables were empty after startup. No wildcard or other IP socket was found.

This validates the requested **no-MAVLink socket configuration** and confirms SERIAL1 and SERIAL2 can be disabled. It does not validate `--serial0=udpclient:127.0.0.1:14541`; that mode was not started, and SERIAL0 was intentionally disabled for this test. No relay, probe, runner, MAVLink client, or receiver was started. No MAVLink traffic was sent.

## Phase A — Supported configuration and source findings

ArduPilot's `SITL_State.h` default serial path array starts with SERIAL0 `tcp:0:wait`, SERIAL1 `tcp:2`, and SERIAL2 `tcp:3`. `SITL_cmdline.cpp` registers `--serial0`, `--serial1`, and `--serial2`, and assigns each supplied value to its corresponding serial-path entry. `UARTDriver.cpp` parses the device type `none` and skips initialization of that serial port. This establishes that the options are supported; the runtime socket inventory below confirms their effect for the tested ArduCopter `+` model.

The build is `/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter`, built in PRD8 with `AP_RCPROTOCOL_UDP_ENABLED=0`. The generated compile commands include `-DAP_RCPROTOCOL_UDP_ENABLED=0` for the RC protocol implementation. That define disables the SITL UDP RC-input backend; it does not disable MAVLink GCS. No build was run or changed in PRD9.

Other default serial entries include internal GPS1/GPS2 paths and TCP device strings for later serial ports. In this exact SITL run, with only SERIAL0–2 overridden and the internal `+` model, none of those paths produced an IP socket. This is runtime evidence for this configuration, not a guarantee for optional models, external simulators, enabled CAN/peripheral paths, or different serial protocol parameters. Those optional configurations must be inspected separately.

### Source references

- [SITL_State.h](../../../ardupilot/libraries/AP_HAL_SITL/SITL_State.h): default SERIAL0–SERIAL8 device paths.
- [SITL_cmdline.cpp](../../../ardupilot/libraries/AP_HAL_SITL/SITL_cmdline.cpp): serial command-line options and assignment of each option to its serial path.
- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp): accepted serial device types and the `none` path that skips a port.
- [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp): deferred heartbeat dispatch and `send_heartbeat()` implementation, establishing that an active MAVLink channel can emit unsolicited traffic.
- [AP_RCProtocol_config.h](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol_config.h): default-on SITL UDP RC backend, unless overridden.
- [AP_RCProtocol.cpp](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol.cpp): backend construction guarded by `AP_RCPROTOCOL_UDP_ENABLED`.
- [AP_RCProtocol_UDP.cpp](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol_UDP.cpp): UDP RC input's `0.0.0.0` bind, absent from the runtime inventory for the custom build.

## Exact configuration and build preservation

Build used:

```text
/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter
```

Runtime arguments:

```text
--model + --speedup 1 --slave 0 --sim-address=127.0.0.1 -I0
--serial0=none: --serial1=none: --serial2=none:
```

The binary was launched directly in a new state directory from inside:

```bash
unshare --user --map-root-user --net bash
ip link set lo up
```

The existing custom build was reused; no build configuration or source was modified. The original ArduPilot binary remained unchanged:

| Binary | Size | Timestamp | Inode |
|---|---:|---|---:|
| Existing `/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter` | 5,831,072 bytes | 2026-10-29 08:19:22 +05:30 | 1745358 |
| Reused `/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter` | 5,830,488 bytes | 2026-10-31 22:46:55 +05:30 | 74019 |

ArduPilot's source worktree remained clean.

## Phase B — Runtime evidence

Observed at `2026-11-01T09:29:42+05:30`:

| Evidence | Observation |
|---|---|
| Test namespace | `net:[4026532769]` |
| SITL PID / process name | `640024` / `arducopter` |
| SITL namespace | `net:[4026532769]` |
| Namespace interfaces | Only `lo`, up |
| IPv4 routes | Empty |
| IPv6 routes | Empty |
| `ss -H -tanup` | Empty |
| `/proc/<pid>/net/tcp` | Header only; no entries |
| `/proc/<pid>/net/tcp6` | Header only; no entries |
| `/proc/<pid>/net/udp` | Header only; no entries |
| `/proc/<pid>/net/udp6` | Header only; no entries |
| Wildcard listeners | None |
| Unexpected IP sockets | None |

### Socket inventory

There were **zero** TCP or UDP sockets in the namespace during inspection. Consequently, no socket had an address, port, or owning process to list. `ss` reported no socket owner; the SITL process remained alive and its namespace-specific kernel tables were inspected directly.

The test and SITL shared one network namespace with no non-loopback interface or route. No external interface, veth, bridge, default route, or other route appeared in the namespace.

This confirms the SERIAL1 and SERIAL2 `none:` overrides took effect: neither wildcard listener on 5762 or 5763 appeared. SERIAL0 was also disabled, so this run makes no claim about UDP-client SERIAL0 behavior.

## Phase C — SERIAL0 UDP client analysis (not runtime-tested)

The supported SERIAL0 setting remains:

```text
--serial0=udpclient:127.0.0.1:14541
```

The intended later peer is a local UDP receiver such as MAVProxy `udpin:127.0.0.1:14541`. `UARTDriver::_udp_start_client()` creates a UDP socket and calls `connect()` to the configured destination; it does not explicitly bind a wildcard local address. With a loopback destination and no non-loopback route, the expected local route is loopback, but the actual local endpoint has not been measured in this PRD.

This channel is **not traffic-free**. Once active, the MAVLink GCS channel can emit unsolicited heartbeats and scheduled telemetry; `GCS_MAVLINK::update_send()` dispatches deferred messages, and the heartbeat message path calls `send_heartbeat()`. Startup and periodic MAVLink traffic may therefore be transmitted to the configured UDP peer even when no receiver has sent a request. No relay or receiver was present in the PRD9 run, and the UDP-client setting was not started.

SERIAL0, SERIAL1, and SERIAL2 are separate serial-path entries, so source configuration allows SERIAL0 to use `udpclient:127.0.0.1:14541` while SERIAL1 and SERIAL2 use `none:`. This coexistence is supported by source structure but has not been runtime-tested. Any such test requires separate explicit authorization for active MAVLink telemetry, a local passive receiver, and a bounded capture/filter that proves the traffic is confined to the intended loopback destination. It must not include mission requests or a mission runner.

## Cleanup and safety

- SITL PID `640024` was terminated and waited for after inspection.
- The fresh temporary state directory contained only the generated `eeprom.bin`; that file and the empty directory were removed.
- Final process inspection found no ArduCopter, SITL launcher, MAVProxy, `xterm`, or mission runner process.
- No MAVLink relay, probe, receiver, or runner was started.
- No MAVLink packets, heartbeats, mission requests, uploads/downloads, flight-control commands, or physical-aircraft connections were made.
- No host interface or route was added.
- The PRD4 verifier, ArduPilot source, TCS v2.0, and Layer 3 → Layer 4 contract were not modified.
- No files were staged or committed.

## Final status and limitations

**Status: `PASS` for the bounded no-MAVLink configuration.** The custom UDP-RC-disabled build plus explicit `none:` settings for SERIAL0–SERIAL2 produced no TCP/UDP sockets in a loopback-only, route-free namespace. In particular, the SERIAL1/SERIAL2 wildcard listeners observed in PRD8 were absent.

**SERIAL0 UDP-client runtime validation remains outstanding by design.** This report does not establish relay interoperability, local endpoint behavior for the UDP client, heartbeat identity, mission integrity, or PRD5 readiness. Do not start PRD5 automatically.
