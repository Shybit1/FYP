# PRD17 — Read-Only Mission Verification Readiness Investigation

## Executive summary

**Recommendation: B — introduce a separate, narrowly scoped readiness check for read-only mission retrieval. Do not implement it as part of this investigation.**

PRD16 stopped in the telemetry probe before the mission runner started. The probe required a full telemetry snapshot, including fields unrelated to identifying the SITL or retrieving its stored mission. More importantly, the exact diagnostic it emitted comes from a branch reached only after `get_telemetry()` considers the ArduPilot heartbeat identified and fresh. The probe did not emit that identity, so its IDs, vehicle type, and endpoint are not recoverable from the retained probe output.

The current adapter also gates read-back on `is_telemetry_fresh()`, which requires fresh position, altitude, and heading in addition to heartbeat and known mode/armed fields. That is broader than mission-list/item retrieval requires. A narrow gate is feasible, but it must retain the adapter's identity, exact-peer, known non-AUTO mode, disarmed, and loopback-socket checks. The mission runner's PRD4 isolation checks and its test-home/origin restrictions must remain mandatory; this recommendation is not to accept an arbitrary heartbeat or bypass canonical-state safety checks.

## PRD16 failure path

1. [`ardupilot_sitl_probe.cpp`](../../CFR-Validator-main/tests/integration/ardupilot_sitl_probe.cpp) binds the configured UDP transport and waits up to 15 seconds for a snapshot. Success requires fresh heartbeat, position, altitude, compass and true-north headings, valid mode and armed state, attitude, airspeed, and energy state.
2. If that complete set does not arrive, the probe calls `transport.get_telemetry()` once more and prints `telemetry.reason`; it does not emit a partial snapshot or heartbeat identity.
3. [`MavlinkArduPilotTransport::get_telemetry()`](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp) sets `heartbeat_fresh` first. If it is false, the reason is either “ArduPilot heartbeat is missing or stale” or “Awaiting a validated ArduPilot heartbeat.” The next branch emits the PRD16 diagnostic:

   `Required position, altitude, heading, or mode telemetry is missing, stale, or unknown`

   That branch is reached only when `heartbeat_fresh` is true. Its predicate then fails because at least one of position, altitude, heading, mode freshness/validity, or armed validity is false. The saved diagnostic cannot identify which one; the probe could also have been missing its additional true-heading, attitude, airspeed, or energy requirements.
4. In [`receive_loop()`](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp), a heartbeat is accepted only for ArduPilot autopilot ID and configured system/component IDs. The first accepted heartbeat pins the peer host and port and supplies mode and armed state. The retained failure output does not include the actual IDs, vehicle type, or peer.
5. Since the probe exited nonzero, the mission runner was not started. No mission-list or mission-item request, read-back, or semantic comparison occurred. PRD16 correctly records the mission outcome as `UNKNOWN`.

### Evidence correction

PRD16's report and evidence say heartbeat identity was not established. The probe did not *output* the identity, but the exact diagnostic path and current source logic imply a fresh validated heartbeat was present at the final telemetry check. The evidence's `heartbeat_validated: false` / `identity_established: false` therefore overstates what can be inferred from the missing JSON snapshot. The safe conclusion is:

- **Source-path inference:** a fresh, accepted ArduPilot heartbeat was present when the final diagnostic was generated.
- **Not retained:** the actual heartbeat IDs, vehicle type, source endpoint, counts, and per-field telemetry state.
- **Not established:** that the observed vehicle type matched the configured quadrotor type, or that mission-readiness checks passed.

This correction does not change PRD16's `UNKNOWN` mission-verification outcome.

## Read-only adapter capability and current gate

The adapter can receive and validate a heartbeat independently of mission retrieval: `connect()` establishes the UDP receive socket, and `receive_loop()` validates heartbeat autopilot/system/component identity and pins the first peer. This is not yet a sufficient read-back gate.

[`verify_stored_mission()`](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp) currently requires:

- A connected transport and a fresh identified heartbeat.
- Configured system, component, and vehicle-type identity.
- Positively disarmed state and a known mode other than `AUTO`.
- The pinned peer to equal the configured mission endpoint.
- `is_telemetry_fresh()`, which additionally requires fresh position, altitude, and heading.
- A positively verified loopback-bound local socket.

Only after these checks does it transmit `MISSION_REQUEST_LIST`; it then requests mission items and compares the stored mission. The current gate fails closed, but couples read-back to broad state telemetry that is not needed to identify or retrieve stored mission items.

The [`mission_runner`](../../demo/backend/mission_runner.cpp) adds separate requirements: it requires canonical state, the expected loopback endpoint, prior acknowledged-upload evidence matching the exact TCS, and the original SITL test home (within its configured position/altitude tolerances). A future B implementation must preserve these controls or replace them with equally explicit, narrowly scoped evidence. It must not treat a heartbeat as mission verification.

## Minimum safe prerequisites for option B

A future read-only readiness path should require, at minimum:

1. **PRD4 isolation remains mandatory.** The mission runner must continue checking the configured ArduCopter process, shared runner/SITL network namespace, exactly the loopback interface, and permitted socket bindings before connection and again before mission protocol traffic. The verifier is unchanged.
2. **Fresh, validated identity:** a fresh ArduPilot heartbeat with the configured system ID, component ID, and expected vehicle type; record the actual values and receive time.
3. **Pinned endpoint:** the heartbeat source is the configured loopback mission peer, and remains the same peer for mission-protocol replies.
4. **Read-only vehicle-state guard:** armed state is positively known false; mode is positively known and non-`AUTO`.
5. **Loopback socket guard:** the adapter's bound local socket is positively verified as loopback.
6. **Runner-specific test-home guard:** retain the existing original-home position and AMSL checks, using fresh position/altitude evidence or another explicit, independently verified home reference. Do not require unrelated heading, attitude, airspeed, energy, or velocity fields merely to pass this gate.
7. **Mission verification controls:** retain the exact intended TCS and acknowledged prior-upload evidence checks; validate count, sequence and all applicable item fields; preserve distinctions among `VERIFIED`, `MISMATCH`, `INCOMPLETE`, `REJECTED`, and `UNKNOWN`. Do not retry an ambiguous transfer, and never treat `UNKNOWN` as success.

This is a design recommendation only. The current APIs and runner still enforce their existing broader checks; no changes were made to relax them.

## Recommendation assessment

- **A — Fix the telemetry probe but retain full-state requirements:** not recommended as the primary remedy. It may improve diagnostics, but would still make read-only mission access depend on unrelated state fields.
- **B — Add a separate, narrowly scoped heartbeat-and-identity readiness check:** recommended for design review. Keep the explicit identity, endpoint, disarmed/mode, loopback, PRD4, and runner test-home safeguards described above.
- **C — Retain current fail-closed behavior:** safe as the current behavior, but unnecessarily blocks mission read-back on unrelated telemetry unless the project explicitly requires a complete canonical snapshot for every Layer 4 operation.

## Tests and scope

Executed the existing filesystem-fixture-only PRD4 safety tests from `ardupilot_adapter_tests`:

`--gtest_filter='ArduPilotAdapterTests.SitlNetworkSafety*'`

**Result: 6/6 passed.** These tests use synthetic `/proc` fixtures and do not open sockets or send MAVLink.

The adapter's fake-peer telemetry and read-only mission tests were inspected but not run: those tests exchange MAVLink over loopback, which is prohibited by PRD17's no-MAVLink-traffic restriction. No SITL process was started; no MAVLink traffic or mission operation was performed.

No source, test, PRD4 verifier, contract, or existing evidence file was changed. This task created only this report and its evidence JSON.

## Source fingerprints

SHA-256 values for the inspected source files at the end of the source-only review:

| File | SHA-256 |
|---|---|
| `CFR-Validator-main/tests/integration/ardupilot_sitl_probe.cpp` | `ec6d23b5cc8f3d968b851c29acf333fda16d6c88b1089c0489119ac9b669a135` |
| `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp` | `d40009f20ed485105a947f41dcc0d3e54af26e916e543d14adf4818cbc64dc47` |
| `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp` | `f0c16093bc5623d8afa68a59acea49275e916f6430d0c58ffbee2411f7589db3` |
| `CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp` | `6c5551719c4c13a2bc555c520dfceeb855c0985de54a2b866c9e97e20a939f12` |
| `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp` | `df518df47749d77848d79b0bfdeaee1e5470c839942e5ec699dfe4d4f18bd76f` |
| `demo/backend/mission_runner.cpp` | `c0acd75ab7ad1867afd5c0a95f7e9119d602d89a00a7b24eb9473179415eb630` |

## Worktree preservation

Before creating the PRD17 artifacts, the worktree contained **830** status entries: **295 staged paths, 96 unstaged paths, and 535 untracked files**. After creating them, it contains **832** entries: **295 staged paths, 96 unstaged paths, and 537 untracked files**. Final `git diff --check` is clean; `git diff --cached --check` still reports 212 lines of diagnostics for existing whitespace issues in staged changes. The two new artifacts have no trailing whitespace. No pre-existing changes were staged, unstaged, or removed by this investigation. The only paths created for PRD17 are:

- `demo/results/LAYER_4_PRD17_READ_ONLY_READINESS_REPORT.md`
- `demo/results/LAYER_4_PRD17_READ_ONLY_READINESS_EVIDENCE.json`

No files were staged or committed.
