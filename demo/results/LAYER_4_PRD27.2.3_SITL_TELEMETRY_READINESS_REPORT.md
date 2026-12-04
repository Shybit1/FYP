# PRD27.2.3 — Isolated SITL Telemetry Readiness Verification

## Result

**NOT READY — estimator-health telemetry was unavailable, so the complete
readiness gate did not pass and no five-second READY interval was established.**

The approved ArduCopter binary ran in a fresh loopback-only user/network
namespace. The unchanged preserved PRD24 verifier returned `verified: true`.
Real GPS, global position, and home telemetry were captured and passed the
PRD27.2.2 checks, including position consistency. No `ESTIMATOR_STATUS`
message was observed during the 25-second window. The production readiness
helper therefore reported `NOT_READY` throughout.

This result does not verify mission upload, mission read-back, or flight
capability.

## Preflight

| Requirement | Result | Evidence |
|---|---|---|
| Approved SITL binary exists and is executable | VERIFIED | `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter` |
| SHA-256 | VERIFIED | Expected and observed: `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e` |
| Build option | VERIFIED | Preserved `config.log` and `compile_commands.json` contain `AP_RCPROTOCOL_UDP_ENABLED=0` |
| Prior SITL terminated | VERIFIED | No active `arducopter`; preserved R2 PID `102708` absent |
| Namespace can be recreated | VERIFIED | `unshare --user --map-root-user --net` succeeded; loopback-only route baseline matched the recorded allowlist |
| PRD24 verifier unchanged | VERIFIED | The preserved executable hash matched R2: `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959` |

The earlier R2 closure and evidence were inspected. R2 established the
isolation baseline only; its startup `Home:` log was not treated as telemetry
readiness evidence. The PRD27.2.1 position report and PRD27.2.2 implementation
report were also inspected before the run.

## SITL startup and isolation

The bounded run used the approved binary, `--model quad`, `--speedup 1`, and
the recorded loopback telemetry endpoint `127.0.0.1:14540`. Serial 0 and
serial 2 were disabled; serial 1 used
`udpclient:127.0.0.1:14540`. No `--wipe` or external endpoint was used.
The namespace was entered with
`unshare --user --map-root-user --net bash /tmp/prd273-run.sh`; the SITL child
was bounded by `timeout --signal=INT --kill-after=5s 45s`.
The startup log is preserved at
`/tmp/fyp-prd2723-run/sitl-startup.log`.

The collector and SITL shared network namespace `net:[4026533651]`. The
unchanged verifier was invoked while SITL was running:

```text
/tmp/fyp-prd272-live-check 147298
```

**Result:** exit code 0, `verified: true`.

| Isolation property | Observed |
|---|---|
| Interface | `lo` only |
| IPv4 routes | Empty |
| IPv6 routes | Three expected local loopback/reject route records |
| Runtime IP socket bindings | UDP `127.0.0.1:14540` and UDP `127.0.0.1:35620`; both non-wildcard |
| Wildcard or non-loopback listener | None |
| Verifier SHA-256 | `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959` |

The verifier JSON is preserved at
`/tmp/fyp-prd2723-run/prd24-isolation-verification.json`. A second
post-observation verifier invocation was not run; the passing verifier
invocation above was the runtime isolation gate before telemetry collection.

## Telemetry capture

The collector listened on `127.0.0.1:14540` and captured raw UDP datagrams,
decoded MAVLink frames, host receive timestamps, and source system/component
IDs. It sent GCS heartbeats and `MAV_CMD_SET_MESSAGE_INTERVAL` requests only
for GPS, global position, home, and estimator telemetry. It contained no
mission or flight-command send path.

Observation duration was 25 seconds, from approximately
`2026-11-05T07:51:02.696+05:30` to `2026-11-05T07:51:27.712+05:30`.
The capture contained 364 MAVLink frames, all from system/component `1/1`:

| Message | Count | Observed result |
|---|---:|---|
| `HEARTBEAT` | 28 | ArduPilot quadrotor identity observed |
| `GPS_RAW_INT` | 102 | Latest fix type 6, 10 satellites |
| `GLOBAL_POSITION_INT` | 102 | Valid coordinates and finite altitude |
| `HOME_POSITION` | 16 | Established coordinates and altitude observed |
| `ESTIMATOR_STATUS` | 0 | Not observed |
| `COMMAND_ACK` | 48 | 36 accepted and 12 denied telemetry-interval requests; acknowledgements do not identify the requested message ID |
| Mission-protocol messages | 0 | None received |

Latest GPS and global-position values were:

- Latitude: `-35.3632621°`
- Longitude: `149.1652374°`
- GPS and global AMSL altitude: `584.090 m`
- Global relative altitude: `-0.005 m`
- Horizontal GPS/global-position delta: `0 m`
- Altitude delta: `0 m`
- GPS/global-position timestamps: within the required 1,000 ms skew

The latest `HOME_POSITION` matched the position and altitude above. Home
telemetry first appeared about 22.1 seconds into the run. All four
non-estimator checks were simultaneously passing for at most 2,849 ms before
the capture ended, shorter than the required 5,000 ms.

## Readiness evaluation

The temporary telemetry-only evaluator included and called the existing
`mission_telemetry_readiness` helper directly from the PRD27.2.2 adapter source.
It did not call `upload_mission` or any mission-protocol API.

| Readiness check | Result | Evidence |
|---|---|---|
| GPS available/fresh, fix type at least 3 | PASS | `GPS_RAW_INT` fix type 6; 10 satellites |
| Global position geographically valid/fresh | PASS | Last sample age 51 ms; valid non-zero coordinates; finite altitude |
| Home available/valid/fresh | PASS | Last sample age 50 ms; `HOME_POSITION` coordinates and altitude valid |
| Estimator health available/fresh/acceptable | **NOT READY** | No `ESTIMATOR_STATUS` frame in 25 seconds; flags unavailable |
| GPS/global-position consistency | PASS | 0 m horizontal and altitude delta; timestamp skew within limit |
| Five-second continuous readiness | **NOT READY** | Full readiness never became true; observed full-ready duration was 0 ms |

**Final readiness decision: `NOT_READY`**, failure reason `estimator_health`.
No evidence establishes why SITL did not provide `ESTIMATOR_STATUS`; the cause
is **UNKNOWN**. The denied interval-request acknowledgements were not
correlated to individual message IDs and are not treated as proof of the
cause.

## Shutdown and safety

After the 25-second collection, the runner sent `SIGINT` to the SITL child and
waited for the bounded process wrapper. The child PID was absent afterward;
`shutdown_status.txt` records `CONFIRMED`. The wrapper returned status 2
after the signal, so a zero application exit status is not claimed. No active
`arducopter` process remained.

- Mission protocol exchange: **NOT PERFORMED**
- Mission upload or read-back: **NOT PERFORMED**
- Mission clear or activation: **NOT PERFORMED**
- Arming, mode change, actuator command, or flight execution: **NOT PERFORMED**

The incoming capture contained zero mission-protocol frames, and the
collector's outgoing mission-protocol frame count was zero. Its only outbound
MAVLink traffic was GCS heartbeats and telemetry-interval requests.

## Offline regression results

All requested tests were run before the live observation:

1. Focused PRD27.2.2 readiness tests: **5/5 passed**.
2. Complete `ardupilot_adapter_tests`: **105 run, 104 passed, 1 skipped,
   0 failed**. The skipped test is the opt-in real-namespace unit test.
3. Layer 4 and ArduPilot CTest targets:
   `ctest --test-dir /tmp/fyp-prd27-build --output-on-failure -R '^(Layer4AdapterTests|ArduPilotAdapterTests)$'`
   — **2/2 passed**.

The full adapter suite and both CTest targets passed; the opt-in namespace
unit test was not enabled as part of this test run.

## Evidence files and limitations

New runtime evidence is preserved under `/tmp/fyp-prd2723-run/`:

- `raw-mavlink.jsonl` — SHA-256
  `65f07fa5a0ca95735f809dcc581053340da90d0185894dc402dd4fd845383941`
- `readiness-samples.jsonl` — SHA-256
  `e2b27f64e912407cfbe5bd45c991ae88d75c859705c99472ff2bc149088a376a`
- `collector-summary.json` — SHA-256
  `5316ddf3784572a3741e09be8b613b907f8ce92b7faa4c5327e6783d62888954`
- `prd24-isolation-verification.json` — SHA-256
  `112f4d93ae9506eccb4a8bd247cfed99fe6e3ee3b1414f16276fda41527ce404`
- `sitl-startup.log` — SHA-256
  `adf0806f36a0bf8873ee9c66643e0c87b894b6a8a5a672116c08a30b88d3ad99`

This experiment verifies real GPS, global-position, and home telemetry, but
does not pass the readiness gate because estimator-health evidence is missing.
No live mission operation was attempted. A separate bounded diagnostic or
ArduPilot telemetry investigation is needed before a new readiness
verification attempt; the readiness policy must not be weakened.
