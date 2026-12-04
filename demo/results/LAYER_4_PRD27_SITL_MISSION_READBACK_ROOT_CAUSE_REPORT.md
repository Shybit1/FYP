# PRD27 — ArduPilot SITL Mission Read-Back Root-Cause Report

**Outcome: BLOCKED — no mission protocol request or upload was sent.**
The source establishes that ArduPilot treats mission sequence 0 as the AHRS
home item, not an ordinary stored waypoint. The PRD25 zero-coordinate value
therefore has a plausible source-level explanation, but this run could not
safely capture an upload/read-back exchange or establish why the AHRS home was
zero. The root-cause classification remains **F — Inconclusive**.

## Result summary

| Result | Status | Evidence |
|---|---|---|
| Preserve repository state | PASS | No existing repository files were edited or staged. PRD27 added only this report and the raw capture listed below. |
| Identify approved PRD15 binary | BLOCKED | `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter` was absent. |
| Identify available SITL | PASS, with limitation | ArduCopter 4.8.0-dev, SHA-256 `6960bff24f6a9ba5b84bd7f49befa15c32f7b2228af19f74dd88df1550344dfd`; source commit `f62fd81c4e530fd1773db98e159f10ff0d8ed143`. Its checkout already had a two-line SITL-only change in `libraries/GCS_MAVLink/GCS_Common.cpp` disabling serial bootloader probing. |
| Verify loopback namespace | PASS, partial | Namespace exposed only `lo`, with no IPv4 routes and only loopback IPv6 entries. |
| Verify PRD24 process isolation gate | FAIL | SITL opened UDP `0.0.0.0:5501`; the PRD24 verifier rejects wildcard socket bindings. No bypass was attempted. |
| Verify heartbeat identity | PASS from raw bytes | MAVLink frames identify system/component `1/1`, ArduPilot autopilot `3`, vehicle type `2`. |
| Capture mission upload/read-back | NOT RUN | No `MISSION_COUNT`, `MISSION_REQUEST[_INT]`, `MISSION_ITEM[_INT]`, or `MISSION_ACK` was sent or received. |
| Automated tests | PASS | Five selected CTest suites passed; all 100 ArduPilot adapter tests passed. |
| Mission activation/execution | NOT RUN | No mode, arm, mission-start, movement, or actuator command was issued. |

## Environment and attempted commands

The approved PRD15 binary was missing. The available executable was built from
the dirty source revision above; its only source modification was unrelated to
mission protocol code. The GPS-for-yaw parameter file matched SHA-256
`2f4b0be29b87e6d722b57eb11ea693838ac3c339f43d3d4a57116179fb8f35ff`.

The dedicated state directory was `/tmp/fyp-prd27-wire.F2xmDZ`. It was verified
empty before startup. SITL was launched in a new user/network namespace with
only loopback:

```text
unshare --user --map-root-user --net
/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter
  --model quad --speedup 1 --home=37.0,-122.0,100,0
  --defaults=/home/shreevidya-n/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm
  --serial0=none: --serial1=udpclient:127.0.0.1:14540 --serial2=none:
```

No `--wipe` option was used. The namespace had no non-loopback interface or
route, but the process socket table included:

```text
udp UNCONN 0 0 0.0.0.0:5501 0.0.0.0:* users:(("arducopter",pid=28869,fd=10))
```

This is a wildcard bind and fails the unchanged PRD24 verifier. The runner was
not invoked. The SITL and relay were stopped immediately after the failed
preflight.

`tcpdump` could not create its capture file in the user namespace
(`Couldn't change ownership of savefile`). A loopback-only UDP relay was used
instead to retain exact UDP payload bytes, timestamps, and source/destination
endpoints. SITL's actual source endpoint was `127.0.0.1:43332`; the relay
endpoint was `127.0.0.1:14540`, and the intended runner/probe listener was
`127.0.0.1:14541`. The raw capture is
[`LAYER_4_PRD27_RAW_MAVLINK.jsonl`](./LAYER_4_PRD27_RAW_MAVLINK.jsonl),
SHA-256 `246f80076e1d2cc4cbe14428792d603a70cb0d178b6fe2abb87a883ff408ce36`.

The capture contains 17 UDP datagrams: 13 `HEARTBEAT`, one `TIMESYNC`, and
three startup payloads (`3020`) that are not MAVLink frames. All decoded
MAVLink frames originated from system/component `1/1`. The initial helper
mistakenly checked pymavlink's destination `target_component` (which was
`0`) rather than the heartbeat's source component; offline decoding corrected
that interpretation. The helper stopped before sending its GCS heartbeat,
telemetry request, or mission-list request. Thus the raw capture contains no
GCS-originated datagrams and no mission-protocol messages.

The SITL log reported configured simulator home `37.000000,-122.000000,100 m`.
That log value does not independently prove the value returned by
`AP::ahrs().get_home()`. No telemetry probe or canonical-state construction
ran, and the fresh mission count was not queried.

## PRD25 evidence and offline expected values

The preserved [PRD25 report](./LAYER_4_PRD25_FINAL_CLOSURE_REPORT.md) and
[PRD25 evidence](./LAYER_4_PRD25_EVIDENCE.json) record an accepted upload ACK,
count `3`, and a sequence-zero response with frame `GLOBAL`, command
`NAV_WAYPOINT`, and zero latitude, longitude, and altitude. The adapter
rejected that mismatch and stopped before requesting sequences 1 and 2. Those
files contain decoded adapter evidence, not an independent raw capture of the
PRD25 exchange.

The prior offline PRD26A encoding fixture records the following intended
controller items. These are **not values transmitted during PRD27**:

| Seq | Frame | Command | x (degrees × 1e7) | y (degrees × 1e7) | z (m) |
|---:|---:|---:|---:|---:|---:|
| 0 | `GLOBAL_INT` (5) | `NAV_WAYPOINT` (16) | 370000000 | -1220000022 | 100.08999633789062 |
| 1 | `GLOBAL_INT` (5) | `NAV_WAYPOINT` (16) | 370000500 | -1219999511 | 100.04499816894531 |
| 2 | `GLOBAL_INT` (5) | `NAV_WAYPOINT` (16) | 370001000 | -1219999000 | 100.0 |

The PRD27 Layer 1–3 pipeline, current-run TCS, controller conversion, and
canonical aircraft state were not generated because the isolation preflight
failed before the probe or runner could connect.

## Source-level trace

The ArduPilot waypoint protocol code explicitly permits sequence 0 as HOME and
reads it through mission storage:

- [`MissionItemProtocol_Waypoints::get_item`](../../../ardupilot/libraries/GCS_MAVLink/MissionItemProtocol_Waypoints.cpp#L65)
  allows sequence 0 and calls `read_cmd_from_storage`.
- [`AP_Mission::read_cmd_from_storage`](../../../ardupilot/libraries/AP_Mission/AP_Mission.cpp#L831)
  constructs index 0 from `AP::ahrs().get_home()` rather than reading an
  ordinary uploaded command.
- [`AP_Mission::replace_cmd`](../../../ardupilot/libraries/AP_Mission/AP_Mission.cpp#L536)
  does not write index 0; its source comment identifies index 0 as home.
- [`AP_Mission::add_cmd`](../../../ardupilot/libraries/AP_Mission/AP_Mission.cpp#L508)
  ensures a home record exists before appending a command.

This is strong evidence that ArduPilot read-back sequence 0 represents home,
not the TCS's first waypoint. It explains how a zero home location could
produce the PRD25 zero-coordinate item. It does **not** establish that the
AHRS home was zero during PRD25, nor does the PRD27 capture establish the
actual upload bytes, stored mission contents, or response association.
Accordingly:

- **A — Mission storage defect:** NOT ESTABLISHED.
- **B — Mission upload defect:** NOT ESTABLISHED by a live wire capture.
- **C — MAVLink decoding defect:** NOT INDICATED by offline adapter tests,
  but not excluded by an independent PRD25 raw frame.
- **D — Response association defect:** remains a protocol limitation;
  PRD26.1 correctly keeps unverifiable matching responses `UNKNOWN`.
- **E — SITL behavior:** sequence-zero-as-home behavior is established by
  source; the zero AHRS-home value is not.
- **F — Inconclusive:** final classification for the PRD25 zero value.

No source or test code was changed. The PRD26.1 provenance safeguard was left
intact.

## Automated checks

Built the missing focused test executables in `/tmp/fyp-prd27-build`, then ran:

```text
ctest --test-dir /tmp/fyp-prd27-build -R '^(CFRValidatorUnitTests|Layer3AcceptanceTests|CanonicalCfrIntegrationTests|Layer4AdapterTests|ArduPilotAdapterTests)$' --output-on-failure
```

Result: **5/5 CTest suites passed**, including all 100 ArduPilot adapter tests.
The adapter suite includes the deterministic PRD25 zero-coordinate read-back
reproduction, read-back mismatch rejection, isolation revalidation, and
fail-closed `UNKNOWN`/no-retry coverage. The separate live SITL upload,
mission-count/ACK/read-back capture, and raw-frame comparison were **NOT RUN**
because the runtime isolation gate failed.

## Changed paths, limitations, and next step

PRD27 added only:

- `demo/results/LAYER_4_PRD27_SITL_MISSION_READBACK_ROOT_CAUSE_REPORT.md`
- `demo/results/LAYER_4_PRD27_RAW_MAVLINK.jsonl`

No files were staged or committed. No mission upload, mission clear, arming,
mode change, mission activation, movement, or actuator command occurred.

Final Git status after report creation: **853 entries** — **295 staged paths**,
**96 unstaged paths**, and **558 untracked paths**. The PRD27 report and raw
capture are the only PRD27 paths in that status; neither is staged or
committed. Existing staged and unstaged diff summaries were respectively
`295 files changed, 25,659 insertions(+)` and
`96 files changed, 10,824 insertions(+), 532 deletions(-)`.
`git diff --check` passed for tracked changes. A separate whitespace check
passed for both new untracked files.

**Future separately authorized verification:** use an approved, fingerprinted
SITL binary and a disposable state directory; first obtain a PASS from the
unchanged PRD24 runtime verifier with no wildcard sockets. Then capture
lossless raw upload and read-back datagrams, verify the AHRS home and exact
item sequence behavior, and preserve PRD26.1's `UNKNOWN` policy wherever
response provenance remains ambiguous. Do not retry with the current
wildcard-binding configuration or weaken the isolation gate.
