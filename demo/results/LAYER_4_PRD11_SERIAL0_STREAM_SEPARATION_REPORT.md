# PRD 11 — SERIAL0 Console and MAVLink Stream Separation Investigation

**Assessment timestamp:** 2026-11-01T22:13:26+05:30
**Final status:** `PASS` — source evidence establishes a supported configuration-only separation candidate. Runtime validation is not authorized by this PRD and remains outstanding.

## Executive summary

PRD10's nine non-MAVLink datagrams are retained in the evidence JSON and are ASCII console output from ArduCopter startup/initialization. The source explains why they share the UDP destination with MAVLink: in SITL, `hal.console` and SERIAL0 refer to the same `UARTDriver` object. `--serial0=udpclient:...` configures that driver's output socket. Both `hal.console->printf()` and the GCS MAVLink channel eventually write into that same driver's transmit buffer.

The UDP packetiser does not filter console text. If its buffer begins with non-MAVLink data, it deliberately emits those bytes as a UDP datagram, looking ahead for a MAVLink frame marker. This matches the interleaved text and valid MAVLink frames in PRD10.

The source-supported configuration-only candidate is:

```text
--serial0=none:
--serial1=udpclient:127.0.0.1:14541
--serial2=none:
```

In the fresh-state ArduCopter build investigated, SERIAL1's protocol default is MAVLink2. The HAL console pointer remains SERIAL0, whose `none:` device path leaves it disconnected and without transmit space; its console writes therefore have no UDP transport. GCS configures a distinct MAVLink backend for SERIAL1, whose UDP client is directed to loopback. SERIAL1 and SERIAL2 device paths are independently configurable through the existing SITL `--serialN` arguments.

This is supported by source structure and configuration defaults, not by a new runtime test. It is a candidate for separate review and explicit authorization before implementation/validation. This report does not start SITL, a receiver, MAVProxy, or any MAVLink connection.

## PRD10 evidence reviewed

Reviewed [the PRD10 report](./LAYER_4_PRD10_SERIAL0_UDP_TRANSPORT_REPORT.md) and [machine-readable evidence](./LAYER_4_PRD10_SERIAL0_UDP_TRANSPORT_EVIDENCE.json). The report records 25 received datagrams (504 bytes), all from `127.0.0.1:43612` to the receiver at `127.0.0.1:14541`. Offline parsing recorded 16 valid MAVLink frames: 15 heartbeats from system/component `1/1` and one `TIMESYNC` message. Nine datagrams (164 bytes) were not MAVLink.

The evidence retains each payload as base64, along with timestamp, source address/port, packet length, ordering, and offline classification. Decoding the nine non-MAVLink payloads shows ASCII:

| Packet(s) | Retained content / classification |
|---|---|
| 0 | Boot banner, free RAM, boot progress, EEPROM erase message |
| 1–3 | Three separate `0 ` datagrams; ASCII, exact originating print call not established |
| 4 | `AP_Logger_File: buffer size=204800` |
| 11 | `Init Gyro` |
| 12, 14 | `*` progress characters |
| 16 | Newline |

The payloads are consistent with console output, rather than a second binary protocol. The output source is identifiable at the UART/console-channel level; not every individual print has a unique source attribution from this evidence. In particular, the `0 ` datagrams are not attributed to a specific function here.

## Source files and call paths inspected

- [HAL_SITL_Class.cpp](../../../ardupilot/libraries/AP_HAL_SITL/HAL_SITL_Class.cpp#L93): constructs the SITL HAL with `sitlSerial0Driver` as both SERIAL0 and the HAL console.
- [SITL_State.h](../../../ardupilot/libraries/AP_HAL_SITL/SITL_State.h#L23): declares independent serial device paths; defaults SERIAL0–2 to TCP devices.
- [SITL_cmdline.cpp](../../../ardupilot/libraries/AP_HAL_SITL/SITL_cmdline.cpp#L87): documents `--console` and per-port `--serialN` options; [argument handling](../../../ardupilot/libraries/AP_HAL_SITL/SITL_cmdline.cpp#L440) assigns each serial override to its corresponding device path.
- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L57): `_begin()` parses each port's device path, including `udpclient` and `none`; [UDP client setup](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L508) connects its socket to the configured endpoint.
- [AP_SerialManager.cpp](../../../ardupilot/libraries/AP_SerialManager/AP_SerialManager.cpp#L37): defaults SERIAL0 and SERIAL1 protocols to MAVLink2 unless overridden at build/parameter level; [console initialization](../../../ardupilot/libraries/AP_SerialManager/AP_SerialManager.cpp#L413) begins `hal.serial(0)`.
- [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L136): stores the selected UART in the GCS backend; [`GCS::setup_console()`](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L2810) and [`GCS::setup_uarts()`](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L2849) create MAVLink backends from SerialManager protocol instances.
- [GCS_MAVLink.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_MAVLink.cpp#L149): writes serialized MAVLink bytes through the channel's UART.
- [AP_HAL/UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL/UARTDriver.cpp#L86): generic UART `write()` dispatches to the platform driver's `_write()`.
- [packetise.cpp](../../../ardupilot/libraries/AP_HAL/utility/packetise.cpp#L13): keeps MAVLink frames on UDP packet boundaries but explicitly sends non-MAVLink bytes before a frame (or up to 256 bytes without a marker).
- [AP_Vehicle.cpp](../../../ardupilot/libraries/AP_Vehicle/AP_Vehicle.cpp#L314), [Parameters.cpp](../../../ardupilot/libraries/AP_Vehicle/Parameters.cpp#L8), [AP_Logger_File.cpp](../../../ardupilot/libraries/AP_Logger/AP_Logger_File.cpp#L95), and [AP_InertialSensor.cpp](../../../ardupilot/libraries/AP_InertialSensor/AP_InertialSensor.cpp#L1745): representative startup and initialization console-output sources.
- [HAL.h](../../../ardupilot/libraries/AP_HAL/HAL.h#L158): defines the scope of `HAL_CONSOLE_DISABLED`.

### Console output path

1. `HAL_SITL::HAL_SITL()` passes `&sitlSerial0Driver` as the HAL console pointer and as serial-array entry 0.
2. `AP_Vehicle::setup()` calls `AP_SerialManager::init_console()`, which invokes `hal.serial(0)->begin(...)`.
3. `hal.console->printf()` ultimately invokes the generic UART `write()` and SITL driver's `_write()` on that same serial0 object.
4. With `--serial0=udpclient:127.0.0.1:14541`, `_begin()` configures the object as a UDP client. The driver's packetiser handles its entire write buffer, including bytes originating from console writes.
5. `mavlink_packetise()` is framing logic, not a console filter: for non-MAVLink data at the buffer head it returns those bytes to be sent, stopping before a later MAVLink marker or after the 256-byte non-MAVLink limit.

Representative observed console call sites:

- `AP_Vehicle::setup()` emits the `Init ArduCopter` banner and free-memory line through `DEV_PRINTF`.
- `AP_Vehicle::load_parameters()` writes the EEPROM-change messages directly with `hal.console->printf()`.
- `AP_Logger_File` emits its buffer-size diagnostic through `DEV_PRINTF`.
- `AP_InertialSensor` emits `Init Gyro` and calibration progress characters through `DEV_PRINTF`.
- The isolated `0 ` progress datagrams are confirmed as ASCII console-channel bytes by the capture, but their exact print call was not established.

### MAVLink output path

The GCS backend retains an `AP_HAL::UARTDriver*` selected by `AP_SerialManager`. Encoded MAVLink channel data is sent using that UART's `write()`. Periodic messages, including heartbeat, are emitted by `GCS_MAVLINK::update_send()` and `send_heartbeat()`. In PRD10, SERIAL0 was the configured MAVLink transport, so these GCS writes and console writes converged on `sitlSerial0Driver`; the packet capture directly observed both kinds of payload from the same UDP source endpoint.

They are distinct logical producers, but this SITL configuration does not provide separate physical/logical output queues for console and MAVLink on SERIAL0.

## Configuration feasibility and candidate ranking

| Rank / option | Mechanism and source evidence | Console effect | MAVLink / UDP effect | Wildcard and isolation impact | Assessment |
|---|---|---|---|---|---|
| **1 — Configuration-only separation (recommended)** | `--serial0=none: --serial1=udpclient:127.0.0.1:14541 --serial2=none:`. The SITL CLI assigns each argument to an independent serial path. `AP_SerialManager` defaults SERIAL1 to MAVLink2 in the investigated build. `GCS::setup_uarts()` creates a backend for the next MAVLink protocol instance, which resolves to SERIAL1 when the default protocol ordering is unchanged. | Console remains mapped to SERIAL0, but its `none:` UART is unconnected; `txspace()` returns zero, so writes are not sent over the UDP socket. This drops console output rather than redirecting it. | SERIAL1 is an independent GCS UART and is configured as a UDP client to the required loopback endpoint. Source establishes backend construction and transport compatibility; heartbeat delivery on SERIAL1 is not runtime-tested here. | `none:` creates no SERIAL0 listener. UDP client connects to `127.0.0.1`; no listener is required on SITL. SERIAL2 is explicitly disabled. Existing UDP-RC-disabled build remains orthogonal. | Supported configuration-only candidate. Requires fresh-state/default SERIAL1_PROTOCOL=MAVLink2 or explicit confirmation of that parameter. |
| **2 — Separate console channel with `--console`** | Documented `--console` / `-C` flag sets `UARTDriver::_console`. Source uses it in `_tcp_start_connection()` to use stdout instead of opening the TCP listener; the UDP-client setup path does not consult `_console`. | Does not redirect `hal.console` away from SERIAL0 for `udpclient:`. It is a TCP-port convenience, not an independent console UART selection. | UDP-client MAVLink remains configured, but console writes still share that socket. | No beneficial effect on UDP socket inventory; not a solution for the mixed UDP stream. | Not suitable for the required UDP-client case. |
| **3 — Suppress `DEV_PRINTF`** | `HAL_CONSOLE_DISABLED` changes `DEV_PRINTF` to an empty macro in `HAL.h`; no runtime SITL option was found. | Could suppress `DEV_PRINTF` call sites such as some banners, logger output, and gyro progress, but direct `hal.console->printf()` calls remain. It is not a complete console-output separation mechanism and would require a build configuration change. | Does not disable GCS MAVLink by itself. | No added socket, but cannot ensure the console text is absent. | Insufficient alone; not a solution. |
| **4 — Change packetisation or MAVLink debug/logging settings** | `AP_MAVLINK_PACKETISE_ENABLED` controls packet framing behavior; logging/debug settings affect individual diagnostics, not the HAL console-to-UART mapping. | Does not redirect or comprehensively suppress console output. Disabling packetisation would not establish a MAVLink-only datagram stream. | May change packet boundaries or suppress selected logs; no evidence it removes all console writes while retaining GCS telemetry. | No route/interface benefit; no support for accepting extra socket types. | Not a valid separation mechanism. |
| **5 — Source-level console remapping/filtering** | Would require decoupling the HAL console UART from SERIAL0, adding a separate console driver/channel, or filtering non-MAVLink bytes before UDP send. | Could provide true routing/filtering if designed correctly. | Must preserve GCS writes and avoid treating valid console bytes as MAVLink. | Must retain a loopback-only destination and avoid creating wildcard listeners. | Not authorized by PRD11; do not implement without review. |

### Details on the recommended configuration

`AP_SerialManager::init_console()` initializes serial index 0. With the device override `--serial0=none:`, SITL's `UARTDriver::_begin()` takes the `none` branch and does not establish a socket or mark the port connected. `txspace()` returns zero for a disconnected port, so console writes to SERIAL0 cannot enter SERIAL1's UDP stream.

The protocol default remains a separate concern from the SITL device-path override. The inspected ArduCopter source defaults both `SERIAL0_PROTOCOL` and `SERIAL1_PROTOCOL` to MAVLink2. GCS setup uses the first matching MAVLink protocol instance for the console GCS backend, then enumerates subsequent instances for additional GCS backends. Under the fresh-state defaults, the latter backend is associated with SERIAL1. This gives SERIAL1 its own UART buffer/UDP client. If a persisted parameter file changes `SERIAL1_PROTOCOL`, this candidate must be re-evaluated; PRD11 did not start SITL or inspect runtime parameter state.

No separate console network channel is necessary for this candidate: console output is dropped on disconnected SERIAL0, while MAVLink has its own SERIAL1 UART path. This preserves neither a readable console nor console logs; it only separates the MAVLink transport.

## Compatibility, safety, and limitations

- The custom PRD8 build's `AP_RCPROTOCOL_UDP_ENABLED=0` setting is independent of SERIAL1 MAVLink transport; it disables the UDP RC-input backend, not GCS MAVLink.
- SERIAL1 UDP-client mode is handled by the same `UARTDriver::_udp_start_client()` implementation as PRD10. The destination can remain exactly `127.0.0.1:14541`; its local port is ephemeral and its local bind is not explicitly wildcard-bound in that setup.
- With SERIAL0 `none:`, SERIAL1 UDP client, and SERIAL2 `none:`, the expected only application UDP socket is the connected SERIAL1 client and no TCP listener is required. This is a source-based expectation, not a new socket inspection.
- No PRD4 verifier change or exception is needed. The candidate must still be tested in the loopback-only namespace and checked for all IPv4/IPv6 sockets.
- PRD10 packet contents were retained, allowing offline classification. No new traffic was generated during this investigation.
- The candidate depends on the active SERIAL1 protocol being MAVLink (default MAVLink2 in this build) and on GCS creating the next backend as shown by source. Runtime telemetry delivery through SERIAL1, the exact output volume, whether any remaining diagnostics bypass `hal.console`, and the final socket inventory remain unverified.
- Source analysis does not prove that every possible ArduPilot startup/debug output goes through `hal.console`; it does establish the output path for the PRD10-captured console channel and identifies several matching source call sites.

## Recommendation and final status

**Recommendation:** Submit the SERIAL0-`none` / SERIAL1-loopback-UDP configuration for review as the next bounded test candidate. If authorized separately, test it with a passive receiver and offline MAVLink validation, while keeping SERIAL2 disabled, the UDP RC backend disabled, all sockets inventoried, and the namespace loopback-only. Do not start PRD12 or mission verification as part of this investigation.

**Final status: `PASS` for identifying a source-supported configuration-only solution; runtime compatibility remains unverified.** This is not a claim that the proposed configuration has already delivered telemetry, that console output is preserved elsewhere, or that PRD10's runtime acceptance criteria are met.
