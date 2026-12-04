# Guide Demo Acceptance

- Passed: **38/38** constructed offline trials.
- Median elapsed: **162.25 ms** on this host (wall time, not flight latency).
- Path: Layer 1 source → archived C++ Layers 2/3 → mock Layer 4 → archived Layer 5 on replayed canonical fixture.
- No full production readiness, flight-controller authority, fresh source build, SITL or real telemetry.

| Command/scenario | Expected | Observed | Passed |
|---|---|---|:---:|
| GO TO WAYPOINT ALPHA / normal | SUCCESS | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / normal | SUCCESS | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / normal | SUCCESS | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / normal | SUCCESS | SUCCESS | ✓ |
| CLIMB TO 250 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| CLIMB TO 250 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| CLIMB TO 250 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| CLIMB TO 250 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| DESCEND TO 50 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| DESCEND TO 50 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| DESCEND TO 50 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| DESCEND TO 50 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| LOITER FOR 30 SECONDS AT 100 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| LOITER FOR 30 SECONDS AT 100 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| LOITER FOR 30 SECONDS AT 100 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| LOITER FOR 30 SECONDS AT 100 METERS AGL / normal | SUCCESS | SUCCESS | ✓ |
| ABORT MISSION / normal | SUCCESS | SUCCESS | ✓ |
| ABORT MISSION / normal | SUCCESS | SUCCESS | ✓ |
| ABORT MISSION / normal | SUCCESS | SUCCESS | ✓ |
| ABORT MISSION / normal | SUCCESS | SUCCESS | ✓ |
| CLIMB TO 100 METERS / normal | REJECTED | REJECTED | ✓ |
| CLIMB TO 100 METERS / normal | REJECTED | REJECTED | ✓ |
| FORMATION WEDGE / normal | REJECTED | REJECTED | ✓ |
| FORMATION WEDGE / normal | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / critical_missing | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / critical_missing | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / critical_stale | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / critical_stale | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / source_mismatch | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / source_mismatch | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / validation_rejection | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / validation_rejection | REJECTED | REJECTED | ✓ |
| GO TO WAYPOINT ALPHA / warning_missing | SUCCESS_WITH_WARNING | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / warning_missing | SUCCESS_WITH_WARNING | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / warning_missing | SUCCESS_WITH_WARNING | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / warning_stale | SUCCESS_WITH_WARNING | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / warning_stale | SUCCESS_WITH_WARNING | SUCCESS | ✓ |
| GO TO WAYPOINT ALPHA / warning_stale | SUCCESS_WITH_WARNING | SUCCESS | ✓ |
