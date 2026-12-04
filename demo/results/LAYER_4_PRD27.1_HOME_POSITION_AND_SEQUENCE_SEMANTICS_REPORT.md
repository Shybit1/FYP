# PRD27.1 — Home Position and Mission Sequence Semantics

**Outcome: PASS for sequence semantics and mapping correction; Layer 4 live
mission verification remains BLOCKED.** Source inspection establishes that
ArduPilot reserves protocol sequence 0 for its AHRS home record. The first TCS
waypoint belongs at ArduPilot sequence 1. The adapter now maps the route
accordingly and preserves an unavailable home reference as unknown. The
specific reason the PRD25 home value was `(0, 0, 0)` remains unproven because
PRD25 has no independent raw-frame capture or contemporaneous AHRS home-state
evidence.

## Result summary

| Result | Status | Evidence |
|---|---|---|
| ArduPilot home/sequence semantics | PASS | Source confirms sequence 0 is home, read from AHRS, and included in mission count. |
| TCS-to-ArduPilot mapping | PASS | TCS route points map to protocol sequences `1..N`; sequence 0 is separate. |
| PRD25 mismatch classification | PASS, with limitation | The route/home sequence mapping defect is established. Why AHRS home read-back was zero is unresolved. |
| TCS v2.0 and Layer 3 → Layer 4 contract | PASS | Schema and Layer 3 contract were not changed. |
| 300-second maximum horizon and no-default-duration policy | PASS | No change to those checks or policies. |
| Home-position comparison | PASS | Actual home data is retained; no waypoint-based comparison or coordinate normalization is performed without an independent home reference. |
| PRD26.1 provenance safeguard | PASS | Matching route items still produce `UNKNOWN` absent independent home reference and transaction provenance. |
| Focused adapter tests | PASS | All 100 `ArduPilotAdapterTests` passed. |
| Relevant CTest suites | PASS | 5/5 established Layer 3/Layer 4 suites passed. |
| Mission runner build | PASS | `mission_runner` built in `/tmp/fyp-prd27-build`; repository binaries were not overwritten. |
| Python syntax check | NOT RUN | No Python source was changed. |
| Live SITL verification | BLOCKED / NOT RUN | PRD27 found the available SITL binds wildcard UDP `0.0.0.0:5501`, rejected by the unchanged isolation verifier. No bypass or mission exchange was attempted. |
| Git staging or commit | PASS | No files were staged or committed. |

## ArduPilot source findings

The inspected ArduPilot checkout is `/home/shreevidya-n/ardupilot`.

### Home record

- [`MissionItemProtocol_Waypoints::get_item`](../../../ardupilot/libraries/GCS_MAVLink/MissionItemProtocol_Waypoints.cpp#L65) allows sequence 0 even when it is outside the ordinary command range, then reads it from mission storage. The waypoint protocol's `item_count()` returns `mission.num_commands()`.
- [`AP_Mission::num_commands`](../../../ardupilot/libraries/AP_Mission/AP_Mission.h#L527) documents that its total includes offset 0, the home location.
- [`AP_Mission::read_cmd_from_storage`](../../../ardupilot/libraries/AP_Mission/AP_Mission.cpp#L825) synthesizes index 0 as `MAV_CMD_NAV_WAYPOINT` and obtains its location from `AP::ahrs().get_home()`. It does not read an ordinary uploaded waypoint at that index.
- [`AP_AHRS::get_home`](../../../ardupilot/libraries/AP_AHRS/AP_AHRS.h#L596) returns `_home`; it does not check `home_is_set()`. `Location()` initializes its fields to zero, while [`Location::initialised`](../../../ardupilot/libraries/AP_Common/Location.h#L198) considers all-zero latitude, longitude, and altitude uninitialized. [`AP_AHRS::set_home`](../../../ardupilot/libraries/AP_AHRS/AP_AHRS.cpp#L1920) refuses an uninitialized location.
- Consequently, if home has not been set, this source path can return a structurally valid home waypoint with `(0, 0, 0)`. This explains how the value is possible, but does not prove that the AHRS home was unset in PRD25. SITL's `--home` configures the simulator start location; it is not, by itself, evidence of the exact AHRS home returned during that earlier exchange.
- [`AP_Mission::write_home_to_storage`](../../../ardupilot/libraries/AP_Mission/AP_Mission.cpp#L1007) also sources home directly from AHRS. The protocol read-back home item is therefore a separate home-position record, not the first TCS route waypoint.

### Upload and read-back sequence behavior

- [`MissionItemProtocol::handle_mission_count`](../../../ardupilot/libraries/GCS_MAVLink/MissionItemProtocol.cpp#L78) truncates the mission to the supplied count and initializes upload requests for sequences `0` through `count - 1`.
- [`MissionItemProtocol_Waypoints::replace_item`](../../../ardupilot/libraries/GCS_MAVLink/MissionItemProtocol_Waypoints.cpp#L106) converts the incoming mission item and calls `AP_Mission::replace_cmd`.
- [`AP_Mission::replace_cmd`](../../../ardupilot/libraries/AP_Mission/AP_Mission.cpp#L529) returns success for index 0 without writing it, explicitly preserving home. Thus an accepted upload ACK does not mean an uploaded sequence-zero waypoint was stored.
- [`MissionItemProtocol::handle_mission_request_list`](../../../ardupilot/libraries/GCS_MAVLink/MissionItemProtocol.cpp#L116) reports the waypoint protocol's item count. [`MissionItemProtocol::handle_mission_request_int`](../../../ardupilot/libraries/GCS_MAVLink/MissionItemProtocol.cpp#L142) requests the requested sequence from `get_item` and returns a `MISSION_ITEM_INT` or an ACK on error.
- A route with `N` TCS points therefore uses mission count `N + 1`; home is sequence 0 and ordinary route points are sequences `1..N`. The first ordinary waypoint is sequence 1, not sequence 0.

## Current TCS-to-ArduPilot mapping

| Representation | Sequence mapping |
|---|---|
| First TCS waypoint | TCS route index 0 |
| Layer 4 expected route item | MAVLink mission sequence 1 |
| First uploaded route waypoint | MAVLink mission sequence 1 |
| Sequence-zero upload item | Protocol placeholder; ArduPilot accepts but ignores writes to the reserved home slot |
| ArduPilot home record | MAVLink mission sequence 0, sourced from AHRS |
| ArduPilot first ordinary waypoint | MAVLink mission sequence 1 |

The frozen [`TCS v2.0 schema`](../../CFR-Validator-main/schemas/tcs.schema.json) remains unchanged. The Layer 3 → Layer 4 contract, 300-second trajectory horizon, and no-default-duration policy were not modified.

## Mapping decision and implementation

**Option B — Home-position offset is required.** The source directly reserves
sequence 0 for home and returns home there. This is not a frame-normalization
issue.

The adapter in [`ardupilot_adapter.cpp`](../../CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp) now:

- includes the home slot when calculating controller mission count;
- uploads the first TCS point again at sequence 0 only as a protocol placeholder, and uploads the actual first route waypoint at sequence 1;
- compares TCS points only with read-back sequences `1..N`;
- records sequence 0 as `kind: home_position`, preserves its actual values, reports `reference_status: UNAVAILABLE` and `matched: null`, and does not normalize home coordinates against a route waypoint;
- returns `UNKNOWN` when route items match because no independent home reference or MAVLink transaction identifier proves the stored mission's provenance.

The fake-peer tests in [`test_ardupilot_adapter.cpp`](../../CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp) model a distinct home record and route items at sequences 1 onward. They verify the PRD25 zero-coordinate read-back is not accepted as a route waypoint, valid home coordinates remain visible and unmodified, route comparisons use the offset sequence, route mismatches are rejected, partial or out-of-order results are not complete, and delayed/duplicate or otherwise unproven responses remain `UNKNOWN`. ACK acceptance alone does not establish mission correctness.

The adapter update also treats an unavailable home comparison (`matched: null`) as unknown rather than attempting to parse it as a boolean. Explicit false route-item comparisons still fail closed.

## PRD25 explanation and remaining uncertainty

PRD25 recorded count `3` for three TCS waypoints and compared the first returned
item (sequence 0) with the first TCS waypoint. Source shows that ArduPilot
sequence 0 is home and that a write to that index is ignored. The first
ordinary TCS waypoint should have been uploaded and compared at sequence 1,
with a controller mission count of 4. Thus the **mapping defect causing the
sequence-zero semantic mismatch is established**.

The exact source of the zero home coordinates is not established. The PRD25
evidence contains decoded adapter values but no independent raw frame or
contemporaneous AHRS `home_is_set()`/home-location evidence. An unset AHRS home
can yield zeros, but no claim is made that it was unset in PRD25. No live
exchange was performed to recreate or further distinguish this condition.

## Isolation, testing, and repository preservation

The PRD27 report documents the available ArduCopter 4.8.0-dev binary binding
`0.0.0.0:5501`, failing the unchanged PRD24 verifier; the approved PRD15 binary
was unavailable. That isolation control was not modified or bypassed. No SITL
was started for PRD27.1, and no mission upload, clear, arm, mode change,
activation, or execution occurred.

Checks run:

```text
cmake --build /tmp/fyp-prd27-build --target ardupilot_adapter_tests mission_runner --parallel 4
ctest --test-dir /tmp/fyp-prd27-build -R '^ArduPilotAdapterTests$' --output-on-failure
ctest --test-dir /tmp/fyp-prd27-build -R '^(CFRValidatorUnitTests|Layer3AcceptanceTests|CanonicalCfrIntegrationTests|Layer4AdapterTests|ArduPilotAdapterTests)$' --output-on-failure
```

The build succeeded; all 100 adapter tests passed; the selected CTest run
passed all 5 suites. Build output included existing generated-MAVLink
pedantic/packed-member warnings and one signedness warning in the fake peer.
No Python files changed, so Python syntax checks were not applicable.

The baseline Git status contained 853 paths: 295 staged, 96 unstaged, and 558
untracked. The adapter source, adapter test, and demo README were already
untracked at baseline; their previous contents therefore cannot be
conclusively separated from pre-existing user work using Git diffs. Four
additional untracked Layer 5 source/test files appeared after the baseline
capture and were not modified:

- `CFR-Validator-main/include/cfr_validator/layer5/fault_recovery.hpp`
- `CFR-Validator-main/src/layer5/fault_recovery.cpp`
- `CFR-Validator-main/tests/unit/test_layer5_aircraft_state_integration.cpp`
- `CFR-Validator-main/tests/unit/test_layer5_fault_recovery.cpp`

An additional untracked `demo/results/LAYER_5_IMPLEMENTATION_REPORT.md` also
appeared after the baseline. The already-dirty
`CFR-Validator-main/src/CMakeLists.txt` and
`CFR-Validator-main/tests/unit/CMakeLists.txt` gained 9 and 22 unstaged
insertions respectively after the baseline; their existing staged status was
preserved. These Layer 5-related changes were not part of PRD27.1 and were not
modified. Their exact authorship/source cannot be established from Git status.

PRD27.1 changed paths:

- `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `demo/README.md`
- `demo/results/LAYER_4_PRD27.1_HOME_POSITION_AND_SEQUENCE_SEMANTICS_REPORT.md`

No files were staged or committed. The final status and `git diff --check`
result after report creation are:

- **859 status entries:** 295 staged paths, 96 unstaged paths, and 564
  untracked paths. The count includes paths with both staged and unstaged
  changes in both respective categories.
- Staged `git diff --stat`: 295 files changed, 25,659 insertions.
- Unstaged `git diff --stat`: 96 files changed, 10,855 insertions, 532
  deletions. The baseline was 10,824 insertions and 532 deletions; the 31
  additional insertions are in the two already-dirty CMakeLists files above,
  not attributable to this task.
- `git diff --check`: **PASS**. A whitespace scan of the four PRD27.1
  untracked deliverable/source paths found no trailing whitespace.
- No staged or committed paths were added by this task.

## Exit condition

The first TCS waypoint belongs at ArduPilot mission sequence **1**. Sequence
**0** is reserved for the ArduPilot home record. Layer 4 remains open until a
separately authorized, safely isolated live SITL exchange establishes trustworthy
upload and read-back behavior. Do not weaken the existing isolation verifier.
