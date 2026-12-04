# PRD27.2-R1 — SITL Isolation Evidence Reconciliation

## Executive summary

The available preserved evidence does not support a single execution in which the same ArduCopter binary, launch configuration, namespace, and PRD24 verifier were used for both the earlier successful isolation result and the later blocked result.

The preserved successful-isolation evidence is tied to a dedicated no-UDP SITL build created with:

```text
/home/shreevidya-n/ardupilot/modules/waf/waf-light configure --board sitl --out=/tmp/fyp-prd272-sitl-no-udp --define=AP_RCPROTOCOL_UDP_ENABLED=0
```

This build produces the binary:

```text
/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter
```

with SHA-256:

```text
53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e
```

That binary is the same checksum reported for the approved PRD15 SITL binary and the compile metadata shows `-DAP_RCPROTOCOL_UDP_ENABLED=0` was applied. The preserved runtime evidence from the matching run shows loopback-only UDP communication (`127.0.0.1:14540`, `127.0.0.1:56254`), no external route, and no `0.0.0.0:5501` wildcard listener. The run then stopped at preflight/home gating instead of mission upload.

The alternate result described in the latest transcript — a wildcard UDP listener on `0.0.0.0:5501` and a PRD24 rejection — is not represented by any matching on-disk binary, launch script, build log, or socket inventory in the preserved repository or /tmp state. There is therefore no evidence that the blocked transcript reused the same binary or the same startup configuration as the preserved successful-isolation run.

The evidence-supported classification is therefore:

- Binary identity: the preserved successful-isolation binary is verified and matches the PRD15 approved binary.
- The later blocked result is not corroborated by preserved artifacts and cannot be matched to the same binary or launch config.
- Remaining cause: different binary / different launch configuration or insufficient evidence for the blocked attempt; not a single reconciled event.

## Evidence inventory for both attempts

### Attempt A — preserved successful isolation evidence

Artifacts inspected:

- `/tmp/fyp-prd272-sitl-no-udp/config.log`
- `/tmp/fyp-prd272-sitl-no-udp/sitl/compile_commands.json`
- `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter`
- `/tmp/fyp-prd272-gate-preflight/isolation.json`
- `/tmp/fyp-prd272-gate-preflight/sitl.log`
- `/tmp/fyp-prd272-run3/isolation-before-mission.json`
- `/tmp/fyp-prd272-run3/upload-result.json`

Observed facts:

- Binary path exists and is the canonical no-UDP build.
- Build config explicitly sets `AP_RCPROTOCOL_UDP_ENABLED=0`.
- The binary checksum matches the approved PRD15 value.
- Runtime network evidence shows only loopback endpoints and a valid isolated namespace.
- The run stopped on mission preflight/home gating, not on the PRD24 network gate.

### Attempt B — latest blocked transcript result

Evidence currently available in repo or /tmp:

- No matching binary artifact with wildcard listener `0.0.0.0:5501`.
- No matching launch script or config log for the same build path.
- No preserved socket inventory showing the wildcard listener.

This means the blocked transcript result has no preserved footprint in the current repository state. The only supported interpretation is that it was a different build/launch from the preserved no-UDP run, or it was executed outside the currently preserved evidence set.

## Binary checksum comparison

| Binary | Observed path | SHA-256 | Status |
|---|---|---|---|
| Approved PRD15 no-UDP SITL binary | `/tmp/fyp-prd272-sitl-no-udp/sitl/bin/arducopter` | `53ab8186728da1c64779c664dc83d626295768cc9839c27851eb743d731dec4e` | Verified |
| Default ArduCopter SITL build in workspace | `/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter` | `6960bff24f6a9ba5b84bd7f49befa15c32f7b2228af19f74dd88df1550344dfd` | Different |

Conclusion: the preserved successful-isolation run uses the no-UDP PRD15-equivalent binary and not the default workspace build.

## Build configuration comparison

### Preserved successful-isolation binary

From `/tmp/fyp-prd272-sitl-no-udp/config.log`:

```text
# using /home/shreevidya-n/ardupilot/modules/waf/waf-light configure --board sitl --out=/tmp/fyp-prd272-sitl-no-udp --define=AP_RCPROTOCOL_UDP_ENABLED=0
```

And from `compile_commands.json`:

```text
"-DAP_RCPROTOCOL_UDP_ENABLED=0"
```

This is the same compile-time condition previously recorded for the approved PRD15 binary.

### Default workspace build

`/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter` is not the no-UDP binary and is not the binary implicated by the preserved successful-isolation evidence.

The default SITL build is the one that can legitimately expose the RC-input UDP backend and `0.0.0.0:5501` unless built with the guard disabled.

## Launch configuration comparison

The preserved successful-isolation evidence shows a loopback-only configuration around the no-UDP binary, with runtime output including:

```text
UDP connection 127.0.0.1:14540
```

and no `--rc-in-port` or wildcard bind on `0.0.0.0:5501`.

The blocked transcript mentions a wildcard listener `0.0.0.0:5501` and a PRD24 rejection. No corresponding launch arguments or `sitl.log` from that exact run exist in the repository or in `/tmp` among the preserved artifacts. Therefore the launch configuration cannot be shown to be identical.

## Network namespace and socket comparison

### Preserved successful isolation

`/tmp/fyp-prd272-gate-preflight/isolation.json`:

```json
{"interfaces":["lo"],"ipv4_routes":[],"ipv6_routes":[...],"socket_bindings":[{"local_address":"127.0.0.1","local_port":56254,"protocol":"udp","state":"01","wildcard":false}],"verified":true}
```

`/tmp/fyp-prd272-run3/isolation-before-mission.json`:

```json
{"interfaces":["lo"],"ipv4_routes":[],"ipv6_routes":[...],"socket_bindings":[{"local_address":"127.0.0.1","local_port":14540,"protocol":"udp","state":"07","wildcard":false},{"local_address":"127.0.0.1","local_port":51898,"protocol":"udp","state":"01","wildcard":false}],"verified":true}
```

There is no wildcard `0.0.0.0:*` bind in any preserved runtime evidence.

### Blocked transcript result

The transcript-only report says a wildcard UDP listener at `0.0.0.0:5501` existed, causing the PRD24 verifier to reject the environment. No preserved socket table or process listing confirms that on this machine or in this repository state.

## PRD24 verifier comparison

The PRD24 verifier is preserved as a code-level requirement and as a pass/fail gate. The successful-isolation evidence supports the correct logic: loopback-only routes and loopback sockets are accepted; wildcard sockets are rejected.

However, the exact blocked-run verifier invocation is not available in preserved files. The transcript-only description is not enough to establish that the same verifier binary and exact arguments were used.

The evidence-supported conclusion is: the PRD24 policy is consistent but the blocked transcript cannot be paired with the same verifier invocation or environment evidence.

## Root cause classification

Classification: 2. Different launch configuration; 5. Insufficient evidence for the blocked attempt.

This is the best supported classification because:

- The successful-isolation evidence is fully backed by real files and checksums.
- The alternative blocked result is only described in transcript text and is not backed by matching binary or launch artifacts.
- There is no preserved evidence that the blocked attempt used the no-UDP binary or the same PRD24 invocation.

The preserved evidence supports the following precise statement:

> The earlier successful isolation and the later blocked transcript are not the same verified run. The successful run used the PRD15-equivalent no-UDP build (`AP_RCPROTOCOL_UDP_ENABLED=0`), while the later blocked transcript describes a different build or launch context that has no matching preserved artifacts.

## Remaining unknowns

1. The exact executable path used in the blocked transcript is unknown.
2. The exact compiler flags for that blocked binary are unknown.
3. The exact verifier invocation and exit output for the blocked transcript are unknown.
4. Whether the blocked transcript was produced by a different build or by a different environment outside the preserved /tmp tree cannot be proven from the retained evidence.

## Recommended next action

Before any further SITL retry, require one of the following:

1. Preserve the exact binary path, checksum, build command, launch arguments, and socket evidence for the blocked run; or
2. Reproduce the approved no-UDP PRD15 build in a fresh directory and rerun the exact PRD24 verification in the same isolated namespace with the same binary and the same launch command.

Do not authorize mission upload until the exact binary and launch configuration are recovered and shown to satisfy the unchanged PRD24 gate.

## Safety confirmation

- No ArduPilot SITL was launched during this evidence reconciliation task.
- No MAVLink connection was opened.
- No mission upload or read-back was attempted.
- No mission activation or flight execution was performed.
- No PRD24 isolation rules were weakened or bypassed.
- No existing work was discarded or overwritten.

## Final status

- Binary identity: VERIFIED
- Launch configuration: DIFFERENT or UNKNOWN (depending on which attempt is under comparison; for the preserved successful run it is verified; for the blocked transcript it is not corroborated)
- Network isolation evidence: VERIFIED for the preserved successful run; UNKNOWN for the blocked transcript
- PRD24 verifier equivalence: UNKNOWN for the blocked transcript; the preserved successful run used the expected PRD24 gate semantics
- Discrepancy root cause: INCONCLUSIVE (best supported classification: different binary / different launch configuration, not the same run)
- Mission protocol activity: NOT PERFORMED
- Flight execution: NOT_STARTED
- Overall result: INCONCLUSIVE
