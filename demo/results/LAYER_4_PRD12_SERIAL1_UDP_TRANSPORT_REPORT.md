# PRD12 — SERIAL1 Loopback UDP Transport Validation

**Test window:** 2026-11-01 22:55:25.085856–22:55:40.345295 +05:30
**Outcome:** **FAIL** — three non-MAVLink datagrams contaminated the SERIAL1 stream.

## Summary

The existing custom ArduCopter SITL binary delivered valid MAVLink telemetry to a passive receiver at `127.0.0.1:14541` over the requested SERIAL1 UDP-client configuration. The 15.006-second harness observation captured 23 datagrams: 20 valid MAVLink frames (19 heartbeats and one `TIMESYNC`) and three non-MAVLink ASCII datagrams. Each non-MAVLink payload was exactly `0 ` (two bytes).

The configuration therefore did not satisfy the requirement for a clean MAVLink-only SERIAL1 stream. This run does not establish the exact source call that emitted those bytes. It does establish that moving the configured endpoint to SERIAL1 did not eliminate all non-MAVLink data. The PRD11 configuration-only candidate is supported as a source/configuration possibility, but this runtime result falsifies the expectation that it would produce a clean stream under this test.

The isolation and telemetry portions passed: SITL and receiver shared an unprivileged user/network namespace with loopback only, no routes, no unexpected sockets, and no observed receiver transmissions. The overall result remains **FAIL**, not PASS.

## Preconditions and build identity

- Reviewed the PRD11 investigation report and its SERIAL1 configuration candidate.
- The custom binary existed and matched the previously recorded PRD11 identity:
  - `/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter`
  - SHA-256: `10adc5cb1b37420052b43cb68ff6a919d18d44ad66961c0c63c44d3f2b9c9576`
  - Size: 5,830,488 bytes.
- Compile-command metadata confirmed `-DAP_RCPROTOCOL_UDP_ENABLED=0` for both `AP_RCProtocol.cpp` and `AP_RCProtocol_UDP.cpp`.
- No rebuild was performed.
- The original binary remained separately identified as `/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter`, SHA-256 `6960bff24f6a9ba5b84bd7f49befa15c32f7b2228af19f74dd88df1550344dfd`.
- No conflicting test process was observed before startup.
- The PRD4 verifier fingerprint before and after the test was the same: `6c5551719c4c13a2bc555c520dfceeb855c0985de54a2b866c9e97e20a939f12`. Its repository status was already untracked (`?? CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp`); it was not edited.
- No files were staged or committed as part of this test. At final inspection, the worktree contained staged paths; this run did not alter the index.

## SITL command

The exact argument vector was:

```text
/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter
--model +
--speedup 1
--slave 0
--sim-address=127.0.0.1
-I0
--serial0=none:
--serial1=udpclient:127.0.0.1:14541
--serial2=none:
```

SITL PID: `712539`. Its working directory was the fresh temporary state directory `/tmp/fyp-prd12-state-wrw25pfp/sitl-state`.

## Namespace and network isolation

SITL, receiver, and runner all reported the same network namespace: `net:[4026532769]`.

Before and during the test, the only interface was loopback:

```text
lo               UNKNOWN        127.0.0.1/8 ::1/128
```

IPv4 and IPv6 route inventories were empty both before and during observation. The socket inventory contained no IPv6 sockets. Thirty socket snapshots were recorded; none reported a violation.

## Receiver and socket inventory

The passive receiver used a Python UDP socket bound exclusively to `127.0.0.1:14541` (PID `712535`). It only called `recvfrom`, recorded timestamp/source/size/base64 payload, and did not use a MAVLink library. The exact launcher argument vector, in order, was:

```text
/usr/bin/strace
-qq
-e
trace=sendto,sendmsg,sendmmsg
-o
/tmp/fyp-prd12-state-wrw25pfp/receiver-send-syscalls.log
python3
-u
-c
[the exact Python source shown below, passed as one argument]
/tmp/fyp-prd12-state-wrw25pfp/capture.jsonl
/tmp/fyp-prd12-state-wrw25pfp/receiver-result.json
```

The `-c` argument was exactly:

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
print(json.dumps({"ready": True, "pid": os.getpid(), "bound_address": "127.0.0.1", "bound_port": 14541}), flush=True)
started = time.monotonic()
count = 0
with open(capture_path, "w", encoding="utf-8") as capture:
    while not stopping and count < 512 and time.monotonic() - started < 15.0:
        sock.settimeout(0.25)
        try:
            data, source = sock.recvfrom(65535)
        except socket.timeout:
            continue
        record = {
            "timestamp": dt.datetime.now().astimezone().isoformat(),
            "source_address": source[0],
            "source_port": source[1],
            "packet_size_bytes": len(data),
            "payload_base64": base64.b64encode(data).decode("ascii")
        }
        capture.write(json.dumps(record) + "\n")
        capture.flush()
        count += 1
sock.close()
with open(result_path, "w", encoding="utf-8") as result:
    json.dump({"packet_count": count, "observation_duration_s": time.monotonic() - started}, result)
```

The exact command vector, source, and raw packet data are also retained in the evidence JSON under `receiver.command`, `receiver.implementation`, and `receiver.packets`.

The receiver ran under `strace` monitoring `sendto`, `sendmsg`, and `sendmmsg`. Zero such transmit syscalls were observed; the trace was empty.

The complete TCP/UDP tables and ownership data for all 30 snapshots are in the evidence JSON. The only observed sockets were:

| Protocol/state | Local endpoint | Peer | Owner | Interpretation |
|---|---|---|---|---|
| UDP `UNCONN` | `127.0.0.1:14541` | `0.0.0.0:*` | Receiver PID `712535` | Receiver bound only to loopback; the peer field is the unconnected socket's unspecified remote peer, not a wildcard local bind. |
| UDP `ESTAB` | `127.0.0.1:37007` | `127.0.0.1:14541` | ArduCopter PID `712539` | SITL's connected UDP-client endpoint to the receiver. |

No TCP listeners, wildcard local binds, unexpected external-facing sockets, IPv6 sockets, UDP RC-input socket on port 5501, or additional serial sockets were observed.

## Capture and offline MAVLink validation

- Harness observation duration: **15.006 seconds**; configured limit: 15 seconds.
- Receiver-reported loop duration: **15.089 seconds**, 89 ms longer than its configured 15.0-second loop limit. The precise reason for this timing difference is not established by the retained evidence.
- Packet limit: 512; captured datagrams: **23**.
- Every datagram originated from `127.0.0.1:37007`.
- Valid MAVLink frames: **20** (`HEARTBEAT`: 19; `TIMESYNC`: 1).
- Heartbeat identity: system ID **1**, component ID **1**, matching the expected SITL IDs.
- Non-MAVLink datagrams: **3**. Offline classification of each retained raw payload:

| Capture index | Timestamp (+05:30) | Source | Size | Decoded payload | Classification |
|---:|---|---|---:|---|---|
| 0 | 2026-11-01 22:55:25.277311 | `127.0.0.1:37007` | 2 bytes | `0 ` | Non-MAVLink ASCII payload |
| 1 | 2026-11-01 22:55:25.277617 | `127.0.0.1:37007` | 2 bytes | `0 ` | Non-MAVLink ASCII payload |
| 2 | 2026-11-01 22:55:25.283282 | `127.0.0.1:37007` | 2 bytes | `0 ` | Non-MAVLink ASCII payload |

The payloads are consistent with the `0 ` ASCII datagrams retained in PRD10, but the available PRD12 evidence does not attribute these three packets to a specific source function. No claim is made that their exact origin or purpose has been established. Their presence is sufficient to fail the no-non-MAVLink-datagrams acceptance condition.

## Prohibited activity and cleanup

- No MAVProxy, mission runner, Layer 4 adapter, or command-producing peer was started.
- No MAVLink commands, mission requests/uploads/downloads, parameter writes, arming, mode changes, movement, actuator commands, or physical-aircraft connections were used.
- Receiver transmit syscalls observed: **0**.
- SITL exit status: **0**.
- Receiver exit status: **0**.
- The PRD12 temporary run directory and SITL state were removed.
- The custom binary and PRD4 verifier were not modified.

## Final decision and limitations

**FAIL.** SITL started with the intended SERIAL1 UDP-client configuration and valid loopback MAVLink heartbeats were received, but three non-MAVLink ASCII datagrams contaminated the stream. The clean-stream criterion is not met.

This bounded telemetry test does not validate MAVProxy compatibility, mission upload/read-back, mission execution, controller tracking, physical-aircraft safety, or flight readiness. The captured evidence and packet payloads are preserved in [the PRD12 evidence JSON](./LAYER_4_PRD12_SERIAL1_UDP_TRANSPORT_EVIDENCE.json). No PRD5 or mission-verification activity was started.
