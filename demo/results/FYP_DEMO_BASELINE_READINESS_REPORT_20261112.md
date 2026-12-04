# FYP Demo Baseline Readiness Report

**Verdict: `NOT_READY_BLOCKED`**

## Executive verdict

The repository's documented entry point is `./demo/run_demo.sh`. Its intended dashboard flow starts a loopback HTTP server, and its “Synthetic demo (no live telemetry)” request does not remain within Layers 1–3: `demo_synthetic` is translated to `webots_simple`, which creates the production UDP `WebotsAdapter` and sends a command through its UDP transport. That is not safe to execute under this task's offline/no-network restrictions without a specifically authorized in-memory demonstration path.

The launcher also unconditionally builds and copies a new binary over the pre-existing untracked `demo/backend/mission_runner`. The server's cache check would likewise trigger a rebuild because the existing binary predates the runner source. I did not overwrite that file or launch the command. No source fixes were made. Consequently, the complete documented demonstration was **not run**, and A6/A7 remain **NOT VERIFIED**. Historical offline five-layer harness and mock-runner evidence is recorded below but does not substitute for running the actual demonstration entry point.

Do not treat this verdict as evidence that the underlying layers fail; the blocker is safe execution and preservation of the existing binary, not a reproduced pipeline failure.

## Baseline and preservation

- Repository root: `/home/shreevidya-n/fyp`.
- Branch: `main`.
- `HEAD`: **unavailable**. `git rev-parse HEAD` reported an ambiguous revision and `git log -1` reported that `main` has no commits yet.
- Full pre-work `git status --porcelain=v1 -uall` snapshot: [fyp-demo-baseline-20261112.initial-status](/home/shreevidya-n/.copilot/session-state/94ae5e2b-d931-4fc2-aa53-42802256bed9/files/fyp-demo-baseline-20261112.initial-status), containing 1,167 paths.
- Initial staged summary: 295 files changed, 25,659 insertions.
- Initial unstaged summary: 108 files changed, 16,628 insertions, 573 deletions.
- Initial untracked status entries: 872.
- The new report files were absent at baseline. No other repository files were edited, staged, or committed in this run.
- Final path/status comparison is recorded after report generation below. Since the baseline is a Git status snapshot rather than a content snapshot, it cannot establish byte-for-byte preservation of pre-existing dirty files.

### Existing build and demo artifact state

- Reusable out-of-tree build `/tmp/l5-hardening-build-20261112` exists and has a CMake cache pointing to this repository. It was not rebuilt.
- The documented demo script's default CMake build directory `/tmp/fyp-mission-console-build` also exists and is configured for this repository. It was not used.
- `demo/backend/mission_runner` existed before this run as an untracked 4,169,328-byte file. It was older than `demo/backend/mission_runner.cpp` and `CFR-Validator-main/build/src/libcfr_validator_impl.a`.
- `demo/backend/build_runner.sh` always invokes CMake build and then `cp`s the resulting executable to `demo/backend/mission_runner`. Running the documented launcher would therefore overwrite pre-existing user data.
- The server's `ensure_runner()` compares those timestamps and would invoke the same build script before processing a command. That behavior was inspected, not executed.

## Actual demonstration entry point and execution

The entry point documented in [demo/README.md](../README.md) is:

```sh
./demo/run_demo.sh
```

The script calls [demo/backend/build_runner.sh](../backend/build_runner.sh), exports the normalizer import path, and executes [demo/backend/server.py](../backend/server.py). The server binds to `127.0.0.1` and serves the frontend/API. The documented synthetic request is a `POST /command` with `{"command":"GO TO WAYPOINT ALPHA","adapter_mode":"demo_synthetic",...}`.

**Execution result:** Not run. The build/copy would overwrite the existing untracked runner. Separately, the command path is not a network-free L1–L3-only path:

1. `server.py` maps `demo_synthetic` to runner mode `webots_simple`.
2. `mission_runner.cpp::build_adapter("webots_simple")` constructs `WebotsAdapter`.
3. `webots_adapter.cpp`'s UDP transport creates/binds UDP sockets and `send_command()` calls `sendto()`.

No launcher, local server, browser, simulator, command request, socket, or network transport was started. No output or generated demo artifacts are claimed for this run. The complete offline demonstration therefore cannot be reported as passed.

## Five-layer execution map

| Layer | Actual component and supported path | Evidence and result | Limitation |
|---|---|---|---|
| 1 — Input/mission processing | `cfr_builder.pipeline.build_cfr_from_command` via the demo server | Historical five-layer harness invoked the real builder; historical mission-runner tests exercised the runner path. **Historical PASS; not rerun here.** | The dashboard itself was not launched this run. |
| 2 — Validation | `validate_canonical_cfr_json` in `demo/backend/mission_runner.cpp` | Historical harness and selected offline regression targets passed. **Historical PASS.** | No new demo-request output was collected. |
| 3 — Adaptation/generation | `L2ToL3Adapter` and `TrajectoryGenerator` in the runner | Historical integration harness asserted generated mission and TCS v2.0; selected CTest target passed. **Historical PASS.** | No new dashboard artifact was generated. |
| 4 — Telemetry/execution adapter | Documented synthetic request routes to production `WebotsAdapter` over UDP; prior harness separately exercised `ArduPilotAdapter` using an in-memory `IArduPilotTransport` | Prior harness verified actual ArduPilot adapter/canonical handoff with in-memory transport. **Historical harness PASS.** | The actual dashboard Webots UDP command path was not run. The prior in-memory transport harness is not the dashboard's Layer 4 path. |
| 5 — Advisory/reporting | `RuntimeAdvisoryAdapter` is used when canonical Layer 4 evidence is supplied; synthetic runner state is explicitly non-canonical and its Layer 5 report remains `NOT_ASSESSED` | Prior canonical integration and mission-runner tests verified the adapter, registry, recovery, and error isolation. **Historical PASS for those test paths.** | The synthetic dashboard mode cannot establish a Layer 5 assessment from real canonical Layer 4 evidence. |

The actual supported demonstration path is therefore not a fully offline five-layer path. The historical harness did establish an offline Layer 1→Layer 5 test path, but it does not demonstrate the frontend/server entry point or its Webots UDP adapter.

## Defects, corrections, and scope

- **No code changes or fixes were made.**
- The build-and-copy behavior and synthetic-to-Webots UDP routing are concrete blockers to safely executing this demonstration under the current preservation and no-network constraints.
- No correction was attempted because redirecting the synthetic demo to a test-only adapter, changing runner integration, or introducing an in-memory transport into the user-facing path would alter the existing demo architecture and needs an explicitly approved scope.
- No new regression test was needed for a fix because no fix was made.
- No LQG/controller implementation, protected contract change, TCS change, PRD24 change, or Layer 5 authority change was made.

## Verification evidence

### Executed in this stabilization run

No build, test suite, server, simulator, network transport, or demonstration request was executed. Read-only activities were limited to Git status/baseline capture, resource inspection, and inspection of the documented launcher, server, runner, and Webots adapter paths.

### Reused historical evidence (not rerun)

The prior [five-layer functional integration report](FIVE_LAYER_FUNCTIONAL_INTEGRATION_REPORT_20261112.md) records:

| Historical command | Recorded result | Scope |
|---|---|---|
| `cmake --build /tmp/l5-hardening-build-20261112 --target five_layer_functional_harness layer5_fault_recovery_tests layer5_aircraft_state_integration_tests mission_runner -j2` | Exit 0 | Build at that earlier milestone; not a build in this stabilization run. |
| `ctest --test-dir /tmp/l5-hardening-build-20261112 --output-on-failure -R '^(CFRValidatorUnitTests\|Layer3AcceptanceTests\|Layer4AdapterTests\|Layer5FaultRecoveryTests\|Layer5AircraftStateIntegrationTests)$'` | Exit 0; 5/5 selected targets passed | Sequential CTest at the earlier milestone. |
| `PYTHONDONTWRITEBYTECODE=1 /home/shreevidya-n/fyp/.venv/bin/python -m unittest demo.tests.test_five_layer_functional_integration` | Exit 0; 1 unittest and 69 sequential scenario invocations passed | Offline in-memory Layer 4→Layer 5 test harness. |
| `MISSION_RUNNER_BINARY=/tmp/l5-hardening-build-20261112/mission_runner PYTHONDONTWRITEBYTECODE=1 /home/shreevidya-n/fyp/.venv/bin/python -m unittest demo.tests.test_layer1_to_layer4` | Exit 0; 3/3 tests passed | Production mission-runner software-only test path. |
| Selected `demo.tests.test_planning_state.PlanningStateTests` test methods | Exit 0; 6/6 passed | Offline planning-state contract tests. |

Those historical outputs were recorded in the prior session/report; no separate durable raw test-log paths were provided there. They are not represented as tests executed by this stabilization run.

## Resource-safety record

- Initial observation: 6.9 GiB RAM total, 4.6 GiB used, 948 MiB free, 2.3 GiB available; swap 1.2/8.0 GiB used; load averages 0.80, 1.13, 1.18.
- Later read-only observation: 2.3 GiB available, 1.2/8.0 GiB swap used; load averages 1.34, 1.07, 1.14.
- No build or test parallelism was used in this run; no build or test was started.
- Existing build directories were inspected and preserved. No new build directory was created.
- No memory, CPU, disk, or system-stability interruption occurred. No process was terminated.

## Acceptance criteria

| ID | Result | Evidence |
|---|---|---|
| A1 | PASS | Complete pre-work porcelain status snapshot saved at the path above. Branch `main`; no resolvable `HEAD`. |
| A2 | PASS (status-level only) | Final comparison found no missing baseline paths or changed baseline status codes. Content-level preservation cannot be proved from status snapshots. |
| A3 | PASS | Documented entry point is `./demo/run_demo.sh`. |
| A4 | PASS | Actual component path for each layer is mapped above, including the distinction between dashboard path and historical harness. |
| A5 | PASS (historical/test paths); NOT VERIFIED (dashboard run) | Historical harness exercised real production components where supported; dashboard entry point was not executed. |
| A6 | NOT VERIFIED | Full demo launch and successful command were not run due binary-overwrite and UDP transport safety blockers. |
| A7 | NOT VERIFIED | No new demo output/artifacts were generated or checked. |
| A8 | PASS | No defect fix was required/performed within safe, authorized scope. |
| A9 | PASS (historical evidence only) | Relevant prior regression results are documented above; not rerun because no code changed. |
| A10 | PASS (historical evidence only) | Prior tests/report verified Layer 5 advisory-only behavior and error isolation. |
| A11 | PASS for this run | No source changes were made to TCS v2.0, protected contracts, or PRD24. |
| A12 | PASS | No Internet, socket, simulator, MAVLink, mission, hardware, or flight activity occurred. |
| A13 | PASS | No expensive build/tests or background processes were launched. |
| A14 | PASS (status-level) | Baseline/final path and status-code comparison below. |
| A15 | PASS | This report and its JSON companion were generated. |

## Worktree comparison and final state

The pre-work snapshot had 1,167 paths. Final comparison after creating the reports found 1,169 paths: all 1,167 baseline paths remain and retain their status codes; the only new paths are these two reports:

- `demo/results/FYP_DEMO_BASELINE_READINESS_REPORT_20261112.md`
- `demo/results/FYP_DEMO_BASELINE_READINESS_REPORT_20261112.json`

No source or build artifacts changed during this run. No files were staged or committed. Existing staged and unstaged repository changes remain extensive; this run did not attempt to normalize them. The worktree contains no resolvable `HEAD`, so a commit-relative diff is unavailable.

## Remaining limitations and recommendation

- Offline test-harness integration is distinct from the user-facing demo path.
- The actual dashboard synthetic path routes to a UDP Webots adapter; it was not run.
- No live Layer 4 telemetry, Webots simulation, SITL, external endpoint, or live aircraft behavior was tested.
- Layer 5 remains advisory and cannot establish measured actuator feedback; the D5 limitation remains.
- Layer 5 history is bounded/in-process unless durable storage is separately established; the D6 limitation remains.
- Demonstration readiness is not flight readiness.

**Phase B recommendation:** Do not begin **Existing Controller Architecture Investigation** until the project owner chooses a preservation-safe, offline execution path for the documented demo (for example, an explicitly approved in-memory demo seam) or authorizes the required local simulator/transport activity. No Phase B investigation or implementation was started.
