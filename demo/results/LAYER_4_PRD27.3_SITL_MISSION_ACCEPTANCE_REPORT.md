# PRD27.3 Isolated SITL Mission Upload/Read-Back Attempt

## Verdict

**NOT READY — stopped at preflight.** The PRD24 verifier present on disk did not match the explicitly approved SHA-256. Per the required abort rule, no SITL was launched and no mission-protocol traffic was sent.

This report records a blocked attempt, not a SITL mission transaction or mission verification result. It does not modify or supersede the accepted PRD27.2.8 telemetry baseline or the existing PRD27.3 offline report.

## Preflight results

| Gate | Result | Evidence |
|---|---|---|
| Approved ArduCopter binary | PASS | `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter`, expected and observed SHA-256 `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e` |
| GPS-yaw parameter file | PASS | `/home/shreevidya-n/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm`, expected and observed SHA-256 `2f4b0be29b87e6d722b57eb11ea693838ac3c339f43d3d4a57116179fb8f35ff` |
| PRD24 verifier identity | **FAIL — hash mismatch** | Expected `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50f7b5a959`; observed `/tmp/fyp-prd272-live-check` SHA-256 `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959` |
| Offline protocol regression | PASS | Selected CTest suite: 3/3 passed, 0 failed |
| Network namespace capability smoke check | PASS, but not a SITL namespace | A separate transient namespace had only `lo`, no IPv4/IPv6 routes, and accepted a bind on `127.0.0.1:14540`. It was not used for a SITL run. |
| SITL identity / telemetry / mission transaction | NOT RUN | Stopped before SITL startup |

The verifier hash differs from the required value. No alternate verifier was substituted, and the verifier was not invoked for a live-process check.

## Intended mission reference

The exact historical mission reference was located in `demo/results/LAYER_1_TO_4_PRD2_EVIDENCE.json`: its Layer 1 CFR is the `WAYPOINT_NAVIGATION` intent targeting waypoint `ALPHA`; its historical Layer 3 TCS has three points. That historical TCS is timestamp-expired and was not used as a live upload input. A fresh TCS would have needed to be generated through the production pipeline from the exact CFR and a fresh canonical snapshot; this was not attempted because preflight failed.

## Production protocol behavior reviewed

The production upload API sends a mission, processes the ACK, requests the stored count and items, and compares returned mission fields item by item in `CFR-Validator-main/src/ardupilot/ardupilot_adapter.cpp`. Its successful full-comparison path still returns `UNKNOWN` because the independent home reference is unavailable and MAVLink does not identify a response transaction. This is the required fail-closed provenance behavior; an ACK or matching values alone cannot be reported as `VERIFIED`.

The earlier offline evidence remains unchanged. This live attempt does not provide live upload, read-back, item-comparison, or response-provenance evidence.

## Regression and build evidence

Before the live preflight, the following command passed:

```bash
cd /home/shreevidya-n/fyp/CFR-Validator-main
ctest --test-dir build --output-on-failure -R '^(CanonicalCfrIntegrationTests|Layer4AdapterTests|ArduPilotAdapterTests)$'
```

Result: 3/3 passed, 0 failed, exit code 0.

Fresh `mission_runner` and `ardupilot_sitl_probe` binaries were built from the current source into `/tmp/prd273-sitl-build.o2fQDn`; the repository build tree was not rebuilt or modified.

## Safety, shutdown, and preservation

- SITL startup was not reached; no ArduCopter process was started by this attempt.
- No MAVLink mission upload, read-back, clear, activation, arming, mode change, flight, or actuator command occurred.
- No PRD24 before/after live-process verification was run because the required verifier hash gate failed.
- No production telemetry probe was run.
- No files were staged, committed, reset, restored, cleaned, checked out, or deleted.
- The initial worktree status had 1,090 entries; the initial snapshot is `/tmp/prd273-live-preflight-status.txt` (SHA-256 `0348b199659e7de29b34802de5c27a2bab039e96bae4a4c6844f952b27358f0e`). Only this report and the associated explicit NOT_RUN evidence artifacts were added under `demo/results/`.
- Final status has 1,100 entries, with no initial path removed and exactly these 10 new evidence files added. The final snapshot is `/tmp/prd273-live-final-status.txt` (SHA-256 `6f3cc6f506b477938375f9f3b6033816fa1f6f2b1a660f97baf354c4696bc204`).
- JSON/JSONL evidence parses successfully, and scoped `git diff --no-index --check` on the 10 new files produced no whitespace diagnostics.
- The required CTest command used the existing repository build directory and refreshed `CFR-Validator-main/build/Testing/Temporary/LastTest.log` and `CTestCostData.txt`. Both paths were already `AM` (staged and unstaged dirty) in the initial snapshot; the test-generated content cannot be conclusively separated from prior changes. They were left untouched after the run. The production build itself was performed only in `/tmp`.

## Next required action

Obtain the exact approved PRD24 verifier binary with SHA-256 `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50f7b5a959`, or obtain explicit approval to revise the verifier identity baseline. Then repeat the preflight from the beginning. Do not start SITL or send mission traffic using the mismatched verifier.
