# PRD 7 — SITL Socket Isolation Compatibility Investigation

**Assessment date:** 2026-10-31
**Recommendation:** Approach A, subject to a build-and-socket-table validation
**PRD 5 readiness:** `NO-GO` until that validation and the mission-state prerequisite are resolved

## Scope and method

This was a source and documentation investigation only. I inspected the ArduPilot SITL socket creation/configuration paths, the PRD4 verifier and its tests, and the PRD6 readiness record. No SITL process was started for PRD7, no live socket probe was run, no MAVLink traffic was authorized or sent, and no Layer 4 safety code was changed.

## Socket inventory

| Socket/path | Purpose | Binding and controls | Relevance |
|---|---|---|---|
| SERIAL0 default (`tcp:0:wait`, base port 5760) | Primary SITL MAVLink serial link used by the normal `sim_vehicle.py`/MAVProxy route | `UARTDriver::_tcp_start_connection()` zero-initializes `sockaddr_in`, sets family and port, then binds; the zero address is `0.0.0.0`. `--base-port` changes the port only. The `tcp:<port>[:wait]` parser has no local-address argument. | Wildcard TCP listener; avoid it for Approach A. |
| SERIAL0 TCP client (`tcpclient:<address>:<port>`) | Outbound serial connection to a separately started TCP server | The client uses the configured address in `connect()`. With `127.0.0.1`, the peer is loopback. This is not a local listening socket. | A possible loopback-only transport if the companion server is bound to loopback. |
| SERIAL0 UDP client (`udpclient:<address>:<port>`) | Outbound UDP serial/MAVLink transport | Creates a UDP socket and `connect()`s to the configured peer; it does not explicitly bind a local wildcard address. For a loopback peer, the kernel selects the loopback route/local address. Confirm the actual local endpoint with socket evidence in a later controlled validation. | Existing project documentation already uses `udpclient:127.0.0.1:<port>` for loopback telemetry. This is the preferred MAVLink path to test. |
| UDP RC input (default port 5501) | Optional SITL UDP RC-input backend | Enabled by default for SITL when `AP_RCPROTOCOL_BACKEND_DEFAULT_ENABLED` is on. `AP_RCProtocol_UDP::init()` binds the fixed address `0.0.0.0` and the configurable `sitl->rcin_port`. `--rc-in-port` changes only the port, not the address. The backend is polled by `AP_RCProtocol::new_input()` and supplies its default PWM values after initialization. | A second wildcard listener in the normal build; no runtime address option was found. It is not the MAVLink mission protocol socket. |
| SITL CAN/peripheral servo input (port 20722 plus instance offset) | Receives simulated CAN peripheral state/servo acknowledgements; sends multicast SITL state | `SITL_State::multicast_state_open()` binds `INADDR_ANY`. It is called only when `HAL_NUM_CAN_IFACES` is enabled and `CANIface::num_interfaces() > 0`. Multicast address/port can be pinned/configured, but the servo-input bind address has no setting in the inspected code. | Conditional, not opened by the ordinary no-CAN ArduCopter configuration. A CAN-enabled setup must account for it separately. |
| External FDM simulator / FlightGear / simulated network devices | Optional model-specific simulator integration, visualization, or simulated peripherals | `--sim-address`, `--sim-port-in`, `--sim-port-out`, `--fg`, `--serialN`, and `--net-device` affect optional paths. Defaults for the simulator address and FlightGear address are loopback, but model-specific code can create its own network clients. | Not required for the ordinary internal `+` quad model used in the startup smoke test. Omit optional network integrations or inspect their sockets individually. |

### Source references

- [UARTDriver.cpp](../../../ardupilot/libraries/AP_HAL_SITL/UARTDriver.cpp): device parsing around `_tcp_start_connection`, `_tcp_start_client`, and `_udp_start_client`; TCP server bind around lines 335–405; client connect paths around 433–555.
- [SITL_cmdline.cpp](../../../ardupilot/libraries/AP_HAL_SITL/SITL_cmdline.cpp): default ports and addresses around lines 248–265; `--serialN`, `--rc-in-port`, and simulator options around lines 350–380 and 522–558.
- [SITL_State.h](../../../ardupilot/libraries/AP_HAL_SITL/SITL_State.h): default SERIAL0 path `tcp:0:wait`.
- [AP_RCProtocol_UDP.cpp](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol_UDP.cpp): wildcard bind at `rc_in.bind("0.0.0.0", sitl->rcin_port)`.
- [AP_RCProtocol_config.h](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol_config.h) and [AP_RCProtocol.cpp](../../../ardupilot/libraries/AP_RCProtocol/AP_RCProtocol.cpp): UDP backend defaults on for SITL and is instantiated/polled.
- [SITL_State.cpp](../../../ardupilot/libraries/AP_HAL_SITL/SITL_State.cpp): conditional CAN/peripheral multicast state path and wildcard servo-input bind.
- [SITL_Multicast.h](../../../ardupilot/libraries/AP_HAL_SITL/SITL_Multicast.h): optional multicast interface pinning via `SITL_MULTICAST_IF_ADDR`; it does not change the servo socket's bind address.
- [PRD 6 readiness report](./LAYER_4_PRD6_ENVIRONMENT_READINESS.md) and [demo README](../README.md): prior namespace evidence, the default SERIAL0/RC socket findings, and the PRD4 gate contract.

## Available binding configuration

1. **SERIAL0 listener:** `--serial0` selects a device string, but the TCP server implementation accepts only port/wait state and binds a zeroed IPv4 address. `--sim-address=127.0.0.1` configures the simulator model link; it does not constrain SERIAL0.
2. **SERIAL0 loopback client:** `--serial0=udpclient:127.0.0.1:<port>` is an existing supported serial-device form and avoids the TCP server bind. The project already documents this arrangement for read-only telemetry. A loopback-bound local receiver/relay can provide the peer.
3. **RC-input port:** `--rc-in-port` only changes the port. The bind address is hard-coded as `0.0.0.0` in the UDP RC backend.
4. **Build-time UDP RC disable:** `AP_RCPROTOCOL_UDP_ENABLED` is guarded by `#ifndef` and defaults on for SITL. ArduPilot Waf exposes `--define` as a C++ build define, and `sim_vehicle.py` exposes `--configure-define` and forwards those values to Waf configuration. A dedicated SITL build with `--configure-define=AP_RCPROTOCOL_UDP_ENABLED=0` is therefore a source-unmodified candidate to omit this backend. This removes UDP RC-input support from that SITL binary; it does not disable MAVLink SERIAL0. The macro path was inspected but not built or runtime-validated in this task.
5. **CAN/peripheral socket:** no command-line bind-address option was found. Avoid enabling/configuring simulated CAN interfaces for the basic mission-readback environment unless its socket behavior is separately resolved.

## Approach A — Loopback-only binding

**Feasibility: plausible with a custom build and runtime configuration; not yet demonstrated end-to-end.**

The candidate configuration is:

- Select `--serial0=udpclient:127.0.0.1:<chosen-port>` instead of the default TCP listener.
- Build the SITL binary with `AP_RCPROTOCOL_UDP_ENABLED=0` using Waf's supported custom define mechanism, accepting the loss of UDP RC-input functionality in this test build.
- Use the internal SITL model and do not enable external FDM, FlightGear, CAN/peripheral, or other optional network integrations.
- In a later approved readiness test, inspect all actual TCP/UDP socket tables and confirm every remaining local endpoint is explicitly loopback. Do not proceed to PRD5 if a wildcard or unexpected socket appears.

The main unresolved technical risk is whether another compiled/enabled backend or model path opens a wildcard socket despite those selections. The macro's effect on the targeted ArduCopter build and the exact loopback UDP MAVLink/probe route have not been tested. Therefore this is a justified next experiment, not a claim that Approach A currently passes.

**Required code changes:** None identified for ArduPilot source or the PRD4 verifier if the Waf define works as inspected. A separate build configuration and a documented isolated startup command would be needed. No build was changed or run here.

## Approach B — Namespace-scoped wildcard binding

**Security analysis: useful containment, but the current verifier cannot independently prove the full PRD7 threat model.**

With only `lo`, no external route, and no veth/bridge, a wildcard-bound IPv4 socket is reachable only within that network namespace; the host's `wlo1` is not part of that namespace. This can be a sound boundary if namespace creation, process placement, membership, lifetime, and privileges are controlled and evidenced.

The existing verifier in [sitl_network_safety.cpp](../../CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp):

- verifies the configured process is named `arducopter`;
- compares the runner and SITL network-namespace identities;
- requires `/proc/<pid>/net/dev` to list exactly `lo`;
- inspects the namespace TCP/UDP IPv4/IPv6 tables and accepts loopback or wildcard local addresses.

It does **not** independently verify all of the conditions PRD7 lists:

- It does not inspect the route table.
- It does not establish that no process outside the operation can join the namespace, or verify namespace-owner/user-namespace and capability policy.
- It checks the runner and SITL identities, but does not independently prove relay/probe membership.
- It does not inventory every namespace process or inspect non-IP socket classes/open descriptors; its IP socket check is limited to the four TCP/UDP tables.
- It provides a point-in-time check; it does not prevent subsequent namespace reconfiguration by a process with sufficient namespace capabilities.

Consequently, a `verified: true` result currently means the checks implemented by PRD4 passed; it is not a standalone proof of “no external process can enter” or the complete no-external-network-path threat model. The successful synthetic regression intentionally accepts a wildcard socket when only `lo` is present; that test validates current behavior, not the stronger PRD7 claim.

**Required changes if Approach B is proposed later:** obtain explicit approval first. Then define the allowed threat model and harden/evidence route state, namespace ownership/capabilities and process placement, including relay/probe, as appropriate. Do not change acceptance behavior or treat namespace-scoped wildcard as acceptable under this investigation.

## Recommendation and decision

**Prefer Approach A.** The documented ArduPilot interfaces offer a loopback UDP client for MAVLink, and the build system exposes a way to disable the SITL UDP RC-input backend without editing ArduPilot source. This avoids changing the meaning of the existing Layer 4 safety gate and is consistent with the requirement to bind explicitly to loopback.

**Approach A validation is pending. Approach B is not approved by this report.**

**Go/no-go:** `NO-GO` for PRD5 now. A bounded, no-MAVLink configuration/build-and-socket inspection may be proposed next to validate Approach A. PRD5 remains separately gated: its original uploaded mission state must also be located and positively identified; this investigation does not authorize or start read-only mission verification.

## Safety and repository state

- No PRD4 verifier, TCS v2.0, or Layer 3 → Layer 4 contract changes.
- No SITL process, MAVLink packet, mission operation, physical endpoint, or flight-control command was used.
- No files were staged or committed. This report is the only intentional PRD7 deliverable.
