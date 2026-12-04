# PRD28 Geographic Safety Verification

**Result: functionally demonstrated with outstanding environment/integration limits; do not treat as flight approval.**

## Decisions and geometric accuracy

- Production `mission_runner` unsafe/safe route cases: **12/12 passed**. Unsafe circle and polygon routes, tangencies, margin contact, and coincident altitude intersections were rejected at Layer 3. Clear routes outside the protected region or outside its altitude band were accepted through mock Layer 4.
- Invalid/unsupported-input cases: **6/6 failed closed**, covering wrong CRS, negative margin, duplicate names, unsupported latitude, AGL trajectory reference, and unauthorized target override.
- Confusion matrix from the 12 analytically labeled, executed cases: **TP=7, TN=5, FP=0, FN=0**; accuracy, precision, recall, and F1 are all **1.0**. Invalid and self-intersecting geometry cases are excluded from this collision-accuracy denominator.
- Independent spherical segment and linear-altitude calculations match all 12 labels. See `INDEPENDENT_REFERENCE_CALCULATIONS.json`.
- The production TCS descent was independently checked by altitude finite differences: maximum commanded and independently computed vertical rate **5.0 m/s**, equal to (not below) the configured limit.

## Regression results

- Native C++ build: **PASS**.
- CTest: **8/8 groups passed**, including Layer 3 geographic tests and vertical-rate regression.
- Five-layer Python integration: **2/2 passed**.
- Complete offline five-layer demo: **PASS**; physical outputs and external transport were not used.
- Broad `demo.tests.test_pipeline`: **14 passed, 4 failed, 21 errors**. `demo/backend/build_runner.sh` requires a missing workspace `.venv/bin/cmake`; runner-rebuild cases are blocked by that path. The full output is retained in `logs/python_pipeline_full.log`.

## Repeated geometry latency

Direct calls to the production `geographic_safety::check` were measured with
`std::chrono::steady_clock`, 200 samples per workload. These are geometry-only
measurements, not end-to-end or flight latency. Values below are mean / median /
P95 / P99 in microseconds:

| Workload | Mean | Median | P95 | P99 |
|---|---:|---:|---:|---:|
| One circle | 0.455 | 0.374 | 0.480 | 0.513 |
| 100 circles | 28.763 | 27.654 | 31.813 | 36.707 |
| One 4-vertex polygon | 1.380 | 1.335 | 1.570 | 1.666 |
| One 16-vertex polygon | 5.813 | 5.751 | 6.089 | 8.226 |
| One 64-vertex polygon | 76.465 | 75.302 | 95.419 | 97.456 |
| One 256-vertex polygon | 929.674 | 1,011.159 | 1,150.906 | 1,224.428 |
| 10 64-vertex polygons | 606.686 | 596.844 | 819.394 | 891.276 |
| 500 trajectory segments | 30.946 | 29.931 | 32.664 | 39.915 |

Minimum, maximum, standard deviation, and every raw sample are in
`GEOMETRIC_BENCHMARK_SUMMARY.json` and `GEOMETRIC_BENCHMARK_RAW.csv`. No
before/after performance claim is made because no comparable baseline was
collected.

## Scope and limitations

- Geometry is evaluated using a local spherical tangent projection, limited to 100 km from the zone origin and absolute latitude at most 85 degrees. Unsupported extents and invalid geometry are rejected rather than accepted.
- Geographic altitude bands are AMSL metres only. No terrain conversion exists; AGL/unknown-reference routes fail closed.
- The server forwards optional zone arrays to the runner, but the normal demo's symbolic target defaults are AGL. End-to-end safe-route acceptance used the runner's explicitly gated synthetic AMSL target override. Production/live AMSL target resolution remains necessary before a normal UI mission can be accepted with a geographic zone.
- No SITL, network transport, simulator, physical aircraft, actuation, or autonomous rerouting was tested.
- There is no Git metadata in the supplied workspace. `SOURCE_CHANGES.patch` therefore contains user-supplied input patches and complete current-source snapshots; it is not a Git-baseline diff. The source patch acceptance criterion remains unverified.

The evidence archive is a verification artifact only; it is not flight-safety certification. Given the broad Python suite failures, missing normal-mode AMSL target resolution, and absent Git baseline, the milestone remains **partially complete**.
