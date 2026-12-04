# Layer 4 Final Freeze Review

## Verdict

**PASS WITH DOCUMENTED LIMITATIONS for the generic interface freeze and
regression review.** No Layer 4 interface or flight behavior was changed in
this review. The evidence supports the earlier, controller-specific,
upload-and-read-back integration, but it does not establish a host-isolated
SITL environment. The earlier upload used ArduPilot's wildcard-bound TCP
SERIAL0 listener; a separate wildcard UDP RC-input socket also remains in the
tested loopback-UDP setup. Do not treat either setup as network-isolated.

No mission upload was repeated for this review. A new upload requires a new
explicit approval and a separately verified host/network isolation boundary.
Generic live MAVLink trajectory execution and cancellation remain unsupported.

## Contracts and lifecycle

- The TCS contract remains **v2.0**, including its existing 300-second
  validity horizon. The canonical-state contract remains
  `canonical_aircraft_state.v2`; no state or lifecycle contract version was
  changed.
- The generic `IFlightControllerAdapter` interface remains unchanged.
  Controller-specific mission upload is not generic trajectory execution.
- Upload evidence has its own `SUBMITTED`, `ACKNOWLEDGED`, `VERIFIED`,
  `FAILED`, and `UNKNOWN` outcome semantics. `ACKNOWLEDGED` means the mission
  protocol accepted the transfer. `VERIFIED` means the mission was read back
  and compared; it does not mean `EXECUTING` or `COMPLETED`.
- Execution lifecycle states remain evidence-based. Upload/read-back does not
  advance execution. `COMPLETED` requires observed execution-completion
  evidence; `UNKNOWN` remains unresolved. An ambiguous upload is not
  automatically retried.
- Status queries do not submit commands. The live ArduPilot generic execute
  and cancel paths remain unsupported. No arm, takeoff, mode, mission-start,
  guided movement, or actuator command is part of the upload path.

## Capability boundary

| Adapter | Supported | Unsupported / boundary |
|---|---|---|
| Live ArduPilot MAVLink generic adapter | Status and vehicle-state queries where telemetry is available; separate validated mission-upload/read-back operation | Generic trajectory dispatch and cancellation |
| ArduPilot upload operation | Bounded TCS v2.0 waypoint missions with AMSL points and configured loopback SITL identity checks | AGL missions, unsupported intents, invalid or stale telemetry, missing endpoint/identity, non-loopback target, and flight actions |
| Webots adapter | `WAYPOINT_NAVIGATION`, `HOLD_LOITER` | `ALTITUDE_CHANGE`, `FORMATION_CHANGE`, `ABORT_RTL`, and cancellation |

The ArduPilot upload path additionally validates the trajectory, configured
loopback target, fresh telemetry source, expected system/component/vehicle
identity, disarmed state, and non-AUTO mode before transfer. Upload verification
requires accepted mission acknowledgement and read-back comparison. A transport
acknowledgement alone is not verification.

## Prior Layer 1–4 integration evidence

The preserved machine-readable evidence is
[`LAYER_1_TO_4_PRD2_EVIDENCE.json`](./LAYER_1_TO_4_PRD2_EVIDENCE.json).
It records:

- Layer 1 CFR build: `BUILT`.
- Layer 2 validation: `VALIDATED`.
- Layer 3 TCS generation: `GENERATED`, contract v2.0.
- Layer 4 controller-specific upload outcome: `VERIFIED`; ArduPilot reported
  `MAV_MISSION_ACCEPTED`.
- Read-back: all three expected items matched. The documented frame
  normalization and sequence-zero/home tolerance were recorded in the
  item-by-item comparison.
- Verified loopback MAVLink relay peer: `127.0.0.1:43025`, system/component
  `1:1`, vehicle type `2`; the safety gate passed.
- Flight execution: `NOT_STARTED`. The generic live `execute` path was not
  used and is not claimed to work.

This is evidence of the earlier approved upload, not a new upload during this
review. Earlier upload/read-back history, including rejected or uncertain
attempts, was preserved at
`/tmp/fyp-sitl-evidence.hq9Bu4/upload-result.json`,
`/tmp/fyp-sitl-evidence.hq9Bu4/independent-readback-check.json`,
`/tmp/fyp-sitl-verification-retry.d1CtmW/verification-result.json`, and
`/tmp/fyp-prd2-sitl.8VUbxy/evidence/final-verification.json`; these artifacts
were not overwritten.

## Network binding and isolation findings

The default ArduPilot SITL `SERIAL0=tcp:5760:wait` listener binds to
`0.0.0.0:5760` in the inspected ArduPilot HAL implementation. Setting
`sim_vehicle.py --sim-address=127.0.0.1` does not constrain that listener.
Thus, although the earlier mission client targeted `127.0.0.1:5760`, the
server socket was not loopback-only.

A later **read-only** experiment used
`--serial0=udpclient:127.0.0.1:14541` and a loopback MAVProxy relay. It
obtained valid ArduCopter telemetry for system/component `1:1`; the captured
snapshot is `/tmp/fyp-prd3-loopback-check.4vDfca/relay-snapshot.json`. The
snapshot parses and identifies source host `127.0.0.1`, system/component
`1:1`, autopilot `3`, vehicle type `2`. The associated SITL/relay command
sessions reported exit code 1 despite the captured snapshot, so this confirms
telemetry observation only, not a clean repeatable process lifecycle. The
experiment removed the TCP `:5760` listener but also observed ArduPilot's
separate RC-input UDP socket at `0.0.0.0:5501` (`SITL_State` binds it using
`INADDR_ANY`). Therefore it did **not** prove complete network isolation.
Mission upload over this alternate UDP route was not tested.

The adapter's loopback destination and identity checks constrain its own
mission transport; they do not constrain unrelated sockets opened by SITL.
Use a separately verified host firewall or network namespace before any
future live-SITL upload. The read-only UDP test is not evidence that the
upload protocol works over that route.

## Regression results

| Command | Result |
|---|---|
| `cmake --build CFR-Validator-main/build --target ardupilot_adapter_tests` | Passed after adding `MissionUploadRequiresExplicitReachableLoopbackEndpoint`; no upload was sent by this test. |
| `ctest --test-dir CFR-Validator-main/build -R ArduPilotAdapterTests --output-on-failure` | Passed in the focused adapter run. |
| `PYTHONPATH=.. PYTHONDONTWRITEBYTECODE=1 python3 -m unittest demo.tests.test_pipeline demo.tests.test_webots_diagnostic demo.tests.test_verification_evidence -v` | **55 tests passed** in 104.804 seconds. The tests built the `mission_runner` target as part of the exercised test setup. |
| `ctest --test-dir CFR-Validator-main/build --output-on-failure` | **6/6 suites passed** in 1.99 seconds: CFR validator, Layer 3 acceptance, canonical CFR integration, Layer 4 adapter, ArduPilot adapter, and Webots adapter. |
| `git diff --check` | Passed (exit 0) for unstaged tracked changes. The README and report are untracked, so ordinary `git diff --check` does not cover them; targeted trailing-whitespace checks on the README, report, and adapter test also passed. |
| `git diff --cached --check` | Failed (exit 2) on pre-existing staged files, with 212 diagnostic lines (trailing whitespace, space before tab, and blank line at EOF); no staged content was changed by this review. |

The CMake build emitted third-party googletest CMake warnings but completed
successfully. No SITL or MAVProxy process remains from the read-only
experiment.

## Worktree and scope

PRD 3 review artifacts/changes are:

- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp` — focused
  missing-endpoint and unreachable-loopback regressions.
- `demo/README.md` — capability freeze and corrected SITL network-safety
  documentation, including the unverified wildcard RC-input limitation.
- `demo/results/LAYER_4_FINAL_FREEZE_REPORT.md` — this report.

The prior PRD 2 evidence file is preserved unchanged. The repository already contains extensive staged, unstaged, and untracked work
outside this review; the complete worktree cannot be attributed to this freeze
task. Final status showed 355 changed/untracked paths: 295 staged indicators,
95 unstaged indicators, and 60 untracked paths (some paths have both staged
and unstaged changes). No files were staged or committed by this review, and
no existing files/evidence were deleted or reset.

## Freeze conclusion

The generic Layer 4 interface and current capability boundary can be frozen
without claiming generic ArduPilot flight execution. Lifecycle distinctions,
unsupported operations, previous upload/read-back evidence, and regression
results are documented. Operational acceptance remains limited: the previous
upload's SITL TCP listener was wildcard-bound, and the alternative loopback
UDP setup still exposes the wildcard RC-input socket and has not been tested
for mission upload. Consequently, the complete **network-isolated** Layer 1–4
acceptance criteria are not established by this review.
