# PRD20 — Bounded Read-Only SITL Mission Verification

**Date:** 2026-11-02 15:15:08 +05:30
**Final outcome:** `UNKNOWN`

## 1. Summary

This bounded read-only verification used the approved PRD15 SITL binary at `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter` and performed one isolated `udpclient:127.0.0.1:14541` loopback mission read in a fresh unprivileged network namespace.

The runtime isolation gate passed with loopback-only interfaces and only the required loopback IPv4/IPv6 routes. A fresh ArduCopter heartbeat was received from `system/component 1/1`. A `MISSION_REQUEST_LIST` followed by `MISSION_REQUEST_INT` succeeded, and the live SITL returned a stored mission with `MISSION_COUNT = 1` and one item at the home waypoint.

The verification did not reach `VERIFIED` or `MISMATCH` because the required historical intended TCS v2.0 reference could not be established in this environment. The command path was therefore stopped before semantic comparison could be claimed as valid. This is a safe fail-closed outcome consistent with the project policy: no mission upload, modification, or execution was attempted.

## 2. Precision and safety constraints

The following operations were explicitly permitted and performed:

- PRD15 approved SITL binary used
- Fresh unprivileged network namespace used
- Loopback-only interface check passed
- Only loopback IPv4 and IPv6 routes were present
- Fresh heartbeat and expected `1/1` identity validated
- `MISSION_REQUEST_LIST` sent
- `MISSION_REQUEST_INT` requests sent for the stored mission
- Mission count and item data collected
- SITL process terminated and temporary state cleaned

The following remained prohibited and were not performed:

- Mission upload or modification
- Mission clear
- Parameter writes
- Arming/disarming
- Takeoff/landing
- Mode changes
- Mission start or execution
- Guided movement
- Actuator commands
- Physical aircraft connection
- External network connection

## 3. Binary and runtime evidence

Approved binary:

- `/tmp/fyp-prd15-sitl-build/sitl/bin/arducopter`
- SHA-256: `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e`

Namespace verification:

- Interface list contained only `lo`
- IPv4 route table contained only `127.0.0.0/8 dev lo`
- IPv6 route table contained only the loopback route entries for `::1/128`
- No default or external routes were present
- Shared namespace and loopback-only runtime gate were verified before mission read-back

## 4. Heartbeat evidence

The live heartbeat received on `127.0.0.1:14541` was:

```json
{
  "type": 2,
  "autopilot": 3,
  "base_mode": 81,
  "custom_mode": 0,
  "system_status": 3,
  "mavlink_version": 3,
  "system_id": 1,
  "component_id": 1
}
```

This matched the expected SITL identity for the read-only mission path.

## 5. Mission retrieval evidence

Mission request sequence:

- `MISSION_REQUEST_LIST` to system/component `1/1`
- `MISSION_COUNT` response returned `1`
- `MISSION_REQUEST_INT` for `seq=0`
- `MISSION_ITEM_INT` returned a single home mission item with command `MAV_CMD_NAV_WAYPOINT` (command 16)

Retrieved mission item:

```json
{
  "seq": 0,
  "frame": 0,
  "command": 16,
  "x": -353632621,
  "y": 1491652374,
  "z": 584.0899658203125,
  "autocontinue": 1,
  "current": 0,
  "mission_type": 0
}
```

This confirms the live SITL stored mission was read-only and reachable without upload or execution.

## 6. Semantic comparison status

The mission retrieval itself succeeded, but the required historical intended TCS v2.0 reference was not available in this environment. No existing repository artifact, prior upload evidence, or stored mission definition was present to compare the live item against.

Because the intended mission reference could not be established, the verification stopped at the safe point before semantic comparison and did not infer or fabricate an expected mission. The result is therefore:

- `UNKNOWN`
- Reason: `Mission data was retrieved but no historically recorded intended TCS v2.0 reference was available to compare against it.`

## 7. Cleanup

The SITL process was terminated after the read-only mission request was captured. Temporary runtime state and per-run files were cleaned up. No mission upload, flight command, or external endpoint operation occurred.

## 8. Git and diff status

The repository remained in its pre-existing dirty state; no files were staged or committed. The PRD20 result files were created under `demo/results/` as untracked deliverables only.

`git diff --check` returned no output, indicating no whitespace or patch-format issues in the tracked diff.

## 9. Final verdict

`UNKNOWN`

Mission read-back was successful, and the live heartbeat/endpoint identity were valid; however, the bounded verification cannot reach a semantically verified success because the required intended TCS v2.0 reference was not available. This is the correct fail-closed outcome for a read-only mission verification without a trustworthy expected mission.
