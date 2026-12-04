# PRD27.2.4 — Estimator Telemetry Compatibility Investigation

## Result

**ROOT CAUSE IDENTIFIED — the PRD27.2.3 collector requested the wrong estimator message for ArduPilot, and the Layer 4 adapter does not support ArduPilot's estimator dialect/message.**

The collector requested MAVLink message ID 230 (`ESTIMATOR_STATUS`). In the preserved capture, ArduPilot returned the explicit status text `No ap_message for mavlink id (230)` 12 times. ArduPilot's source maps and sends `EKF_STATUS_REPORT`, message ID 193, instead. The Layer 4 adapter is built from MAVLink `common.xml` and only decodes/stores `ESTIMATOR_STATUS`; it has no `EKF_STATUS_REPORT` receive path.

This explains why estimator-health telemetry was unavailable in that run. It does **not** establish whether the same SITL instance would have emitted a valid `EKF_STATUS_REPORT` after a correct request: ArduPilot's sender suppresses the message when its configured estimator's status or variance data is not valid. No corrected live request was made in this investigation.

## Evidence inspected

Inspected the preserved PRD27.2.3 raw capture, collector summary, readiness samples, startup log, report, and evidence JSON. The raw capture and summary hashes match the values recorded in the PRD27.2.3 evidence:

| Artifact | SHA-256 |
|---|---|
| `/tmp/fyp-prd2723-run/raw-mavlink.jsonl` | `65f07fa5a0ca95735f809dcc581053340da90d0185894dc402dd4fd845383941` |
| `/tmp/fyp-prd2723-run/collector-summary.json` | `5316ddf3784572a3741e09be8b613b907f8ce92b7faa4c5327e6783d62888954` |

The report and evidence document the run as telemetry-only and the readiness decision as `NOT_READY`. The raw records were independently decoded with both pymavlink MAVLink 2.0 `common` and `ardupilotmega` dialects. Both decoders accounted for all 364 frames; all observed frames were sourced from system/component `1/1`.

### Raw message counts

| Message | Count |
|---|---:|
| `HEARTBEAT` | 28 |
| `GPS_RAW_INT` | 102 |
| `GLOBAL_POSITION_INT` | 102 |
| `HOME_POSITION` | 16 |
| `COMMAND_ACK` | 48 |
| `STATUSTEXT` | 28 |
| `PARAM_VALUE` | 37 |
| `TIMESYNC` | 2 |
| `GPS_GLOBAL_ORIGIN` | 1 |
| `ESTIMATOR_STATUS` | 0 |
| `EKF_STATUS_REPORT` | 0 |

The 28 `STATUSTEXT` frames include **12** instances of `No ap_message for mavlink id (230)`. `COMMAND_ACK` contained 36 `MAV_RESULT_ACCEPTED` and 12 `MAV_RESULT_DENIED` results for command 511 (`MAV_CMD_SET_MESSAGE_INTERVAL`). ACKs identify the command, not the message ID, so the ACKs alone do not attribute each denial to a particular request. The status text independently identifies ID 230 as unsupported by this ArduPilot message map.

## Compatibility findings

### ArduPilot publication and interval handling

- The selected ArduPilot source defines `EKF_STATUS_REPORT` in `ardupilotmega.xml` as message ID **193**, with CRC extra **71**. The generated ArduPilot SITL headers also contain this definition.
- ArduPilot's `GCS_MAVLINK::mavlink_id_to_ap_message_id` maps ID 193 to `MSG_EKF_STATUS_REPORT` when AHRS support is enabled. Its interval handler returns `MAV_RESULT_DENIED` and emits the observed `No ap_message for mavlink id (...)` text when an ID has no mapping.
- `MSG_EKF_STATUS_REPORT` is included in `STREAM_EXTRA3`; ArduCopter's source default for `EXTRA3` is zero. The effective per-link stream-rate parameter in the historical run was not independently established (`UNKNOWN`), but the collector's request log proves it did not request ID 193.
- `AP_AHRS::send_ekf_status_report` sends the message only when filter status, estimator variances, and terrain-altitude variance are valid. The actual sender therefore provides no guarantee that a corrected request would yield a frame during a particular observation window.
- A source search in the inspected ArduPilot tree found no `ESTIMATOR_STATUS` publisher/send path. The historical capture also contains no frame with that name or ID.

### Collector request and capture

The preserved collector source uses these four `MAV_CMD_SET_MESSAGE_INTERVAL` IDs at 200,000 μs: 24 (`GPS_RAW_INT`), 33 (`GLOBAL_POSITION_INT`), 242 (`HOME_POSITION`), and 230 (`ESTIMATOR_STATUS`). The summary records 48 interval requests, i.e. 12 repetitions of those four requests. It never requests 193.

Independent decoding of every captured raw datagram with the ArduPilot dialect found zero `EKF_STATUS_REPORT` frames and zero `ESTIMATOR_STATUS` frames. This establishes that neither estimator message was received in the run; it does not show that the ArduPilot sender would have emitted message 193 if correctly requested.

### Adapter dialect, parser, and readiness

- [The adapter source](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp) includes `common/mavlink.h`; its CMake generation command uses ArduPilot's `common.xml`, not `ardupilotmega.xml`.
- The parser retains only successfully framed messages and has an explicit estimator branch for `MAVLINK_MSG_ID_ESTIMATOR_STATUS` (230). That branch stores its flags and receive timestamp. There is no `EKF_STATUS_REPORT` decode or storage branch.
- [The readiness helper](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp) requires the estimator status to be present and to include mask **55**: attitude, horizontal and vertical velocity, absolute horizontal position, and absolute vertical position. Missing estimator status correctly remains fail-closed.
- An offline generated-frame check confirmed the dialect distinction: pymavlink's `ardupilotmega` decoder identified a valid synthetic ID 193 frame as `EKF_STATUS_REPORT`; its `common` decoder reported `UNKNOWN_193`. This check used no vehicle or network traffic.

### Flag semantics

The five positive health bits required by the existing readiness gate have the same values and corresponding meanings in both XML definitions:

| Required condition | Bit |
|---|---:|
| Attitude good | 1 |
| Horizontal velocity good | 2 |
| Vertical velocity good | 4 |
| Absolute horizontal position good | 16 |
| Absolute vertical position good | 32 |

These shared bits can represent the existing required mask without weakening it. Other bits must not be blindly reinterpreted: bit 1024 means `ESTIMATOR_GPS_GLITCH` in `common`, but `EKF_UNINITIALIZED` in `ardupilotmega`; ArduPilot's `EKF_GPS_GLITCHING` is bit 32768. Any implementation must use the ArduPilot definitions explicitly and preserve the source identity, freshness, and fail-closed requirements. It should reject the ArduPilot uninitialized and GPS-glitch indicators rather than treating missing or unknown flags as healthy.

## Root-cause conclusion and remaining uncertainty

**The immediate cause of missing estimator health in PRD27.2.3 is established:** the collector requested ID 230, which the captured ArduPilot SITL explicitly rejected as unmapped; the supported ArduPilot status message is ID 193. Separately, the adapter's common-only dialect and ID-230-only parser cannot consume the ArduPilot message as typed estimator telemetry.

The capture cannot establish whether a correct ID-193 request would have produced a message or what its actual flags would have been. The sender's validity guards, effective `EXTRA3` setting, and live estimator flags were not established from this capture. Therefore the required estimator-health state remains unverified, and PRD27.2.3 remains `NOT READY`.

## Recommended minimal correction

After implementation approval, use the ArduPilot MAVLink dialect for adapter decoding while preserving existing common-message support; add an `EKF_STATUS_REPORT` decode/storage path with the existing source-system, source-component, peer, and freshness safeguards; and request message ID 193 where the adapter's telemetry setup requires explicit intervals. Map only the five semantically shared positive health bits to the existing readiness mask, and explicitly reject `EKF_UNINITIALIZED` and `EKF_GPS_GLITCHING`. Keep missing, stale, malformed, or unexpected-source estimator data `NOT_READY`.

Add deterministic fake-peer coverage for valid and unhealthy ArduPilot flags, missing/stale status, unexpected source, malformed data, unsupported messages, both dialect messages arriving, and the status-provenance checks. Do not implement the compatibility change until approved; this investigation made no production or test changes.

## Tests and verification

This investigation ran no repository regression suite because it changed no production code and the compatibility implementation has not been approved. The offline checks performed were:

- Decoded all 364 preserved raw frames with both `common` and `ardupilotmega` dialects and compared their message counts and source IDs.
- Counted and decoded all captured `STATUSTEXT` and `COMMAND_ACK` messages.
- Inspected the preserved collector request list and ArduPilot message mapping, sender, dialect XML, stream defaults, and adapter parser/readiness code.
- Ran an offline synthetic-message dialect check for ID 193.
- Confirmed the raw capture and collector-summary hashes against the prior evidence record.

The PRD27.2.3 report records historical results (not rerun for this investigation): focused readiness tests **5/5 passed**; adapter suite **105 run, 104 passed, 1 skipped**; Layer 4 and ArduPilot CTest targets **2/2 passed**.

## Safety and scope

No SITL was launched for PRD27.2.4; no external connections or MAVLink traffic were sent. The preserved PRD27.2.3 report records that its SITL process terminated and that no mission protocol, mission upload/read-back, arming, mode change, actuator command, or flight execution occurred. This investigation performed no mission or flight activity and changed no production code, tests, TCS v2.0, Layer 3, or Layer 5.

Mission upload, mission read-back, mission execution, and flight capability remain unverified and outside this investigation.
