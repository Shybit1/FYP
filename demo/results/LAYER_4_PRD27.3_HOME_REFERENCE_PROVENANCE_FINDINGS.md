# PRD27.3 Home Reference and Mission Transaction Provenance Findings

## Findings

**Home reference: `HOME_REFERENCE_CONTRACT_GAP`.** RUN2 received an independent
`HOME_POSITION` from the already identity-pinned ArduPilot peer before mission
upload. The RUN2 upload telemetry-readiness record reports it available and
fresh (age 8 ms), at WGS84 `(37.0, -122.0000022)` and AMSL `100.09 m`. The raw
capture records system/component `1/1`, source `127.0.0.1:58778`, and a
`HOME_POSITION` immediately before the upload. The read-back sequence-0 item
contains the same coordinates and `100.0899963 m`, within the existing `0.01 m`
altitude tolerance. This comparison is independently reproducible from the
two preserved records; it does not use the read-back item to create its
expected value.

The adapter already receives `HOME_POSITION` only from the pinned system,
component, and UDP peer, stores its receipt time, and marks it fresh under the
configured position-age limit. The readiness check validates coordinate
ranges and finite, non-placeholder altitude. The generated MAVLink definition
specifies WGS84 latitude/longitude and MSL altitude, compatible with the
ArduPilot sequence-0 `GLOBAL`/`GLOBAL_INT` home item and the project's AMSL
comparison. However, the canonical aircraft/planning-state contract does not
include home, and Layer 4's `home_position_comparison` hardcodes
`reference_status: UNAVAILABLE`; the upload/read-back result does not preserve
the pre-upload snapshot. Thus the information exists but is not carried into
the comparison contract.

The preserved RUN2 records independently establish that its home reference
was valid: the latest pre-upload `HOME_POSITION` reports `(370000000,
-1220000022)` degE7 and `100090` mm MSL from system/component `1/1`,
`127.0.0.1:58778`. The returned sequence-0 item has the same exact coordinates
and altitude `100.08999633789062 m`; the altitude delta is approximately
`0.00000366 m`, within the existing `0.01 m` tolerance. This recovers a
home-item content comparison from preserved telemetry and read-back, but does
not rewrite the old RUN2 evidence or upgrade its overall result.

The compatible Layer 4 gap is now closed offline. The adapter freezes the
identity-pinned `TelemetrySnapshot` at the operation boundary, verifies
identity/endpoint, freshness, coordinate validity and finite AMSL altitude,
then compares sequence 0's exact WGS84 degE7 coordinates and AMSL altitude
within `0.01 m`. Comparison evidence records the source identity and capture
metadata. Missing, stale, invalid, or identity-mismatched references remain
unmatched; a known home mismatch is rejected. No TCS v2.0, Layer 3, Layer 5,
or canonical-state contract was changed.

**Transaction provenance: `TRANSACTION_PROVENANCE_UNRESOLVED`.** MAVLink
mission responses expose source system/component, mission type, and (for
items/requests) sequence, but no transaction identifier. The adapter
serializes operations, clears its bounded receive queue at operation start,
filters the pinned source/peer and mission type, discards messages timestamped
before each request, checks sequence/order, and times out without automatic
retry. These controls reject many stale, malformed, duplicate, and wrong-source
responses, but an otherwise valid same-peer, same-type, same-sequence response
arriving after the next request is indistinguishable from that request's
response.

Existing fake-peer tests exercise delayed identical sequence-0 data after a
timeout, stale queued items, duplicate/out-of-order responses, wrong source,
wrong mission type, and timeout behavior. The delayed-response test returns
`UNKNOWN` even when the stale value matches. No protocol-compatible mechanism
or formally bounded response lifetime establishes exclusive response
ownership, so no provenance change is justified. Preserve PRD26.1's `UNKNOWN`
semantics.

## Implementation and offline verification

Changed files:

- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp` — captures and
  validates the immutable home reference for upload and read-only verification,
  includes its source in comparison evidence, compares the home item, and
  rejects a known mismatch. A matching home item still ends in `UNKNOWN`
  because transaction provenance is unresolved.
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp` — aligns the fake
  peer's home telemetry and stored home record; tests matching within altitude
  tolerance, mismatching coordinates, and missing, stale, invalid, and
  wrong-identity references. Existing adversarial transaction tests continue
  to cover delayed identical, duplicate/out-of-order, wrong source/type,
  queued stale data, and timeout followed by a later operation.

Results:

- `ArduPilotAdapterTests`: 122 cases, 121 passed, 1 skipped
  (`SitlNetworkSafetyValidatesFreshNamespaceProcEvidence`, environment-gated).
- CTest selection `CanonicalCfrIntegrationTests`, `Layer4AdapterTests`, and
  `ArduPilotAdapterTests`: 3/3 passed.
- `python3 -m pytest -q demo/tests/test_layer1_to_layer4.py demo/tests/test_pipeline.py`:
  41 passed and 10 subtests passed.
- No live SITL, live MAVLink traffic, mission transaction, or vehicle operation
  was performed.

## Worktree preservation

The final `git status --short --untracked-files=all` snapshot contains 1,131
entries. Removing the two new deliverable paths reproduces the initial 1,129
entries and SHA-256 exactly
(`8a48f4e64f2e2139d3c840c63ea70a8320fb1a0f3864d1ba0b240d83f47edc5d`).
No files were staged or committed by this task. The adapter source and test
were already untracked before this work, so Git cannot establish their
pre-task contents or an exact content diff. The task files have no trailing
whitespace. Unstaged `git diff --check` passes; staged `git diff --check`
reports pre-existing whitespace errors in other staged files, which were left
untouched.

**Final verdict: `NOT_READY`.** The home-reference comparison gap is closed
and RUN2 sequence 0 can be compared from independent preserved telemetry, but
MAVLink does not establish exclusive response ownership. PRD26.1 therefore
requires the overall mission-verification result to remain `UNKNOWN`; this
investigation does not propose another live transaction.

## Evidence sources

- RUN2 report, structured evidence, upload, read-back, comparison, canonical
  state, decoded MAVLink capture, and decode summary in this directory.
- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/include/cfr_validator/ardupilot/ardupilot_adapter.hpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `demo/backend/mission_runner.cpp`
- `demo/results/LAYER_4_PRD26.1_MISSION_RESPONSE_PROVENANCE_REPORT.md`
- `demo/results/LAYER_4_PRD27.1_HOME_POSITION_AND_SEQUENCE_SEMANTICS_REPORT.md`
