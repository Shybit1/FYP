# Unified Demo Architecture and Gap Report

**Document:** BM-MASTER-PRD-01 Stage 0
**Date:** 13 November 2026
**Status:** Stage 0 audit snapshot with implementation follow-up
**Verdict:** `IMPLEMENTATION_IN_PROGRESS`

> **Current-state note:** The findings below describe the initial Stage 0
> snapshot unless explicitly identified as the follow-up. Since that snapshot,
> the interactive offline path, unified navigation, and Layer 4 telemetry-input
> fault injection have been implemented. The current evidence and remaining
> limitations are recorded in the follow-up section at the end of this report.

## Historical Stage 0 scope and preservation

This report records the Stage 0 architecture audit. No application, production,
test, or documentation source files were changed. The only new files are this
report and its JSON companion.

The worktree was already heavily modified before the audit:

- Branch: `main`
- `git status --porcelain=v1 -uall`: 1,234 entries; 295 staged entries,
  108 unstaged entries, and 939 untracked entries.
- Unstaged diff summary: 108 files changed, 16,628 insertions, 573 deletions.
- Staged diff summary: 295 files changed, 25,659 insertions.
- All inspected demo implementation paths are already untracked. Their
  authorship and relationship to prior work cannot be established from Git
  history in this worktree.
- Protected paths were not rebuilt or modified.

Initial protected-file SHA-256 values:

| Path | SHA-256 |
|---|---|
| `demo/backend/mission_runner` | `1695901970cc1e86a62560140698c3af81ef0778f64b354e02b995c5211be4d5` |
| `demo/backend/server.py` | `eb4387abea3cd365303c2012dbee24c1e55f47ffee0473498ca88250ec3c58d1` |
| `demo/frontend/index.html` | `f1c3aee5cd679224e5d643ee3f25eb713ca0b820c1b636c045c05a19849aa506` |
| `demo/frontend/app.js` | `6592de257f7c1888ba26e29b004c55c1241078e8aea9f19a235de3d061eef3f3` |
| `CFR-Validator-main/src/ardupilot/canonical_state_handoff.cpp` | `92d800b3e0ef7f350880564e4de3d32adeee03689156c5a464f12c7cead233d5` |
| `CFR-Validator-main/src/layer5/runtime_advisory.cpp` | `b601f7df11e6645975c5da0ee39cefe3052ae7f6adefa3d419eeb40d3613c5f5` |

No staging, commit, reset, clean, restore, or checkout operation was performed.
The existing `mission_runner` binary was not rebuilt. No server, simulator, or
external transport was started.

Final status after adding the two Stage 0 reports: 1,236 entries; 295 staged
entries, 108 unstaged entries, and 941 untracked entries. `git diff --check`
passed. `git diff --cached --check` reported existing whitespace issues in
staged files including `CFR-Validator-main/README.md` and generated files under
`CFR-Validator-main/build`; these were not modified to avoid unrelated changes.

## Existing architecture and execution map

### Interactive console

1. `demo/run_demo.sh` calls `demo/backend/build_runner.sh`, sets the
   normalizer import path, and starts `demo/backend/server.py`.
2. The server serves `demo/frontend/index.html` and handles `POST /command`.
3. `execute_command()` builds the CFR using the production Python
   `cfr_builder.pipeline.build_cfr_from_command`.
4. In normal modes, the backend invokes `demo/backend/mission_runner` with the
   selected adapter mode and any canonical planning-state file.
5. The runner performs the production Layer 2 and Layer 3 processing and its
   Layer 4 path. It serializes its result and any Layer 5 advisory to the
   backend.
6. `demo/frontend/app.js` renders the response, timeline, Layer 4 evidence,
   Layer 5 advisory, trajectory, and bounded in-page recent-command list.

The existing interactive `in_memory_acceptance` option is enabled only by
`MISSION_CONSOLE_ENABLE_TEST_HOOKS=1`. It invokes the five-layer harness from
the backend and is not an ordinary, production-facing offline source mode.
The regular console adapter options include synthetic and runtime-specific
paths; the console does not currently default to the production in-memory
five-layer pipeline.

### Offline production integration

`demo/run_offline_demo.sh` builds only the existing out-of-tree
`five_layer_functional_harness` target in `/tmp/l5-hardening-build-20261112`
with `-j1`, then invokes `demo/scripts/offline_five_layer_demo.py`.

The harness uses an in-memory `IArduPilotTransport` implementation. Its current
healthy path connects an `ArduPilotAdapter`, reads the transport's
`TelemetrySnapshot`, calls `canonical_state_from_telemetry()`, parses the
canonical v2 document, validates and adapts the mission, executes against the
in-memory adapter, and calls the production `RuntimeAdvisoryAdapter`.
Layer 5 compares the source identity and canonical fields; non-interference
signatures cover the authoritative outputs.

The offline driver writes unique run directories containing summary, event,
scenario-output, telemetry-snapshot, and health-assessment artifacts. The
read-only dashboard loads these saved artifacts.

### Existing dashboard and reports

`demo/backend/dashboard_server.py` and `demo/frontend/dashboard.html` /
`dashboard.js` provide a separate loopback-only read-only application. It
browses saved offline run artifacts, telemetry, Layer 5 health, events and
scenario summaries, and supports JSON and Markdown exports. Its deterministic
fake telemetry option is an explicitly simulated display fixture; it does not
execute the production pipeline. This server is separate from the interactive
console server.

## Verified gaps against the master PRD

### 1. No unified application shell

The mission console and evidence dashboard are separate pages and servers.
There is no shared application navigation or single shell exposing all
requested sections. The current mission console is primarily a command text
input, not a structured CFR-backed mission configuration form.

### 2. Scenario execution is not an interactive laboratory

The offline driver currently runs a small set of scenarios (normal processing,
Layer 2 invalid input, one missing critical signal, and non-interference).
Broader scenario coverage exists in the integration test, but there is no
interactive catalog, controlled scenario execution UI, run comparison flow,
or recovery sequence interface.

### 3. Critical evidence faults are not produced at the Layer 4 input boundary

The harness currently creates a healthy `TelemetrySnapshot` for every
scenario, connects the production adapter, and creates the canonical document
before applying `critical_missing`, `critical_stale`, `critical_invalid`, and
related mutations. Those mutations are applied to a copy of the canonical
document for Layer 5 assessment. The UI's note accurately calls this a
"Layer 5 canonical-evidence assessment copy"; it is not proof that Layer 4
received or emitted the injected fault.

The production canonical serializer currently rejects missing required
position/altitude/velocity fields, stale required fields, invalid true-north
heading inputs, and non-finite values. It serializes optional absent/stale
fields as `UNAVAILABLE`, with a reason for stale values. The canonical v2
parser and Layer 5 envelope validator preserve strict state/evidence
consistency. Therefore, under the current contract and implementation,
missing/stale required critical telemetry generally prevents canonical state
production and cannot be passed as a valid state to Layer 5. This is an
architectural limitation requiring an explicit contract/product decision; it
must not be hidden by fabricating state or by claiming post-handoff mutation as
Layer 4 evidence.

### 4. Fault and error UI behavior needs a real interactive offline path

The current frontend renders returned Layer 4 and Layer 5 artifacts, and the
frontend test invokes the real backend handler through an in-memory bridge.
However, the selectable production in-memory route is test-hook gated. The
current UI therefore does not provide an ordinary offline interactive route
to execute the real five-layer path and inspect actual Layer 4 input faults.

### 5. History, dashboard, and export are only partially integrated

The read-only dashboard can browse saved offline runs and export their
evidence. The console's recent history is in-page and bounded, while status
records are in-memory. There is no common run store and navigation joining
console execution with dashboard history and exports. The existing run
artifacts are offline and non-durable; the UI and reports must continue to say
so.

### 6. Geometry assertion mismatch

The focused test
`demo.tests.test_five_layer_functional_integration.FiveLayerFunctionalIntegrationTests.test_complete_pipeline_quality_recovery_and_non_interference`
was run using the existing prebuilt harness and failed at the target assertion.
The test expects
`{"kind":"WAYPOINT","name":"ALPHA","has_geometry":true}`. The actual Layer 3
result is
`{"kind":"WAYPOINT","name":"ALPHA","geometry":{"altitude":56.0,"altitude_reference":"AGL","latitude":37.0001,"longitude":-121.9999}}`.
This is a test expectation/output-shape mismatch; no production contract change
is warranted. Since the harness and test files are untracked in this worktree,
the mismatch's historical origin cannot be determined from Git history.

## Focused verification performed

| Command | Result |
|---|---|
| `python -m pytest demo/tests/test_layer1_to_layer4.py -q` | Exit 0; 3 passed in 47.06 s |
| `node demo/tests/test_frontend.js` | Exit 0; 10 passed, 0 failed |
| `PYTHONDONTWRITEBYTECODE=1 FIVE_LAYER_HARNESS=/tmp/l5-hardening-build-20261112/tests/unit/five_layer_functional_harness PYTHONPATH=CNL-Normalizer-main .venv/bin/python -m unittest demo.tests.test_five_layer_functional_integration.FiveLayerFunctionalIntegrationTests.test_complete_pipeline_quality_recovery_and_non_interference` | Exit 1; failed at the `has_geometry` assertion described above |

These results establish focused existing behavior only. They do not establish
full unified-demo acceptance or the required Layer 4 input-boundary fault
propagation.

## Resource and safety observations

At audit time, available memory was approximately 3.7 GiB and `/tmp` had
approximately 3.2 GiB free. The repository filesystem had approximately
4.3 GiB free (93% used). No build was run in this Stage 0 audit. Any subsequent
build must reuse the existing out-of-tree directory, use `-j1`, and check
resource conditions again.

No SITL, Webots, MAVLink runtime, external endpoint, mission upload, or flight
operation was started. No actuator or flight-control output was produced.

## Stage 0 conclusion

Reusable production components and an offline in-memory Layer 1–5 harness
already exist. The primary gaps are the unified shell and ordinary interactive
offline route, interactive scenario/report integration, and the lack of
contract-compatible Layer 4 canonical output for missing/stale required
critical telemetry. The geometry assertion should be corrected as a test-only
expectation in a separate verification step.

## Follow-up implementation and verification

The following changes were made after the Stage 0 snapshot. All listed demo
paths were already untracked in the initial worktree, so their pre-existing
authorship cannot be conclusively separated from this work.

- `demo/backend/server.py`: added ordinary `offline_in_memory` request mode
  using the production five-layer harness, plus same-server read-only dashboard
  routes and explicit Layer 4 canonical-rejection serialization.
- `demo/frontend/index.html`, `app.js`, `dashboard.html`, `dashboard.js`, and
  `navigation.css`: unified console/dashboard navigation, offline scenario
  controls, and namespaced dashboard API requests.
- `CFR-Validator-main/tests/integration/five_layer_functional_harness.cpp`:
  injects missing, stale, and invalid evidence at the in-memory Layer 4
  transport input and reports fail-closed rejection evidence. No Layer 2–4
  public contract or production behavior was changed.
- `demo/tests/test_interactive_console_observability.py`,
  `demo/tests/test_frontend.js`, and `demo/README.md`: focused API/UI coverage
  and usage documentation.
- `demo/tests/test_five_layer_functional_integration.py`: corrected the
  Layer 3 result assertion to check the emitted `geometry` object rather than
  the obsolete `has_geometry` boolean; no production contract changed.

### Current execution and evidence

The ordinary interactive `offline_in_memory` mode runs Layer 1 processing,
the production Layer 2/3 pipeline, the in-memory production Layer 4 adapter and
canonical-v2 producer, then passes that canonical output to the production
Layer 5 runtime advisory adapter. The backend returns that result to the
interactive frontend. The read-only dashboard is available from the same
server at `/dashboard`, with its API isolated under `/dashboard-api/`.

The healthy UI scenario verifies the canonical document received by Layer 5
matches the Layer 4-produced document. For missing, stale, or invalid values
in each of the seven required critical signals, the fault is injected at the
Layer 4 in-memory transport boundary. The current canonical-v2 producer and
adapter reject those inputs before a valid canonical state can be passed to
Layer 5. The backend therefore reports a Layer 4 rejection, Layer 5
`NOT_ASSESSED`, and submission `NOT_REACHED`; it does not fabricate a state or
report a healthy assessment. For stale true-north heading, rejection occurs
during canonical construction; the other required stale fields are rejected
by the adapter readiness check. Separate post-canonical Layer 5 assessment
copies remain labeled as such and are not represented as Layer 4 fault
propagation.

The follow-up also injects the seven optional warning signals at the Layer 4
transport boundary. For five signals (`pitch_deg`, `roll_deg`, `airspeed_mps`,
`fuel_remaining_percent`, and `energy_state`), missing and stale values become
canonical-v2 `UNAVAILABLE` records with `SOURCE_FIELD_NOT_PUBLISHED` or
`STALE_AT_SNAPSHOT`, and Layer 5 receives the exact Layer 4 field records.
Non-finite values for those emitted signals are rejected during canonical
construction, leaving Layer 5 `NOT_ASSESSED`. There are two scoped contract /
pipeline limitations:

- Legacy compass `heading_deg` is not emitted by canonical-v2. Missing, stale,
  or invalid injected compass heading therefore remains absent from canonical
  evidence; Layer 5 reports `MISSING`, and the UI explicitly shows
  `canonical_field_emitted=false`. This is not evidence that the invalidity
  itself survived canonical-state construction.
- Missing or stale `altitude_agl_m` produces an unavailable canonical field,
  but the selected AGL-referenced waypoint then fails Layer 3 generation
  (`AGL altitude is required by this waypoint`). The actual pipeline stops
  before Layer 5, so those two scenarios are recorded as upstream-blocked,
  not as Layer 5 assessments.

The scenario UI now renders the Layer 4 injected signal, quality, canonical
state production, field-emission status, and rejection stage when available.
This keeps absent or rejected evidence distinguishable from healthy evidence.

### Follow-up focused checks

| Command | Result |
|---|---|
| `node demo/tests/test_frontend.js` | Exit 0; 13 passed, including healthy interactive backend/UI flow, all seven required signals × missing/stale/invalid Layer 4 input faults, and optional warning input scenarios |
| `python -m pytest demo/tests/test_interactive_console_observability.py demo/tests/test_dashboard_observability.py -q` | Exit 0; 11 passed |
| `node --test demo/tests/frontend_startup.test.js` | Exit 0; 18 passed |
| `PYTHONDONTWRITEBYTECODE=1 FIVE_LAYER_HARNESS=/tmp/l5-hardening-build-20261112/tests/unit/five_layer_functional_harness PYTHONPATH=CNL-Normalizer-main .venv/bin/python -m unittest demo.tests.test_five_layer_functional_integration.FiveLayerFunctionalIntegrationTests.test_complete_pipeline_quality_recovery_and_non_interference` | Exit 0; 1 passed; 90 deterministic harness invocations |
| `cmake --build /tmp/l5-hardening-build-20261112 --target five_layer_functional_harness -j1` | Exit 0; rebuilt the updated in-memory integration harness |
| `node --test --test-name-pattern='optional warning faults' demo/tests/test_frontend.js` | Exit 0; 1 passed, exercising Layer 4 missing/stale/invalid warning inputs through the actual interactive backend and UI, including explicit Layer 3 blocks for missing/stale AGL |
| `git diff --check` | Exit 0 |

The separate Layer 3 geometry test discrepancy is resolved at the test
expectation: it now checks the actual deterministic `geometry` object. The
focused integration test passes. The mismatch's historic origin remains
indeterminate because the relevant files were untracked; no Layer 3 contract or
implementation was changed.

### Current worktree and limitations

Current `git status --porcelain=v1 -uall` reports 1,243 entries: 295 staged,
108 unstaged, and 948 untracked. This is two more untracked entries than the
previous follow-up status; their authorship cannot be conclusively separated
from the already heavily modified worktree. The Stage 0 baseline was 1,234
entries. No files were staged or committed, and no destructive Git command was
used. The existing
`demo/backend/mission_runner` binary and Layer 3 production code were not
rebuilt or modified. Its SHA-256 remains
`1695901970cc1e86a62560140698c3af81ef0778f64b354e02b995c5211be4d5`.
`git diff --cached --check` continues to report pre-existing whitespace in
staged files; it was not changed.

The healthy interactive five-layer handoff is exercised, and Layer 4 required
signal faults are proven to fail closed. Five optional warning signals pass
missing/stale evidence to Layer 5; non-finite invalid values for emitted
optional fields fail closed during canonical construction. Compass-heading
omission and the AGL Layer 3 block remain as documented limitations. It remains
unverified that missing, stale, or invalid required evidence can be represented
in canonical-v2 and then assessed by Layer 5: current producer / validator
contracts reject it before that handoff. This report does not establish full
five-layer interactive acceptance, live telemetry, SITL, Webots, MAVLink, or
flight acceptance.
The overall verdict remains `IMPLEMENTATION_IN_PROGRESS`.
