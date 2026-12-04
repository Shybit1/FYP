# PRD26A — Offline Layer 4 Mismatch Isolation

**Outcome: Adapter conversion and MAVLink encoding are not the source of the
observed mismatch. ArduPilot sequence-zero home semantics explain the returned
item shape; the reason ArduPilot returned an all-zero home location remains
unresolved from the preserved PRD25 evidence.**

This investigation was source inspection and deterministic fake-peer testing
only. No SITL process was started, no MAVLink connection was made, and no
mission traffic was sent. The PRD25 report and evidence were preserved
byte-for-byte.

## 1. PRD25 evidence reviewed

Reviewed:

- [`LAYER_4_PRD25_FINAL_CLOSURE_REPORT.md`](./LAYER_4_PRD25_FINAL_CLOSURE_REPORT.md)
- [`LAYER_4_PRD25_EVIDENCE.json`](./LAYER_4_PRD25_EVIDENCE.json)

The PRD25 evidence records a generated three-item TCS v2.0 waypoint mission,
one `MISSION_COUNT` upload, an accepted `MISSION_ACK` from system/component
`1/1`, read-back count `3`, and a failed sequence-zero read-back:

| Field | Submitted sequence 0 | Returned sequence 0 |
|---|---:|---:|
| Frame | `5` (`GLOBAL_INT`) | `0` (`GLOBAL`) |
| Command | `16` (`NAV_WAYPOINT`) | `16` |
| Latitude | `37.0` | `0.0` |
| Longitude | `-122.0000022` | `0.0` |
| Altitude | `100.08999633789062` m | `0.0` m |
| Mission type | `0` | `0` |
| Sequence | `0` | `0` |

The adapter stopped at this first mismatch. It did not request read-back
sequences 1 or 2. The persisted PRD25 outcome is `REJECTED`, not verified.
SHA-256 fingerprints of the preserved PRD25 report and JSON were unchanged
during this work:

- Report: `af24b1f38f5b8e8aa3923ec77de146e9522c899cd09c8a494c63a2d7762cd2e3`
- Evidence: `990c4db3459d5f10bf1c0edcecc79601a903b759f19c0b88dc1960b412da1d3e`

## 2. Offline path trace

### TCS conversion and encoding

The adapter's `mission_item_for_point` conversion assigns:

- `seq` from the zero-based trajectory index;
- `MAV_FRAME_GLOBAL_INT`;
- `MAV_CMD_NAV_WAYPOINT`;
- `current=0`, `autocontinue=1`;
- latitude and longitude rounded to signed integer degrees × `1e7`;
- altitude in metres to `z`;
- heading to `param4`; and
- `MAV_MISSION_TYPE_MISSION`.

The upload path packs `MISSION_COUNT` with count equal to the TCS point count,
target system/component `1/1`, and mission type `0`. It then packs each
`MISSION_ITEM_INT` with sender `255/190`, target `1/1`, and the converted
item fields. The fake peer decodes the serialized packets and confirms the
PRD25 fixture's exact three submitted items:

| Seq | Frame | Command | x | y | z (m) | Mission type |
|---:|---:|---:|---:|---:|---:|---:|
| 0 | 5 | 16 | 370000000 | -1220000022 | 100.08999633789062 | 0 |
| 1 | 5 | 16 | 370000500 | -1219999511 | 100.04499816894531 | 0 |
| 2 | 5 | 16 | 370001000 | -1219999000 | 100.0 | 0 |

This is consistent with the TCS and the preserved pre-upload conversion.
The test exercises MAVLink pack, serialization, UDP transfer to a local fake
peer, and decode; it is not merely a test of the JSON conversion helper.

### Upload sequencing and ACK

The adapter sends `MISSION_COUNT`, then accepts each requested sequence once,
responding with the corresponding `MISSION_ITEM_INT`. The peer requests
sequences 0, 1, and 2. It sends `MISSION_ACK` type `MAV_MISSION_ACCEPTED`
after the final item. The adapter pins protocol responses to the heartbeat
identity and UDP source endpoint; its wait logic requires the configured
system/component IDs.

Thus the PRD25 accepted ACK is consistent with completion of the protocol
upload exchange. It is not evidence that sequence 0 was stored as an ordinary
waypoint or that the later read-back matches.

### Read-back request, decode, and comparison

After ACK, the adapter sends `MISSION_REQUEST_LIST` for mission type 0,
requires a `MISSION_COUNT`, and requests items with `MISSION_REQUEST_INT` in
sequence order. It accepts `MISSION_ITEM_INT` (not legacy `MISSION_ITEM`) as
the item response. The receive thread decodes the integer coordinates, frame,
command, altitude, parameters, flags, and mission type into the protocol
record. The upload path copies those decoded fields into the comparison item
without converting x/y to floating-point and back.

The PRD25 response was reported as frame 0, x=0, y=0, z=0. This agrees with
the adapter's decoded `MISSION_ITEM_INT` evidence. A different or absent
response message would time out or produce `UNKNOWN`; it would not be
misreported as a successful comparison.

For sequence 0, the adapter permits `GLOBAL`/`GLOBAL_INT` frame equivalence
and a coordinate difference no greater than 1 metre for the home-position
representation. It still compares altitude and all other meaningful fields.
The observed zero coordinates are many kilometres from the expected point,
so the comparator rejects them as `position` before altitude comparison.
No coordinate or altitude conversion in the adapter can turn the encoded
nonzero values into the recorded all-zero decoded item.

## 3. ArduPilot sequence-zero semantics

Inspection of the ArduPilot source at
`/home/shreevidya-n/ardupilot/libraries/GCS_MAVLink/MissionItemProtocol_Waypoints.cpp`
establishes that waypoint index 0 is special:

1. `MissionItemProtocol_Waypoints::get_item(0, ...)` reads the item from
   mission storage and converts it back to `MISSION_ITEM_INT`.
2. `AP_Mission::read_cmd_from_storage(0, ...)` does not read an ordinary
   uploaded waypoint record. It constructs the special home command from
   `AP::ahrs().get_home()`.
3. `MissionItemProtocol_Waypoints::replace_item` delegates to
   `AP_Mission::replace_cmd`; that implementation explicitly does not permit
   writing index 0 and returns success without changing home.
4. If appending a command while the mission is empty,
   `AP_Mission::add_cmd` first calls `write_home_to_storage`, which obtains
   the home location from `AP::ahrs().get_home()`.

Therefore, a response for sequence 0 is ArduPilot's home representation,
not proof that the submitted sequence-zero waypoint was stored as a normal
mission command. The source explains why a zero home value would be returned
if the AHRS home location was zero/unset at read-back. The available PRD25
evidence confirms that the returned item was zero, but does not independently
record the AHRS home validity/value or explain why it was zero while fresh
position telemetry was near `(37,-122)`. That lower-level runtime state remains
unresolved. No additional runtime inspection was authorized here.

## 4. Root-cause classification

| Candidate | Finding |
|---|---|
| Adapter TCS-to-item conversion | **Ruled out for the recorded upload.** Pre-upload conversion and decoded transmitted items have the expected coordinates, altitude, sequence, frame, and command. |
| MAVLink message construction/serialization | **Ruled out for the recorded upload.** The offline peer decodes the serialized `MISSION_ITEM_INT` packets back to the expected item fields. |
| Upload sequence/type/target | **No discrepancy found.** Count is three, requested upload sequence is 0–2, mission type is 0, and destination identity is 1/1. |
| Read-back parsing | **No evidence of a parser-induced zero.** ArduPilot's specified response is `MISSION_ITEM_INT`; the recorded fields are the values decoded from that response. The path would not silently interpret a legacy `MISSION_ITEM` as this item. |
| Semantic comparator | **Correctly rejected the zero position.** It did, however, emit an inaccurate home-tolerance normalization note for out-of-tolerance coordinates. That evidence-only defect is fixed in this change. |
| ArduPilot mission storage behavior | **Confirmed key interaction.** Sequence 0 is home sourced from AHRS, and writes to home index 0 do not replace the home location. |
| Exact reason AHRS home was zero | **Unresolved.** PRD25 evidence lacks direct home validity/value evidence. |

**Conclusion:** The mismatch is not caused by the adapter's conversion or
integer-item parsing. It is explained at the interface boundary by ArduPilot's
special sequence-zero home semantics, with the exact source of the zero AHRS
home state unresolved. The ACK confirms protocol acceptance only; the
semantic mismatch remains a real failure.

## 5. Regression changes and results

Changed source paths:

- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`

The deterministic fake peer can now return the PRD25 sequence-zero response:
frame `GLOBAL`, x/y/z all zero. The new test verifies that:

- all three transmitted `MISSION_ITEM_INT` messages decode to the expected
  PRD25 sequence, frame, command, coordinates, altitude, and mission type;
- the peer returns `MISSION_ACK` accepted and read-back count 3;
- the adapter requests only sequence 0 after receiving the count;
- zero position is rejected, `readback_verified` remains false, and lifecycle
  ends `FAILED`, not `VERIFIED`;
- the normalization evidence does not claim that the zero coordinate is
  within 1 metre. Only the valid `GLOBAL_INT` to `GLOBAL` frame normalization
  is recorded.

The comparator now shares the exact sequence-zero distance check between
acceptance and normalization evidence, so it only reports the 1 m home
normalization when the coordinates actually meet that bound.

Additional coverage:

- The existing matching upload/read-back fake-peer test still verifies
  acceptance and complete item comparisons.
- A new post-ACK read-back timeout test verifies `UNKNOWN`,
  `readback_verified=false`, and no success-shaped fallback.
- The existing pre-read-back isolation failure test continues to verify
  `UNKNOWN` and no read-back request.
- Existing read-only timeout coverage remains in place.

Validation used the isolated build tree `/tmp/fyp-prd24-build`; no workspace
binary was overwritten:

| Validation | Result |
|---|---|
| Focused fake-peer tests: exact zero mismatch, matching read-back, read-back isolation | 3/3 passed |
| Full `ArduPilotAdapterTests` CTest suite | Passed; 91 tests run, 90 passed, one skipped |
| `git diff --check` | Passed |
| PRD25 report/evidence SHA-256 | Unchanged |

No ArduPilot source, isolation control, or prior PRD evidence was modified.

## 6. Limitations and future recommendation

- The fake peer proves the adapter encodes, decodes, rejects, and reports the
  exact zero-item case correctly. It cannot determine why the prior SITL
  instance's AHRS home was zero.
- This offline investigation does not establish that the submitted mission
  was stored as intended; PRD25 read-back remains a mismatch and only sequence
  0 was returned before stopping.
- No live SITL, MAVLink packet, or mission operation was performed in PRD26A.

Do not retry based on the ACK or this offline reproduction. Before a future,
separately authorized SITL attempt:

1. Define explicitly that ArduPilot mission index 0 is home and distinguish it
   from the first ordinary route waypoint.
2. Require fresh, provenance-bearing home evidence and abort before upload if
   the home location is absent, invalid, or outside the documented tolerance
   of the TCS's sequence-zero/home point.
3. Confirm the mission count and TCS-to-ArduPilot index mapping preserve every
   intended ordinary waypoint.
4. Only after those changes and their fake-peer tests pass, request a separate
   authorization for one isolated SITL validation. Preserve stop-on-mismatch,
   stop-on-unknown, and no-retry behavior.

No future SITL attempt is authorized by PRD26A.
