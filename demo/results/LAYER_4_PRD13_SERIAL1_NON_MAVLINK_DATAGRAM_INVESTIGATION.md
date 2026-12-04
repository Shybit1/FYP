# PRD13 — SERIAL1 Non-MAVLink Datagram Investigation

**Investigation date:** 2026-11-01
**Classification:** `ROOT_CAUSE_CONFIRMED`
**Confidence:** High (9/10)

## 1. Executive summary

The three PRD12 datagrams containing bytes `30 20` are not console text, malformed MAVLink, or receiver/parser artifacts. They match an explicit startup sequence in `GCS_MAVLINK::init()`:

```cpp
for (uint8_t i=0; i<3; i++) {
    hal.scheduler->delay(1);
    _port->write(0x30);
    _port->write(0x20);
}
```

The source comment identifies the sequence as a SiK-radio bootloader recovery pulse: send `0x30 0x20` at 115200 baud to help a SiK radio stuck in bootloader mode boot normally. In ASCII, those byte values display as `0 `, but this is an intentional UART control sequence, not a textual status message and not a MAVLink frame.

PRD12 configured SERIAL1 as a MAVLink UDP client. `GCS::setup_uarts()` creates a MAVLink backend for that port, and its `init()` call runs the unconditional three-pair sequence on the backend's UART. SITL's UDP UART packetiser intentionally sends non-MAVLink bytes as UDP datagrams, so the sequence reaches the passive receiver before the first heartbeat.

No supported parameter or SITL startup flag to suppress this sequence while retaining MAVLink on the same UART was found in the inspected source. Disabling SERIAL1's MAVLink protocol would avoid the initializer but also remove the required telemetry. No remediation was implemented or runtime-tested.

## 2. PRD12 evidence reviewed

Reviewed:

- [PRD12 test report](./LAYER_4_PRD12_SERIAL1_UDP_TRANSPORT_REPORT.md)
- [PRD12 evidence JSON](./LAYER_4_PRD12_SERIAL1_UDP_TRANSPORT_EVIDENCE.json)
- [PRD11 source investigation](./LAYER_4_PRD11_SERIAL0_STREAM_SEPARATION_REPORT.md)
- [PRD10 SERIAL0 transport report](./LAYER_4_PRD10_SERIAL0_UDP_TRANSPORT_REPORT.md)
- [PRD8 loopback/build report](./LAYER_4_PRD8_LOOPBACK_CONFIGURATION_REPORT.md)

The PRD12 JSON retains raw packet payloads in base64, datagram ordering, timestamps, sizes, and source endpoint. It records the custom binary SHA-256 as `10adc5cb1b37420052b43cb68ff6a919d18d44ad66961c0c63c44d3f2b9c9576`, and compile-command observations showing `AP_RCPROTOCOL_UDP_ENABLED=0` for `AP_RCProtocol.cpp` and `AP_RCProtocol_UDP.cpp`. The corresponding compile database is `/tmp/fyp-prd8-sitl-build/sitl/compile_commands.json`. This build define disables UDP RC input; it does not disable MAVLink GCS initialization or the UART bootloader sequence.

PRD12's capture was received from `127.0.0.1:37007` in the isolated namespace. The three non-MAVLink datagrams were the first three captured records, before the first valid MAVLink frame. Their raw contents are:

| Capture index | Timestamp (+05:30) | Source endpoint | Size | Raw bytes | ASCII rendering |
|---:|---|---|---:|---|---|
| 0 | 2026-11-01 22:55:25.277311 | `127.0.0.1:37007` | 2 | `30 20` | `0 ` |
| 1 | 2026-11-01 22:55:25.277617 | `127.0.0.1:37007` | 2 | `30 20` | `0 ` |
| 2 | 2026-11-01 22:55:25.283282 | `127.0.0.1:37007` | 2 | `30 20` | `0 ` |

The next captured datagram, index 3, arrived at `22:55:26.256499` and began with `fd 09`, a MAVLink 2 frame. The complete capture had 23 datagrams: 20 valid MAVLink frames (19 `HEARTBEAT`, one `TIMESYNC`) and these three non-MAVLink datagrams. Heartbeats had system/component ID `1/1`.

## 3. Source files and functions inspected

- [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L143): `GCS_MAVLINK::init()`, including the exact three-pair write and its SiK-radio rationale at lines 203–225.
- [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L2849): `GCS::setup_uarts()` finds MAVLink serial ports and creates their GCS backends; `create_gcs_mavlink_backend()` calls the backend's `init()`.
- [AP_SerialManager.cpp](../../../ardupilot/libraries/AP_SerialManager/AP_SerialManager.cpp#L47): the fresh-state default for SERIAL1 is MAVLink2. `AP_SerialManager::init()` begins UARTs selected for MAVLink protocols.
- [HAL_SITL_Class.cpp](../../../ardupilot/libraries/AP_HAL_SITL/HAL_SITL_Class.cpp#L93): SITL maps the HAL console to SERIAL0, not SERIAL1.
- [SITL_cmdline.cpp](../../../ardupilot/libraries/AP_HAL_SITL/SITL_cmdline.cpp#L87): documents `--serialN` and `--console`; the SERIAL1 device override is parsed independently of SERIAL0.
- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L139): recognizes the `udpclient` device. [`_udp_start_client()`](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L518) connects the UART socket to the configured endpoint and enables packetisation for GCS builds.
- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L865): `handle_writing_from_writebuffer_to_device()` packetises the UART write buffer and sends each selected portion as one UDP datagram.
- [packetise.cpp](../../../ardupilot/libraries/AP_HAL/utility/packetise.cpp#L13): `mavlink_packetise()` sends a leading non-MAVLink prefix as bytes, otherwise waits for and emits a complete MAVLink frame.
- [UARTDriver.h](../../../ardupilot/libraries/AP_HAL/UARTDriver.h#L88): UART flow-control and option definitions; no option documented there suppresses the GCS initialization pulse.

The exact `0x30` then `0x20` pair occurs in the relevant GCS initialization source at the three-iteration loop; its adjacent comment describes the SiK bootloader purpose. The bootloader pulse code is not guarded by a SITL-specific, UDP-specific, or runtime configuration condition.

## 4. SERIAL1 output-path trace

1. The PRD12 command selected `--serial1=udpclient:127.0.0.1:14541` and disabled SERIAL0 and SERIAL2. The SITL UART driver parses the SERIAL1 device string and connects its UDP socket to the loopback destination.
2. With the fresh-state SERIAL1 protocol defaulting to MAVLink2, `AP_SerialManager` initializes SERIAL1 as a MAVLink UART.
3. `GCS::setup_uarts()` locates the MAVLink protocol instance and calls `create_gcs_mavlink_backend()`.
4. The newly created `GCS_MAVLINK` backend retains the UART reference as `_port`; its `init(instance)` resolves the matching serial protocol state and then executes the unconditional SiK recovery sequence.
5. Each loop iteration writes bytes `0x30` and `0x20` to `_port`. For PRD12, `_port` is SERIAL1's UDP-client UART, so these bytes enter that UART's transmit buffer.
6. The SITL UDP write path calls `mavlink_packetise()`. Since `0x30` is neither MAVLink 1 nor MAVLink 2 start byte, the packetiser returns the non-MAVLink prefix for transmission. `send()` emits it as a UDP datagram to the connected peer.
7. Later, the same backend sends valid MAVLink messages through the UART. The PRD12 capture observed both the three startup pairs and subsequent MAVLink frames from the same source endpoint.

This is a GCS backend initialization sequence that uses the serial transport. It is not `hal.console` output: SITL maps `hal.console` to SERIAL0, while the writes occur through the `GCS_MAVLINK` instance's `_port` for SERIAL1.

## 5. Root-cause determination

**Confirmed root cause:** the three datagrams are the three repetitions of the SiK-radio bootloader recovery sequence in `GCS_MAVLINK::init()`.

Evidence supporting the attribution:

- Source explicitly writes the ordered byte pair `0x30`, `0x20` exactly three times during backend initialization.
- The source comment describes why that pair is sent and the target device behavior.
- PRD12 records exactly three separate two-byte datagrams with exactly that byte pair.
- Those records are the first three capture entries and precede the first MAVLink frame.
- All three came from the connected SERIAL1 UDP source endpoint; the receiver itself only called `recvfrom` and recorded the raw payloads.
- The SERIAL1 MAVLink backend is created in the tested configuration, so its `init()` is on the path to the observed UDP UART.

**Confidence: 9/10.** The byte-for-byte, count, order, and startup-time match is strong source and capture evidence. The test did not use runtime call-stack tracing, and the evidence does not record an exact source revision identifier for the custom binary, so the report does not claim an observed runtime stack frame. These limitations do not provide a plausible competing explanation for the exact triplicate sequence.

The bytes' purpose is a SiK bootloader recovery/kick sequence, not telemetry, MAVLink, or ordinary console/status text. The source comment says the sequence tells a SiK radio stuck in bootloader mode (for example with CTS held) to reset and boot normally. Whether such a radio is actually present at the loopback UDP endpoint is not established; SITL emits the sequence unconditionally for the GCS backend regardless.

## 6. Packet-framing analysis

The UDP-client UART uses `mavlink_packetise()` when GCS support is enabled:

- If the write buffer begins with neither MAVLink 1 (`0xFE`) nor MAVLink 2 (`0xFD`) start byte, the function searches ahead up to 256 bytes for a start byte. It returns the preceding non-MAVLink bytes, or up to the 256-byte limit if there is no marker.
- If the buffer begins with a MAVLink marker, the function reads the advertised payload length and MAVLink 2 signed-frame flag. It waits if the complete frame is not buffered yet, and truncates the send length to one complete frame if additional bytes follow.
- The UART send path passes the selected bytes to one UDP `send()` call. Thus UDP datagrams reflect the packetiser's chosen chunks, not a byte-stream property guaranteed by UDP itself.

Consequences:

- The packetiser is not a general UART-chunk-to-datagram copier for valid MAVLink frames: it attempts to keep each complete frame on one datagram boundary and does not send an incomplete leading MAVLink frame.
- Non-MAVLink data is not filtered. It can be sent in separate datagrams before later MAVLink frames, exactly as observed here.
- The raw evidence shows each of the three bootloader pairs arrived as its own 2-byte UDP datagram. The source loop's 1 ms delays and repeated writes are consistent with these boundaries. The evidence does not timestamp individual UART buffer flushes, so the exact scheduler flush event that created each datagram boundary is not independently recorded.
- The packetiser checks framing/length, not MAVLink checksum validity. PRD12's offline validation separately classified the captured MAVLink frames.

PRD12 stores and classifies each UDP datagram's raw payload. The JSON contains per-datagram offline classifications and decoded message counts but not the parser implementation or its internal stream state. Therefore the exact parser state policy cannot be independently reproduced from the evidence file alone. This limitation does not affect attribution: the receiver's retained raw bytes themselves are `30 20`, and a parser cannot have introduced bytes into that capture.

## 7. Assessment of the five possible explanations

| Explanation | Assessment | Evidence |
|---|---|---|
| Genuine non-MAVLink console output | **No.** The bytes are not emitted by `hal.console`; that HAL pointer is SERIAL0. The source directly identifies a distinct GCS backend UART write. | HAL mapping in `HAL_SITL_Class.cpp`; exact `_port->write()` calls in `GCS_MAVLINK::init()`. |
| Partial or fragmented MAVLink data | **No.** `30 20` contains no MAVLink start byte and matches the explicit UART bootloader sequence. PRD12's other records contain complete valid MAVLink frames. | Raw packet bytes and `mavlink_packetise()` logic. |
| UART packetisation artifact | **Not the origin; it is the delivery mechanism.** Packetisation explains why the non-MAVLink bytes are forwarded as UDP datagrams, not why those bytes exist. | GCS initialization produces the pair; SITL packetiser emits non-MAVLink prefixes. |
| Output from another subsystem | **No competing subsystem is needed or supported by evidence.** The source-level origin is GCS MAVLink backend initialization's SiK recovery sequence. | Exact literal pair and triplicate loop in the active backend initializer. |
| Capture or parsing artifact | **No.** The receiver stores the raw bytes returned by `recvfrom`; parser classification did not create or alter them. | Retained base64 packet payloads decode to `30 20`; receiver source contains no MAVLink parser. |

## 8. Configuration-only remediation options

No configuration-only option was established that both suppresses this initialization sequence and preserves MAVLink telemetry on the same SERIAL1 UART.

| Candidate | Expected effect | Telemetry and isolation | Support and test status |
|---|---|---|---|
| `--serial1=none:` or `SERIAL1_PROTOCOL=None` | Prevents a usable SERIAL1 MAVLink backend/transport, so this initialization sequence would not be emitted over the telemetry endpoint. | Also removes the required SERIAL1 MAVLink telemetry; does not satisfy PRD12. Loopback isolation would remain, but there would be no validated telemetry stream. | The `None` protocol/device handling is present in source. Not tested for PRD13; rejected as a solution because it disables the required channel. |
| Change `SERIAL1_OPTIONS` or flow-control settings | No suppression is supported by the inspected initialization path. The code explicitly disables flow control around the sequence and writes the pair unconditionally for each initialized GCS backend. | MAVLink should remain enabled, but the source gives no basis to expect the bytes to stop. Loopback endpoint is unchanged. | No matching opt-out option was found in inspected `GCS_MAVLINK::init()` or the UART/SerialManager option handling. Untested; not recommended as a fix. |
| Use `--console` or move the HAL console | Does not redirect this sequence: the writes use the GCS backend's `_port`, not `hal.console`. | Does not remove MAVLink and does not prevent the three SERIAL1 writes. | `--console` is a SITL UART/console mode, but no evidence supports it as a suppression setting for this GCS initialization sequence. Untested; not a solution. |
| Move MAVLink to another UART | Each created GCS MAVLink backend runs `GCS_MAVLINK::init()`, so changing the telemetry UART is not supported as a way to avoid the sequence. | Could preserve telemetry on another port, but the same source path may emit the sequence there; additional listeners/endpoints would require separate isolation review. | Source evidence indicates the initialization is backend-wide. Not tested and not recommended as a fix. |
| Receiver-side filtering | Could hide the bytes from a downstream application while retaining later MAVLink frames. | Does not prevent the bytes from reaching the UDP receiver and therefore cannot meet a clean transport-stream acceptance criterion. It also risks discarding evidence unless raw capture is preserved. | Not a transport remediation; not tested or proposed for implementation. |

The inspected source contains no runtime parameter or SITL command-line option controlling the bootloader pulse. A future source change might make the sequence conditional for transports that cannot connect to SiK radios, but source modification is outside PRD13 authorization and is not proposed here.

## 9. Remaining uncertainties and missing evidence

- No runtime function tracing was performed, by design. Attribution is based on the exact source sequence and exact repeated raw payload signature.
- The PRD12 evidence records binary SHA-256 and compile-command defines, but not a source commit identifier proving the precise checked-out ArduPilot revision used to build that binary.
- UART buffer flush timestamps are not retained, so why the scheduler produced one two-byte UDP datagram per loop iteration is inferred from packetiser behavior and observed boundaries rather than directly traced.
- The PRD12 offline parser implementation/state is not stored; only dialect, classifications, message counts, and raw datagrams are retained.
- No SiK radio or bootloader was connected to the SITL UDP endpoint. The intended hardware meaning comes from the source comment; no receiver-side radio effect was tested.
- No configuration-only suppression preserving telemetry was found in the inspected source. Absence of such a control is bounded to the source/settings inspected here, not a claim about every ArduPilot release or external downstream patch.

## 10. Recommended next step

Review this root-cause finding and decide whether the project permits a separately scoped remediation investigation. If a clean SERIAL1 UDP stream remains mandatory, the next authorized task should identify a supported upstream/configuration mechanism or explicitly authorize a narrowly scoped source change to avoid sending the SiK bootloader sequence on this SITL UDP-client path. Any subsequent runtime test requires its own approval and must retain the existing isolation and passive-receiver constraints.

## 11. Execution boundary confirmation

This PRD was completed by source/evidence inspection only. No SITL or other runtime process was started; no socket or packet test was run; no new network traffic or MAVLink connection was made; no ArduPilot source, verifier, contracts, or binaries were changed or rebuilt; and no flight or mission commands were issued. Existing staged, unstaged, and untracked work was preserved. No files were staged or committed.
