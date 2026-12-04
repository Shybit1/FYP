# Interactive Five-Layer Real-Path Acceptance Report

**Verdict: `INTERACTIVE_PATH_ACCEPTED_WITH_LIMITATIONS`**  
**Execution boundary:** offline, in-memory only; no HTTP server, TCP/UDP socket, Webots, SITL, MAVLink runtime, mission upload, or flight operation was started.

## Result

The healthy interactive request was exercised from the frontend form through the actual backend `Handler.do_POST`, production Layer 1, the existing production five-layer harness, and back into the frontend renderer. The harness uses the production `ArduPilotAdapter` with its deterministic in-memory transport, produces the canonical v2 document through `canonical_state_from_telemetry`, and passes that document to the production Layer 5 runtime adapter. In the healthy scenario the serialized canonical fields observed by Layer 5 exactly equal the fields emitted by Layer 4.

The frontend test invokes the actual JavaScript in a DOM test environment. Its `/command` request is dispatched to the real backend handler with in-memory streams. This is not a browser-to-HTTP-server run; starting the server would violate this PRD's no-network-service/no-socket restriction.

Missing, stale, and invalid evidence scenarios pass through the interactive form and handler, but the existing harness mutates a copy of the canonical document for the Layer 5 assessment. The Layer 4 canonical document remains the actual healthy output. These scenarios verify Layer 5 fail-safe handling and UI reporting, **not** that the production Layer 4 producer emits missing, stale, or invalid critical telemetry. The requested Layer 4 fault-origin verification remains unverified.

## Source-level execution map

| Step | File and function | Data exchanged |
|---|---|---|
| Frontend submission | `demo/frontend/app.js` — `execute()` | Form command, selected adapter mode, run ID; posts `/command`. |
| In-memory request bridge | `demo/tests/interactive_memory_bridge.py` — `MemoryHandler` | JSON request/response over process streams; calls the real `Handler.do_POST`/`do_GET`; no sockets. |
| Backend request | `demo/backend/server.py` — `Handler.do_POST()` | Validates the request and calls `execute_command()`. |
| Layer 1 | `demo/backend/server.py` — `execute_command()` / `build_cfr_from_command()` | Command becomes canonical CFR; run ID and scenario ID are carried onward. |
| Test-only path | `demo/backend/server.py` — `_execute_in_memory_acceptance()` | CFR and controlled scenario are sent to the existing five-layer harness. |
| Layers 2–4 | `CFR-Validator-main/tests/integration/five_layer_functional_harness.cpp` — `main()` | Actual validator, Layer 3 adaptation/generation, production `ArduPilotAdapter`, and in-memory transport. |
| Canonical producer | `CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp` — `canonical_state_from_telemetry()` | In-memory `TelemetrySnapshot` becomes `canonical_aircraft_state.v2`, with source identity, field status, values, timestamps, freshness, and provenance. |
| Layer 5 consumer | `CFR-Validator-main/tests/integration/five_layer_functional_harness.cpp` — `assess_variant()` / `RuntimeAdvisoryAdapter::assess()` | Receives the canonical document; produces advisory assessment and enabled/disabled/forced-error comparison. |
| API response | `demo/backend/server.py` — `_execute_in_memory_acceptance()` / `Handler._send()` | Returns Layer 1–5, Layer 4 canonical document, assessment, run/scenario/correlation IDs, and non-interference evidence. |
| Frontend rendering | `demo/frontend/app.js` — `renderStages()`, `renderLayer4()`, `renderLayer5()` | Displays the returned actual result, canonical state, signal status, and scenario provenance caveat. |

Normal `webots_simple` and `ardupilot_sitl` selections are unchanged. `in_memory_acceptance` is added to the backend mode list and UI only when `MISSION_CONSOLE_ENABLE_TEST_HOOKS=1`. The acceptance test does not call `demo/run_demo.sh` or overwrite the protected runner binary.

## Scenario outcomes

| Scenario | Result | Qualification |
|---|---|---|
| Normal evidence | **PASS** | Production Layer 1–4 path, canonical v2 producer, Layer 5 consumer, backend serialization, and frontend display exercised. Layer 5's observed canonical fields exactly equal Layer 4's fields. |
| Missing critical `latitude_deg` | **PASS for Layer 5/UI; Layer 4 origin unverified** | Layer 5 reports `MISSING`/critical and the UI displays it. The harness injects it into a copy after canonical production. |
| Stale critical `latitude_deg` | **PASS for Layer 5/UI; Layer 4 origin unverified** | Layer 5 reports `STALE`; UI identifies the scenario as a Layer 5 assessment copy. |
| Invalid critical `latitude_deg` evidence | **PASS for Layer 5/UI; Layer 4 origin unverified** | Layer 5 returns `INVALID_INPUT`, recovery remains false, and the UI displays the canonical-envelope mismatch. |
| Non-interference | **PASS** | Existing harness reports identical authoritative signatures for Layer 5 enabled, disabled, and forced-error variants; disabled status is `NOT_ASSESSED`, forced error is `ERROR`, and no actuator/control output is reported. |

The production canonical producer currently requires fresh required fields before it emits a canonical document. Therefore, actual missing/stale/invalid required input at the producer boundary cannot be shown to reach Layer 5 through this harness. This boundary is explicitly not papered over by presenting a fabricated frontend response.

## Verification

All commands were run sequentially after the initial parallel invocation was repeated sequentially.

| Command | Result |
|---|---|
| `node --test demo/tests/test_frontend.js` | **PASS**, 10 tests; includes four actual frontend → in-memory backend-handler → production-harness runs (healthy, missing, stale, invalid). |
| `PYTHONDONTWRITEBYTECODE=1 .venv/bin/python -m unittest discover -s demo/tests -p 'test_interactive_console_observability.py' -v` | **PASS**, 4 tests. |
| `FIVE_LAYER_HARNESS=/tmp/l5-hardening-build-20261112/tests/unit/five_layer_functional_harness PYTHONDONTWRITEBYTECODE=1 .venv/bin/python -m unittest discover -s demo/tests -p 'test_five_layer_functional_integration.py' -v` | **FAIL**, 0 tests passed; the first healthy scenario reaches an existing target-shape assertion and stops. |
| `node --check demo/frontend/app.js` and `node --check demo/tests/test_frontend.js` | **PASS**. |
| Python `ast.parse` on `demo/backend/server.py` and `demo/tests/interactive_memory_bridge.py` | **PASS**. |
| Touched-file trailing-whitespace scan | **PASS**, zero trailing-whitespace lines in all six modified implementation/documentation files. |
| `git diff --check` | **PASS**, exit 0 for unstaged diff. |
| `git diff --cached --check` | **Existing findings**, exit 2 with 90 staged trailing-whitespace findings across the pre-existing staged set. The staged count is unchanged from baseline; none are in files changed for this task. |

The existing out-of-tree harness at `/tmp/l5-hardening-build-20261112/tests/unit/five_layer_functional_harness` was reused. No C++ rebuild was needed: the harness source and test were unchanged, and the existing binary ran the required scenarios. No test suite with network or live-system activity was run.

## Layer 3 discrepancy

The integration test expects the resolved target `{"kind":"WAYPOINT","name":"ALPHA","has_geometry":true}`. The unchanged harness emits the same target with a `geometry` object instead. The test and harness source hashes were captured before this task and remain unchanged; a baseline in-memory harness run confirmed the emitted `geometry` object. The discrepancy was reproduced by the focused existing test above and is independent of this implementation. No Layer 3 contract or production behavior was changed.

## Worktree preservation and resources

Baseline snapshot before edits: **1,227 status paths** — 295 staged paths, 108 unstaged tracked entries, and 932 untracked paths. Baseline diff summaries were 295 staged files (`25,659` insertions) and 108 unstaged files (`16,628` insertions, `573` deletions).

Implementation/documentation paths changed by this task:

- `demo/backend/server.py`
- `demo/frontend/app.js`
- `demo/frontend/index.html`
- `demo/tests/test_frontend.js`
- `demo/tests/interactive_memory_bridge.py` (new)
- `demo/README.md`

Evidence reports added by this task:

- `demo/results/INTERACTIVE_FIVE_LAYER_REAL_PATH_ACCEPTANCE_REPORT_20261112.md`
- `demo/results/INTERACTIVE_FIVE_LAYER_REAL_PATH_ACCEPTANCE_REPORT_20261112.json`

Four Python bytecode cache paths were generated by the first frontend-to-handler test run and preserved, not deleted:

- `demo/backend/__pycache__/ardupilot_sitl.cpython-311.pyc`
- `demo/backend/__pycache__/server.cpython-311.pyc`
- `demo/backend/__pycache__/webots_diagnostic.cpython-311.pyc`
- `webots/controllers/bridge/__pycache__/diagnostic_protocol.cpython-311.pyc`

The later bridge/test runs disable bytecode writing. No baseline paths disappeared. A complete initial hash was not captured for `demo/README.md`; the change was an additive paragraph, but that file's exact pre-edit bytes cannot be independently hash-compared.

At the last pre-report check: 1,232 status paths (295 staged, 108 unstaged, 937 untracked). Final status is recorded below after report creation. No files were staged or committed.

Resource snapshot after focused tests: approximately 2.0 GiB memory available, 5.9 GiB swap free, and 4.4 GiB disk free. No build was run, no background process or service was started, and no unrelated process was terminated.

Protected SHA-256 values were identical before and after the task:

| File | SHA-256 |
|---|---|
| `demo/backend/mission_runner` | `1695901970cc1e86a62560140698c3af81ef0778f64b354e02b995c5211be4d5` |
| `demo/backend/mission_runner.cpp` | `c4bb7bc5212559bc771074f008f1c17c51d54eef74b3b2f9d12449ae8a4008df` |
| `demo/run_demo.sh` | `ac3a74721eb9d13fe1cc0e082e6305b1558260f9df22c7cf2255c253db387102` |
| Five-layer harness source | `16397dff418fa3768e87c0c0983cb9e41108a6ef4ca2b30c22d219ad7b6e1c13` |
| Existing integration test | `fb3ce61f8f2f42f074363eee3ea83ce140f914f664020f24f6722a3177d88063` |
| `CFR-Validator-main/src/layer5/runtime_advisory.cpp` | `b601f7df11e6645975c5da0ee39cefe3052ae7f6adefa3d419eeb40d3613c5f5` |

## Remaining limitations

- No real TCP/HTTP server or graphical browser session was used because sockets and network services are expressly prohibited. The real backend handler and frontend JavaScript were exercised through in-memory request/response streams and a DOM test environment.
- Layer 4-origin missing/stale/invalid critical signal generation remains unverified; those scenarios operate on an assessment copy after the actual canonical producer.
- The existing geometry-shape assertion prevents the broader integration test from proceeding to its later scenario loop.
- Live telemetry, Webots, SITL, MAVLink, mission-protocol, upload/read-back, and flight acceptance remain unverified.

No TCS v2.0, public Layer 2–4 contract, normal adapter, authoritative execution behavior, PRD24 verification, or Layer 5 advisory-only policy was changed.
