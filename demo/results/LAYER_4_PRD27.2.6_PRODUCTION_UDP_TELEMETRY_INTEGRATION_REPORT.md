# PRD27.2.6 — Production UDP Telemetry Integration Report

## Verdict

**NOT READY — the production UDP transport path was exercised, but the
20-second observation did not establish all mandatory readiness conditions.**

The actual `MavlinkArduPilotTransport` connected to isolated SITL, validated
the expected ArduCopter heartbeat and loopback peer, received fresh GPS and
global-position telemetry, passed the existing GPS/position consistency
checks, and received accepted ACKs for its telemetry requests. It did not
receive `HOME_POSITION`; the final EKF status flags were `167`, which fail the
existing required absolute-position health mask (`55`). No readiness sample
was `READY`, so the continuous five-second interval was not achieved.

The readiness gate was not relaxed, and the observation was not extended
beyond the specified 20 seconds. This result does not verify mission upload,
mission read-back, mission execution, or flight capability.

## Objective and scope

This run tested the production UDP transport end-to-end against the previously
approved ArduCopter SITL binary. The probe used `MavlinkArduPilotTransport`,
`receive_loop()`, `get_telemetry()`, and the existing
`mission_telemetry_readiness()` evaluator through a new read-only readiness
interface. It did not call a mission-upload or read-back function.

The existing integration CMake target was already wired in
`tests/integration/CMakeLists.txt`; no CMake change was needed.

## Implementation changes

Changed code paths:

- `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/integration/ardupilot_sitl_probe.cpp`

The transport now exposes `get_read_only_telemetry_readiness()`. It reuses the
existing readiness evaluator and adds mandatory expected identity, loopback
peer, required-stream request/ACK, and home-request/ACK checks for the
read-only probe. The evaluator's existing freshness, validity, estimator
health, and GPS/global-position tolerances were not weakened.

On the validated heartbeat, the transport requests `EKF_STATUS_REPORT`,
`GPS_RAW_INT`, `GLOBAL_POSITION_INT`, and `HOME_POSITION` sequentially at the
configured 200,000-microsecond interval. It permits only one outstanding
`MAV_CMD_SET_MESSAGE_INTERVAL` at a time; each ACK is associated with that
single pending request and validated for command, vehicle source identity,
pinned loopback peer, target, and reception time. After the home interval ACK,
it also sends `MAV_CMD_REQUEST_MESSAGE` for `HOME_POSITION` and records its
ACK. A request ACK alone does not make telemetry available or healthy.

The probe samples the read-only readiness result every 50 ms for at most 20
seconds. It resets the stable timer on any failed check. A transport datagram
observer records received packets and successfully sent telemetry requests
as JSONL with the raw datagram bytes.

## Build and offline tests

Build tree: `/tmp/fyp-prd276-build`

Configuration:

```text
cmake -S /home/shreevidya-n/fyp/CFR-Validator-main \
  -B /tmp/fyp-prd276-build \
  -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON
```

Targets built:

```text
cmake --build /tmp/fyp-prd276-build \
  --target ardupilot_adapter_tests mission_runner ardupilot_sitl_probe -j2
```

**Build passed.** The generated MAVLink headers produced compiler warnings;
there were no build errors.

| Validation | Result |
|---|---:|
| Focused read-only transport, estimator ACK, and denied-request tests | 3/3 passed |
| Complete `ardupilot_adapter_tests` | 112 run; 111 passed, 1 skipped, 0 failed |
| Layer 4 and ArduPilot CTest targets | 2/2 passed |
| Skipped test | `ArduPilotAdapterTests.SitlNetworkSafetyValidatesFreshNamespaceProcEvidence` (opt-in live-proc test) |

The new fake-peer test confirms the read-only readiness API uses the production
transport, observes incoming and outgoing datagrams, validates all four
interval ACKs plus the home-message ACK, and sends no mission protocol
messages.

## Isolated SITL configuration and PRD24 verification

- Approved binary:
  `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter`
- Expected and observed SHA-256:
  `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`
- Unchanged PRD24 verifier:
  `/tmp/fyp-prd272-live-check`
- Expected and observed verifier SHA-256:
  `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959`
- A fresh unprivileged user/network namespace was created. Only `lo` was
  present; IPv4 routes were empty; IPv6 routes matched the reviewed
  loopback/reject set.
- The unchanged verifier returned `verified: true` before and after the
  observation. The production probe and SITL shared namespace
  `net:[4026532767]`; observed UDP bindings were loopback-only and
  non-wildcard.
- SITL used `--model quad --speedup 1` and a loopback UDP output to the
  production probe's `127.0.0.1:14540` endpoint.

## Live telemetry observations

The production transport was connected throughout the 20-second observation.
It received 310 valid MAVLink frames from the expected vehicle source
system/component `1/1`; the production probe originated five frames as GCS
system/component `255/190`. Independent `ardupilotmega` decoding reported
zero parser errors.

| Message | Received |
|---|---:|
| `HEARTBEAT` | 23 |
| `GPS_RAW_INT` | 78 |
| `GLOBAL_POSITION_INT` | 78 |
| `EKF_STATUS_REPORT` | 73 |
| `HOME_POSITION` | 0 |
| `COMMAND_ACK` | 5 |
| `PARAM_VALUE` | 34 |
| `STATUSTEXT` | 13 |
| `TIMESYNC` | 1 |

All four `MAV_CMD_SET_MESSAGE_INTERVAL` requests were ACKed with
`MAV_RESULT_ACCEPTED` (`0`), including `EKF_STATUS_REPORT` ID 193,
`GPS_RAW_INT` ID 24, `GLOBAL_POSITION_INT` ID 33, and `HOME_POSITION` ID 242.
The one-shot `MAV_CMD_REQUEST_MESSAGE` for ID 242 was also ACKed with result
`0`. Despite the accepted home request, no `HOME_POSITION` frame was observed.

| Readiness check | Final observation |
|---|---|
| Vehicle identity | Pass — system 1, component 1, ArduCopter type 2, autopilot ArduPilot, loopback peer `127.0.0.1:48343` |
| GPS | Pass — fix type 6 (minimum 3); 10 satellites reported, with no satellite threshold applied |
| Global position / AMSL altitude | Pass — `-35.3632621`, `149.1652374`, `584.09 m`; fresh |
| GPS/global-position consistency | Pass — horizontal difference 0 m, altitude difference 0 m, within existing 25 m / 10 m / 1,000 ms thresholds |
| Home position | **Fail** — unavailable; no home frame received |
| Estimator message | Received and fresh as `EKF_STATUS_REPORT`, source 1/1 |
| Estimator health | **Fail** — final flags `167` do not satisfy required mask `55` |
| Estimator interval ACK | Pass — accepted |
| Continuous readiness | **Fail** — 0 READY samples; stable duration 0 ms of required 5,000 ms |

The 400 readiness samples cover the full 20-second limit at approximately
50-ms intervals. The final readiness status was `NOT_READY`, with failure
reasons `estimator_health` and `home_position`.

## Mission and flight safety

The raw capture contained zero inbound or outbound mission-protocol frames:
`MISSION_COUNT`, `MISSION_REQUEST`, `MISSION_REQUEST_INT`, `MISSION_ITEM`,
`MISSION_ITEM_INT`, and `MISSION_ACK` were all absent. The only outbound
commands were four `MAV_CMD_SET_MESSAGE_INTERVAL` requests and one
`MAV_CMD_REQUEST_MESSAGE` for telemetry. No arm/disarm, mode, takeoff/landing,
actuator, or mission-start command was sent. The probe called neither mission
upload nor read-back.

The probe exited with status 1 because readiness was not established.
Shutdown sent SIGINT to the bounded SITL process; the wrapper returned 2
after the signal, shutdown was confirmed, and no `arducopter` process remained.
The transport disconnected after the observation.

## Evidence files and limitations

- [Structured evidence](./LAYER_4_PRD27.2.6_EVIDENCE.json)
- [Raw production-transport MAVLink capture](./LAYER_4_PRD27.2.6_RAW_MAVLINK.jsonl)
- Readiness samples retained at `/tmp/fyp-prd276-run4/readiness-samples.jsonl`
  (400 records; SHA-256
  `a474652f8282d635c049b322ee30fb1b1416c42c40c0cc6efb713b36331d5a30`).
- Namespace, process, startup/shutdown, and verifier logs are retained under
  `/tmp/fyp-prd276-run4/`.

This is a **NOT READY** result, not a passing closure of PRD27.2.6. In
particular, the 20-second cap ended before the required estimator health and
home telemetry were established. A prior, separate-collector PRD27.2.5 run
first observed READY at about 43.8 seconds; that is not production-transport
evidence and does not change this bounded run's result. Further telemetry
verification would require a separately authorized observation window or a
newly specified startup/timeout policy. No mission or flight capability was
tested.

## Repository preservation

No files were staged or committed, and no reset, restore, or cleanup command
was used. The task left the pre-existing staged, unstaged, and untracked
worktree content intact. `git diff --check` returned 0 for the unstaged
tracked diff. The new report and evidence JSON also passed a direct
trailing-whitespace check and the JSON/JSONL deliverables parsed successfully.
`git diff --cached --check` still returns 2 on whitespace errors in
pre-existing staged content; no task file was staged.
