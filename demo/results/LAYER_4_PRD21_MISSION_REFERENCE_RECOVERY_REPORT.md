# PRD21 — Historical Mission Reference Recovery and Offline Semantic Comparison

**Date:** 2026-11-02 15:42:00 +05:30
**Final outcome:** `MISMATCH`

## 1. Objective

This PRD performed an offline-only recovery of the historically intended TCS v2.0 mission and compared it against the live read-only mission returned in PRD20.

The goal was to determine whether the retrieved SITL mission item matched the project’s original mission or instead reflected a default/home waypoint that was unrelated to the intended mission.

## 2. Search locations and evidence recovered

The repository already contained the authoritative historical mission read-back evidence needed to recover the intended mission. The key source was:

- `demo/results/LAYER_1_TO_4_PRD2_EVIDENCE.json`

This file records a successful TCS v2.0 mission upload and read-back verification with a stored mission count of 3 and a validated item-by-item comparison against the original TCS mission.

Additional supporting evidence reviewed:

- `demo/results/LAYER_4_PRD20_VERIFICATION_EVIDENCE.json`
- `demo/results/LAYER_4_PRD20_VERIFICATION_REPORT.md`

## 3. Recovered intended mission reference

The historical evidence from PRD2 establishes the intended mission as a 3-item waypoint mission (`expected_item_count = 3`), with the following mission items recovered from the stored comparison section:

### Item 0
- sequence: `0`
- command: `MAV_CMD_NAV_WAYPOINT` (`16`)
- frame: `GLOBAL` (`5`) after normalization from `GLOBAL_INT`
- latitude: `36.9999999`
- longitude: `-121.9999999`
- altitude_amsl_m: `100.08999633789062`
- mission_type: `0`
- autocontinue: `1`
- current: `0`

### Item 1
- sequence: `1`
- command: `MAV_CMD_NAV_WAYPOINT` (`16`)
- frame: `GLOBAL` (`5`) after normalization from `GLOBAL_INT`
- latitude: `37.00005`
- longitude: `-121.99995`
- altitude_amsl_m: `100.04499816894531`
- mission_type: `0`
- autocontinue: `1`
- current: `0`

### Item 2
- sequence: `2`
- command: `MAV_CMD_NAV_WAYPOINT` (`16`)
- frame: `GLOBAL` (`5`) after normalization from `GLOBAL_INT`
- latitude: `37.0001`
- longitude: `-121.9999`
- altitude_amsl_m: `100.0`
- mission_type: `0`
- autocontinue: `1`
- current: `0`

The PRD2 evidence explicitly records:

- `readback_completed: true`
- `stored_item_count: 3`
- `outcome: "VERIFIED"`
- `reason: "Stored mission count and every item match the original TCS"`

This is the authoritative intended mission reference for the offline comparison.

## 4. PRD20 live read-back mission

The PRD20 evidence captured a single mission item retrieved from the isolated SITL instance:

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

This item corresponds to latitude/longitude approximately:

- latitude: `-35.3632621`
- longitude: `149.1652374`

This is a default ArduPilot home/waypoint location in the southern hemisphere, not the project’s historical TCS mission in the 37.0 N / -122.0 W region.

## 5. Field-by-field semantic comparison

### Item count
- Recovered intended mission: `3`
- PRD20 read-back: `1`
- Result: `MISMATCH`

### Sequence ordering
- Intended mission sequences: `0, 1, 2`
- PRD20 read-back sequence: `0`
- Result: `MISMATCH`

### Command IDs
- Intended mission command for each item: `16` (`MAV_CMD_NAV_WAYPOINT`)
- PRD20 read-back command: `16`
- Result: `MATCH` for the single item that was returned, but not sufficient to establish equivalence because the mission is incomplete.

### Coordinate values
- Intended mission coordinates are in the vicinity of 37.0 N / -122.0 W.
- PRD20 read-back coordinates are in the vicinity of -35.36 N / 149.17 E.
- Result: `MISMATCH` (different mission geography by thousands of kilometers)

### Frame semantics
- Intended mission evidence records `GLOBAL_INT` and normalizes it to equivalent `GLOBAL` frame for comparison.
- PRD20 item is reported as `frame = 0` in a single-item read-back.
- Result: `MISMATCH` in both mission identity and frame semantics because the retrieved data is not the same stored mission payload.

### Altitude values
- Intended mission altitudes are about `100.0` to `100.09` meters AMSL.
- PRD20 item altitude is `584.0899658203125` meters at the default home point.
- Result: `MISMATCH`

### Mission parameters and flags
- Intended mission has three waypoint items, each with `autocontinue = 1`, `current = 0`, `mission_type = 0`.
- PRD20 item also shows `autocontinue = 1`, `current = 0`, `mission_type = 0`.
- However, the counts and geographic values remain inconsistent.
- Result: partial parameter match, but not enough to identify the same mission.

## 6. Normalization rules applied

The only documented normalization used by the project’s historical mission verification is:

- `GLOBAL_INT normalized to equivalent GLOBAL frame`
- `sequence-zero home position differs within the documented 1 m tolerance`

Those normalizations do not bridge the fundamental mismatch between the intended 3-item mission in the 37/-122 region and the PRD20 single-item home-point capture in -35/+149 region.

## 7. Final determination

The offline evidence recovery succeeded and the intended mission was recovered from the historical PRD2 evidence.

The current PRD20 mission read-back did not match that intended mission. The retrieved item is a single default ArduPilot home/waypoint item, not the project’s TCS v2.0 mission.

Therefore the correct final classification is:

- `MISMATCH`

with the reason:

- `The live SITL read-back returned a single home/default waypoint (system 1/1, seq 0, global coordinates near -35.36/+149.17) whereas the authoritative historical mission reference is a 3-item TCS waypoint mission in the 37.0/-122.0 region.`

## 8. Limitations

- This PRD was explicitly offline-only and did not contact live SITL or any physical endpoint.
- The historical evidence used here came from the repository’s existing validation artifacts rather than a new upload or live mission definition.
- The evidence proves the intended mission recovered from PRD2, and this comparison is reproducible using the stored artifacts.
- The result is a semantic mismatch based on historical evidence, not a claim of successful live verification.

## 9. Git state and repository protection

The repo remained in its existing dirty state. No files were staged or committed, and no resets or history rewrites were used.

After creating the PRD21 deliverables, the working tree still contains the pre-existing modifications plus the new evidence files under `demo/results/`.

## 10. Commands executed

The following shell actions were used for the offline evidence recovery:

```bash
cd /home/shreevidya-n/fyp
git --no-pager status --short
git --no-pager diff --check
```

The `git diff --check` result was empty, indicating no whitespace or patch-format issues in the tracked diff state.
