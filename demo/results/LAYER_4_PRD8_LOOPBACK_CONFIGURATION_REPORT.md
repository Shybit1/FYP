# PRD 8 — Loopback-Only SITL Configuration Validation

**Assessment timestamp:** 2026-10-31T22:48:28+05:30
**Overall result:** `FAIL` — custom UDP-RC-disabled build passed, but the bounded runtime socket check still found wildcard listeners. The exact loopback UDP SERIAL0 path was not started because it could emit MAVLink telemetry, which PRD 8 prohibits.

## Summary

The proposed build define is supported and was validated in a separate Waf output directory. ArduCopter compiled successfully with `AP_RCPROTOCOL_UDP_ENABLED=0`; the existing `/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter` binary was not overwritten. In the bounded run, the custom binary did not create the UDP RC-input socket on port 5501.

The no-MAVLink runtime check explicitly disabled SERIAL0 with `--serial0=none:`. It still found ArduCopter-owned wildcard TCP listeners on ports **5762** and **5763**, corresponding to the default SERIAL1 and SERIAL2 paths. Per PRD 8, the test was stopped after this unexpected wildcard finding. The intended UDP-client SERIAL0 configuration was confirmed in source, but not launched: an active MAVLink serial channel could emit telemetry, contrary to the no-MAVLink-traffic restriction.

Thus, the build configuration portion passed, but the requested loopback-only SITL runtime configuration is **not validated and does not pass**. Do not proceed to PRD5 based on this result.

## Build configuration and result

The ArduPilot Waf configure option accepts a C++ preprocessor definition. The separate build was configured and built with:

```bash
cd /home/shreevidya-n/ardupilot
./waf configure --board sitl \
  --out=/tmp/fyp-prd8-sitl-build \
  --define=AP_RCPROTOCOL_UDP_ENABLED=0
./waf --out=/tmp/fyp-prd8-sitl-build copter -j2
```

**Result:** both commands completed successfully. The resulting executable is:

`/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter`

The generated `compile_commands.json` contains `-DAP_RCPROTOCOL_UDP_ENABLED=0` for both `AP_RCProtocol.cpp` and `AP_RCProtocol_UDP.cpp`. In the source, this macro guards creation/polling of the UDP RC backend; it does not disable MAVLink GCS channels or other RC protocol backends. UDP packet RC-input support is intentionally absent from this test binary.

The original binary remained at 5,831,072 bytes, timestamp `2026-10-29 08:19:22 +0530`, inode `1745358`. The separate custom binary is 5,830,488 bytes, timestamp `2026-10-31 22:46:55 +0530`, inode `74019`. ArduPilot's source worktree reported no changes.

## SERIAL0 configuration

ArduPilot's supported serial-device parser accepts `udpclient:<address>:<port>`. The intended loopback configuration is:

```text
--serial0=udpclient:127.0.0.1:14541
```

This makes SERIAL0 an outbound UDP client to `127.0.0.1:14541`, rather than the default `tcp:0:wait` listener. The project's documented eventual local peer is a MAVProxy UDP input at `127.0.0.1:14541` (`udpin:127.0.0.1:14541`). That relay was **not** started.

Source inspection shows the UDP client uses `connect()` with the supplied destination and does not explicitly bind a wildcard local address. The local endpoint and actual packet behavior were not runtime-validated here. Starting this channel for runtime inspection could transmit MAVLink telemetry, so it was deliberately not done under PRD 8's prohibition.

The bounded runtime command used `--serial0=none:` to avoid creating a MAVLink channel or emitting MAVLink traffic. Therefore this run does not satisfy the SERIAL0-specific acceptance item.

## Bounded SITL validation

The custom binary was started directly inside an unprivileged user+network namespace with a fresh temporary working/state directory. Only loopback was brought up. No `sim_vehicle.py` launcher, MAVProxy relay, probe, runner, MAVLink client, or other peer was started.

Equivalent SITL arguments:

```text
/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter
  --model + --speedup 1 --slave 0 --sim-address=127.0.0.1
  -I0 --serial0=none:
```

Observed at `2026-10-31T22:47:51+05:30`:

- Runner/test namespace: `net:[4026532768]`; SITL PID `635749` had the same namespace identity.
- `ip -brief link`: only `lo`, up.
- `ip route show`: empty.
- `ip -6 route show`: empty.
- `ss -H -tanup` and `/proc/<pid>/net/{tcp,tcp6,udp,udp6}` showed two sockets, both owned by `arducopter`; no UDP or IPv6 sockets were listed.

### Complete observed TCP/UDP socket inventory

| Protocol | Local address | Port | Socket role | Owner |
|---|---:|---:|---|---|
| TCP | `0.0.0.0` | 5762 | Listening; default SERIAL1 path `tcp:2` | `arducopter`, PID 635749 |
| TCP | `0.0.0.0` | 5763 | Listening; default SERIAL2 path `tcp:3` | `arducopter`, PID 635749 |

No TCP listener on 5760 appeared because this bounded run selected `--serial0=none:`. No UDP RC-input socket on 5501 appeared, consistent with the custom build define. The two wildcard listeners were unexpected for the requested loopback-only result. SITL was stopped immediately after inspection; no connection was made to either listener.

## Source findings

- [SITL_State.h](../../../ardupilot/libraries/AP_HAL_SITL/SITL_State.h) sets default serial paths to `tcp:0:wait`, `tcp:2`, and `tcp:3` for SERIAL0–SERIAL2.
- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp) parses `tcp`, `tcpclient`, `udpclient`, and `none` serial-device forms. Its TCP listener binds a zero-initialized IPv4 address; the UDP-client path connects to its configured destination.
- [AP_RCProtocol_config.h](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol_config.h) defaults `AP_RCPROTOCOL_UDP_ENABLED` on for SITL unless overridden. [AP_RCProtocol.cpp](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol.cpp) and [AP_RCProtocol_UDP.cpp](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol_UDP.cpp) use that macro to register and implement the UDP RC-input backend; the latter binds `0.0.0.0:<rc-in-port>`.
- The existing [PRD4 verifier](../../CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp) was not changed. Its namespace-scoped wildcard acceptance was not used as an exception; this PRD's requested loopback-only policy is stricter.

## Cleanup and safety

- SITL PID `635749` was terminated and waited for after inspection.
- Final process inspection found no ArduCopter, SITL launcher, MAVProxy, or `xterm` process.
- The temporary SITL state contained only the test-created `eeprom.bin`; that file and its empty temporary directory were removed.
- The custom build output remains at `/tmp/fyp-prd8-sitl-build` for inspection. The original build was preserved.
- No MAVLink packets, mission requests, uploads/downloads, flight-control commands, or physical-aircraft connections were made.
- No host interfaces/routes were added. The host network namespace remained unchanged.
- No ArduPilot source, PRD4 verifier, TCS v2.0, or Layer 3 → Layer 4 contract was modified.
- No files were staged or committed.

## Remaining limitations and decision

1. The validated test build disables UDP RC input, which is not the UDP MAVLink channel and did not disable the other default serial listeners.
2. The default SERIAL1/SERIAL2 TCP listeners must be disabled or otherwise explicitly constrained for a loopback-only runtime. No second startup was attempted after the unexpected wildcard sockets appeared.
3. The exact SERIAL0 UDP-client mode has not been runtime-tested because doing so with an active MAVLink channel could violate the explicit no-MAVLink-traffic constraint.
4. No telemetry relay compatibility, heartbeat, mission retrieval, or PRD4 live verification was tested.

**Decision: `FAIL` for the tested runtime socket configuration; `BLOCKED` for full loopback UDP SERIAL0 validation under the no-MAVLink-traffic boundary.** The PRD4 verifier remains unchanged. Do not begin PRD5 automatically.
