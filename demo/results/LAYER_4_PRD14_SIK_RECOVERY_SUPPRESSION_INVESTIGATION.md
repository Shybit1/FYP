# PRD14 — SiK Bootloader Recovery Sequence Suppression Investigation

**Investigation date:** 2026-11-01
**Classification:** `SOURCE_GUARD_RECOMMENDED`

## 1. Executive summary

PRD13's root-cause attribution is confirmed against the current ArduPilot source tree. The three `30 20` UDP datagrams match the three writes in `GCS_MAVLINK::init()`, an initialization sequence documented in source as a SiK-radio bootloader recovery pulse.

The sequence executes for every successfully initialized GCS MAVLink backend. The inspected code does not test the UART transport, device type, presence of a SiK radio, board capability, runtime parameter, or SITL setting before writing the bytes. It is not currently bypassed by an existing SITL-specific condition.

No supported configuration or startup option was found that suppresses only the pulse while preserving SERIAL1 MAVLink. Selecting a different MAVLink UART does not avoid it because each backend runs the same initializer.

**Recommended remediation for separate review:** a narrow compile-time guard around only the three-pair pulse in `GCS_MAVLINK::init()`:

```cpp
#if CONFIG_HAL_BOARD != HAL_BOARD_SITL
    // existing SiK bootloader recovery sequence
#endif
```

This is a design proposal only. It is not implemented, compiled, or runtime-validated. The guard would leave all surrounding GCS backend/channel initialization in place and would retain the sequence for non-SITL boards. Runtime validation is still required to prove the exact PRD12 SERIAL1 stream has no `30 20` packets while retaining heartbeat and configured TIMESYNC telemetry.

## 2. PRD13 root-cause confirmation

Reviewed [PRD13](./LAYER_4_PRD13_SERIAL1_NON_MAVLINK_DATAGRAM_INVESTIGATION.md), the PRD12 report and JSON evidence, PRD11, PRD8, and PRD9. The current source still contains the exact triplicate sequence in `GCS_MAVLINK::init()`:

```cpp
for (uint8_t i=0; i<3; i++) {
    hal.scheduler->delay(1);
    _port->write(0x30);
    _port->write(0x20);
}
```

The adjacent comment says these bytes are sent at 115200 baud to help a SiK radio stuck in bootloader mode boot normally. PRD12 retained three two-byte datagrams with payload `30 20`, before the first captured MAVLink frame. This is a byte-for-byte and count match.

The current SITL UDP UART path connects to its configured UDP destination, enables packetisation for GCS builds, and forwards non-MAVLink prefixes as datagrams. This explains transport of the pulse; it is not the origin of the bytes. The PRD8 build's `AP_RCPROTOCOL_UDP_ENABLED=0` define concerns the UDP RC-input backend and does not control GCS MAVLink initialization.

## 3. Source files and initialization call chain

Relevant current source:

- [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L143): `GCS_MAVLINK::init()`, including the unconditional sequence at lines 203–225.
- [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L2825): `GCS::create_gcs_mavlink_backend()` constructs a GCS backend and invokes its `init()`.
- [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L2849): `GCS::setup_uarts()` enumerates MAVLink protocol ports starting at instance 1 and creates a backend for each.
- [AP_Vehicle.cpp](../../../ardupilot/libraries/AP_Vehicle/AP_Vehicle.cpp#L382): vehicle startup calls `gcs().setup_console()` after SerialManager initialization; this initializes the console/first MAVLink backend where a matching port exists.
- [ArduCopter/system.cpp](../../../ardupilot/ArduCopter/system.cpp#L38): ArduCopter later calls `gcs().setup_uarts()` for remaining MAVLink ports.
- [AP_SerialManager.cpp](../../../ardupilot/libraries/AP_SerialManager/AP_SerialManager.cpp#L600): `find_protocol_instance()` enumerates ports by protocol; MAVLink2 and MAVLinkHL match the MAVLink protocol.
- [AP_SerialManager.cpp](../../../ardupilot/libraries/AP_SerialManager/AP_SerialManager.cpp#L632): `find_serial()` resolves the selected serial index to its HAL UART.
- [AP_SerialManager.cpp](../../../ardupilot/libraries/AP_SerialManager/AP_SerialManager.cpp#L47): fresh-state default SERIAL1 protocol is MAVLink2.
- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L532): SITL UDP client socket creation; lines 547 onward connect to the configured endpoint and set UDP/GCS packetisation state.
- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp#L874): packetiser and UDP send path.
- [packetise.cpp](../../../ardupilot/libraries/AP_HAL/utility/packetise.cpp#L13): packet framing behavior for MAVLink and non-MAVLink prefixes.
- [HAL_SITL_Class.cpp](../../../ardupilot/libraries/AP_HAL_SITL/HAL_SITL_Class.cpp#L93): SITL HAL wiring; the `hal.console` object is SERIAL0.
- [SITL_cmdline.cpp](../../../ardupilot/libraries/AP_HAL_SITL/SITL_cmdline.cpp#L87): documents the console and serial-path startup arguments.

The path for PRD12's SERIAL1 backend is:

1. The SITL command configures the SERIAL1 device path as `udpclient:127.0.0.1:14541`; SERIAL0 and SERIAL2 device paths are `none:`.
2. The fresh-state SERIAL1 protocol default remains MAVLink2. A `none:` device path is a HAL transport choice, not a change to the SerialManager protocol parameter.
3. During vehicle startup, `GCS::setup_uarts()` finds SERIAL1 as a MAVLink protocol instance and passes its UART to `create_gcs_mavlink_backend()`.
4. `create_gcs_mavlink_backend()` calls `GCS_MAVLINK::init()`. After validating the channel and finding the associated protocol state, `init()` performs the SiK pulse through that backend's `_port`.
5. In PRD12, `_port` is SERIAL1's connected UDP-client UART. The SITL packetiser sends each non-MAVLink prefix through the UDP socket.
6. The same backend continues initialization, assigns `mavlink_comm_port[chan]`, and can send normal MAVLink traffic.

`GCS::setup_console()` also creates the first MAVLink backend where a matching protocol port exists. The PRD12 `--serial0=none:` setting disconnects that transport; it does not itself switch SERIAL0's SerialManager protocol to `None`. The active SERIAL1 backend is separately initialized by `setup_uarts()`, which is sufficient to explain the observed packets.

## 4. Conditions controlling the recovery sequence

The sequence is reached after `GCS_MAVLINK::init()` has assigned a valid channel and found a corresponding MAVLink protocol instance. For each backend that reaches that point, the code:

- Calls `_port->begin(115200)`.
- Reads and temporarily disables flow control.
- Performs a three-iteration loop with a scheduler delay and writes `0x30`, then `0x20`.
- Restores flow control and begins the configured UART baud rate.
- Continues setting up the MAVLink channel and protocol.

The sequence itself has no conditional around it in the inspected source. In particular, it is not conditional on:

1. **UART type:** no check distinguishes a physical UART from SITL UDP, TCP, file, or other UART transports.
2. **Hardware detection:** no SiK device or bootloader detection precedes the writes. The comment describes the intended target; it is not a detection gate.
3. **Board configuration:** no `CONFIG_HAL_BOARD` or other HAL conditional encloses the sequence. `GCS_Common.cpp` already uses `CONFIG_HAL_BOARD == HAL_BOARD_SITL` for unrelated behavior elsewhere, showing the distinction is available to this file.
4. **Compile-time option:** no macro guarding this sequence was found.
5. **Runtime parameter or serial setting:** no parameter, `SERIALn_OPTIONS`, or `MAVn_OPTIONS` check controls it. The UART flow-control setting is explicitly disabled around the writes.
6. **Existing SITL bypass:** no existing SITL-specific bypass of this sequence was found in the current path.

Conditions outside the sequence can prevent it from running only by preventing that GCS backend from reaching the sequence—for example, no matching MAVLink port, invalid channel, or failed backend initialization. Those conditions do not satisfy the requirement to keep SERIAL1 MAVLink initialization and telemetry.

## 5. Approach A — Existing configuration or startup option

No suitable supported configuration-only solution was found in the inspected source and reports.

| Candidate | Source behavior | Preserves GCS/MAVLink? | Affects other ports? | Assessment |
|---|---|---|---|---|
| `--serial1=none:` | Selects a disconnected SITL UART transport; it does not add a condition around `GCS_MAVLINK::init()`. | No usable telemetry transport; not a valid solution. | Only selects that SITL device path. | Rejected: suppressing delivery by disconnecting the transport fails the primary requirement. |
| `SERIAL1_PROTOCOL=None` | Prevents SERIAL1 from being selected as a MAVLink protocol instance, so it avoids creating that GCS backend. | No SERIAL1 GCS MAVLink backend or telemetry. | Changes SERIAL1 protocol only. | Rejected: disables the behavior that must be preserved. |
| `SERIAL1_OPTIONS` | Its documented bits concern UART electrical/driver behavior (such as inversion, half duplex, pin swap, pulls, DMA, FIFO) and legacy forwarding/stream settings. No bit gates the startup sequence. | Ordinarily preserves MAVLink, but does not suppress the pulse. | Applies to that serial port. | Not a solution; do not repurpose an unrelated bit. |
| `MAV1_OPTIONS` | GCS options include forwarding, stream override, signing-related, and CRC-forwarding behavior; none controls the initialization pulse. | Yes, but source offers no suppression effect. | Applies to the selected MAVLink backend. | Not a solution. |
| `--console` / `-C` | SITL option sets the UART driver's console mode, principally affecting console/TCP device behavior. The recovery bytes are written by the GCS backend through `_port`, not `hal.console`. | Does not turn off GCS, but does not suppress the pulse. | Changes console handling, not the recovery logic. | Not a solution. |
| Flow-control setting | `GCS_MAVLINK::init()` saves flow control, disables it for the writes, then restores it. | Preserves GCS, but the code deliberately writes regardless of the previous flow setting. | Per port. | Not a solution. |

No parameter or startup option is invented or recommended.

## 6. Approach B — Existing SITL-specific conditional

There is no existing SITL-specific conditional around the pulse and no existing setting elsewhere that bypasses it. `CONFIG_HAL_BOARD == HAL_BOARD_SITL` is available and is already used elsewhere in `GCS_Common.cpp`, but adding it around the pulse would be a **new source-level guard**, not an existing SITL solution. This approach therefore does not independently solve the problem.

The sequence is described for physical SiK radios, but source does not limit it to physical UARTs. It is executed for the PRD12 SITL UDP UART because that UART participates in a normal MAVLink GCS backend. Skipping it in SITL would leave the channel creation, UART binding, MAVLink protocol selection, and later telemetry code intact, provided the guard encloses only the pulse block.

## 7. Approach C — Narrow source-level guard

If the project authorizes source modification, the narrowest board-scoped proposal is to wrap only the existing SiK pulse block in `GCS_MAVLINK::init()` (current source lines 203–225):

```cpp
#if CONFIG_HAL_BOARD != HAL_BOARD_SITL
    // existing SiK bootloader recovery sequence, including flow-control save/restore
#endif
```

The guard should include the temporary `begin(115200)`, flow-control change, all three writes, restoration, and baud-rate reinitialization as one unit. No other part of `GCS_MAVLINK::init()` should be moved inside the conditional.

Source-based expected effects:

- **SITL:** does not enqueue `0x30 0x20` on a SITL GCS UART, including a UDP-client UART.
- **GCS/MAVLink setup:** preserves channel selection, channel port assignment, protocol selection, signing setup, backend registration, and later writes because they remain outside the guard.
- **Physical boards:** preserve the existing sequence because `CONFIG_HAL_BOARD != HAL_BOARD_SITL`.
- **Other serial ports:** all SITL MAVLink ports skip the same sequence; non-SITL ports retain existing behavior. This is intentional for the board-wide SITL test target but could affect any SITL-specific radio emulation that relies on receiving the pulse.
- **Transport:** does not change SERIAL1 protocol, UDP-client destination, or socket setup.
- **UDP RC input:** does not affect the separate `AP_RCPROTOCOL_UDP_ENABLED=0` build setting.
- **Contracts and verifier:** does not require changes to the PRD4 verifier, TCS v2.0, Layer 3 → Layer 4 contract, or capability model.

This remains a proposed design only. It has not been implemented, compiled, tested, or confirmed against every board/build combination. Review should confirm the project intends to suppress this physical-radio recovery pulse for all SITL UART backends before authorizing a patch.

## 8. Approach D — Alternative telemetry UART

Not recommended. `GCS::setup_console()` and `GCS::setup_uarts()` both create `GCS_MAVLINK` backends through `create_gcs_mavlink_backend()`, and each backend runs the same `GCS_MAVLINK::init()` function. The pulse is not conditioned on UART index or transport type. Moving MAVLink from SERIAL1 to SERIAL0 or another MAVLink serial port therefore does not provide source evidence that the pulse will be absent; it is expected to execute for the alternative backend as well.

The only exception would be an alternative channel that is not initialized as a MAVLink GCS backend, which cannot satisfy the telemetry requirement. No alternative UART is recommended.

## 9. Compatibility and safety matrix

The following describes the **proposed SITL-only guard**, not an implemented or validated change.

| Requirement | Expected with proposed guard | Evidence / limitation |
|---|---|---|
| SERIAL1 MAVLink initialization | Preserved | Backend creation and all code outside the pulse block remain unchanged. Requires compile/runtime confirmation. |
| HEARTBEAT transmission | Preserved | GCS channel and UART assignment remain initialized; PRD12 already demonstrated heartbeat output before any hypothetical guard. Post-guard output remains untested. |
| TIMESYNC transmission when configured | Preserved | The guard does not change message scheduling or serialization. PRD12 observed one TIMESYNC; post-guard behavior remains untested. |
| SiK recovery bytes on SITL UARTs | Suppressed | Intended direct effect of the guard; must be verified by a new authorized passive capture. |
| Loopback UDP destination | Preserved | No change to `--serial1=udpclient:127.0.0.1:14541` or `_udp_start_client()`. Runtime socket behavior after change remains untested. |
| UDP RC-input backend disabled | Preserved | Separate build define `AP_RCPROTOCOL_UDP_ENABLED=0` is unaffected; no rebuild was authorized here. |
| SERIAL0 disabled | Preserved | No serial-device argument changes are proposed. |
| SERIAL2 disabled | Preserved | No serial-device argument changes are proposed. |
| PRD4 runtime isolation verifier | Unchanged | No verifier changes are part of the proposal or this investigation. |
| Physical-aircraft behavior | Preserved by design | Non-SITL board builds retain the original code. Must be confirmed in build/preprocessor review if a patch is authorized. |
| TCS v2.0 | Unchanged | No contract change proposed. |
| Layer 4 generic contract | Unchanged | This is an ArduPilot SITL-specific implementation consideration, not a generic capability/contract change. |

## 10. Recommended remediation

**Recommend `SOURCE_GUARD_RECOMMENDED`:** after explicit project approval, make the minimal `CONFIG_HAL_BOARD != HAL_BOARD_SITL` guard around the complete SiK pulse block in `GCS_MAVLINK::init()`. Do not change protocol defaults, serial arguments, generic Layer 4 contracts, the PRD4 verifier, or RC-input build configuration.

The source evidence supports this as the most direct solution: it gates exactly the identified producer, preserves all following MAVLink initialization, and leaves non-SITL builds on the original path. This recommendation is conditional on review of the board-wide SITL scope, especially any test setup that emulates a SiK bootloader over a SITL UART.

## 11. Runtime validation required

If a source change is separately authorized and built, a new bounded telemetry-only test should:

1. Confirm the tested binary identity and that the SITL guard is active in that build.
2. Reuse the approved loopback-only, unprivileged user/network namespace approach; only `lo`, no routes, and receiver bound exclusively to `127.0.0.1:14541`.
3. Use a strictly passive receiver that records raw payloads and cannot transmit; do not start MAVProxy, a mission runner, or a command-capable peer.
4. Run the exact SERIAL1 configuration with SERIAL0 and SERIAL2 disabled and the UDP RC-input backend still disabled.
5. Inspect all sockets for wildcard/external-facing endpoints and unexpected services.
6. Capture a fixed observation interval and parse offline, retaining all packets.
7. Verify zero `30 20` recovery-pulse datagrams, valid MAVLink framing/checksums, expected `HEARTBEAT` system/component identity, and `TIMESYNC` where configured.
8. Reconfirm cleanup, process exit, PRD4 verifier identity, original SITL binary identity, and unchanged contracts.

This investigation itself did none of those runtime steps.

## 12. Remaining uncertainties

- The exact ArduPilot source revision used for the PRD12 custom binary is not recorded in its evidence, although the current source contains the matching pulse and call path.
- No compiler or runtime validation has established that the proposed guard has zero impact on all supported SITL build variants.
- A nonstandard SITL integration that intentionally models a SiK bootloader could depend on this pulse; no such integration is described in the reviewed PRDs.
- Post-guard heartbeat and TIMESYNC delivery are source-supported expectations only until separately authorized runtime validation.
- `CONFIG_HAL_BOARD` is a compile-time board distinction. A Linux-hosted SITL-like executable built as `HAL_BOARD_LINUX` would not satisfy this proposed guard; the PRD8/PRD12 binary is the ArduPilot `sitl` build, but broader deployments should be checked when authorizing implementation.

## 13. Execution boundary confirmation

This investigation consisted only of report and source inspection. No runtime tests, SITL startup, socket inspection for a new test, packet capture, network traffic, MAVLink connection, flight/mission command, source edit, rebuild, or binary replacement occurred. The PRD4 verifier, TCS v2.0, contracts, capability model, and existing staged/unstaged/untracked work were left unchanged. No files were staged or committed.
