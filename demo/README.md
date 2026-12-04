# Integrated Mission Console

## December 2026 guide demonstration — no new C++ build required

For an immediately runnable offline **mock** presentation (on compatible Linux), use
`./demo/run_guide_demo.sh` or `./demo/run_demo.sh --offline-guide`, then open
`http://127.0.0.1:8010/guide.html`. It executes real Layer 1 Python and the
**archived** C++ Layer 2/3/5 runner against an explicitly rebased historical
canonical fixture, with a mock Layer 4. It does **not** replace or verify the
production ArduPilot harness, nor represent live aircraft telemetry. See
[`README_GUIDE_DEMO.md`](README_GUIDE_DEMO.md) and
[`PROJECT_CLOSURE_AND_DEMO.md`](../PROJECT_CLOSURE_AND_DEMO.md) for all caveats,
acceptance evidence, and outstanding work.


An isolated, local demonstration of the five-layer mission pipeline, with a
separate explicitly gated upload-only path for loopback ArduPilot SITL.

The console sends the operator's command unchanged to the real Layer 1 Python
pipeline, passes the resulting canonical CFR through the real Layer 2 validator,
then invokes the real `L2ToL3Adapter` and Layer 3 trajectory generator. The
backend now retains the canonical Layer 4 input and adapter lifecycle evidence,
and forwards the production runner's Layer 5 advisory result. The browser
displays the actual CFR, VMP, L3Mission, TCS, per-layer status, telemetry
validity/freshness/provenance, faults, recovery and allocation limitations.
Layer 5 remains advisory-only and cannot change the authoritative processing
result. Lifecycle stages not emitted by an adapter are shown as unknown rather
than inferred.

The dashboard path is not physical flight control and does not connect to
ArduPilot, MAVLink, or hardware. The separate `mission_runner` upload-only mode
can connect only to an explicitly configured IPv4 loopback endpoint, verifies
the expected ArduCopter SITL identity and home, and stores one bounded mission.
It never arms or executes that mission. The dashboard's Webots and synthetic
demonstrations remain separate from this path.

## Architecture

```text
browser
  -> demo/backend/server.py
  -> real Layer 1: CNL-Normalizer-main/cfr_builder/pipeline.py
  -> demo/backend/mission_runner.cpp
  -> real Layer 2: validate_canonical_cfr_json
  -> real L2ToL3Adapter
  -> real Layer 3: TrajectoryGenerator
  -> JSON artifact envelope
```

The demo-specific code is isolated under `demo/`. It does not create a parser, CFR builder, validator, constraint evaluator, target resolver, or trajectory algorithm.

## Geographic no-fly zones

The `POST /command` request may include an optional `geographic_no_fly_zones`
array. Zones use WGS84 coordinates and explicit metre-based fields:

```json
{
  "name": "restricted-area",
  "shape": "CIRCLE",
  "coordinate_reference": "WGS84",
  "center_latitude_deg": 37.0,
  "center_longitude_deg": -122.0,
  "radius_m": 100.0,
  "min_altitude_amsl_m": 100.0,
  "max_altitude_amsl_m": 200.0,
  "margin_m": 5.0
}
```

`POLYGON` zones use `vertices_lat_lon_deg` as `[latitude, longitude]` pairs
instead of circle center/radius fields. Altitude bands are AMSL metres; AGL
trajectory validation is unsupported and fails closed. The direct
`mission_runner` input retains legacy plain-CFR JSON and additionally accepts
`{"cfr": ..., "environment": {"geographic_no_fly_zones": [...]}}`.
Target-coordinate overrides are limited to the explicit synthetic software
test mode and are not accepted by normal mission submissions.

## Run

Prerequisites:

- Python 3.11 environment with the repository's normalizer dependencies available.
- The existing CFR-Validator build at `CFR-Validator-main/build`.
- A C++20 compiler.

From the repository root, use the single documented launch procedure:

```bash
./demo/run_demo.sh
```

The script builds the existing `mission_runner`, configures the normalizer import
path, and starts the backend that serves both the frontend and APIs. Open
<http://127.0.0.1:8000>. Use `MISSION_CONSOLE_PORT=8001 ./demo/run_demo.sh` to
select another local port.

For a genuinely offline five-layer software demonstration, run
`./demo/run_offline_demo.sh`. It uses the existing out-of-tree integration
harness with an explicit in-memory fake transport, refuses other transport
selections, never overwrites `demo/backend/mission_runner`, and writes a
run-specific evidence bundle under `demo/results/offline_demo_runs/`. Detailed
per-layer output is the default; use `./demo/run_offline_demo.sh --summary` for
concise scenario statuses or `--detailed` to explicitly request full detail. The
bundle contains a summary, correlated layer events, complete scenario outputs,
a canonical telemetry snapshot, and the Layer 5 advisory assessment. It exercises
normal processing, Layer 2 rejection, missing critical evidence, and Layer 5
non-interference. This is not a live Webots, SITL, MAVLink, or flight run. The
dashboard launcher above remains a separate mode and must not be described as
network-free.

To browse saved offline evidence without starting the command console, run:

```bash
.venv/bin/python demo/backend/dashboard_server.py
```

Open <http://127.0.0.1:8010/>. The evidence dashboard is read-only and binds
only to loopback. Telemetry is disabled by default; `--telemetry-source fake`
selects deterministic simulated values for UI testing only. No live telemetry
source is implemented. The dashboard neither submits missions nor issues
commands, and its saved telemetry view is historical offline evidence rather
than current aircraft state.

When the interactive console backend is already running, its **Telemetry
evidence** and **Run history and reports** navigation opens the same read-only
dashboard at `/dashboard`. The dashboard API is namespaced separately from the
console API and continues to read only saved offline run artifacts.

The bridge builds automatically when the server starts if its executable is absent. `MISSION_CONSOLE_PORT=8001` selects another local port.

Opening or refreshing the dashboard performs read-only health and preset requests; it does not execute a command. Select a preset or enter text, then explicitly submit the form (or press Enter while in the command input) to start processing. Choose **Synthetic demo (no live telemetry)** for the deterministic Layer 1 -> Layer 2 -> Layer 3 demonstration. The `webots_simple` mode is the live-state path: it requires fresh telemetry and a valid `MISSION_CONSOLE_PLANNING_STATE_CONFIG`; missing or invalid canonical state is rejected before the runner is built or started. It never substitutes synthetic state. Plots display generated TCS trajectories, not live vehicle telemetry, and adapter lifecycle status alone does not prove physical flight or real-controller execution. Start the Webots world and its bridge separately when testing supported simulator interaction; opening the dashboard does not start Webots.

`GET /status/<execution_id>` exposes timestamped Layer 4 transitions while a command request is running. Status records are in-memory only and are lost when the server process restarts; UNKNOWN is never revived from a new bridge heartbeat.

Dashboard status polling is bounded by a 30-second total deadline, a 5-second per-request timeout, and 300 attempts by default. It checks HTTP status before accepting a body as a status record and rejects a response whose execution ID differs from the requested ID. `ACKNOWLEDGED` denotes adapter acceptance, not completion; `UNKNOWN` is never treated as success.

The optional read-only Webots diagnostic provider is exposed at `GET /api/telemetry`. It is independent of the synthetic Layer 2/Layer 3 path and does not submit commands. To enable it, pass the same explicit `WEBOTS_DIAGNOSTIC_*` settings to both the demo server and the Webots controller environment: `PORT`, `DEPLOYMENT_ID`, `VEHICLE_ID`, `WORLD_FRAME_ID`, `LOCAL_FRAME_ID`, `ORIGIN_ID`, `MAX_FRAME_BYTES`, `FRAME_TIMEOUT_S`, `HANDSHAKE_TIMEOUT_S`, `FRESHNESS_TIMEOUT_S`, and `RECONNECT_BACKOFF_S`. No operational values are defaulted. Missing or invalid settings leave diagnostic telemetry unavailable with a reason; the existing UDP command/state path is not a fallback for this provider. The Webots bridge listens on loopback TCP; the HTTP-server-owned provider connects to it. `planning_ready` and `execution_authorized` remain false.

The expired-TCS and hard-speed-constraint injection paths are test-only. They are disabled unless the server is started with `MISSION_CONSOLE_ENABLE_TEST_HOOKS=1` and a request explicitly includes `test_only: {"expired_tcs": true}` or `test_only: {"max_speed_violation": true}`. These options mutate the generated TCS after Layer 3 and still pass through normal Webots adapter preparation. They must not be enabled in normal demo operation.

When the production five-layer harness is available, the interactive console
offers an **Offline production path (in-memory transport; no sockets)** mode
without enabling test hooks. Healthy runs use the production Layer 4 adapter
and canonical-state producer, then pass that state to the production Layer 5
runtime adapter. The scenario lab can also run controlled Layer 5 assessment
copies for missing, stale, and invalid evidence; those cases leave the displayed
Layer 4 canonical state unchanged and do not claim that Layer 4 emitted the
injected fault. Separate Layer 4 input scenarios inject missing, stale, or
invalid values for each of the seven required critical signals through the
in-memory transport. The canonical-v2 producer rejects those inputs, so the
console reports Layer 4 `CANONICAL_REJECTED` and Layer 5 `NOT_ASSESSED` rather
than presenting a fabricated canonical state or healthy assessment. No sockets,
external transport, actuator outputs, or flight-control outputs are used.

The scenario lab also injects missing, stale, and invalid optional warning
signals at the Layer 4 input. For `pitch_deg`, `roll_deg`, `airspeed_mps`,
`fuel_remaining_percent`, and `energy_state`, missing or stale values are
emitted as `UNAVAILABLE` with a reason and that same canonical document is
assessed by Layer 5. The legacy compass `heading_deg` signal is not emitted by
canonical-v2; the UI exposes that omission and Layer 5 reports it as `MISSING`,
not as evidence of the injected quality. `altitude_agl_m` is emitted as
unavailable, but its loss prevents the selected AGL-referenced waypoint from
being generated by Layer 3, so Layer 5 is not reached for missing/stale AGL
scenarios. Non-finite values in emitted optional fields are rejected during
canonical construction. These deterministic test scenarios do not change
production contracts or establish live telemetry.

The scenario lab includes healthy evidence, an impossible Layer 2 speed
constraint (expected validation rejection), actual Layer 3 trajectory
adaptation, Layer 4 telemetry degradation, Layer 5 recovery-copy sequence, and
Layer 5 non-interference comparison. Each run displays the actual returned
layer results and the scenario-specific boundary. The impossible constraint
does not submit a mission. Trajectory adaptation displays the generated TCS
v2.0 points but does not generate executable flight-control output.

The console's recent-run panel keeps the last eight complete backend responses
in page memory. It displays run ID, scenario ID, adapter/source, result, and
UTC capture time; the JSON and Markdown exports include the actual results and
their in-memory-only retention limitation. This console history clears on
refresh and is not durable. Separately, `demo/results/offline_demo_runs/`
contains recorded offline harness bundles, which the read-only dashboard
selects by run ID and exports as JSON or Markdown. Recorded evidence is not
current telemetry. The telemetry dashboard's live source remains disabled;
the explicit deterministic fake mode is simulated UI data only.

For a reproducible interactive offline session using the existing out-of-tree
harness without rebuilding or overwriting `mission_runner`, first build only
the harness if required:

```bash
cmake --build /tmp/l5-hardening-build-20261112 \
  --target five_layer_functional_harness -j1
```

Then start the console backend, pointing it at that harness:

```bash
MISSION_CONSOLE_FIVE_LAYER_HARNESS=/tmp/l5-hardening-build-20261112/tests/unit/five_layer_functional_harness \
MISSION_CONSOLE_PORT=8000 \
.venv/bin/python demo/backend/server.py
```

Open `http://127.0.0.1:8000/`, select **Offline production path**, and run the
default `GO TO WAYPOINT ALPHA` mission first. Then run the healthy,
constraint-violation, trajectory-adaptation, telemetry-degradation, recovery,
and non-interference scenarios in sequence. For each, save a JSON or Markdown
history export before refreshing: console history is intentionally
page-memory-only. The server serves the console and read-only evidence
dashboard from loopback; the in-memory scenarios make no external, simulator,
MAVLink, or flight-control connection. Do not select a live adapter mode for
this offline procedure.

The browser console does not request remote fonts or other remote page assets.

The test-hook-only `in_memory_acceptance` mode remains available for focused
acceptance tests when `MISSION_CONSOLE_ENABLE_TEST_HOOKS=1`. Its request path
uses the production five-layer harness through in-memory streams and does not
start the HTTP server. Do not enable test hooks for ordinary demo operation.

## Example commands

- `CLIMB TO 100 METERS AGL`
- `GO TO WAYPOINT ALPHA`
- `LOITER AT 100 METERS AGL FOR 30 SECONDS`
- `FORMATION WEDGE`
- `CLIMB TO 100 METERS`

The last command demonstrates Layer 1 rejection for missing altitude frame. Formation demonstrates the real Layer 3 capability rejection.

For the deterministic synthetic API demonstration, submit one command and inspect
its response. The explicit `demo_synthetic` mode is separate from live Webots
planning:

```bash
curl -fsS http://127.0.0.1:8000/api/health
curl -fsS -H 'Content-Type: application/json' \
  -d '{"command":"GO TO WAYPOINT ALPHA","adapter_mode":"demo_synthetic","execution_id":"w3-4-28-valid"}' \
  http://127.0.0.1:8000/command
curl -fsS -H 'Content-Type: application/json' \
  -d '{"command":"CLIMB TO 100 METERS","adapter_mode":"demo_synthetic","execution_id":"w3-4-28-rejected"}' \
  http://127.0.0.1:8000/command
curl -fsS http://127.0.0.1:8000/api/telemetry
curl -fsS http://127.0.0.1:8000/api/planning-state
```

The valid synthetic command should report `SUCCESS` from all three layers and a non-empty
TCS under `layer3.tcs.points`. The rejected command should report a Layer 1
rejection and leave both Layer 2 and Layer 3 unexecuted. The telemetry and
planning endpoints remain diagnostic/read-only and should be treated as live
availability evidence only; neither endpoint supplies synthetic data to the
Layer 2/3 pipeline.

## Tests

The software-only Layer 1 -> Layer 4 integration regression uses the real
normalizer, validator, L2-to-L3 adapter, and trajectory generator, then drives
the generic Layer 4 lifecycle with a mock adapter. It builds `mission_runner`
in a temporary directory, uses explicit synthetic state, and performs no
simulator or controller I/O:

```bash
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest demo.tests.test_layer1_to_layer4 -v
```

The test adapter is available only when `MISSION_CONSOLE_ENABLE_TEST_HOOKS=1`
and `--demo-synthetic-state` are both explicit. It is not a simulator or SITL
acceptance run.

For a read-only ArduPilot SITL telemetry check, configure an isolated build with
`-DBUILD_INTEGRATION_TESTS=ON`, build `ardupilot_sitl_probe`, and run it while
SITL is sending telemetry to `127.0.0.1:14540`:

```bash
cmake -S CFR-Validator-main -B /tmp/cfr-sitl-probe \
  -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON
cmake --build /tmp/cfr-sitl-probe --target ardupilot_sitl_probe
python3 /path/to/ardupilot/Tools/autotest/sim_vehicle.py \
  -v ArduCopter -f quad --no-mavproxy --use-dir=/tmp/ardupilot-sitl-state
python3 /path/to/venv/bin/mavproxy.py \
  --master=tcp:127.0.0.1:5760 --out=udp:127.0.0.1:14540 \
  --daemon --non-interactive --no-state
/tmp/cfr-sitl-probe/tests/integration/ardupilot_sitl_probe
```

The probe only binds the configured loopback endpoint and reads MAVLink
telemetry; it never submits a command, arms, or connects to a physical vehicle.
`MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT` may select another local listen port;
the default is `14540`.
To have the server query the read-only snapshot provider, set
`MISSION_CONSOLE_SITL_TELEMETRY_PROBE` to the absolute path of this executable.
The provider is intentionally fixed to system/component `1:1` and loopback UDP
port `14540`.

The transport converts GLOBAL_POSITION_INT position/velocity (WGS84 and NED),
ATTITUDE roll/pitch (radians to degrees), VFR_HUD airspeed (not groundspeed),
ALTITUDE AMSL/terrain altitude, and SYS_STATUS battery remaining (ratio).
GLOBAL_POSITION_INT heading remains compass-only. True-north heading is read
separately from GPS_RAW_INT.yaw or GPS2_RAW.yaw (`0` means unavailable;
`36000` means north), with the supplying message retained as provenance.
The probe waits for a valid true-north sample and fails closed if none arrives
within its telemetry deadline. The observed ArduCopter SITL published this
field through GPS2_RAW; terrain altitude and fuel remained unavailable. A
missing true-north heading blocks the current absolute-heading planning path,
and AGL is required only when the mission's target or constraints use AGL.
No home-altitude, battery-to-fuel, groundspeed-to-airspeed, or synthetic
telemetry substitution is performed.

### Historical PRD 2 upload (not a safe-to-repeat host procedure)

This section records the earlier PRD 2 integration run, which used the real
Layer 1 builder, Layer 2 validator, Layer 3 adapter/generator, and Layer 4
MAVLink mission-upload transport. Its client connected to `127.0.0.1:5760`,
but the SITL TCP listener itself was later confirmed to bind to
`0.0.0.0:5760`. Therefore that historical setup was **not host-network
isolated**, despite using a loopback client and relay. The command sequence
below is retained as historical evidence only; do not run it in the host
network namespace. A future approved operation must run the processes inside
the PRD 4 loopback-only network namespace and pass the new runtime `/proc`
verification gate below. The loopback UDP override was exercised only for
read-only telemetry; mission upload over that alternate transport was not
validated. PRD 4 does not authorize a new upload.

Build the probe and mission runner in an isolated build directory:

```bash
BUILD_DIR="$(mktemp -d /tmp/cfr-sitl-upload.XXXXXX)"
export BUILD_DIR
cmake -S CFR-Validator-main -B "$BUILD_DIR" \
  -DBUILD_TESTS=ON -DBUILD_INTEGRATION_TESTS=ON
cmake --build "$BUILD_DIR" --target ardupilot_sitl_probe mission_runner
```

In another terminal, start one fresh SITL instance with the simulated
true-north GPS source. Use a new state directory:

```bash
python3 /path/to/ardupilot/Tools/autotest/sim_vehicle.py \
  -v ArduCopter -f quad --no-rebuild --no-mavproxy \
  --use-dir="$(mktemp -d /tmp/ardupilot-sitl-upload.XXXXXX)" \
  --custom-location=37.000000,-122.000000,100,0 \
  --add-param-file=/path/to/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm
```

In a third terminal, forward only the loopback SITL link to the read-only
probe. Keep the following build/capture/runner steps in the same shell so the
isolated paths and endpoint configuration remain consistent:

```bash
python3 /path/to/venv/bin/mavproxy.py \
  --master=tcp:127.0.0.1:5760 --out=udp:127.0.0.1:14540 \
  --daemon --non-interactive --no-state
```

Capture one fresh telemetry snapshot and build the Layer 1 input:

```bash
set -e
UPLOAD_DIR="$(mktemp -d /tmp/sitl-upload-evidence.XXXXXX)"
export UPLOAD_DIR
MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT=14540 \
  "$BUILD_DIR/tests/integration/ardupilot_sitl_probe" \
  > "$UPLOAD_DIR/snapshot.json"
PYTHONPATH=CNL-Normalizer-main python3 -c \
  'import json; from cfr_builder.pipeline import build_cfr_from_command; print(json.dumps(build_cfr_from_command("GO TO WAYPOINT ALPHA")))' \
  > "$UPLOAD_DIR/mission-cfr.json"
```

Convert that same snapshot to the provenance-preserving canonical state, derive
the mission-specific conditional requirements, and run exactly one upload.
The explicit target port is taken from the probe's identified UDP peer (the
MAVProxy source port); the runner independently checks that the loopback peer
matches a fresh heartbeat from system/component `1:1`, vehicle type `2`, and a
disarmed, non-AUTO vehicle:

```bash
PYTHONPATH=CNL-Normalizer-main python3 - <<'PY'
import json
import os
from pathlib import Path
from demo.backend.planning_state import (
    build_sitl_canonical_planning_state,
    sitl_required_fields_for_mission,
)

cfr = json.loads(Path(os.environ["UPLOAD_DIR"], "mission-cfr.json").read_text())
snapshot = json.loads(Path(os.environ["UPLOAD_DIR"], "snapshot.json").read_text())
canonical = build_sitl_canonical_planning_state(
    snapshot, expected_system_id=1, expected_component_id=1,
    required_fields=sitl_required_fields_for_mission(cfr),
)
Path(os.environ["UPLOAD_DIR"], "canonical-state.json").write_text(json.dumps(canonical))
PY
export MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT=14540
export MISSION_CONSOLE_SITL_MISSION_TARGET_HOST=127.0.0.1
export MISSION_CONSOLE_SITL_MISSION_TARGET_PORT="$(
  python3 -c 'import json, os; print(json.load(open(os.path.join(os.environ["UPLOAD_DIR"], "snapshot.json")))["source"]["source_port"])'
)"
"$BUILD_DIR/mission_runner" ardupilot_sitl \
  --canonical-state-file="$UPLOAD_DIR/canonical-state.json" \
  --upload-sitl-mission-only < "$UPLOAD_DIR/mission-cfr.json" \
  > "$UPLOAD_DIR/upload-result.json"
```

The canonical snapshot must be fresh when Layer 2 runs. The runner also rejects
any home more than 25 m from `37.0,-122.0` or more than 10 m from 100 m AMSL.
The test route is the fixed AMSL waypoint 14 m from that home. Preserve the
runner's JSON result as upload evidence: only `VERIFIED` with an accepted
`MISSION_ACK` and matching complete read-back means the mission was stored.
`flight_execution.status` must remain `NOT_STARTED`; upload is not execution or
completion. If an upload result is `UNKNOWN`, do not retry it. This procedure is for one
explicitly authorized upload only; never use a physical aircraft.

### Read-only verification after reconnect

The runner also supports a separate `--verify-sitl-mission-only` operation.
It sends only `MISSION_REQUEST_LIST` and `MISSION_REQUEST_INT`; it does not
send `MISSION_COUNT`, mission items, arming, mode, start, or actuator commands.
Restart ArduCopter with the **same** preserved `--use-dir` from the upload run,
reconnect the loopback MAVProxy relay, and collect a fresh probe snapshot. Keep
the original upload JSON unchanged. Extract its exact TCS, rebuild canonical
provenance from the fresh telemetry snapshot, then invoke read-only verification:

```bash
set -e
VERIFY_DIR="$(mktemp -d /tmp/sitl-upload-verify.XXXXXX)"
export VERIFY_DIR
python3 - <<'PY'
import json
import os
from pathlib import Path
upload = json.loads(Path("/path/to/original/upload-result.json").read_text())
Path(os.environ["VERIFY_DIR"], "tcs.json").write_text(
    json.dumps(upload["tcs"]))
PY
MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT=14540 \
  "$BUILD_DIR/tests/integration/ardupilot_sitl_probe" > "$VERIFY_DIR/snapshot.json"
PYTHONPATH=CNL-Normalizer-main python3 - <<'PY'
import json
import os
from pathlib import Path
from demo.backend.planning_state import build_sitl_canonical_planning_state
directory = Path(os.environ["VERIFY_DIR"])
snapshot = json.loads((directory / "snapshot.json").read_text())
canonical = build_sitl_canonical_planning_state(snapshot, 1, 1)
(directory / "canonical-state.json").write_text(json.dumps(canonical))
PY
export MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT=14540
export MISSION_CONSOLE_SITL_MISSION_TARGET_HOST=127.0.0.1
export MISSION_CONSOLE_SITL_MISSION_TARGET_PORT="$(
  python3 -c 'import json, os; print(json.load(open(os.path.join(os.environ["VERIFY_DIR"], "snapshot.json")))["source"]["source_port"])'
)"
"$BUILD_DIR/mission_runner" ardupilot_sitl \
  --canonical-state-file="$VERIFY_DIR/canonical-state.json" \
  --upload-evidence-file=/path/to/original/upload-result.json \
  --verify-sitl-mission-only < "$VERIFY_DIR/tcs.json" \
  > "$VERIFY_DIR/verification-result.json"
```

The machine-readable result includes the original CFR/VMP/TCS and upload
acknowledgement evidence, fresh canonical-state provenance, reconnected
endpoint/vehicle identity, and item-by-item expected/actual comparisons.
ArduPilot's equivalent `GLOBAL`/`GLOBAL_INT` frame normalization is reported
explicitly. Sequence zero is represented separately as ArduPilot's home record;
TCS waypoints occupy mission sequences one onward. Home coordinates are reported
without comparison when no independent home-position reference is available.
Upload lifecycle is separate from
execution lifecycle: `SUBMITTED`, `ACKNOWLEDGED`, and `VERIFIED` describe
mission storage; `EXECUTING`/`COMPLETED` are never inferred from upload or
read-back and `flight_execution.status` remains `NOT_STARTED`.

### Layer 4 capability boundary (PRD 2 / PRD 4)

The generic `IFlightControllerAdapter` contract is frozen without an API
version change. The real MAVLink transport advertises generic trajectory
execution and cancellation as unsupported; `send_command` fails closed. Do not
interpret mission upload support as support for generic execution.

When a transport has no generic trajectory dispatch, the ArduPilot capability
report also marks generic coordinate/velocity-frame, altitude-reference,
heading-semantics, and execution-status capabilities unsupported instead of
reporting metadata capabilities as usable in isolation. Webots reports only
its implemented waypoint and hold operations, conditional altitude
references, and unsupported cancellation.

The currently supported live ArduPilot operation is the separate,
controller-specific `ArduPilotAdapter::upload_validated_mission` path. It
accepts only generated TCS v2.0 `WAYPOINT_NAVIGATION` missions with explicit
AMSL points, no constraints, 1–16 waypoints, a 1000 m horizontal bound, and
timestamps within the 300-second horizon. It requires a positively matched
IPv4 loopback telemetry peer and expected SITL system/component/vehicle
identity, fresh telemetry, a disarmed vehicle, and a known non-AUTO mode.
AGL missions and unsupported operations fail closed. No upload operation arms,
changes mode, starts the mission, or reports flight execution.

Upload lifecycle is separate from execution lifecycle: `SUBMITTED` records
transfer initiation, `ACKNOWLEDGED` records `MAV_MISSION_ACCEPTED`, and
`VERIFIED` requires a successful read-back comparison. `VERIFIED` is not
`EXECUTING` or `COMPLETED`. `UNKNOWN` remains unresolved and must not trigger
an automatic retry. Execution completion is not established by this
upload-only path.

### SITL network binding and isolation boundary (PRD 3)

The default ArduPilot SITL `SERIAL0=tcp:5760:wait` listener is not loopback
only. In the ArduPilot HAL implementation, `_tcp_start_connection()` zeroes
the IPv4 bind address before `bind()`, so the operating system reports
`0.0.0.0:5760`. `sim_vehicle.py --sim-address=127.0.0.1` configures the
simulator link; it does not change this SERIAL0 listener.

For read-only telemetry inspection, SERIAL0 can instead be directed at an
explicit loopback UDP receiver:

```bash
python3 /path/to/ardupilot/Tools/autotest/sim_vehicle.py \
  -v ArduCopter -f quad --no-rebuild --no-mavproxy --no-extra-ports \
  --use-dir=/tmp/ardupilot-sitl-state \
  --custom-location=37.000000,-122.000000,100,0 \
  --add-param-file=/path/to/ardupilot/Tools/autotest/default_params/copter-gps-for-yaw.parm \
  -A '--serial0=udpclient:127.0.0.1:14541'
```

The loopback-only relay and probe can then use:

```bash
python3 /path/to/venv/bin/mavproxy.py \
  --master=udpin:127.0.0.1:14541 --out=udp:127.0.0.1:14542 \
  --non-interactive --no-state
MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT=14542 \
  /path/to/ardupilot_sitl_probe
```

The PRD 3 read-only experiment observed valid ArduCopter telemetry through
system/component `1:1` using that route; `ss` showed the relay at
`127.0.0.1:14541` and no `:5760` listener. It also showed ArduPilot's separate
UDP RC-input socket at `0.0.0.0:5501`. The RC-input socket is created by
`SITL_State` with `INADDR_ANY`; changing its port does not make it loopback
only. Therefore this configuration removes the exposed TCP SERIAL0 listener
but **does not provide complete host network isolation**. Do not expose this
SITL host to an untrusted network or claim the whole SITL instance is private.
A network namespace or host firewall boundary would need separate verification.

The adapter independently restricts its mission destination and local MAVLink
socket to IPv4 loopback, requires an explicit target port, matches fresh
telemetry source host/port to that target, and validates expected system,
component and vehicle identity. These controls do not make unrelated SITL
sockets private.

### PRD 4 runtime network-isolation gate

The upload-only and read-only mission-verification entrypoints now require
`MISSION_CONSOLE_SITL_PID` to identify the actual `arducopter` process. Before
opening the adapter transport, the runner inspects that process's `/proc`
network namespace and its own namespace identity: the process name must match,
the runner and SITL must share one namespace, the namespace must expose exactly
`lo`, and every listed TCP/UDP IPv4/IPv6 local bind must be loopback or
wildcard. A wildcard bind is accepted only because the shared namespace has no
non-loopback interface; it is recorded as namespace-scoped. Missing PID,
unreadable proc evidence, different namespaces, extra interfaces, malformed
socket entries, or a non-loopback bind rejects the operation before transport
connection.

Use a Linux network namespace to contain SITL's wildcard TCP/UDP sockets.
Start the namespace and run **SITL, its MAVLink relay, the telemetry probe,
and mission runner inside that same namespace**. Adapt only the port and state
directory values from the historical sequence above; do not use separate
host-namespace terminals:

```bash
sudo unshare --net --mount-proc bash
ip link set lo up
ip -brief link
```

The `ip -brief link` output must show only `lo`. In that shell, start the
ArduPilot SITL and relay using the loopback endpoints in the procedure above.
Set the PID to the ArduCopter child process (not `sim_vehicle.py`):

```bash
pgrep -x arducopter
export MISSION_CONSOLE_SITL_PID=<the-single-arducopter-pid>
```

Do not run upload or verification if more than one PID is returned. The
machine-readable result includes the verifier's process ID/name, both
namespace identities, interfaces, inspected socket bindings, and pass/reject
reason.
This is a runtime gate, not evidence that the earlier PRD 2 upload used this
boundary. No upload was run to validate the namespace procedure in PRD 4.
If namespace setup or runtime verification is unavailable, the runner fails
closed rather than labelling the SITL operation isolated.

The generic Layer 4 interface and TCS/canonical-state contracts remain
unchanged. Generic live MAVLink execution and cancellation remain unsupported;
the separate bounded upload operation has live SITL evidence from PRD 2 and
now requires the runtime namespace/socket-binding check above. See
[LAYER_4_FINAL_FREEZE_REPORT.md](./results/LAYER_4_FINAL_FREEZE_REPORT.md) for
PRD 3 history, and
[LAYER_4_PRD4_VERIFICATION_REPORT.md](./results/LAYER_4_PRD4_VERIFICATION_REPORT.md)
for the network gate and current verification results.

The PRD 2 run used actual Layer 1 CFR building, Layer 2 validation, Layer 3
TCS v2.0 generation, and the ArduPilot-specific Layer 4 upload/read-back
operation. It did **not** use the generic adapter `execute` method, which is
intentionally unsupported for live MAVLink. The complete machine-readable
run, canonical-state provenance, endpoint identity, upload evidence,
item-by-item read-back, and test results are recorded in
[LAYER_1_TO_4_PRD2_EVIDENCE.json](./results/LAYER_1_TO_4_PRD2_EVIDENCE.json).

Run the demo bridge tests with:

```bash
cd demo
PYTHONPATH=.. python3 -m unittest discover -s tests -v
```

Run the focused dashboard request tests with:

```bash
node --test tests/test_frontend.js
```

Run the reproducible W3.4.24 verification driver from the repository root with:

```bash
python3 demo/scripts/run_w3_4_24_verification.py
```

Each run writes a new evidence JSON file and never overwrites an existing report. Use
`--skip-ctest --skip-pipeline` when the existing CTest log and mission-runner binary
must remain untouched; the evidence marks those checks as not run. The safe
pipeline selection itself excludes `test_run_cfr_rebuilds_stale_runner_before_lifecycle_probe`
because that test rebuilds the existing runner binary.

The hold-duration acceptance tests exercise explicit 5-second and 300-second commands, Layer 1/Layer 2 rejection of missing or invalid durations, Layer 3 rejection beyond the configured horizon, TCS v2.0 schema validity, and the runner's `adapter_submit=NOT_REACHED` evidence for rejected commands.

The frozen project regressions remain the authoritative baseline. Run them from the repository root as documented by the core projects.

## Latency Baseline

Start the Webots world `webots/worlds/minimal_bridge.wbt` with its `bridge` controller, then start the local demo server as above. The bridge must be reachable on UDP command/state ports 9100/9101. From the repository root, collect ten sequential successful commands into a new report file:

```bash
PYTHONPATH=CNL-Normalizer-main python3 demo/profile_latency.py --runs 10 --command "GO TO WAYPOINT ALPHA" --output demo/results/w3.0_latency_baseline.json
```

Choose a different `--output` path to preserve any earlier report. Each sample records the requested and server-confirmed execution ID, command ID, adapter execution ID, outcome, and individual stage measurements. `stage_summary` reports nearest-rank p95 and median/minimum/maximum over valid durations, plus counts of stage statuses and absent/invalid durations. Outcome counts keep failed, rejected, unknown, timeout, and request-error runs distinct.

Python stages and client round trips use `time.perf_counter`; C++ runner stages use `std::chrono::steady_clock`. Durations are computed only within their respective monotonic clock domain. Lifecycle `timestamp_ms` values are Unix epoch display timestamps and Webots simulation time is a separate domain; neither is subtracted from host timing values. Adapter computation is separate from acknowledgement, simulator-terminal, adapter status-polling, runner wait, and client round-trip durations.

## Known limitations

- The bridge uses a deterministic demo-only runtime context; it is not live telemetry.
- Formation is surfaced as `UNSUPPORTED_EXECUTION_CAPABILITY` because the frozen Layer 3 implementation does not have formation execution geometry.
- The frontend visualizes only coordinates and metadata present in the actual TCS. It does not invent aircraft, formation, wind, battery, or flight-control data.
- The local server is intended for a single-user engineering demonstration, not internet exposure.
