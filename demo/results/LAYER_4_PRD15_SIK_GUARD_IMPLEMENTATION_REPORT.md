# PRD15 — SITL-Specific SiK Recovery Guard Implementation and SERIAL1 Telemetry Validation

**Test window:** 2026-11-02 07:45:47–07:46:02 +05:30
**Final classification:** `PASS_CLEAN_SERIAL1_MAVLINK`

## 1. Executive summary

The PRD14-recommended compile-time guard was added around only the SiK-radio bootloader recovery sequence in `GCS_MAVLINK::init()`. A fresh ArduCopter SITL binary was built in `/tmp/fyp-prd15-sitl-build` with `AP_RCPROTOCOL_UDP_ENABLED=0`; neither pre-existing SITL binary was overwritten.

The modified binary was run for a 15.004-second observation in a fresh unprivileged user/network namespace. The existing PRD4 runtime isolation verifier passed. Only loopback was available, the IPv4 and IPv6 route tables were empty, and all 30 socket snapshots had loopback local addresses with no wildcard bindings.

The passive receiver captured **19 datagrams**. Offline MAVLink 2 parsing validated every byte of every datagram: **18 HEARTBEAT** frames and **1 TIMESYNC** frame, all from `127.0.0.1:42045`; heartbeats had system/component ID `1/1`. No non-MAVLink or invalid bytes were observed. The receiver recorded **zero send syscalls**. SITL and receiver were terminated and no relevant test process remained.

**Result: `PASS_CLEAN_SERIAL1_MAVLINK`.** This validates the tested SITL build/configuration only. No physical-hardware behavior was tested.

## 2. PRD14 recommendation and source change

PRD14 recommended guarding the complete SiK recovery block with `#if CONFIG_HAL_BOARD != HAL_BOARD_SITL`. The current build configuration defines `CONFIG_HAL_BOARD=HAL_BOARD_SITL`, and `GCS_Common.cpp` already uses that board macro in other code.

In [GCS_Common.cpp](../../../ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp#L203), the guard now surrounds the existing SiK recovery comment, temporary 115200 baud setup, flow-control save/disable/restore, three `0x30 0x20` writes, delay, and restoration of the configured baud:

```cpp
#if CONFIG_HAL_BOARD != HAL_BOARD_SITL
    // Existing SiK bootloader recovery sequence, unchanged.
#endif
```

The non-SITL sequence itself is unchanged. The rest of `GCS_MAVLINK::init()`—MAVLink channel UART assignment, protocol selection, signing setup, and return path—remains outside the guard.

### Source hashes and diff

| Item | SHA-256 |
|---|---|
| Original `GCS_Common.cpp` before the edit | `e800e65e361f3ff4c2be75b6cc0a26688bab9a8a5320c377d31aaf6bf3f05411` |
| Modified `GCS_Common.cpp` | `8790abc325083ed46dc6e3a44bb91df398cb4f1bbd5cac7f54a1505f275c643b` |

The source diff is exactly **two added preprocessor lines** (`#if` and `#endif`), with no other changes to that file. A static comparison removed those delimiters from the modified `GCS_MAVLINK::init()` body and verified that it exactly equals the original function body from ArduPilot `HEAD`. `git diff --check` for the ArduPilot source was clean.

## 3. Build configuration and result

The build used a new output directory; `/tmp/fyp-prd15-sitl-build` did not exist before configuration.

```bash
cd /home/shreevidya-n/ardupilot
./waf configure --board sitl \
  --out=/tmp/fyp-prd15-sitl-build \
  --define=AP_RCPROTOCOL_UDP_ENABLED=0
./waf --out=/tmp/fyp-prd15-sitl-build copter -j2
```

Both commands completed successfully. The modified `libraries/GCS_MAVLink/GCS_Common.cpp` compiled as task 1285/1426, and the final link produced:

`/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter`

The build used `/usr/bin/g++` 15.2.0 and Python 3.14.4. Its compile commands show `CONFIG_HAL_BOARD=HAL_BOARD_SITL` for `GCS_Common.cpp` and `AP_RCProtocol_UDP_ENABLED=0` for both `AP_RCProtocol.cpp` and `AP_RCProtocol_UDP.cpp`.

| Binary | SHA-256 before PRD15 | SHA-256 after PRD15 |
|---|---|---|
| Original `/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter` | `6960bff24f6a9ba5b84bd7f49befa15c32f7b2228af19f74dd88df1550344dfd` | Same |
| Existing PRD8 `/tmp/fyp-prd8-sitl-build/sitl/bin/arducopter` | `10adc5cb1b37420052b43cb68ff6a919d18d44ad66961c0c63c44d3f2b9c9576` | Same |
| New PRD15 `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter` | Not present before build | `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e` |

## 4. Static verification and unit tests

- **Guard scope:** verified that only the SiK recovery block is conditional on `CONFIG_HAL_BOARD != HAL_BOARD_SITL`.
- **Non-SITL source preservation:** exact comparison against the original `GCS_MAVLINK::init()` passed after removing the two guard directives.
- **SITL build configuration:** compile commands define `CONFIG_HAL_BOARD=HAL_BOARD_SITL`.
- **UDP RC-input isolation:** compile commands for `AP_RCProtocol.cpp` and `AP_RCProtocol_UDP.cpp` both include `-DAP_RCPROTOCOL_UDP_ENABLED=0`.
- **PRD4 verifier:** source SHA-256 before and after remained `6c5551719c4c13a2bc555c520dfceeb855c0985de54a2b866c9e97e20a939f12`.
- **Focused existing unit tests:** all six `SitlNetworkSafety*` tests passed in `ardupilot_adapter_tests`. These cover loopback namespace acceptance and rejection of external interfaces, non-loopback sockets, namespace mismatch, wrong process identity, and incomplete proc evidence.
- No GCS-specific unit test for `GCS_MAVLINK::init()` was found. The new SITL target build and the bounded runtime test below validate the changed path.
- No TCS v2.0, Layer 3 → Layer 4 contract, capability model, PRD4 verifier, serial selection, or UDP transport source was changed.

## 5. Runtime setup and isolation

The test ran under a fresh unprivileged user/network namespace created with:

```text
unshare --user --map-root-user --net
```

The namespace identity for the runner, SITL, and receiver was `net:[4026533592]`. Only loopback was present before and after:

```text
lo               UNKNOWN        127.0.0.1/8 ::1/128
```

IPv4 and IPv6 route tables were empty before and after the observation. The runtime recorded 30 complete socket snapshots. No snapshot reported a violation, and no local socket address was wildcard-bound.

The existing PRD4 `verify_sitl_network_isolation()` implementation was invoked against the live `arducopter` PID from a helper running in the same namespace. It returned `verified: true`, identified the sole interface as `lo`, and reported the runner and SITL namespace as identical. Its socket table showed only:

| Owner | Protocol | Local endpoint | Peer |
|---|---|---|---|
| Receiver | UDP | `127.0.0.1:14541` | Unconnected peer placeholder `0.0.0.0:*` |
| `arducopter` | UDP | `127.0.0.1:42045` | `127.0.0.1:14541` |

The receiver's `0.0.0.0:*` is only the unconnected socket's remote-peer placeholder; its local bind was exclusively `127.0.0.1:14541`. This distinction is also visible in all recorded `ss` snapshots.

## 6. SITL and passive receiver

The exact SITL argument vector was:

```text
/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter
--model +
--speedup 1
--slave 0
--sim-address=127.0.0.1
-I0
--serial0=none:
--serial1=udpclient:127.0.0.1:14541
--serial2=none:
```

SITL PID: `732414`. Receiver Python PID: `732413`. The receiver was launched under `strace`, bound only to `127.0.0.1:14541`, called only `recvfrom`, and preserved each packet's timestamp, source endpoint, length, and base64-encoded raw bytes. The exact receiver source and launcher arguments are included in [the machine-readable evidence](./LAYER_4_PRD15_SIK_GUARD_VALIDATION_EVIDENCE.json).

The observation lasted **15.004 seconds**. The receiver's syscall trace covered `sendto`, `sendmsg`, and `sendmmsg`; **zero transmit syscalls** were recorded.

## 7. Packet-level MAVLink results

Offline parsing used `pymavlink.dialects.v20.ardupilotmega`. Each datagram was independently checked for complete MAVLink framing and checksum-valid parsed messages; the report did not filter the capture.

| Observation | Result |
|---|---:|
| UDP datagrams received | 19 |
| Valid MAVLink frames | 19 |
| HEARTBEAT | 18 |
| TIMESYNC | 1 |
| Non-MAVLink or invalid bytes/datagrams | 0 |
| Source endpoint | `127.0.0.1:42045` |
| HEARTBEAT system/component IDs | `1/1` |

All 19 captured datagrams were classified as valid MAVLink frames with no non-MAVLink byte ranges. No `30 20` recovery datagram was observed. The raw payloads and per-datagram offline classifications are retained in the evidence JSON.

## 8. Cleanup and remaining limitations

- SITL received SIGINT after the fixed observation window and terminated; its process return code was `-2` (terminated by SIGINT).
- The receiver exited normally with status `0`.
- Post-run process inspection found no remaining ArduCopter, MAVProxy, or mission-runner process in the test namespace; host process inspection also found no remaining test PIDs.
- The temporary SITL state/capture directory was removed.
- Original ArduPilot binaries and the PRD4 verifier retained their original hashes.
- No MAVProxy, mission runner, adapter, command-producing peer, flight command, mission operation, or physical-aircraft endpoint was used.

This proves only the tested SITL build and loopback UDP telemetry path. It does not certify physical-hardware behavior merely because the non-SITL source branch is unchanged. Any physical target build or radio behavior requires separate validation.

## 9. Final classification and changed paths

**`PASS_CLEAN_SERIAL1_MAVLINK`**

Files modified or created by PRD15:

1. Modified: `/home/shreevidya-n/ardupilot/libraries/GCS_MAVLink/GCS_Common.cpp`
2. Created: `demo/results/LAYER_4_PRD15_SIK_GUARD_IMPLEMENTATION_REPORT.md`
3. Created: `demo/results/LAYER_4_PRD15_SIK_GUARD_VALIDATION_EVIDENCE.json`

At final inspection, the FYP worktree reported 828 status entries: 295 staged paths, 96 unstaged tracked paths, and 533 untracked paths. The two PRD15 deliverables are among the untracked paths. In the separate ArduPilot checkout, only `libraries/GCS_MAVLink/GCS_Common.cpp` was modified by this task, with two added lines and no staged change. The unstaged `git diff --check` was clean; the existing staged diff check reported 212 diagnostic lines in staged content, which this task did not alter. No files were staged or committed. Existing staged, unstaged, and untracked work was preserved. No PRD5 or mission-verification activity was started.
