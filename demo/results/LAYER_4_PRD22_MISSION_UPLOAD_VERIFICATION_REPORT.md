# PRD22 Retry Attempt — Isolated SITL Mission Upload and Read-Back Verification

**Attempt date:** 2026-11-03
**Authorization:** One bounded retry authorized after PRD24 PASS
**Latest outcome:** `REJECTED` - fresh planning telemetry was incomplete; no mission upload was attempted.

## 1. Preconditions and decision

| Precondition | Result | Evidence |
|---|---|---|
| PRD24 isolation resolution | PASS | [PRD24 report](./LAYER_4_PRD24_IPV6_ISOLATION_RESOLUTION_REPORT.md) records PASS and separate-retry eligibility. |
| Updated isolation gate in runner | PASS, static verification | `/tmp/fyp-prd24-build/mission_runner` has SHA-256 `f8388dbb67bb9d1a2365246e99e971162f9a83d1d4a4ca8076928b5ea6158c3d`; its linked symbols include `verify_sitl_network_isolation`, and it contains the pre-connection and pre-transmission isolation rejection paths. The runner was not invoked because the canonical planning-state precondition failed. |
| Approved SITL binary | PASS | `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter` SHA-256 matched `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`. |
| Expected PRD2 mission | PASS, reference mapping | PRD2 evidence identifies TCS v2.0, `WAYPOINT_NAVIGATION`, command `cmd-1755a7da6d7e43b7ab7481264a1ec6c1`. Its three points map to the expected wire items below. |
| Fresh isolated namespace | PASS | Only `lo` was present. IPv4 had only local loopback routes. IPv6 `/proc/net/ipv6_route` contained the exact duplicate reject-route pair allowed by PRD24 plus the `::1/128` loopback row. No external interface, route, or TCP/UDP socket was observed. |
| Fresh telemetry/canonical state | **FAIL** | The passive probe received fresh heartbeats but no required position, altitude, heading, and mode telemetry. It exited 1 and emitted no canonical snapshot. The attempt stopped at this gate. |

Because a required precondition failed, the mission runner was not invoked and no mission protocol traffic was sent.

## 2. Expected mission from PRD2

All items use frame `5` (`GLOBAL_INT`), command `16` (`NAV_WAYPOINT`), parameters 1-4 equal to `0`, `current=0`, `autocontinue=1`, and mission type `0`.

| Seq | x (1e-7 deg) | y (1e-7 deg) | z (AMSL m) |
|---:|---:|---:|---:|
| 0 | 369999999 | -1219999999 | 100.08999633789062 |
| 1 | 370000500 | -1219999500 | 100.04499816894531 |
| 2 | 370001000 | -1219999000 | 100.0 |

These are the expected items derived from the PRD2 TCS points and the adapter's `MISSION_ITEM_INT` mapping. The live runner-generated TCS was not produced because the passive probe did not provide a usable canonical state.

## 3. Namespace, route, socket, and endpoint evidence

The attempt used a fresh unprivileged user/network namespace (`user:[4026533702]`, `net:[4026533703]`). The only interface was `lo`, with `127.0.0.1/8` and `::1/128`. IPv4 routes were limited to `127.0.0.0/8`, `127.0.0.1`, and its loopback broadcast entry. `ip -6 route show table all` showed only `local ::1 dev lo table local`; no external route was present.

Raw `/proc/net/ipv6_route` at preflight:

```text
00000000000000000000000000000000 00 00000000000000000000000000000000 00 00000000000000000000000000000000 ffffffff 00000001 00000000 00200200       lo
00000000000000000000000000000001 80 00000000000000000000000000000000 00 00000000000000000000000000000000 00000000 00000002 00000000 80200001       lo
00000000000000000000000000000000 00 00000000000000000000000000000000 00 00000000000000000000000000000000 ffffffff 00000001 00000000 00200200       lo
```

The first and third rows are the exact duplicate `::/0` reject/no-next-hop entries accepted by the PRD24 verifier; the middle row is `::1/128` on `lo`. During SITL, the sole TCP/UDP socket was the expected connected loopback UDP socket `127.0.0.1:34922 -> 127.0.0.1:14541`. A passive packet-capture helper also had one AF_PACKET socket bound to `lo`; it did not create an IP route or external endpoint.

The approved SITL's SERIAL1 destination was `127.0.0.1:14541`. A captured heartbeat came from `127.0.0.1:34922` and identified system/component `1/1`, ArduPilot autopilot `3`, quadrotor type `2`. Its raw MAVLink bytes were `fd09000000010100000000000000020359010382c2`. The fresh telemetry probe nevertheless rejected the snapshot because required planning fields were missing or stale. Thus the heartbeat identity was observed, but the complete endpoint/canonical-state precondition did not pass.

## 4. Upload, acknowledgement, read-back, and comparison

- Mission upload: **not attempted**; no `MISSION_COUNT` or `MISSION_ITEM_INT` was sent.
- `MISSION_ACK`: **not sent / not applicable**; no acknowledgement was expected because upload did not begin.
- Stored mission read-back: **not performed**.
- Semantic comparison: **not performed**. No live upload/read-back result exists to compare.
- Final outcome: **`REJECTED` - preflight telemetry failure before mission-runner connection**.

The passive capture contained 68 UDP datagrams, all from `127.0.0.1:34922` to `127.0.0.1:14541`: 61 HEARTBEAT, 5 TIMESYNC, 1 GPS_GLOBAL_ORIGIN, and 1 HOME_POSITION. There were no datagrams from local port `14541`, and no MISSION_COUNT, MISSION_ITEM_INT, MISSION_REQUEST_INT, or MISSION_ACK messages.

## 5. Safety, cleanup, and limitations

No mission runner or MAVProxy process was started. No mission upload, mission clear, arming/disarming command, mode change, takeoff/landing, mission execution, guided movement, actuator command, or external/physical endpoint communication occurred. The approved SITL process was stopped after the probe failed.

One passive `tcpdump` helper (PID `863698`) remains in the same loopback-only namespace. It has only an AF_PACKET capture socket on `lo`, with no TCP/UDP socket or external route. Attempts to signal it from this environment returned `EPERM`; it is disclosed rather than claimed as stopped. The capture file SHA-256 is `50ee86d963817069e9c209d8c72c7d3587c664597da515c8b23025e84538ff76`. No retry or further SITL run is authorized by this report.

The passive probe target built successfully in `/tmp/fyp-prd24-build`; its runtime probe failed as described. No test suite was run for this attempt. PRD24's previously recorded verifier and regression-test results were not repeated.

## 6. Repository preservation

Before updating these deliverables, Git status contained 295 staged paths, 96 unstaged paths, and 550 untracked paths. Final status retained the same counts; both PRD22 report/evidence files remain untracked. Their prior report content is retained verbatim below, and the complete prior JSON evidence is nested under `previous_attempt` in the updated evidence file. `git diff --check` passed, and the deliverables have no trailing whitespace. No source, binary, or unrelated path was changed; no Git staging, commit, reset, checkout, clean, or stash was performed.

---

## Preserved prior PRD22 attempt report

# PRD22 — Isolated SITL Mission Upload and Read-Back Verification

**Date:** 2026-11-03 07:00 +05:30
**Final outcome:** `REJECTED`

## 1. Objective and scope

PRD22 authorizes one bounded upload of the historical three-item TCS v2.0 waypoint mission to isolated ArduPilot SITL, followed by complete read-back and semantic comparison.

The attempt stopped during isolation preflight. The isolated namespace's `/proc/net/ipv6_route` contained route entries that the PRD19 verifier does not allow. SITL was not started, the verifier was not invoked against a SITL process, and no MAVLink connection or mission packet was made.

## 2. Authoritative mission source and validation

The reference was recovered from [`LAYER_1_TO_4_PRD2_EVIDENCE.json`](./LAYER_1_TO_4_PRD2_EVIDENCE.json), specifically `pipeline.layer3.tcs` and `endpoint_identity.verification.item_comparisons`.

The evidence records TCS contract version `2.0`, intent `WAYPOINT_NAVIGATION`, three source points, and a historical read-back result of `VERIFIED` with an expected/stored item count of three. The TCS source points were checked against the three expected mission items and the current adapter mapping (`mission_item_for_point`). The mapping uses `MAV_FRAME_GLOBAL_INT` (frame `5`), `MAV_CMD_NAV_WAYPOINT` (command `16`), zero `param1`–`param3`, TCS heading as `param4`, `current=0`, `autocontinue=1`, and mission type `0`.

| Seq | TCS latitude, longitude | TCS altitude | Altitude reference | MAVLink latitude, longitude | MAVLink altitude | Command parameters `(p1,p2,p3,p4)` |
|---:|---|---:|---|---|---:|---|
| 0 | `36.9999999, -121.9999999` | `100.09` | AMSL | `36.9999999, -121.9999999` | `100.08999633789062` | `(0, 0, 0, 0)` |
| 1 | `37.000049950000005, -121.99994995` | `100.045` | AMSL | `37.00005, -121.99995` | `100.04499816894531` | `(0, 0, 0, 0)` |
| 2 | `37.0001, -121.9999` | `100.0` | AMSL | `37.0001, -121.9999` | `100.0` | `(0, 0, 0, 0)` |

All three items are command `16`, frame `5` (`GLOBAL_INT`), `current=0`, `autocontinue=1`, and mission type `0`. The altitude values above reflect the adapter's float conversion. The original TCS point times are `0`, `1`, and `2` seconds; the source points contain no default hold duration.

No values were inferred from PRD20's unrelated home item. The temporary preflight driver validated the three source points against the PRD2 comparison records before it attempted its process/isolation admission check. Its test invocation used PID `1` only to exercise the fail-closed pre-connect path; it returned `REJECTED` because that process was not ArduCopter and sent no packet.

## 3. Approved binary fingerprint

The approved binary path was checked against the fingerprint recorded in the PRD15 report and PRD20 evidence:

- Path: `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter`
- Expected SHA-256: `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`
- Observed before preflight: same
- Observed after preflight: same
- Executed: **No**

## 4. Isolation preflight and stop condition

Unprivileged user/network namespace creation succeeded. A fresh namespace was inspected after bringing up only `lo`; it had exactly one interface and no sockets before any SITL or adapter process was started.

- Planned transport, from the validated PRD12/PRD15 configuration: `--serial0=none: --serial1=udpclient:127.0.0.1:14541 --serial2=none:`
- Planned MAVLink receiver endpoint: `127.0.0.1:14541`
- SITL peer endpoint: not established; SITL was not started
- Interface: `lo` only
- `ip -4 route show`: empty
- `/proc/net/route`: header only, no IPv4 route entries
- `ip -6 route show`: empty
- `/proc/net/ipv6_route`: two `::/0` entries on `lo` plus one `::1/128` entry on `lo`
- TCP/UDP socket inventory: empty

The PRD19 verifier explicitly permits only reviewed IPv6 loopback destinations with prefix `80` (`::1/128`). Its source rejects other destinations, including these `::/0` entries. Although the `ip -6 route` view showed no routes and the entries were attached to `lo`, there is no documented exception for the `/proc` entries. I did not alter the route table, disable IPv6, weaken or bypass the verifier, or retry with a different namespace setup.

Because the required isolation evidence could not be admitted, I stopped before SITL startup. The live verifier therefore was **not** run against a SITL PID; this report does not claim that it passed or returned a live verifier result.

## 5. Upload, heartbeat, and read-back

| Stage | Result |
|---|---|
| SITL startup | Not attempted |
| PRD4 live verification against SITL | Not attempted; isolation preflight was rejected first |
| MAVLink connection / heartbeat | Not attempted |
| Identity and endpoint verification | Not attempted |
| Mission upload / `MISSION_COUNT` | Not sent |
| Upload acknowledgement | None |
| Mission read-back | Not requested |
| Retrieved mission items | None |
| Semantic comparison | Not performed |

The upload path was not exercised against SITL. The acknowledgement, read-back, and semantic-verification requirements remain unestablished. Focused fake-peer tests passed, but they are not evidence of live SITL upload.

## 6. Normalization

No normalization was applied because no live item was retrieved. The existing project verification documents acceptance of `GLOBAL_INT` versus equivalent `GLOBAL` frame normalization and a sequence-zero home-position difference within one metre. Neither rule was used to claim a result in this attempt.

## 7. Safety boundary, cleanup, and limitations

- No SITL, MAVProxy, mission runner, or physical endpoint was started or contacted.
- No MAVLink packet was sent to SITL; no mission, parameter, or flight-control operation occurred.
- The fake-peer regression tests used local test-harness sockets only.
- The temporary namespace exited after inspection. The temporary API-driver source and binary were removed.
- Process inspection found no ArduCopter, mission runner, MAVProxy, or PRD22 helper process.
- No ArduPilot EEPROM file was found under `/home/shreevidya-n/ardupilot` during the inventory check; no SITL working directory was created.
- The approved binary fingerprint was unchanged.

The blocker is the mismatch between the active namespace's IPv6 `/proc` route evidence and the verifier's strict allowlist. Resolving it requires a separately reviewed, authorized change or environment provision; this attempt made no such change.

## 8. Tests and commands

Passed focused local-only tests:

```text
CFR-Validator-main/build/tests/unit/ardupilot_adapter_tests --gtest_filter='ArduPilotAdapterTests.LoopbackMissionUploadRequiresAckAndMatchingReadback:ArduPilotAdapterTests.ReadOnlyMissionVerificationMatchesExactStoredTcs:ArduPilotAdapterTests.ReadOnlyMissionVerificationAcceptsDocumentedArduPilotNormalization:ArduPilotAdapterTests.MissionUploadRejectsReadbackMismatch'
4 passed, 0 failed

CFR-Validator-main/build/tests/unit/ardupilot_adapter_tests --gtest_filter='ArduPilotAdapterTests.SitlNetworkSafety*'
12 passed, 0 failed
```

The latter tests use synthetic `/proc` fixtures; neither command starts SITL.

Other relevant commands:

```bash
sha256sum /tmp/fyp-prd15-sitl-build/sitl/bin/arducopter
unshare --user --map-root-user --net true
unshare --user --map-root-user --net --fork bash -c 'set -euo pipefail; ip link set lo up; echo "interfaces:"; ip -o link show; echo "ipv4 routes:"; ip -4 route show; echo "ipv6 routes:"; ip -6 route show; echo "proc ipv4:"; cat /proc/net/route; echo "proc ipv6:"; cat /proc/net/ipv6_route; echo "sockets:"; ss -H -tulapn'
git diff --check
```

The temporary driver compile had one initial failed invocation due to a mistyped include flag (`-Isystem`); the corrected compile succeeded. The driver was then invoked with dummy PID `1`, rejected before connecting, and removed. No runtime command started SITL.

## 9. Repository state

Before PRD22, the repository already had 295 staged paths, 96 unstaged tracked paths, and 546 untracked files. After the attempt, those counts remained 295 staged and 96 unstaged, and the untracked-file count is 548 (the two PRD22 deliverables). Those pre-existing changes were preserved. No files were staged or committed. The only persistent paths created by this attempt are this report and its JSON evidence.

`git diff --check` exited `0` for the tracked diff. The new untracked deliverables were also checked for trailing whitespace separately.

## 10. Final outcome

**`REJECTED`** — isolated namespace preflight did not satisfy the PRD19 IPv6 route allowlist. The attempt stopped before SITL startup, transport connection, or mission upload. No claim is made about mission upload acknowledgement, read-back, or semantic verification.
