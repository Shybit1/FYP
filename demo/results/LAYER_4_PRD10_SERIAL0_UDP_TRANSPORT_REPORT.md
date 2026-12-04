# PRD 10 — SERIAL0 Loopback UDP Transport Validation

**Assessment timestamp:** 2026-11-01T22:07:53+05:30
**Overall result:** `FAIL` — loopback transport and MAVLink telemetry were observed, but startup console bytes were also sent through SERIAL0 and did not validate as MAVLink frames.

## Summary

The PRD8 custom ArduCopter binary started in a fresh unprivileged user+network namespace with only loopback and no routes. SERIAL0 opened a connected UDP socket from `127.0.0.1:43612` to `127.0.0.1:14541`; SERIAL1 and SERIAL2 were disabled. The passive receiver bound only to `127.0.0.1:14541`.

During the fixed 12-second observation window, the receiver captured 25 datagrams (504 bytes), all from `127.0.0.1:43612`. Offline pymavlink parsing validated 16 MAVLink frames: 15 `HEARTBEAT` messages and one `TIMESYNC` message. All heartbeats identified system/component `1/1`, as expected for SITL instance 0.

Nine other datagrams (164 bytes) were ASCII console output, not MAVLink frames. ArduPilot's SITL HAL maps its console to SERIAL0, so this is consistent with the observed startup and initialization diagnostics. These bytes were preserved and classified in the JSON evidence rather than discarded. Since the PRD's PASS criteria require the received packets to validate as MAVLink telemetry, the mixed stream does not meet full acceptance. The result is therefore `FAIL`, even though the intended MAVLink telemetry was delivered and validated.

No wildcard local bind, TCP socket, IPv6 socket, UDP RC-input socket on port 5501, or SERIAL1/SERIAL2 listener was observed. The receiver made no network-send syscall. The PRD4 verifier and ArduPilot source were unchanged.

## Preconditions and binary fingerprints

- PRD8 report reviewed: [LAYER_4_PRD8_LOOPBACK_CONFIGURATION_REPORT.md](./LAYER_4_PRD8_LOOPBACK_CONFIGURATION_REPORT.md).
- PRD9 report reviewed: [LAYER_4_PRD9_SERIAL_ISOLATION_REPORT.md](./LAYER_4_PRD9_SERIAL_ISOLATION_REPORT.md).
- PRD4 verifier inspected: [sitl_network_safety.cpp](../../CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp). Its hash was unchanged before and after the test. The test did not rely on its namespace-scoped wildcard allowance; the PRD10 socket inventory independently required loopback local addresses.
- No conflicting SITL, MAVProxy, xterm, mission-runner, or receiver process was found before the run.
- Unprivileged user+network namespace creation succeeded.
- The custom binary remained at `/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter`, size 5,830,488 bytes, inode 74019, SHA-256 `10adc5cb1b37420052b43cb68ff6a919d18d44ad66961c0c63c44d3f2b9c9576`.
- Its existing `compile_commands.json` contains `-DAP_RCPROTOCOL_UDP_ENABLED=0` for both `AP_RCProtocol.cpp` and `AP_RCProtocol_UDP.cpp`. The binary's size, timestamp, and inode matched the PRD9 record; it was not rebuilt.
- The original binary remained unchanged: `/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter`, 5,831,072 bytes, inode 1745358, SHA-256 `6960bff24f6a9ba5b84bd7f49befa15c32f7b2228af19f74dd88df1550344dfd`.

## Exact SITL configuration

The binary was launched directly, with no `sim_vehicle.py`, MAVProxy, relay, mission runner, or other peer:

```text
/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter
  --model + --speedup 1 --slave 0 --sim-address=127.0.0.1 -I0
  --serial0=udpclient:127.0.0.1:14541
  --serial1=none:
  --serial2=none:
```

The process used a fresh temporary working/state directory. Before it started, the test brought up only `lo`; it added no interface, route, or gateway.

## Passive receiver implementation and command

The receiver was a plain Python UDP socket under `strace`. It binds only the requested IPv4 loopback endpoint, calls only `recvfrom` on that socket, writes captured datagrams to a local temporary JSONL file, and exits on the fixed 12-second test stop or a 256-packet cap. It contains no MAVLink library, response path, or socket-send call.

```python
import base64, datetime as dt, json, os, signal, socket, sys, time
capture_path, result_path = sys.argv[1:3]
stopping = False
def stop(signum, frame):
    global stopping
    stopping = True
signal.signal(signal.SIGTERM, stop)
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.bind(("127.0.0.1", 14541))
started = time.monotonic()
print(json.dumps({"ready": True, "pid": os.getpid(), "bound_address": "127.0.0.1", "bound_port": 14541}), flush=True)
count = 0
with open(capture_path, "w", encoding="utf-8") as capture:
    while not stopping and count < 256:
        sock.settimeout(0.25)
        try:
            data, source = sock.recvfrom(65535)
        except socket.timeout:
            continue
        capture.write(json.dumps({
            "timestamp": dt.datetime.now().astimezone().isoformat(),
            "source_address": source[0],
            "source_port": source[1],
            "packet_size_bytes": len(data),
            "payload_base64": base64.b64encode(data).decode("ascii")
        }) + "\n")
        capture.flush()
        count += 1
sock.close()
with open(result_path, "w", encoding="utf-8") as result:
    json.dump({"packet_count": count, "observation_duration_s": time.monotonic() - started}, result)
```

The receiver command was:

```text
/usr/bin/strace -qq -e trace=sendto,sendmsg,sendmmsg
  -o /tmp/fyp-prd10-state-l4dzpl3z/receiver-send-syscalls.log
  python3 -u -c '<exact implementation above>'
  /tmp/fyp-prd10-state-l4dzpl3z/packets.jsonl
  /tmp/fyp-prd10-state-l4dzpl3z/receiver-result.json
```

The exact command argument array and receiver source are also stored in the machine-readable evidence. The syscall trace recorded zero `sendto`, `sendmsg`, or `sendmmsg` calls by the receiver.

## Namespace and socket evidence

Observed at `2026-11-01T22:07:40.880300+05:30` through `2026-11-01T22:07:53.159618+05:30`:

| Evidence | Observation |
|---|---|
| Test namespace | `net:[4026532768]` |
| SITL PID / process | `708393` / `arducopter` |
| Receiver PID / process | `708389` / `python3` |
| Namespace identity | Test, SITL, and receiver all shared `net:[4026532768]` |
| Interfaces | Only `lo` (`127.0.0.1/8`, `::1/128`); brought up before test |
| IPv4 routes | Empty |
| IPv6 routes | Empty |
| Observation duration | 12.002 seconds |
| Socket snapshots | 24; every snapshot passed the local-address and owner checks |

The repeated complete inventory contained exactly these two UDP sockets:

| Owner | Local endpoint | Peer | Result |
|---|---|---|---|
| `python3`, PID 708389 | `127.0.0.1:14541` | Unconnected receive socket | Expected receiver bind |
| `arducopter`, PID 708393 | `127.0.0.1:43612` | `127.0.0.1:14541` | Expected connected SERIAL0 client |

No TCP sockets, IPv6 sockets, wildcard local binds, port 5501 socket, or SERIAL1/SERIAL2 listeners on ports 5762/5763 appeared. The `0.0.0.0:*` shown in `ss` was only the peer placeholder for the unconnected receiver socket; its local bind was `127.0.0.1:14541`.

## Captured datagrams and offline MAVLink validation

| Classification | Datagrams | Bytes | Offline result |
|---|---:|---:|---|
| Valid MAVLink | 16 | 340 | 15 `HEARTBEAT` + 1 `TIMESYNC`; CRC-valid in pymavlink v2.0 ArduPilotMega dialect |
| ASCII startup/initialization console output | 9 | 164 | Not MAVLink; preserved in evidence |
| **Total** | **25** | **504** | All sourced from `127.0.0.1:43612` |

The heartbeat system/component identifiers were `1/1`, matching the expected SITL identity. The captured non-MAVLink bytes included ArduCopter boot/EEPROM messages, logger initialization text, and gyro initialization output. Source inspection corroborates the path: [HAL_SITL_Class.cpp](../../../ardupilot/libraries/AP_HAL_SITL/HAL_SITL_Class.cpp#L93) assigns `sitlSerial0Driver` as `hal.console`; [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L508) configures the UDP client, and its write path sends queued serial bytes through the connected socket. Initialization output includes [Parameters.cpp](../../../ardupilot/libraries/AP_Vehicle/Parameters.cpp#L14), [AP_Logger_File.cpp](../../../ardupilot/libraries/AP_Logger/AP_Logger_File.cpp#L95), and [AP_InertialSensor.cpp](../../../ardupilot/libraries/AP_InertialSensor/AP_InertialSensor.cpp#L1745).

The receiver did not filter these bytes. They are expected ArduPilot console output on the shared SERIAL0 channel, not an external-network leak or a command from the receiver. Nonetheless, not every datagram was MAVLink telemetry. Under the strict PRD10 PASS criteria, the mixed stream prevents a PASS result.

## Safety and cleanup

- No MAVProxy, relay, mission runner, Layer 4 adapter, or command-capable MAVLink client was started.
- No mission request/upload/download, arming, mode change, movement, actuator, parameter-write, or physical-aircraft command was sent.
- The receiver's send-syscall trace contained no packet-send syscall.
- SITL and receiver were stopped and exited with status `0`.
- The temporary test/state directory and captured scratch files were removed after their packet data was embedded in the evidence JSON.
- The unshared network namespace ended with the test process.
- Final process inspection found no ArduCopter, SITL launcher, MAVProxy, xterm, mission runner, or PRD10 receiver/trace process.
- The original SITL binary, custom SITL binary, ArduPilot source, and PRD4 verifier were not modified. No file was staged or committed.

Two preliminary harness attempts were also recorded in the JSON: the first stopped before SITL startup due to an incorrect namespace-symlink read; the second captured traffic but its receiver timeout expired just before a final socket check. The final run corrected both issues and is the evidence summarized above.

## Final status and limitation

**Overall status: `FAIL` against full PRD10 acceptance.** The intended SERIAL0 loopback UDP transport worked and CRC-valid MAVLink telemetry, including the expected heartbeat, reached the passive receiver. However, the same channel also carried nine non-MAVLink startup/initialization console datagrams. The full acceptance criterion that the received stream be validated as MAVLink telemetry was therefore not met.

This result does not indicate an isolation failure: all observed local socket binds and routes satisfied the loopback-only constraints. It does mean SERIAL0 is not a MAVLink-only datagram stream from process startup under this configuration. No configuration change, verifier change, or PRD5 activity was attempted. Mission upload/retrieval, mission execution, and flight behavior remain untested.
