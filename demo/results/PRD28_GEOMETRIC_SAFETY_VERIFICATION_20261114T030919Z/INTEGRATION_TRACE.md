# PRD28 production integration trace

| Pipeline stage | Production implementation | Geographic-zone data and decision |
|---|---|---|
| HTTP input | `demo/backend/server.py`, `execute_command` and `Handler.do_POST` | Optional `geographic_no_fly_zones` request array is validated as an array of objects. Plain requests remain unchanged. |
| Runner input | `demo/backend/mission_runner.cpp`, `main` | Accepts legacy plain CFR or the strict `{cfr, environment, targets?}` envelope. Test-only target overrides require enabled hooks, `software_pipeline_test`, and synthetic state. |
| Parsing | `CFR-Validator-main/src/json_boundary.cpp`, `parse_geographic_no_fly_zones` | Rejects unknown keys, duplicate/empty names, non-WGS84 references, malformed geometry, non-finite/out-of-range coordinates, negative margins, and invalid altitude bands. |
| Environment | `CFR-Validator-main/include/cfr_validator/types.hpp`, `EnvironmentModel` | Stores the parsed `GeographicNoFlyZone` values in `geographic_no_fly_zones`; the runner moves that vector into the environment passed to Layer 2 and Layer 3. |
| Generation and geometry | `CFR-Validator-main/src/trajectory_generator.cpp`, `TrajectoryGenerator::generate`; `include/cfr_validator/geographic_no_fly.hpp` | Every generated trajectory is checked against every configured geographic zone. Circle and polygon checks calculate horizontal occupancy intervals and intersect them with the segment's AMSL altitude-band intervals. `UNKNOWN` and `CONFLICT` both fail closed. |
| Mission decision | `demo/backend/mission_runner.cpp`, Layer 3 result handling and Layer 4 execution | A geometric failure is returned as `REJECTED` at `LAYER_3`; Layer 4 is not invoked. Clear trajectories continue to the selected adapter. |
| Legacy named zones | `CFR-Validator-main/src/constraint_engine.cpp`, `NO_FLY_ZONE` handling | Name-only restrictions remain on the existing named-zone path. They are not converted to coordinates and do not replace geographic checks. |

## Exercised route

The saved end-to-end fixtures use the real `mission_runner` executable and real CFR/zone parsers. They traverse Layer 2 validation, Layer 3 adaptation and trajectory generation, geographic rejection/acceptance, and the software-only mock Layer 4 for accepted routes. Unsafe fixtures stop before Layer 4. No SITL, external network, simulator, actuator, or physical aircraft was used.

The test-only AMSL target override is intentionally unavailable in normal/live modes. The current demo's symbolic waypoint defaults are AGL; a geographic zone with such a route returns a fail-closed `UNKNOWN` result because no terrain conversion model is present.

## Projection and fail-closed boundaries

The local projection is limited to 100 km from its zone origin and latitude magnitude at most 85 degrees. Out-of-range routes, high latitudes, invalid coordinates, unsupported altitude references, and self-intersecting/degenerate polygons are rejected as `UNKNOWN`; they are not counted as geometric collisions in the confusion matrix.
