# FYP Offline Demo Blocker Resolution Report

**Verdict: `OFFLINE_DEMO_READY_WITH_LIMITATIONS`**

## Executive verdict

The two Phase A blockers are resolved for a dedicated offline demonstration:

1. The new [run_offline_demo.sh](../run_offline_demo.sh) reuses the existing out-of-tree integration harness and does not build, replace, rename, or write to `demo/backend/mission_runner`.
2. The offline harness requires an explicit `transport=in_memory` selection and constructs the production `ArduPilotAdapter` around an in-memory implementation of the existing transport interface. A request specifying UDP is rejected before adapter construction.

The command `./demo/run_offline_demo.sh` completed successfully. It ran the normal, invalid-input, degraded-evidence, and Layer 5 non-interference scenarios, repeated the normal scenario for a deterministic-output comparison, and verified external-transport rejection. The existing five-layer harness was extended rather than duplicated. Layer 1 uses the production CFR builder; Layers 2–5 use the production validator, trajectory components, ArduPilot adapter/canonical handoff, and Layer 5 runtime adapter.

This is an offline software demonstration using controlled in-memory telemetry and execution. It does not establish live telemetry, Webots/SITL acceptance, physical actuator feedback, or flight readiness. The complete dashboard launcher remains a separate mode and still uses its existing build-and-copy behavior and Webots UDP path; it is not represented as the offline demo.

## Original blockers and root causes

### Blocker A — runner overwrite risk

`demo/backend/build_runner.sh` built a target and unconditionally copied it over `demo/backend/mission_runner`. At the start of this run that destination was a pre-existing untracked file. The documented `run_demo.sh` therefore could overwrite user data.

**Resolution:** the offline entry point does not call `build_runner.sh` or use the backend runner. It incrementally builds `five_layer_functional_harness` in the already-configured out-of-tree directory `/tmp/l5-hardening-build-20261112`. The original runner is left at its existing path.

### Blocker B — synthetic request used UDP

The existing server translated `demo_synthetic` to `webots_simple`, which creates the Webots adapter and its UDP transport. Thus the original dashboard's synthetic path was not a network-free five-layer run.

**Resolution:** the dedicated offline path invokes the existing five-layer integration harness, whose `ArduPilotAdapter` receives an explicit in-memory `IArduPilotTransport`. The harness refuses all missing or non-`in_memory` transport selections before constructing the adapter. The dashboard path was not changed or run.

## Changes made

- Added [demo/run_offline_demo.sh](../run_offline_demo.sh), which validates the existing build directory and performs an incremental `-j1` build of only the harness target before running the driver. It does not invoke or overwrite the mission-runner binary.
- Added [demo/scripts/offline_five_layer_demo.py](../scripts/offline_five_layer_demo.py), a small sequential scenario driver that calls the real Layer 1 builder and the existing harness. It writes JSON and Markdown evidence into a unique run directory.
- Extended the existing [five_layer_functional_harness.cpp](../../CFR-Validator-main/tests/integration/five_layer_functional_harness.cpp) to require explicit in-memory transport, demonstrate a Layer 2 hard-constraint rejection, and compare complete authoritative Layer 1 CFR, Layer 2 VMP, Layer 3 mission, TCS v2.0 points, and Layer 4 execution signatures before and after Layer 5 assessments.
- Updated [demo/README.md](../README.md) to document the new offline command and to distinguish it from the dashboard/Webots path.
- Updated the existing [integration test driver](../tests/test_five_layer_functional_integration.py) to explicitly select the in-memory transport.
- No production Layer 2–4 contract, TCS v2.0, PRD24 verifier, mission-runner integration, or Layer 5 criticality mapping was changed.
- No LQG/PID/controller work or unrelated cleanup was performed.

## Original runner preservation

| Observation | Before | After final run |
|---|---|---|
| Path | `demo/backend/mission_runner` | `demo/backend/mission_runner` |
| Size | 4,169,328 bytes | 4,169,328 bytes |
| Modification time (Unix seconds) | `1794402925` | `1794402925` |
| SHA-256 | `c9b9bd2140352cb133bb9aabb65bc4285e8fad60dfa8b0b4d327bbd65dad316f` | `c9b9bd2140352cb133bb9aabb65bc4285e8fad60dfa8b0b4d327bbd65dad316f` |

The build script SHA-256 also remained `f3cdad56798f757629740edd62cba38bfe741cae1781c361a21feb0611cf7989`. The offline command never invoked that script. The original untracked executable therefore remained byte-for-byte unchanged as checked by its hash.

## Offline transport and production components

The offline execution path is:

```text
./demo/run_offline_demo.sh
  -> existing /tmp/l5-hardening-build-20261112/tests/unit/five_layer_functional_harness
  -> real Layer 1 build_cfr_from_command
  -> real Layer 2 validate_canonical_cfr_json
  -> real Layer 3 adaptation and trajectory generation
  -> real Layer 4 ArduPilotAdapter
       -> InMemoryArduPilotTransport implementing IArduPilotTransport
       -> canonical_state_from_telemetry
  -> real Layer 5 RuntimeAdvisoryAdapter and approved registry
  -> run-specific JSON/Markdown summary
```

The harness does not construct Webots or `MavlinkArduPilotTransport`. Source inspection of the selected path found no socket creation, `sendto`, TCP connection, or Webots construction in the launcher or driver. The in-memory fake performs the Layer 4 lifecycle locally and returns deterministic telemetry and acknowledgements. Layer 4 canonical state identity, source fields, timestamps, freshness, and provenance are exercised by the existing production canonical handoff and parser.

The offline transport guard was exercised by requesting `transport=udp`; the harness returned exit code 1 with an explicit in-memory transport requirement before creating the adapter. No external transport test was run.

## Demonstration execution

- Entry point: `./demo/run_offline_demo.sh`
- Final command exit status: **0**
- Run ID: `20261112T091748Z-ed1c879b`
- Run directory: [offline demo evidence](./offline_demo_runs/20261112T091748Z-ed1c879b/)
- Machine-readable output: [summary.json](./offline_demo_runs/20261112T091748Z-ed1c879b/summary.json)
- Readable output: [summary.md](./offline_demo_runs/20261112T091748Z-ed1c879b/summary.md)
- Harness build: successful, incremental, one target, `-j1`.
- The driver used sequential subprocess calls. It executed four requested cases, a repeat of normal processing, and one negative transport-selection check.

### Scenario output

| Scenario | Result | Layer 1 | Layer 2 | Layer 3 | Layer 4 | Layer 5 | Key evidence |
|---|---|---|---|---|---|---|---|
| Normal processing | `SUCCESS` | `SUCCESS` | `VALIDATED` | `GENERATED` | `COMPLETED` | `ASSESSED` | Canonical v2 handoff; actual `ArduPilotAdapter`; required evidence supports recovery. Overall Layer 5 state is `DEGRADED` because the production handoff omits optional `heading_deg`. |
| Invalid input | `EXPECTED_REJECTION` | `SUCCESS` | `REJECTED` | `NOT_EXECUTED` | Canonical prepared; execution not submitted | `NOT_ASSESSED` | A deliberately infeasible hard `MIN_SPEED` constraint is rejected by Layer 2 as `CONSTRAINT_VIOLATION`. |
| Degraded telemetry | `SUCCESS` | `SUCCESS` | `VALIDATED` | `GENERATED` | `COMPLETED` | `ASSESSED` | Missing `latitude_deg` is retained as `MISSING`, `CRITICAL`; Layer 5 state is `CRITICAL`, recovery is false. |
| Layer 5 non-interference | `SUCCESS` | `SUCCESS` | `VALIDATED` | `GENERATED` | `COMPLETED` | `ASSESSED` | Full authoritative signatures before and after enabled, disabled, and forced-error reporting match. Forced error is advisory `ERROR`; no actuator or flight-control output exists. |

Repeatability: two normal runs produced equal stable authoritative summaries. The comparison intentionally excludes wall-clock freshness values while including mission identity, full validated CFR representations, Layer 3 mission/waypoint content, TCS points and contract identity, and Layer 4 completion identity.

## Verification commands and results

| Command | Exit | Result |
|---|---:|---|
| `bash -n demo/run_offline_demo.sh` | 0 | Launcher syntax valid. |
| `PYTHONDONTWRITEBYTECODE=1 .venv/bin/python -c 'compile(open("demo/scripts/offline_five_layer_demo.py").read(), "demo/scripts/offline_five_layer_demo.py", "exec")'` | 0 | Driver syntax valid. |
| `cmake --build /tmp/l5-hardening-build-20261112 --target five_layer_functional_harness -j1` | 0 on final attempt | Existing build directory reused; only the affected harness target needed recompilation. |
| `./demo/run_offline_demo.sh` | 0 | Four scenarios passed; repeated normal output matched; external UDP selection rejected. |
| `MISSION_RUNNER_BINARY=/tmp/l5-hardening-build-20261112/mission_runner PYTHONDONTWRITEBYTECODE=1 /home/shreevidya-n/fyp/.venv/bin/python -m unittest demo.tests.test_layer1_to_layer4` | 0 | Existing production mission-runner offline suite: 3/3 tests passed. |

During implementation, two intermediate harness compilation attempts failed: first because I referenced serializer helpers not present in the harness, then because the helper lambda and JSON result reused an identifier. Those errors were corrected locally; the final targeted build and demonstration passed. No broad test suite was run. Historical 69-scenario integration and selected CTest results are preserved in [FIVE_LAYER_FUNCTIONAL_INTEGRATION_REPORT_20261112.md](./FIVE_LAYER_FUNCTIONAL_INTEGRATION_REPORT_20261112.md); this task did not rerun that broad historical suite.

## Safety and evidence limits

- No Internet, network socket, UDP/TCP, MAVLink runtime, Webots, SITL, external endpoint, mission upload/readback, hardware, arming, flight, mode change, actuator, or flight-control operation occurred.
- The existing dashboard launch behavior was not runtime-tested because its launcher may overwrite the pre-existing backend runner and the command path uses UDP. Its source path was not modified; this offline task verifies only the dedicated entry point.
- Layer 4 execution submission and completion are software lifecycle results from the in-memory fake, not physical execution.
- The degraded case is a controlled evidence mutation at the existing harness's Layer 4→5 boundary after a valid canonical baseline. It proves Layer 5 does not promote missing critical evidence to healthy; it does not claim that production Layer 4 emits partial required telemetry.
- The production canonical handoff omits optional `heading_deg`, so normal required evidence can establish recovery while the overall advisory remains `DEGRADED`.
- The invalid input case injects an impossible hard constraint after the valid Layer 1 CFR is built, then exercises the production Layer 2 rejection path; it is not a malformed natural-language command.
- D5 measured actuator feedback is not established. D6 durable history is not established; bounded in-process history remains the documented limitation.
- Offline demonstration readiness is not live SITL acceptance or flight readiness.

## Resource-safety record

- Fresh initial observation: 6.9 GiB RAM total, 2.9 GiB available; swap 1.8/8.0 GiB used; load averages 1.39, 1.21, 1.06.
- Before the first harness build: 2.6 GiB available, swap 1.8 GiB used; build ran with `-j1`.
- Before the final focused regression: 2.7 GiB available, swap 1.8 GiB used; tests ran sequentially.
- Existing `/tmp/l5-hardening-build-20261112` was reused; no other build directory was created.
- No test suites ran in parallel. No process was terminated. No resource interruption occurred.
- The root filesystem was 92% used at baseline, so no repository build artifacts or large datasets were created.

## Repository preservation

- Pre-work status snapshot: [fyp-offline-demo-blocker-resolution.initial-status](/home/shreevidya-n/.copilot/session-state/94ae5e2b-d931-4fc2-aa53-42802256bed9/files/fyp-offline-demo-blocker-resolution.initial-status), 1,169 paths.
- Final path/status snapshot: [fyp-offline-demo-blocker-resolution.final-status](/home/shreevidya-n/.copilot/session-state/94ae5e2b-d931-4fc2-aa53-42802256bed9/files/fyp-offline-demo-blocker-resolution.final-status), 1,179 paths. The 1,169 original paths remain with identical status codes; ten added paths are exactly the offline launcher, driver, three run directories containing two files each, and the two requested reports. Existing staged and unstaged work remains unstaged/unchanged in status.
- Staged summary remains 295 files changed and 25,659 insertions; unstaged tracked summary remains 108 files changed, 16,628 insertions, and 573 deletions. `git diff --check` passes for unstaged tracked changes, and all touched/new text files have no trailing whitespace.
- The original runner and builder hashes are recorded above. The existing historical integration report was not overwritten.
- No `git add`, commit, stash, reset, clean, restore, or destructive checkout was used.
- Status/path comparison cannot prove content-level preservation of all other pre-existing dirty files; only the runner and build script received direct hash comparisons.

## Phase A recommendation

Phase A's preservation-safe offline demonstration blocker is resolved. The new offline command is separate from the existing dashboard/Webots path and passes the specified representative scenarios. Phase A can be declared complete **for the offline software demonstration scope with documented limitations**. Do not infer live simulator or flight acceptance. Phase B has not been started.
