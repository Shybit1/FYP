# PRD27.2-R2 — Reproducible SITL Isolation Closure Report

**Result:** PASS — REPRODUCIBLE LOOPBACK-ONLY SITL ISOLATION BASELINE VERIFIED

**Scope:** Network isolation baseline only. Mission upload/read-back and flight execution are not verified.

## Executive summary

The preserved ArduCopter SITL binary matches the approved SHA-256, and the preserved build records confirm `AP_RCPROTOCOL_UDP_ENABLED=0`. During the recorded bounded SITL run, the unchanged PRD24 verifier returned `verified: true`: the process was in a loopback-only network namespace, had only the `lo` interface, no IPv4 routes, the expected IPv6 loopback/reject routes, and one observed non-wildcard UDP binding at `127.0.0.1:52495`.

The corrected real-namespace Google Test passed separately (1/1). The ordinary ArduPilot adapter suite passed 99 tests and skipped its one opt-in real-namespace test. These test results are distinct from the PRD24 live verifier result.

SITL was shut down after the live check. No mission protocol exchange, mission upload, read-back, activation, or flight execution was performed. This PASS establishes the isolation baseline only; it does not establish mission correctness.

## Evidence inventory

No `LAYER_4_PRD27.2-R2*` report or evidence artifact was present in `demo/results` before this closure report was created. Preserved runtime and build evidence was found under `/tmp/fyp-prd272-r2-run` and `/tmp/fyp-prd272-sitl-no-udp`.

The R1 reconciliation report and JSON were inspected. They document the approved binary and earlier separate successful-isolation evidence. This R2 closure relies on the independently recalculated binary checksum and the R2 runtime verifier evidence described below; it does not conflate the earlier R1 run with this R2 run.

## Binary identity and build configuration

| Check | Result | Evidence |
|---|---|---|
| Approved binary exists and is executable | PASS | `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter` |
| SHA-256 matches expected value | PASS | `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e` |
| UDP RC backend disabled | PASS | `config.log` records `--define=AP_RCPROTOCOL_UDP_ENABLED=0`; `compile_commands.json` includes `-DAP_RCPROTOCOL_UDP_ENABLED=0` |

The checksum was recalculated during this closure. Build records were read-only inspected; no binary was rebuilt or changed.

## Live PRD24 verifier result

The preserved `/tmp/fyp-prd272-r2-run/verification.json` reports `verified: true`. This is the live isolation verifier result, not a Google Test result.

| Runtime property | Observed result |
|---|---|
| Network namespace | `net:[4026533543]` |
| Runner network namespace | `net:[4026533543]` |
| Interfaces | `lo` only |
| IPv4 routes | Empty |
| IPv6 routes | Three recorded loopback/reject routes: the expected kernel IPv6 reject-route pair and the loopback route |
| Socket binding reported by verifier | UDP `127.0.0.1:52495`, `wildcard: false` |
| Wildcard listener | None reported |
| PRD24 verifier | `verified: true` |

The full route records and verifier result are preserved in `/tmp/fyp-prd272-r2-run/verification.json`. The separate `interfaces.txt`, `ipv4-routes.txt`, and `ipv6-routes.txt` files also show only `lo`, no IPv4 routes, and no entries in the external IPv6 route table. The verifier's detailed IPv6 route evidence includes the expected local loopback/reject routes.

## Test results

Test results are reported separately from the live verifier:

| Check | Result |
|---|---|
| Corrected focused test `SitlNetworkSafetyValidatesFreshNamespaceProcEvidence` | PASS — 1/1 passed in a fresh loopback-only namespace |
| Ordinary `ardupilot_adapter_tests` suite | PASS — 99 passed, 1 skipped |
| Skipped test | The opt-in real-namespace test, which was run separately with `PRD24_REAL_NAMESPACE_CHECK=1` in the focused check above |

The focused test verified the corrected loopback-only/non-wildcard socket assertion; it did not launch SITL. The ordinary suite was run without the opt-in environment variable. The preserved `/tmp/fyp-prd272-r2-run/gtest.out` is from the earlier pre-correction attempt and records the old empty-socket assertion failure; it is not the result of the corrected focused test or the later ordinary suite.

## Shutdown and safety boundary

The bounded SITL process was terminated and waited for after verification. The recorded shutdown command completed, the final socket-table check showed no remaining test-owned listener, and PID `102708` was absent from `/proc` when checked during this closure.

| Activity | Status |
|---|---|
| Mission protocol exchange | NOT PERFORMED |
| Mission upload | NOT PERFORMED |
| Mission read-back | NOT PERFORMED |
| Mission activation | NOT PERFORMED |
| Flight execution / arming / mode change | NOT STARTED |

No SITL process was launched during this documentation closure. No MAVLink mission operation was attempted.

## Evidence limitations

- The exact PRD24 verifier harness source/binary provenance is preserved only through the temporary harness and run records; no standalone verifier checksum was specified by the R2 procedure. The observed R2 verifier output is available and reports `verified: true`.
- `sockets.txt` is empty, while the verifier's own `/proc` evidence records the UDP binding at `127.0.0.1:52495`. The socket finding in this report is taken from the verifier evidence, which is the authoritative check used for the pass result.
- Mission protocol integrity and flight-controller mission behavior remain outside this isolation-only phase and unverified.

## Final status

- Binary identity: **VERIFIED**
- Build configuration: **VERIFIED** (`AP_RCPROTOCOL_UDP_ENABLED=0`)
- Network namespace: **VERIFIED**
- External routes: **ABSENT**
- Wildcard listeners: **ABSENT**
- PRD24 verifier: **PASS**
- SITL shutdown: **CONFIRMED**
- Mission protocol activity: **NOT PERFORMED**
- Flight execution: **NOT STARTED**
- Overall result: **PASS — REPRODUCIBLE LOOPBACK-ONLY SITL ISOLATION BASELINE VERIFIED**

This result does not pass or claim mission upload/read-back verification.
