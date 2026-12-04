# PRD 4 — Layer 4 Safety and Lifecycle Verification

## Result

**Implementation outcome: fail-closed network gate implemented; capability and
lifecycle behavior verified by tests. A live, isolated SITL operation was not
run.** The current host was not certified as isolated, and no mission upload
or read-only mission request was sent during PRD 4. The end-to-end live SITL
acceptance remains unverified pending an approved isolated-namespace run.

The runner now refuses the upload and read-only verification paths unless
runtime `/proc` evidence verifies the configured ArduCopter process is in the
same network namespace as the runner, with exactly the loopback interface
and only loopback or namespace-scoped wildcard IP socket binds. Missing,
unreadable, malformed, or unexpected evidence returns `REJECTED` before
connecting. The check is repeated after local transport connection and
immediately before the mission protocol operation.

## Implementation changes

- Added the Linux SITL network evidence verifier in
  `CFR-Validator-main/include/cfr_validator/ardupilot/sitl_network_safety.hpp`
  and `CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp`. It verifies
  `comm == arducopter`, captures the network namespace identity and interfaces,
  requires the runner and SITL namespace identifiers to match, and reads the
  namespace TCP/UDP IPv4/IPv6 socket tables. It accepts a
  wildcard bind only when the namespace has no interface other than `lo`;
  observed bindings are included in machine-readable evidence.
- Registered the verifier with the ArduPilot adapter library in
  `CFR-Validator-main/src/CMakeLists.txt`.
- Gated both `--upload-sitl-mission-only` and
  `--verify-sitl-mission-only` in `demo/backend/mission_runner.cpp`. The
  required `MISSION_CONSOLE_SITL_PID` identifies the actual ArduCopter child,
  not `sim_vehicle.py`. Results carry `network_isolation` evidence. Missing
  PID or failed checks leave adapter connection `NOT_REACHED`, mission
  outcome `REJECTED`, and flight execution `NOT_STARTED`.
- Updated ArduPilot generic capability reporting: if the transport has no
  generic trajectory dispatch, frame/reference/heading and execution-status
  declarations are also reported unsupported. Mission upload remains a
  separate ArduPilot-specific operation, not generic `execute`.
- Corrected upload `SUBMITTED` evidence to state that local `sendto` accepted
  the packet for transmission; it no longer claims remote delivery. The
  successful upload lifecycle regression asserts `SUBMITTED`,
  `ACKNOWLEDGED`, `VERIFIED` and no execution transition.
- Added network parser and runner-preflight regressions, and documented the
  safe namespace procedure and the historical wildcard-bound PRD 2 setup in
  `demo/README.md`.

No TCS, canonical-state, or generic adapter interface version changed.
TCS remains v2.0 with the 300-second horizon. Generic live MAVLink execute
and cancellation remain unsupported. `VERIFIED` mission storage does not
represent `EXECUTING` or `COMPLETED`; unknown upload outcomes do not trigger
automatic retry.

## Network safety evidence

The C++ regressions use a synthetic `/proc` tree to check the verifier:

- A namespace with only `lo` and wildcard TCP/UDP bindings is accepted and
  reports each binding as namespace-scoped.
- An external interface, non-loopback socket address, wrong process, zero or
  missing process identity, mismatched runner namespace, and incomplete proc
  evidence fail closed.

The runner regression executes real Layer 1, Layer 2, and Layer 3 code with
fresh SITL-shaped canonical state, but with `MISSION_CONSOLE_SITL_PID` absent.
It observed Layer 2 `SUCCEEDED`, Layer 3 `SUCCEEDED`, network verification
`false`, upload `REJECTED`, flight execution `NOT_STARTED`, and adapter
connection `NOT_REACHED`. No MAVLink mission protocol message was sent.

The synthetic proc fixtures validate the parser and gate behavior; they are
not actual kernel socket evidence from an ArduCopter SITL process. PRD 3's
observed wildcard TCP `:5760` and UDP RC-input `:5501` findings remain
applicable. The documented `unshare --net` setup and runtime pass case were
not exercised against live SITL. The earlier PRD 2 upload evidence remains
historical and does not prove that run was isolated.

## Capability and lifecycle verification

- Live ArduPilot generic trajectory dispatch and cancellation are explicitly
  unsupported. Its generic coordinate/velocity-frame, altitude-reference,
  heading-semantics, and execution-status capabilities are not advertised as
  supported when generic dispatch is absent.
- Webots continues to advertise `WAYPOINT_NAVIGATION` and `HOLD_LOITER`,
  conditional altitude references, and unsupported cancellation/other
  intents.
- Upload acceptance (`ACKNOWLEDGED`) remains distinct from upload
  verification (`VERIFIED`). Neither advances the flight execution lifecycle.
- Existing failure-injection tests cover rejection, missing acknowledgement,
  interrupted/unknown outcome, read-back mismatch, duplicate upload identity,
  unsupported operations, and no automatic resubmission after an unknown
  upload. These exercise a local fake MAVLink peer, not SITL.

## Commands and actual results

| Command | Result |
|---|---|
| `cmake --build CFR-Validator-main/build --target mission_runner ardupilot_adapter_tests layer4_adapter_tests webots_adapter_tests -j2` | Passed. |
| `ctest --test-dir CFR-Validator-main/build --output-on-failure` | Passed: **6/6 suites** in 5.23 seconds, including all ArduPilot adapter network, capability, upload-lifecycle, retry, and Webots tests. |
| `PYTHONPATH=.. PYTHONDONTWRITEBYTECODE=1 python3 -m unittest demo.tests.test_pipeline demo.tests.test_webots_diagnostic demo.tests.test_verification_evidence demo.tests.test_planning_state -v` | Passed: **77 tests** in 30.490 seconds. |
| Runner missing-isolation smoke test | Passed as a rejection test: Layers 1–3 succeeded; Layer 4 connection was not reached; no transmission occurred. |

No real SITL or MAVProxy process was started for PRD 4. No mission upload,
mission-start command, arm command, mode change, guided movement, actuator
command, or physical-aircraft communication occurred.

## Changed paths and repository preservation

PRD 4 edits:

- `CFR-Validator-main/include/cfr_validator/ardupilot/sitl_network_safety.hpp`
- `CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp`
- `CFR-Validator-main/src/CMakeLists.txt`
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `demo/backend/mission_runner.cpp`
- `demo/tests/test_pipeline.py`
- `demo/README.md`
- `demo/results/LAYER_4_PRD4_VERIFICATION_REPORT.md`

The worktree was already substantially dirty, and several paths above were
already reported as untracked before this PRD. Existing content was preserved;
no staging or commit commands were run for PRD 4. Final status and whitespace
check results:

- Final `git status --short`: 351 entries; 295 staged indicators, 96
  unstaged indicators, and 56 untracked paths. Some paths have both staged and
  unstaged changes. `CFR-Validator-main/src/CMakeLists.txt` is `AM`; its
  existing staged content was not altered by staging commands in PRD 4.
- `git diff --check`: passed (exit 0). Explicit trailing-whitespace checks
  passed for all nine PRD 4 paths listed above.
- `git diff --cached --check`: failed (exit 2) with 212 diagnostics in
  pre-existing staged content, including whitespace in `CFR-Validator-main`
  documentation/build outputs. No staged files were changed by PRD 4.

## Remaining acceptance item

Before any future live SITL upload is considered, start SITL, MAVProxy, probe,
and runner inside a controlled Linux network namespace exposing only `lo`.
The runtime check must report identical runner/SITL namespace identifiers.
Confirm the runtime evidence reports `verified: true` and expected endpoints
before separately requesting approval for any upload. If the check cannot
pass, the runner will continue to reject the affected mode. This PRD did not
exercise or authorize a new upload.
