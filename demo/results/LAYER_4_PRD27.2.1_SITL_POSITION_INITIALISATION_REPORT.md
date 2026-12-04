# PRD27.2.1 — SITL Position Initialization Investigation

**Result:** PASS — ROOT CAUSE IDENTIFIED

**Scope:** Position/home readiness diagnosis only. Mission read-back is not verified.

## Executive summary

The preserved run3 telemetry establishes the cause of the earlier upload-only preflight rejection: the bounded read-only telemetry probe accepted fresh but uninitialized position values while GPS and estimator initialization were still in progress. At the probe snapshot, `GLOBAL_POSITION_INT` supplied latitude, longitude, AMSL altitude, and relative altitude all as zero. The upload-only runner gate compared that state with its required test origin near `(37.0, -122.0, 100 m AMSL)` and rejected it before Layer 2 validation, adapter connection, or mission protocol traffic.

The raw capture shows the timing: `GPS_RAW_INT` repeatedly reported `fix_type=0`, `satellites_visible=0`, and zero coordinates until the last recorded packet, at about 11.886 seconds into the capture, which reported only `fix_type=1`, three satellites, and coordinates different from the requested test origin. `GLOBAL_POSITION_INT` remained zero throughout all 26 captured messages. ArduPilot also emitted `EKF3 waiting for GPS config data` before later reporting GPS receiver probing/detection. No `HOME_POSITION` or EKF status message was captured.

The later R2 log's `Home: -35.363262 149.165237 alt=584 m` is a startup/configuration log at SITL's default location. R2 used the isolation baseline and did not record GPS/EKF telemetry. It therefore does not contradict the earlier failure and is not evidence that a 3D GPS fix, EKF position solution, or MAVLink `HOME_POSITION` was ready.

**Root cause:** insufficient telemetry-readiness gating during SITL startup, evidenced by the zero position passed from `GLOBAL_POSITION_INT` into the preflight state while GPS had no usable fix and the EKF was still waiting for GPS configuration. The immediate runner rejection is proven. Whether GPS startup timing alone or the complete startup/receiver configuration caused the unusually slow/partial fix remains unresolved; later settled GPS/EKF/home readiness was not captured.

## Evidence reviewed

| Artifact | Observation |
|---|---|
| `demo/results/LAYER_4_PRD27.2_EVIDENCE.json` | Present but zero bytes. Its contents and any claimed findings are **UNKNOWN**. |
| `demo/results/LAYER_4_PRD27.2-R1_EVIDENCE.json` | Preserved binary and network reconciliation; it does not establish GPS/EKF readiness. |
| `demo/results/LAYER_4_PRD27.2-R2_EVIDENCE.json` | Confirms the approved no-UDP binary, loopback isolation, PRD24 verifier PASS, and shutdown. It contains no GPS, position, HOME_POSITION, or EKF observations. |
| `/tmp/fyp-prd272-run3/sitl.log` | Requested home logged as `37.000000,-122.000000,100 m`; the configured GPS-for-yaw parameter file was loaded. |
| `/tmp/fyp-prd272-run3/raw-mavlink.jsonl` | 26 each `GPS_RAW_INT` and `GLOBAL_POSITION_INT` packets; six status texts; no `HOME_POSITION`, `EKF_STATUS_REPORT`, or `ESTIMATOR_STATUS`. |
| `/tmp/fyp-prd272-run3/telemetry-snapshot.json` | Fresh, identified snapshot at epoch ms `1793792800844`; latitude, longitude, and AMSL altitude all `0.0`. |
| `/tmp/fyp-prd272-run3/canonical-state.json` | Carries the same zero position and altitude as available fields with `GLOBAL_POSITION_INT`/`ALTITUDE` provenance. |
| `/tmp/fyp-prd272-run3/upload-result.json` | `ERROR` at `LAYER_2`, `adapter_connect`, `adapter_submit`, and mission stages all `NOT_REACHED`; failure says the verified SITL home must be near `37.0,-122.0` at 100 m AMSL. |
| `/tmp/fyp-prd272-r2-run/sitl.log` | Startup `Home:` logged at default `-35.363262,149.165237,584 m`; no telemetry capture in this run. |
| `/tmp/fyp-prd272-r2-run/verification.json` | PRD24 isolation `verified: true`; not a GPS/EKF/home readiness check. |

The R2 binary identity recorded in the evidence is SHA-256 `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`, built with `AP_RCPROTOCOL_UDP_ENABLED=0`. The R2 startup procedure was an isolation diagnostic, not a repeat of run3's expected-location/GPS initialization setup.

## Position discrepancy timeline

Offline decoding of the preserved run3 raw MAVLink packets with the installed `pymavlink` common dialect produced:

| Time from first captured packet | Message evidence |
|---:|---|
| 5.627 s through 11.873 s | All 26 `GLOBAL_POSITION_INT` samples carried `lat=0`, `lon=0`, `alt=0 mm`, and `relative_alt=0 mm`. |
| 5.633 s through 11.635 s | First 25 `GPS_RAW_INT` samples carried `fix_type=0`, `satellites_visible=0`, `lat=0`, `lon=0`, and `alt=0`. |
| 8.987 s | SITL emitted `EKF3 waiting for GPS config data` twice. |
| 11.794–11.814 s | SITL emitted GPS receiver probing/detection status text. |
| 11.886 s | Last captured `GPS_RAW_INT` had `fix_type=1`, `satellites_visible=3`, `lat=367107346`, `lon=-1210462082`, and `alt=99300 mm`; this is not a 3D fix and is not the expected test origin. |
| 11.873 s | Last captured `GLOBAL_POSITION_INT` still had zero position and altitude. |
| Snapshot time `1793792800844` epoch ms | The telemetry probe output zero position/AMSL altitude as fresh and valid. |

No evidence records a later 3D fix, converged global position, EKF healthy flags, or an actual MAVLink `HOME_POSITION` in run3. Their eventual values are **UNKNOWN**.

## Startup configuration comparison

### Earlier run3 preflight failure

- SITL startup log printed the intended `Home: 37.000000 -122.000000 alt=100.000000m hdg=0.000000`.
- The run loaded `copter-gps-for-yaw.parm`.
- The passive probe requested HEARTBEAT and `REQUEST_DATA_STREAM`, then sampled for at most 15 seconds.
- The probe's success predicate required fresh heartbeat, position, altitude, compass/true heading, mode, attitude, airspeed, and energy. It did **not** require `GPS_RAW_INT.fix_type >= 3`, a satellite minimum, EKF health, or a matching `HOME_POSITION`.
- `GLOBAL_POSITION_INT` validity only checked that coordinates were within broad numeric latitude/longitude ranges; `(0,0)` passes that range check. It therefore set `has_position` and emitted zero-valued fields as `VALID`.
- The mission runner's upload-only gate then rejected the snapshot because its origin predicate requires horizontal distance <=25 m from `37.0,-122.0` and AMSL altitude within 10 m of 100 m.

### Later R2 isolation run

- R2 startup printed `Home: -35.363262 149.165237 alt=584.000000m hdg=353.000000`, a different location from run3's requested test origin.
- R2 used the approved no-UDP binary for isolation verification. The preserved R2 evidence does not record its complete launch arguments or parameter-file list; whether an explicit `--home` option was used is **UNKNOWN**. Run3's log does record the GPS-for-yaw parameter file and its intended home.
- R2 preserved no raw MAVLink capture or telemetry snapshot. Its `verified: true` result is the network isolation verifier's result only.
- An ArduPilot startup `Home:` line proves only that the SITL process logged a configured home value. Without a `HOME_POSITION` message and valid GPS/EKF position samples, it does not prove navigation readiness.

## Root-cause assessment

**Immediate preflight rejection — established.** The upload-only origin predicate at `demo/backend/mission_runner.cpp` rejected the canonical state because its latitude, longitude, and AMSL altitude were zero. The recorded result shows adapter connection and every mission stage were not reached.

**Underlying readiness cause — established to the telemetry-readiness boundary.** At the time of capture, GPS had no fix for almost the entire sample; the only fix was type 1 with three satellites. EKF status text explicitly said it was waiting for GPS configuration. At the same time, the probe treated fresh zero-valued `GLOBAL_POSITION_INT` fields as usable and returned a snapshot. This is sufficient to explain the failed preflight as an early/unready telemetry snapshot, not a mission mapping or Layer 4 defect.

**More specific cause of slow/partial GPS initialization — INCONCLUSIVE.** The evidence does not establish whether the remaining delay came from SITL startup timing, GPS simulation/receiver configuration, parameter interactions, or another cause. The captured data ends before any later settled state. No `HOME_POSITION` or EKF flags were captured.

**Telemetry decoding — no evidence of a wrong numeric decode.** The preserved raw MAVLink packets decode to zeros, and the snapshot/canonical state reproduce those zeros. The defect in the observed path is acceptance of those values without navigation-readiness qualification, not evidence that nonzero packet data was decoded as zero.

## Existing preflight behavior and timeout

- The telemetry probe has a 15-second monotonic deadline and polls every 50 ms.
- `GLOBAL_POSITION_INT` coordinates are accepted if within legal numeric ranges; zero is legal under that check.
- GPS fix type and satellite count are not part of the probe's readiness predicate. The transport reads GPS messages for yaw only.
- The runner's upload-only test then applies the expected-origin test: horizontal position within 25 m and AMSL altitude within 10 m of 100 m.
- The preserved failure occurred before Layer 2 validation/adapter connection; no mission packet or Layer 4 request followed.

## Recommended measurable readiness gate

Before any future mission read-back attempt is considered, use a bounded, read-only preflight that records all of the following from the identified vehicle (`system_id=1`, `component_id=1`) and returns **UNKNOWN/NOT_READY** on missing evidence:

1. **Heartbeat identity and freshness:** expected ArduCopter vehicle identity; latest heartbeat age <=3 seconds.
2. **GPS quality:** `GPS_RAW_INT.fix_type >= 3` (3D fix) and `satellites_visible >= 6`, with five consecutive samples over at least five seconds meeting both conditions.
3. **Global position:** five consecutive `GLOBAL_POSITION_INT` samples over the same >=5-second interval; timestamps fresh <=3 seconds; latitude/longitude within 25 m of the explicitly configured test origin; AMSL altitude within 10 m of 100 m. Reject exact `(0,0)` or uninitialized zero altitude for this test site.
4. **Home position:** receive `HOME_POSITION`; latitude/longitude within 25 m and altitude within 10 m of the same configured origin. If absent or its provenance cannot be tied to the identified vehicle, keep home readiness **UNKNOWN**.
5. **Estimator readiness:** receive `EKF_STATUS_REPORT` (or a version-specific authoritative status) and require attitude, horizontal/vertical velocity, absolute horizontal position, and absolute vertical position health flags for five consecutive samples. Confirm flag semantics against the exact ArduPilot/MAVLink version used before implementing the gate.
6. **Consistency and timeout:** require all above samples to share the same identified peer and remain within a declared position-stability bound (recommended maximum 5 m spread over the five-second window). Apply a bounded overall wait (recommended 60 seconds); on timeout, report each unmet field and stop before runner/adapter connection.

These are recommended acceptance thresholds, not claims about existing code or observed run3 behavior. Do not relax PRD24 isolation or convert missing/ambiguous provenance into success.

## Tests and safety

- Historical R2 isolation verification: **PASS**, PRD24 verifier reported `verified: true`; this is only an isolation result.
- Historical corrected isolation test: **PASS**, focused test 1/1; ordinary ArduPilot adapter suite 99 passed, 1 skipped. These are not GPS/EKF readiness tests.
- Raw packet decoding for this investigation: completed offline from the preserved capture.
- New code or live diagnostic tests: **NOT RUN**; no production/test code was changed and no new SITL launch was required because historical packets establish the failed snapshot path.
- Mission protocol exchange, upload, download, clear, activation, and read-back: **NOT PERFORMED**.
- Arming, mode change, takeoff, movement, actuator command, and flight execution: **NOT PERFORMED**.
- No external network connections were made; no isolation policy was changed.

## Readiness decision

Another controlled mission read-back attempt is **not justified yet**. First establish the measurable GPS/global-position/HOME_POSITION/EKF readiness gate above using a bounded, read-only diagnostic in the already verified loopback-only environment. Proceed only after that gate passes and the expected origin is independently corroborated. The R2 isolation PASS does not authorize or prove mission upload/read-back.

## Final classification

**PASS — ROOT CAUSE IDENTIFIED** for the earlier preflight rejection: a premature/unready telemetry snapshot represented uninitialized position as fresh zero-valued data, which the runner's expected-origin check rejected. The more specific cause of GPS startup delay and eventual home/EKF convergence remains **INCONCLUSIVE**. No mission read-back verification is claimed.
