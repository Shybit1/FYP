# PRD 5 — Isolated SITL Read-Only Mission Verification

**Test timestamp:** 2026-10-31T20:36:21+05:30
**Final verification status:** `REJECTED`

## Result

The PRD 5 live test was stopped at the namespace prerequisite. `unshare --net true` failed with exit code 1 and `Operation not permitted`; the documented privileged command, `sudo -n unshare --net true`, failed because interactive authentication is required. The ambient environment was not an acceptable substitute: its network namespace exposed `wlo1` in addition to loopback and had wildcard UDP listeners on `0.0.0.0:5353` and `[::]:5353`.

The PRD4 runtime isolation gate was **not** run against a SITL process. No ArduCopter, MAVProxy, or mission runner was started. No MAVLink endpoint was contacted, no heartbeat or mission items were received, and no mission or flight-control command was sent. The task therefore has a `REJECTED` precondition result; it does not establish a successful live test or a current mission verification.

## Pre-test review

- Reviewed the PRD4 runtime isolation verifier and its admission/rejection regression coverage.
- Reviewed the documented isolated namespace setup and the read-only stored-mission verification path.
- The read-only path uses `MISSION_REQUEST_LIST` and `MISSION_REQUEST_INT` to retrieve items; no upload or flight-control method was invoked.
- The preserved PRD2 evidence identifies the historical endpoint as `127.0.0.1:43025`, expected system/component IDs as `1:1`, and the intended TCS v2.0 as three items. These are historical references only, not evidence of this run's endpoint identity or read-back.

## Isolation evidence

| Check | Observation |
|---|---|
| Namespace creation | `unshare --net true` failed: `Operation not permitted`; `sudo -n unshare --net true` failed: interactive authentication required |
| Ambient audit process namespace | `net:[4026531833]` |
| Interfaces observed | `lo` and non-loopback `wlo1` |
| Wildcard sockets observed | UDP `0.0.0.0:5353` (`firefox`, PID 572327, plus one unowned socket) and `[::]:5353` |
| Other observed listeners | UDP loopback/resolver ports `127.0.0.54:53`, `127.0.0.53:53`, `127.0.0.1:323`, `[::1]:323`; TCP loopback/resolver ports `127.0.0.53:53`, `127.0.0.54:53`, `127.0.0.1:44135`, `127.0.0.1:37099`, `127.0.0.1:631`, `127.0.0.1:38271`, `[::1]:631` |
| SITL/runner/MAVProxy started | No |
| PRD4 live admission gate run | No |
| Isolation established | No |

Because isolation could not be established, the endpoint and mission protocol steps were not attempted.

## Read-back and identity

| Evidence | Result |
|---|---|
| Planned endpoint (historical) | `127.0.0.1:43025`; not contacted |
| Expected system/component IDs (historical) | `1:1` |
| Fresh heartbeat / observed IDs | Not received / not observed |
| Mission request | Not sent |
| Mission items / comparisons | None |
| Normalizations | None |
| Current semantic verification | Not performed |

The prior PRD2 read-back record says `VERIFIED`, but this test did not treat that historical result as fresh evidence. Stored mission integrity remains unverified for PRD 5.

## Safety and cleanup

- No mission upload or re-upload, arming, takeoff, mode change, mission start, guided movement, actuator command, or physical endpoint was used.
- No MAVLink packets were sent; no safety check was weakened or bypassed.
- No SITL, MAVProxy, or mission runner was launched. A final process inspection found no such active process, so there were no test-started processes to stop.

## Regression tests

| Suite | Result |
|---|---|
| `ctest --test-dir CFR-Validator-main/build --output-on-failure` (2026-10-31 20:36 +05:30) | 6/6 passed |
| Focused Python pipeline, Webots diagnostic, verification-evidence, and planning-state suites (2026-10-31 20:36 +05:30) | 77 passed |

The machine-readable details are in [LAYER_4_PRD5_VERIFICATION_EVIDENCE.json](./LAYER_4_PRD5_VERIFICATION_EVIDENCE.json).

## Remaining limitations

PRD 5 acceptance criteria for live namespace admission, SITL identity, read-only mission retrieval, and semantic comparison are unmet. An authorized environment capable of creating the documented isolated network namespace is required before the live test can proceed. No claim is made about mission execution, aircraft response, or flight readiness.
