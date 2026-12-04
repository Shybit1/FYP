# PRD16 — Isolated SITL Read-Only Mission Verification

**Test date:** 2026-11-02
**Primary outcome:** `UNKNOWN`

## 1. Executive summary

PRD16 stopped safely before mission-protocol activity. The PRD15 ArduCopter
binary started in a fresh unprivileged user/network namespace using a copy of
the preserved SITL state. The namespace had only loopback, no IPv4 or IPv6
routes, and no wildcard local socket bindings. The harness and SITL shared
the same network namespace.

The documented read-only telemetry probe ran, but returned:

```text
SITL_READ_ONLY_PROBE_FAILED: Required position, altitude, heading, or mode telemetry is missing, stale, or unknown
```

It did not produce a telemetry snapshot, so this run did not establish the
heartbeat identity or a fresh canonical planning state. The mission runner was
not started, the PRD4 runtime verifier was therefore not invoked, and no
`MISSION_REQUEST_LIST` or `MISSION_REQUEST_INT` was sent. No current mission
items were received or compared.

**Outcome: `UNKNOWN`.** This is not a successful mission verification. No
mission transfer was attempted, and the current stored mission contents
remain unknown.

## 2. Preconditions

Reviewed the PRD4, PRD8, PRD12, PRD14, and PRD15 reports. Confirmed:

- The PRD15 SITL guard is present in `GCS_Common.cpp`.
- The PRD15 binary exists at `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter`,
  SHA-256 `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`.
- Its compile database defines `CONFIG_HAL_BOARD=HAL_BOARD_SITL` for
  `GCS_Common.cpp` and `AP_RCPROTOCOL_UDP_ENABLED=0` for both RC protocol
  translation units.
- The original ArduPilot and PRD8 SITL binaries still match their recorded
  SHA-256 values:
  - Original: `6960bff24f6a9ba5b84bd7f49befa15c32f7b2228af19f74dd88df1550344dfd`
  - PRD8: `10adc5cb1b37420052b43cb68ff6a919d18d44ad66961c0c63c44d3f2b9c9576`
- The PRD4 verifier source is unchanged, SHA-256
  `6c5551719c4c13a2bc555c520dfceeb855c0985de54a2b866c9e97e20a939f12`.
- No conflicting ArduCopter, MAVProxy, or mission-runner process was present.
- Unprivileged user/network namespace creation succeeded.

The intended reference was taken from the recorded TCS v2.0 at
`pipeline.layer3.tcs` in `LAYER_1_TO_4_PRD2_EVIDENCE.json`. It contains three
waypoints and is separate from this run's attempted read-back. The old PRD2
upload record reports an acknowledged, verified three-item upload; that
historical result was used only to identify the intended reference and saved
SITL state, not as evidence of this run's mission contents. The canonical-JSON
TCS fingerprint is
`9255ea77e7ccc8303bb34e06a28c1fde061561e15fc52361f1e53536e46c8d0d`.

## 3. Build and runtime configuration

The documented read-only probe and mission runner were built in a separate
temporary CMake directory:

```text
cmake -S CFR-Validator-main -B /tmp/fyp-prd16-probe-build \
  -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON
cmake --build /tmp/fyp-prd16-probe-build \
  --target ardupilot_sitl_probe mission_runner -j2
```

The build succeeded. The probe SHA-256 was
`9faad6f1670f71f1e205d26b0b1a4577e77bfd32ec35bbab8a29ec6c5266f612`;
the runner SHA-256 was
`b850750855288ce0fbc6415dacdc37531fc1529c505796ce70ac7fdcea767c7d`.
The runner executable was built but not started.

SITL was started with the PRD15 binary and required serial settings:

```text
/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter
--model + --speedup 1 --slave 0 --sim-address=127.0.0.1 -I0
--home=37.0,-122.0,100,0
--serial0=none:
--serial1=udpclient:127.0.0.1:14541
--serial2=none:
```

The existing PRD2 EEPROM was copied into a new temporary SITL state directory;
the original was not used as the writable working directory. Its SHA-256
remained `bc500948ca87331e9e0661cab63e32f4fe59654b3767ebb2020444af20161e00`.
The temporary copy changed during SITL startup and was removed during cleanup.
No mission write operation was issued.

## 4. Network isolation

The runtime namespace was `net:[4026533214]`. The harness and ArduCopter PID
`735880` had the same namespace identity. Before and after the probe:

- Only interface: `lo` (`127.0.0.1/8`, `::1/128`).
- IPv4 routes: none.
- IPv6 routes: none.
- Observed SITL socket:
  `udp ESTAB 127.0.0.1:59223 -> 127.0.0.1:14541`.
- Wildcard local bindings: none.

These are direct namespace/interface/route/socket observations. The PRD4
runtime verifier was **not run**: the mission runner, which invokes it, was
not started after the telemetry probe failed. Therefore the required live
verifier result is unavailable; this report does not claim that PRD4 runtime
verification passed.

## 5. Heartbeat and telemetry probe

The documented `ardupilot_sitl_probe` exited with status `1` and emitted no
JSON snapshot. Its exact diagnostic was that required position, altitude,
heading, or mode telemetry was missing, stale, or unknown. The diagnostic
does not identify which field failed. No heartbeat identity was included in
the probe output; system/component identity for this runtime is therefore
**not established**.

Because there was no complete fresh snapshot, no canonical state was created
and the mission runner's identity, armed-state, mode, endpoint, and test-origin
gates were not reached.

## 6. Mission request, response, and semantic comparison

| Evidence | Result |
|---|---|
| Mission runner started | No |
| PRD4 gate invoked by runner | No |
| `MISSION_REQUEST_LIST` sent | No |
| `MISSION_REQUEST_INT` sent | No |
| Mission count response received by adapter | Not observed |
| Mission items received | None |
| Retrieved mission items | None |
| Sequence/count validation | Not performed |
| Semantic comparison | Not performed |
| Normalizations applied | None |

The expected mission reference remains the three-point TCS cited above. No
current stored-mission contents are inferred from the prior PRD2 read-back or
from the expected TCS. Since no mission request was sent, there is no
ambiguous transfer and no retry was attempted.

## 7. Outcome

**`UNKNOWN`**

The telemetry precondition did not establish a fresh identity/canonical state.
The mission transfer state is **not started**, not complete, and not
rejected by the controller. A heartbeat alone would not satisfy verification;
in this run even a usable heartbeat identity was not emitted by the probe.

## 8. Safety, cleanup, and regression tests

- No MAVProxy was started and no physical endpoint was contacted. The
  documented read-only probe (which uses the ArduPilot transport) was started;
  the mission runner was not started because probe validation failed.
- No mission request, upload, clear, mission-start, arming, mode change,
  parameter write, guided movement, or actuator command was issued by the
  mission runner.
- The probe implementation is telemetry-read-only. Its temporary syscall
  trace was removed with the temporary test directory after the probe failed,
  so a runtime syscall count is not retained.
- SITL received SIGINT and exited with status `-2`; no SITL process remained.
- The copied state and temporary run directory were removed. The original
  PRD2 EEPROM hash was unchanged.
- Focused existing Layer 4 regressions passed:
  `Layer4AdapterTests` and `ArduPilotAdapterTests` (**2/2**).

## 9. Repository preservation and limitations

PRD16 created only:

- `demo/results/LAYER_4_PRD16_VERIFICATION_REPORT.md`
- `demo/results/LAYER_4_PRD16_VERIFICATION_EVIDENCE.json`

No source, PRD4 verifier, TCS v2.0 contract, canonical state contract, or
mission data was modified. Nothing was staged or committed. Before the two
deliverables, the FYP worktree had 828 status entries (295 staged, 96
unstaged tracked, 533 untracked); after adding these deliverables it has 830
entries (295 staged, 96 unstaged tracked, 535 untracked). Existing work was
preserved.

The unstaged `git diff --check` is clean. The staged diff check continues to
report 212 diagnostics in pre-existing staged content; no staged changes were
made by PRD16. The separate ArduPilot checkout retains the pre-existing
PRD15-only two-line guard change; PRD16 did not change it.

**Stop condition respected:** no retry, follow-on PRD, mission operation, or
flight operation was started after the probe blocker.
