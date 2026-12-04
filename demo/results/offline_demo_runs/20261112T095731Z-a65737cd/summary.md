# Offline Five-Layer Demonstration

- Run ID: `20261112T095731Z-a65737cd`
- Transport: explicit in-memory fake; no sockets.
- Scope: offline software demonstration; not SITL or flight acceptance.

| Scenario | Result | Layer 1 | Layer 2 | Layer 3 | Layer 4 | Layer 5 |
|---|---|---|---|---|---|---|
| normal_processing | SUCCESS | SUCCESS | VALIDATED | GENERATED | COMPLETED | ASSESSED |
| invalid_input | EXPECTED_REJECTION | SUCCESS | REJECTED | NOT_EXECUTED | CANONICAL_READY_EXECUTION_NOT_SUBMITTED | NOT_ASSESSED |
| degraded_telemetry | SUCCESS | SUCCESS | VALIDATED | GENERATED | COMPLETED | ASSESSED |
| layer5_non_interference | SUCCESS | SUCCESS | VALIDATED | GENERATED | COMPLETED | ASSESSED |

External transport selection: `REJECTED_BEFORE_ADAPTER_CONSTRUCTION`.
Canonical state: `canonical_aircraft_state.v2` from `offline_in_memory`.
Layer 5 advisory state: `DEGRADED`; recovery established: `True`.

All Layer 4 submissions in successful scenarios terminate in the in-memory fake. No actuator command, flight-control output, network transport, simulator, or live telemetry was used.

Scenario detail is in `summary.json` in this run directory.
