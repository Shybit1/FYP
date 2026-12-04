# PRD 6 — Isolated SITL Environment Readiness

**Assessment timestamp:** 2026-10-31T20:49:20+05:30
**Overall status:** `BLOCKED`

## Summary

An unprivileged user-plus-network namespace is available on this Linux host. A bounded startup-only smoke test confirmed that the compiled ArduCopter process can run in that namespace, shares its network-namespace identity with the launcher, and sees only `lo` with no routes. The host's ordinary `wlo1` interface remained in a different namespace. No SITL relay, telemetry probe, mission runner, or MAVLink client was started.

This is not yet a PRD6-approved environment. The default ArduCopter startup opened a wildcard TCP listener at `0.0.0.0:5760`; the ArduPilot source also binds its servo-input socket to `INADDR_ANY` (the documented default is UDP `:5501`). PRD4's gate can accept namespace-scoped wildcard sockets, but PRD6 explicitly prohibits wildcard bindings. Namespace containment does not override that restriction. The startup-only test was stopped, and no attempt was made to connect to the listener.

There is a second PRD5 blocker: the historical mission's SITL state directory is not available at the documented `/tmp/ardupilot-sitl-state` path. The historical PRD2 JSON proves a prior upload/read-back result, but it does not restore that SITL instance's persistent mission storage. PRD5 must not upload again.

## Environment and namespace evidence

| Check | Evidence |
|---|---|
| Host | Ubuntu Linux, x86_64, kernel `7.0.0-38-generic` |
| User namespaces | `unshare --user true` succeeded; `/proc/sys/user/max_user_namespaces` is `28088`; `/proc/sys/kernel/unprivileged_userns_clone` is `1` |
| Network namespaces | `unshare --net true` failed with `Operation not permitted`; `unshare --user --map-root-user --net ...` succeeded |
| Proc mount | Adding `--mount --mount-proc` failed with `Operation not permitted`. A new proc mount is unnecessary here: the existing `/proc` exposed namespace-specific `/proc/self/net` tables and process namespace links |
| Candidate namespace | After `ip link set lo up`, `ip -brief link` showed only `lo`; `ip route show` was empty |
| Host separation | Host namespace was `net:[4026531833]` and retained `wlo1`; the SITL smoke-test namespace was `net:[4026533814]` and exposed only `lo` |
| Physical endpoint reachability | No non-loopback interface or route was present in the test namespace. No physical endpoint was contacted |

The reproducible namespace-only probe, which did not start a simulator, was:

```bash
unshare --user --map-root-user --net sh -c '
  ip link set lo up
  readlink /proc/self/ns/net
  ip -brief link
  ip route show
  cat /proc/self/net/dev
'
```

The `--mount-proc` variant from the existing README was not usable in this environment. Do not add privileges or change system settings to make it work.

## SITL startup smoke test

The local ArduCopter executable exists at `/home/shreevidya-n/ardupilot/build/sitl/bin/arducopter`; the `sim_vehicle.py` launcher and ArduPilot Python environment are present. A startup-only test ran that executable inside the candidate user/network namespace. It observed:

- SITL PID `624345`, process name `arducopter`.
- Launcher and SITL network namespace both `net:[4026533814]`.
- Only interface `lo`, no routes.
- TCP listener `0.0.0.0:5760`.
- The process was stopped and waited for. Final process inspection found no ArduCopter, MAVProxy, or SITL launcher process.

The test did not connect to SITL. It sent no MAVLink packets, mission requests, uploads, or flight-control commands.

The documented `sim_vehicle.py --no-mavproxy` command attempted to start ArduCopter in an `xterm`, which failed with `Cannot chown /dev/pts/2 to 0,5: Invalid argument`. The exact test-started `xterm` process was stopped. Running the compiled executable directly succeeded, but its default wildcard binding means that success does not meet PRD6's network-binding requirement.

The ArduPilot source confirms the binding concern:

- `libraries/AP_HAL_SITL/SITL_State.cpp` binds the servo-input socket to `INADDR_ANY`.
- `libraries/AP_HAL_SITL/UARTDriver.cpp` handles the default TCP serial listener.
- `demo/README.md` documents that the default TCP listener is wildcard-bound and that the loopback-UDP serial alternative still has a separate wildcard-bound RC-input socket.

Do not treat the PRD4 gate's acceptance of namespace-scoped wildcard sockets as permission to use them under PRD6.

## Available isolation options

| Option | Observed availability | Assessment |
|---|---|---|
| Unprivileged user + network namespace | Works without `sudo`; only loopback and no routes were observed | Selected candidate for isolation, but **not approved for PRD5 yet** because the SITL wildcard sockets violate PRD6 |
| Administrator-created network namespace | `sudo -n` previously required interactive authentication; no administrator authorization was obtained | Not used |
| Container runtime | Docker CLI `29.7.2` is installed, but `/var/run/docker.sock` is absent and no user Docker socket was found. Podman, `runc`, `crun`, and LXC are unavailable | No usable container runtime demonstrated |
| Dedicated Linux VM | QEMU `10.2.1` and `/dev/kvm` are available; no configured VM image or VM manager was found (`virsh` and `virt-manager` unavailable) | No dedicated VM demonstrated or selected |

## Readiness gaps

1. **Wildcard socket conflict:** The tested default ArduCopter configuration binds wildcard sockets. A safe supported configuration that removes every wildcard binding has not been demonstrated. The documented loopback-UDP SERIAL0 option is insufficient by itself because the separate RC-input socket remains wildcard-bound.
2. **Historical mission storage:** `/tmp/ardupilot-sitl-state` is absent. No verified persistent state directory for the already-uploaded mission was identified. A fresh SITL instance cannot be assumed to contain that mission.
3. **Probe build:** `CFR-Validator-main/build/CMakeCache.txt` has `BUILD_INTEGRATION_TESTS=OFF`; the `ardupilot_sitl_probe` executable is absent. The `mission_runner` binary is present. No probe or runner was started.
4. **Live gate admission:** The runner's network gate was not executed against the smoke-test SITL process. Its preflight is coupled to the read-only verification operation; invoking that operation would begin PRD5, which this PRD explicitly defers.

The PRD4 verifier and its tests were not edited. No code test suite was run for this environment-only assessment. The previous PRD4 CTest and focused Python results remain historical, not a validation of live admission.

## Exact next steps before PRD5

1. Resolve the wildcard-binding conflict without weakening or bypassing the PRD4 verifier. Demonstrate, using actual process socket tables, a supported ArduCopter configuration with no wildcard TCP or UDP sockets. If ArduCopter cannot satisfy that constraint, obtain a separately approved resolution before proceeding; do not silently rely on namespace-scoped wildcard acceptance.
2. Locate and positively identify the original SITL `--use-dir` that contains the previously uploaded mission. If it is unavailable, stop: PRD5 prohibits upload/re-upload, so do not substitute a new or empty SITL state.
3. After readiness review, use the verified unprivileged namespace form (`unshare --user --map-root-user --net`) without `--mount-proc`; bring up `lo` and confirm only `lo`, no routes, and the required socket policy before starting SITL.
4. Build `ardupilot_sitl_probe` in a separate temporary CMake build configured with `-DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON`. Keep SITL, relay, probe, and runner in the same namespace and verify their process and network namespace identities.
5. Only after these prerequisites are met, begin the separately requested PRD5 read-only operation. Confirm the existing runtime gate and identity checks before allowing mission retrieval. Do not upload, arm, change mode, start the mission, or execute flight-control commands.

**No PRD5 verification was started. No files were staged or committed.** This report is the only intentional repository change from the PRD6 assessment.
