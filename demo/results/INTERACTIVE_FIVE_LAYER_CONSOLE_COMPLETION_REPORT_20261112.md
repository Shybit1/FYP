# Interactive Five-Layer Console Completion Report

**Date:** 12 November 2026  
**Verdict:** `CONSOLE_COMPLETE_WITH_LIMITATIONS`

## Summary

The existing interactive console now presents five layer statuses and detailed
Layer 4 / Layer 5 evidence without introducing a second assessment engine or
changing the runner, TCS, transport, or mission-decision behavior.

The backend preserves the canonical planning-state document it passes to the
runner, exposes runner-reported Layer 4 lifecycle/timing and Layer 5 advisory
outputs, and assigns run/correlation identifiers. The frontend shows
available telemetry with actual quality/provenance, canonical state,
mission-lifecycle distinctions, all runtime-returned criticality mappings,
fault/recovery evidence, bounded history metadata, and the explicit advisory
allocation limitation. Absent or malformed information is represented as
unknown/unavailable, not inferred as healthy.

## Production path and root causes

Trace inspected:

`command form -> demo/backend/server.py::execute_command -> Layer 1 CFR builder
-> mission_runner -> Layer 2 validation -> Layer 3 generation -> Layer 4 adapter
-> Layer 5 RuntimeAdvisoryAdapter -> interactive result renderer`

The actual Layer 5 producer is
[RuntimeAdvisoryAdapter::assess](../../CFR-Validator-main/src/layer5/runtime_advisory.cpp),
called through `run_advisory_safely` in
[mission_runner.cpp](../backend/mission_runner.cpp). It serializes the
assessment, per-signal registry classifications, faults, allocation status,
monitor events, and bounded-history metadata. The canonical v2 document is
built/validated in [planning_state.py](../backend/planning_state.py) and passed
to the runner in a temporary state file.

**Layer 4 presentation root cause:** the backend created and passed the
canonical state but returned only the runner's VMP, mission, TCS, and
`flight_execution`; the browser rendered that lifecycle partially. It discarded
the canonical-state input and did not expose a Layer 4 presentation object.

**Layer 5 presentation root cause:** the C++ runner already attached
`layer5_advisory` to its JSON output, but `execute_command` did not copy it into
the interactive API response. The existing frontend had no Layer 5 assessment,
signal, fault, recovery, allocation, or history renderer.

## Field-level source-to-console mapping

| Runtime source | Interactive API / UI |
|---|---|
| Original command and Layer 1 `cfr` / `failure` | Operator command; CFR artifact; Layer 1 status and expandable processing diagnostics. |
| Runner `vmp`, `constraint_results`, Layer 2 failure | VMP artifact; constraint rows with actual values/limits/margins when emitted; failure and downstream status in processing diagnostics. |
| Runner `mission`, `tcs`, points | L3 mission and TCS tabs; trajectory map/profile; expandable table of location, altitude/frame, N/E/D velocity, heading, and timing. |
| Backend-held canonical state passed to runner | `layer4.canonical_state.document`; raw state detail and field table with the emitted status, validity, age, limit, source, and provenance. Missing canonical data stays unavailable. |
| Runner `flight_execution`, adapter timing | Layer 4 adapter lifecycle, transitions, execution identity, prepare/submit/connect timings, and distinct generated/submitted/acknowledged/executing/completed/failed/unknown states. Read-back, verification, and home reference are explicitly UNKNOWN where this path emits none. |
| Runner `layer5_advisory.assessment` | Runtime overall state; signals with runtime requiredness/criticality, quality, value, reason, and provenance; faults; recovery and unresolved conditions. No frontend registry copy is used. |
| Runner allocation recommendation and history metadata/events | Non-executable allocation JSON and reason; monitor events and bounded/in-process, non-durable history status, retained/dropped/truncated counts. |
| Backend execution ID / CFR command ID | `run_id` and `correlation_id`, displayed with the advisory evidence. |

Transport labels are mode-derived. The API explicitly says transport
configuration details are not emitted and avoids exposing sensitive settings.
No adapter connection or telemetry-readiness state is invented when the runner
does not provide it. A synthetic demo state is not represented as canonical
telemetry.

## Changes

- [server.py](../backend/server.py): additive `layer4`, `layer5_advisory`,
  `run_id`, and `correlation_id` fields; canonical input is retained for
  reporting; absent upstream Layer 5 remains NOT_ASSESSED; malformed output is
  an explicit reporting error. Existing authoritative `status`, Layer 2/3
  outputs, TCS, and flight-execution response remain intact.
- [index.html](../frontend/index.html), [app.js](../frontend/app.js), and
  [observability.css](../frontend/observability.css): five-layer overview,
  Layer 4 and Layer 5 detail panels, actual signal/fault/history rendering,
  expandable diagnostics, and trajectory table.
- [test_interactive_console_observability.py](../tests/test_interactive_console_observability.py)
  and [test_frontend.js](../tests/test_frontend.js): response passthrough,
  Layer 5 exception isolation, missing/malformed handling, evidence display,
  and quality-state rendering tests.
- [README.md](../README.md): describes the interactive five-layer reporting
  path and its evidence boundaries.

No changes were made to Layer 1–3 production behavior, TCS v2.0, Layer 4
transport or execution semantics, Layer 5 authority, the PRD24 verifier,
`run_demo.sh`, or the mission-runner binary/source.

## Verification

| Check | Result |
|---|---|
| `PYTHONDONTWRITEBYTECODE=1 .venv/bin/python -m unittest discover -s demo/tests -p 'test_interactive_console_observability.py' -v` | Exit 0; 4 tests passed. |
| `node --check demo/frontend/app.js` | Exit 0. |
| `node --test demo/tests/test_frontend.js demo/tests/frontend_startup.test.js` | Exit 0; 27 tests passed. |
| `ctest --test-dir /tmp/l5-hardening-build-20261112 -R 'Layer5(FaultRecovery\|AircraftStateIntegration)Tests' --output-on-failure -j1` | Exit 0; 2 Layer 5 tests passed sequentially. |
| `MISSION_RUNNER_BINARY=/tmp/l5-hardening-build-20261112/mission_runner PYTHONDONTWRITEBYTECODE=1 .venv/bin/python -m unittest discover -s demo/tests -p 'test_layer1_to_layer4.py' -v` | Exit 0; 3 software-only production-runner tests passed. |
| `PYTHONDONTWRITEBYTECODE=1 ./demo/run_offline_demo.sh --summary` | Exit 0; PASS; four existing offline scenarios, repeatability, external-transport rejection, and no physical outputs; run `20261112T111331Z-74a69e7f`. |
| Local browser console at `http://127.0.0.1:18080/` | Opened successfully. The command submission was intercepted with a clearly synthetic fixture to avoid invoking the runner/build script. The page rendered five layers, lifecycle, canonical-unavailable status, NOT_ASSESSED Layer 5, and trajectory. Local server stopped after verification. |
| `git diff --check` | Exit 0; no whitespace errors. |
| `FIVE_LAYER_HARNESS=/tmp/l5-hardening-build-20261112/tests/unit/five_layer_functional_harness PYTHONDONTWRITEBYTECODE=1 .venv/bin/python -m unittest discover -s demo/tests -p 'test_five_layer_functional_integration.py' -v` | **Failed** at an existing test expectation: expected target summary `has_geometry: true`, while actual harness output has the `geometry` object. No Layer 1–3 contract or behavior was changed to mask this mismatch. The test stopped at that assertion; remaining cases in that one test were not reached. |

Browser verification confirms the real page/stylesheet/script and frontend
rendering, but uses an intercepted synthetic response rather than a command
executed by the production runner. Production response construction and
exception isolation were covered separately by in-process API tests; the
production runner advisory path was covered by the 3 passing integration tests.

## Safety and resource boundaries

- No SITL, Webots runtime, MAVLink session, telemetry endpoint, upload/read-back,
  arming, mode change, or actuator operation was performed.
- The temporary interactive server bound only to `127.0.0.1`; diagnostic
  provider configuration was absent, so no provider was started. It was stopped
  after browser verification.
- No C++ build was required for these reporting/UI changes; the existing
  out-of-tree runner and harness were reused for tests.
- The original [mission_runner](../backend/mission_runner) SHA-256 remained
  `1695901970cc1e86a62560140698c3af81ef0778f64b354e02b995c5211be4d5`.
- At initial capture, available memory was 2.5 GiB, swap use 1.7 GiB, and root
  filesystem free space 4.5 GiB. Final observed available memory was 2.3 GiB,
  swap use 2.3 GiB, and root filesystem free space 4.5 GiB.

## Worktree preservation and changed paths

Initial status capture: 1,217 paths; 295 staged paths, 108 unstaged tracked
entries, 922 untracked paths. Final capture before creating these two reports:
1,225 paths; 295 staged paths, 108 unstaged tracked entries, 930 untracked
paths. The staged and unstaged counts are unchanged. The eight additional
untracked paths consist of this task's two new implementation/test files and
the six files generated by its new offline demo run. After report creation the
expected total is 1,227 paths, 295 staged, 108 unstaged tracked, and 932
untracked. No files were staged or committed.

The repository has no resolvable `HEAD`, and the kickoff snapshot did not retain
a complete path-by-path status listing. Therefore, preserving the total
pre-existing status counts and selected hashes is confirmed, but preservation
of every original path/status code cannot be conclusively proven. No unrelated
existing report was overwritten.

Task paths:

- `demo/backend/server.py`
- `demo/frontend/index.html`
- `demo/frontend/app.js`
- `demo/frontend/observability.css` (new)
- `demo/tests/test_frontend.js`
- `demo/tests/test_interactive_console_observability.py` (new)
- `demo/README.md`
- `demo/results/offline_demo_runs/20261112T111331Z-74a69e7f/health_assessment.json`
- `demo/results/offline_demo_runs/20261112T111331Z-74a69e7f/layer_events.json`
- `demo/results/offline_demo_runs/20261112T111331Z-74a69e7f/scenario_outputs.json`
- `demo/results/offline_demo_runs/20261112T111331Z-74a69e7f/summary.json`
- `demo/results/offline_demo_runs/20261112T111331Z-74a69e7f/summary.md`
- `demo/results/offline_demo_runs/20261112T111331Z-74a69e7f/telemetry_snapshot.json`
- `demo/results/INTERACTIVE_FIVE_LAYER_CONSOLE_COMPLETION_REPORT_20261112.md`
- `demo/results/INTERACTIVE_FIVE_LAYER_CONSOLE_COMPLETION_REPORT_20261112.json`

## Remaining limitations

- Browser command response used an intercepted synthetic fixture, not a
  production-runner command; no actual live telemetry was used.
- Layer 4 transport internals, home reference, read-back, and verification are
  not emitted by this console path and are displayed as unavailable/unknown.
- Layer 5 recovery eligibility is not a separate production field and is
  displayed as UNKNOWN. Fault provenance is not emitted by the runtime. History
  remains bounded in-process and non-durable.
- The established five-layer integration test has the target-shape assertion
  mismatch documented above.
- No live SITL, Webots, or physical acceptance is claimed.
