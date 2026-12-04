# PRD26.1 — MAVLink Mission Response Provenance

**Overall result: PASS — Option C (explicit `UNKNOWN` when transaction provenance is unavailable).**

## 1. Scope and safety

This work used source inspection and isolated loopback fake-peer tests only. No SITL binary, `mission_runner`, MAVProxy, real vehicle, or external endpoint was started or contacted. No live MAVLink traffic, mission upload, mission change, mission activation, arming, mode change, or flight execution occurred. The PRD20 evidence was read-only and was not changed.

The adapter preserves semantic comparison evidence, but matching mission values are no longer reported as `VERIFIED`: MAVLink does not identify which request produced an otherwise valid response. The operational consequence is intentional—read-back is diagnostic evidence, not proof of stored mission provenance, and cannot authorize mission reuse or a retry.

## 2. Protocol fields inspected

The project-generated MAVLink common dialect defines:

| Message | Mission fields available | Correlation limits |
|---|---|---|
| `MISSION_REQUEST` | `seq`, mission type | Identifies an item requested by the controller during upload; no transaction ID. |
| `MISSION_REQUEST_INT` | `seq`, mission type | Same correlation fields as `MISSION_REQUEST`; no transaction ID. |
| `MISSION_ITEM_INT` | `seq`, mission type, frame, command, coordinates, altitude, parameters and flags | Item sequence and mission type can be checked, but do not distinguish two requests for the same item. |
| `MISSION_COUNT` | item count, mission type | Has no item sequence or transaction ID. A matching count cannot prove which request it answers. |
| `MISSION_ACK` | acknowledgement result, mission type | Has no item sequence or transaction ID. Acceptance is not proof of the uploaded or stored mission contents. |

The sender's system and component IDs are available in the MAVLink packet header. The adapter also checks the pinned UDP peer host/port. `mavlink_message_t` has an 8-bit packet sequence field, but that is a sender packet counter—not a mission transaction or generation identifier—and cannot establish that a response belongs to a particular request. The inspected mission messages and generated dialect contain no supported transaction identifier.

## 3. Correlation guarantees and best-effort safeguards

**Verified guarantees (PASS):**

- `upload_mutex_` serializes upload and read-only mission operations.
- The protocol queue is cleared at transaction start; collection is enabled only while a transaction is active and is disabled by scope guards on return.
- The receive loop queues only messages from the pinned system/component and validated UDP peer. The queue is bounded to 64 messages.
- Messages received before an individual request timestamp are discarded.
- Mission type is validated on each relevant request, count, item, and acknowledgement message.
- Read-back item sequence must equal the currently requested sequence.
- Invalid/duplicate upload item requests and wrong/out-of-order read-back item sequences fail closed.
- Each wait has a configured timeout. Missing or partial responses cannot complete verification.
- Coordinate, altitude, heading, command, frame, and mission flag comparisons remain intact. Normalization notes appear only when comparison succeeds and the stated normalization applies.

**Not guaranteed by the protocol (BLOCKED as a guarantee):**

- A same-source, same-type, same-sequence response delivered after a new request is indistinguishable from that request's response.
- `MISSION_COUNT` and `MISSION_ACK` lack item sequence fields, so they cannot be tied to a specific list/upload exchange.
- The protocol and target implementation provide no bounded response lifetime that would make a quarantine delay a proof of freshness.
- Queue clearing, serialization, timestamps, sequence/type checks, and timeouts reduce stale-message risk and detect many duplicates, but do not create transaction identity.

## 4. Controlled fake-peer experiments

All experiments were run against the test-only loopback `MissionSitlPeer`; no SITL process was used.

| Case | Experiment | Result |
|---|---|---|
| A | Normal response with matching sequence, mission type, and mission data | **PASS** — item comparisons match; overall result is `UNKNOWN`, not `VERIFIED`, because provenance is unavailable. |
| B | Requested sequence N, returned N+1 | **PASS** — response cannot satisfy the request; verification remains incomplete and unsuccessful. |
| C | Duplicate response for the previous item while the next item is outstanding | **PASS** — duplicate sequence is rejected; it cannot complete the next item. |
| D | Out-of-order response followed by the expected sequence | **PASS** — unexpected sequence fails closed rather than being associated with the active item. |
| E | Item response queued before the next request | **PASS** — pre-request packet is discarded and does not satisfy the later request. |
| F | Identical delayed response after a new request for the same type and sequence | **PASS** — the peer first withholds sequence 0, causing request A to time out. The stored sequence-0 item is then changed. During request B, the peer sends the cached response from A with the same sender, mission type, and sequence, while suppressing the current sequence-0 response. The captured sequence-0 comparison matches the old value although current fake storage differs. The adapter returns `UNKNOWN`, leaves `readback_verified` false, and does not claim stored-mission verification. This reproduces the protocol ambiguity and verifies the fail-closed policy. |
| G | Otherwise valid response with the wrong mission type | **PASS** — rejected; wrong-type responses do not satisfy the request. |
| H | Otherwise valid item from a different component identity | **PASS** — receive filtering drops it; the request times out as `UNKNOWN`. |
| I | Fewer or additional items than expected | **PASS** — count mismatch rejects; missing item/timeout leaves read-back incomplete. |
| J | Request timeout followed by a late response during recovery | **PASS** — the delayed response is observed after request B begins in case F; it cannot produce successful verification. |

The experiment demonstrates why a successful semantic comparison alone cannot establish response provenance. If the safety policy required a positive transaction-provenance assertion rather than an explicit unknown result, the available protocol would be insufficient.

## 5. Design decision and implementation

**Selected: Option C — Explicit ambiguity state.**

The project has no supported mission transaction identifier, and the controlled identical-response experiment confirms that timestamp and sequence filtering cannot resolve the critical case. Rather than add a quarantine timing heuristic or claim Option A/strong correlation, both read-only verification and the upload-plus-read-back path now return the existing `UNKNOWN` outcome after all received item data matches semantically. The semantic comparisons are retained for diagnosis. Upload `MISSION_ACK` remains recorded as acknowledgement evidence only; `readback_verified` remains false and no `VERIFIED` lifecycle event is emitted.

Wrong types/sequences and semantic mismatches continue to fail closed. No TCS v2.0, Layer 2/3, mission comparison, physical dispatch, or flight execution behavior was broadened.

## 6. Automated verification

Build directory: `/tmp/fyp-prd26-build` (out of repository).

Commands:

```text
cmake -S /home/shreevidya-n/fyp/CFR-Validator-main -B /tmp/fyp-prd26-build -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON
cmake --build /tmp/fyp-prd26-build --target ardupilot_adapter_tests -j2
ctest --test-dir /tmp/fyp-prd26-build -R '^ArduPilotAdapterTests$' --output-on-failure
ctest --test-dir /tmp/fyp-prd26-build -R '^(CFRValidatorUnitTests|Layer3AcceptanceTests|CanonicalCfrIntegrationTests|Layer4AdapterTests|ArduPilotAdapterTests|webots_adapter_tests)$' --output-on-failure
```

| Verification | Result |
|---|---|
| CMake configure and focused adapter build | **PASS** |
| `ArduPilotAdapterTests` | **PASS** — all 100 test cases passed, including the new delayed-response recovery case. |
| CFR Validator / Layer 2 tests | **PASS** |
| Layer 3 acceptance tests | **PASS** |
| Canonical CFR integration tests | **PASS** |
| Layer 4 adapter tests | **PASS** |
| Webots adapter tests | **PASS** |
| Selected CTest suites | **PASS** — 6/6 suites passed. |
| Live SITL / live MAVLink verification | **NOT RUN** — excluded by this PRD. |

## 7. Files changed

- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp` — matching semantic data now yields `UNKNOWN` absent transaction provenance.
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp` — delayed-after-timeout fake-peer experiment, wrong-source test, and updated assertions for explicit `UNKNOWN`.
- `CFR-Validator-main/PHASE_8_2_5_MAVLINK_TELEMETRY.md` — documents that matching read-back is not transaction-proven verification.
- `demo/results/LAYER_4_PRD26.1_MISSION_RESPONSE_PROVENANCE_REPORT.md` — this report.

The adapter implementation and test source were already untracked before this milestone and contained prior work; their complete contents cannot be attributed solely to PRD26.1. The telemetry documentation was also already untracked. The report file did not exist in the initial snapshot.

## 8. Repository preservation and final status

Initial snapshot: **850** status entries — **295 staged**, **96 unstaged**, **555 untracked**. Final snapshot: **851** entries — **295 staged**, **96 unstaged**, **556 untracked**. The increase is the new report. The existing staged and unstaged diff summaries were preserved. No files were staged or committed; no reset, restore, clean, stash, or deletion was performed.

`git diff --check`: **PASS**. A trailing-whitespace scan of the changed source, test, documentation, and report files: **PASS**.

## 9. Remaining limitation and operational consequence

MAVLink mission responses cannot prove transaction provenance for an identical delayed message. Accordingly, matching values are retained as diagnostic comparisons but remain `UNKNOWN`; they must not be used to claim mission storage verification or authorize another upload. A separately authorized isolated SITL diagnostic may collect and preserve raw responses, but must retain the `UNKNOWN` lifecycle and must not retry or activate a mission based on those responses.
