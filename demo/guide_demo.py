#!/usr/bin/env python3
"""Offline guide demonstration: real Layer 1 and archived Layer 2/3/5, mock L4.

Safety boundary: loopback HTTP only, no controller sockets, no actuator authority.
The canonical input is a *rebased archived fixture*, never fresh aircraft telemetry.
The archived runner has NOT been freshly built in this distribution.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import uuid
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]
NORMALIZER = ROOT / "CNL-Normalizer-main"
RUNNER = ROOT / "demo/backend/mission_runner"
FRONTEND = ROOT / "demo/frontend"
ARCHIVED = ROOT / "demo/results/offline_demo_runs"
sys.path.insert(0, str(NORMALIZER))
from cfr_builder.pipeline import build_cfr_from_command  # noqa: E402
from cfr_builder.errors import CFRBuildError  # noqa: E402
from demo.backend.dashboard_server import DashboardService  # noqa: E402

PRESETS = [
    ("Waypoint", "GO TO WAYPOINT ALPHA"),
    ("Climb", "CLIMB TO 250 METERS AGL"),
    ("Descend", "DESCEND TO 50 METERS AGL"),
    ("Formation unsupported (reject)", "FORMATION WEDGE"),
    ("Return to launch", "ABORT MISSION"),
    ("Loiter", "LOITER FOR 30 SECONDS AT 100 METERS AGL"),
    ("Missing reference (reject)", "CLIMB TO 100 METERS"),
]
SCENARIOS = {
    "normal": "Standard archived telemetry replay (rebased)",
    "warning_missing": "Optional pitch evidence missing (test injection)",
    "warning_stale": "Optional pitch evidence stale (test injection)",
    "critical_missing": "Required latitude evidence missing (test injection)",
    "critical_stale": "Required latitude evidence stale (test injection)",
    "source_mismatch": "Source identity mismatch (test injection)",
    "validation_rejection": "Malformed CFR contract injected after Layer 1 (test injection)",
}
MAX_BODY = 8192
MAX_COMMAND = 240
MAX_RECORDS = 40
RUNS: dict[str, dict] = {}
LOCK = threading.Lock()


def checksum(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def fixture_path() -> Path:
    candidates = sorted(ARCHIVED.glob("*/telemetry_snapshot.json"), reverse=True)
    for p in candidates:
        try:
            doc = json.loads(p.read_text())
            if (doc.get("canonical_schema") == "canonical_aircraft_state.v2"
                    and doc.get("planning_state", {}).get("requirements")
                    and doc.get("state", {}).get("position")):
                return p
        except (OSError, ValueError):
            continue
    raise RuntimeError("No complete archived canonical telemetry snapshot is available")


def canonical_fixture(scenario: str) -> tuple[dict, str]:
    source = fixture_path()
    snapshot = json.loads(source.read_text())
    doc = {k: copy.deepcopy(snapshot[k]) for k in ("planning_state", "state", "fields")}
    doc["contract"] = snapshot["canonical_schema"]
    now = int(time.time() * 1000)
    previous = doc["planning_state"]["sampled_at_epoch_ms"]
    doc["planning_state"]["sampled_at_epoch_ms"] = now
    doc["state"]["timestamp_ms"] = now
    for field in doc["fields"].values():
        observed = field.get("observed_at_epoch_ms")
        if isinstance(observed, int) and observed > 0:
            offset = max(0, min(100000, previous - observed))
            field["observed_at_epoch_ms"] = now - offset
            field["age_ms"] = offset
    if scenario in {"warning_missing", "warning_stale"}:
        # Match the production canonical-v2 shape for *optional* unavailable
        # fields; this is a manually generated test fixture, not L4 output.
        field = doc["fields"]["pitch_deg"]
        field.update(status="UNAVAILABLE", value=None, observed_at_epoch_ms=None,
                     reason="SOURCE_FIELD_NOT_PUBLISHED" if scenario == "warning_missing" else "STALE_AT_SNAPSHOT")
        field.pop("age_ms", None)
        doc["state"]["pitch"] = None
    if scenario == "critical_missing":
        # Intentionally invalid required evidence: expected parser rejection.
        field = doc["fields"]["latitude_deg"]
        field.update(status="UNAVAILABLE", value=None, observed_at_epoch_ms=None,
                     reason="SOURCE_FIELD_NOT_PUBLISHED")
        field.pop("age_ms", None)
    if scenario == "critical_stale":
        field = doc["fields"]["latitude_deg"]
        field["observed_at_epoch_ms"] = now - 5000
        field["age_ms"] = 5000
    if scenario == "source_mismatch":
        doc["planning_state"]["source"]["system_id"] = 2
    return doc, str(source.relative_to(ROOT))


def step(number: int, name: str, status: str, data=None, detail: str = "", origin: str = "") -> dict:
    return dict(number=number, name=name, status=status, data=data, detail=detail, origin=origin)


def perform(command: str, scenario: str = "normal", *, timeout: float = 10.0) -> dict:
    if not isinstance(command, str) or not command.strip() or len(command) > MAX_COMMAND:
        raise ValueError(f"Command must be between 1 and {MAX_COMMAND} characters")
    if any(ord(x) < 32 and x not in '\t\r\n' for x in command):
        raise ValueError("Control characters are not allowed")
    if scenario not in SCENARIOS:
        raise ValueError("Unsupported scenario")
    if not RUNNER.is_file() or not os.access(RUNNER, os.X_OK):
        raise RuntimeError("Archived runner not executable. Install original archive or build it separately.")
    started = time.perf_counter()
    record = dict(id=uuid.uuid4().hex[:12], command=command, scenario=scenario,
                  created_at=datetime.now(timezone.utc).isoformat(),
                  source_mode="ARCHIVED_CPP_RUNNER_AND_REBASED_CANONICAL_FIXTURE",
                  transport="NO_CONTROLLER_CONNECTION; MOCK_LAYER4_ONLY",
                  physical_flight_authority=False, layers=[], caveats=[
                      "Layer 1 is executed from Python source. Layers 2, 3 and 5 use the archived executable, whose source-to-binary equivalence is not freshly verified.",
                      "Layer 4 is a mock adapter. This is not the ArduPilot integration harness, SITL, or hardware.",
                      "Canonical telemetry is from an archived in-memory scenario with updated clock fields, not newly produced vehicle telemetry.",
                      "Layer 5 is advisory only, and the mock execution status does not imply flight safety.",
                  ])
    try:
        cfr = build_cfr_from_command(command)
    except CFRBuildError as exc:
        record['status'] = 'REJECTED'
        record['layers'] = [step(1, "Language → CFR", "REJECTED", {"code": exc.code, "message": exc.message},
                                 "Layer 1 rejected the command; downstream layers were not run.", "LIVE_LAYER1_PYTHON")]
        record['layers'] += [step(i, title, "NOT_EXECUTED") for i, title in
                             [(2, "Constraint validation"), (3, "Trajectory generation"),
                              (4, "Mock execution"), (5, "Runtime advisory")]]
        record['elapsed_ms'] = round((time.perf_counter()-started)*1000, 2)
        return record
    record['layers'].append(step(1, "Language → CFR", "SUCCESS", cfr,
                                 "Actual normalization, grammar parsing, constraint extraction and CFR generation.",
                                 "LIVE_LAYER1_PYTHON"))
    runner_cfr = copy.deepcopy(cfr)
    if scenario == 'validation_rejection':
        runner_cfr['schema_version'] = 'unsupported-contract-for-test'
        record['cfr_injection'] = "Schema version deliberately corrupted after Layer 1."
    canonical_path = None
    with tempfile.TemporaryDirectory(prefix='fyp-guide-', dir=None) as tmp:
        doc, source = canonical_fixture(scenario)
        canonical_path = Path(tmp) / 'canonical.json'
        canonical_path.write_text(json.dumps(doc), encoding='utf-8')
        record['canonical_fixture_provenance'] = source
        args = [str(RUNNER), 'software_pipeline_test', '--test-canonical-state',
                f'--canonical-state-file={canonical_path}']
        env = dict(os.environ, MISSION_CONSOLE_ENABLE_TEST_HOOKS='1')
        try:
            completed = subprocess.run(args, input=json.dumps(runner_cfr), capture_output=True,
                                       text=True, cwd=ROOT, env=env, timeout=timeout,
                                       check=False)
            try:
                output = json.loads(completed.stdout)
                if not isinstance(output, dict):
                    raise ValueError('Runner returned a non-object')
            except (ValueError, TypeError):
                raise RuntimeError('Archived runner did not return a JSON result')
        except subprocess.TimeoutExpired:
            raise RuntimeError('Archived runner exceeded its bounded execution timeout')
    record['runner_exit_code'] = completed.returncode
    record['runner_status'] = output.get('status', 'UNKNOWN')
    record['runner_failure'] = output.get('failure')
    l2 = output.get('vmp') or {}
    mission = output.get('mission') or {}
    tcs = output.get('tcs') or {}
    flight = output.get('flight_execution') or {}
    adv = output.get('layer5_advisory') or {}
    status = output.get('status')
    failure_stage = (output.get('failure') or {}).get('failed_stage', '')
    preflight_error = (output.get('failure') or {}).get('code') == 'PIPELINE_RUNTIME_ERROR'
    if preflight_error:
        # This archived mode validates the canonical document before running
        # its normal mission pipeline; do not mislabel it as an L2 rejection.
        record['layers'] += [
            step(2,'Constraint validation','NOT_EXECUTED', output.get('failure'),
                 'Canonical replay input rejected before a validated VMP was returned.', 'ARCHIVED_CPP_PREFLIGHT'),
            step(3,'Trajectory generation','NOT_EXECUTED'),
            step(4,'Mock execution','NOT_EXECUTED'),
            step(5,'Runtime advisory','NOT_ASSESSED',adv or None),
        ]
    else:
        record['layers'].append(step(2, 'Constraint validation',
                                     'SUCCESS' if l2.get('status') == 'VALIDATED' else 'REJECTED',
                                     l2 or output.get('failure') or {},
                                     'Actual archived C++ validation result. A rejected CFR does not reach Layer 3.',
                                     'ARCHIVED_CPP_VALIDATOR'))
        if not tcs.get('points'):
            record['layers'] += [step(3,'Trajectory generation',
                                     'REJECTED' if failure_stage in {'trajectory_generation','execution_capability'} else 'NOT_EXECUTED',
                                     mission or output.get('failure') or None,
                                     'No trajectory was generated, so Layer 4 was not invoked.'),
                                 step(4,'Mock execution','NOT_EXECUTED'),
                                 step(5,'Runtime advisory','NOT_ASSESSED',adv or None)]
        else:
            record['layers'].append(step(3,'Trajectory generation','SUCCESS',
                                         {'mission':mission,'tcs':tcs},
                                         f"{len(tcs.get('points', []))} waypoint/trajectory records generated by archived Layer 3.",
                                         'ARCHIVED_CPP_TRAJECTORY'))
            record['layers'].append(step(4,'Mock execution',flight.get('status') or 'UNKNOWN',
                                         flight or None,
                                         'MockFlightControllerAdapter: no MAVLink connection, motors, or physical flight.',
                                         'ARCHIVED_CPP_MOCK_L4'))
            record['layers'].append(step(5,'Runtime advisory',adv.get('status') or 'NOT_ASSESSED',
                                         adv or None,
                                         'Actual archived Layer 5 assessor on a REBASED CANONICAL FIXTURE; not live telemetry.',
                                         'ARCHIVED_CPP_LAYER5_FIXTURE'))
    record['status'] = 'SUCCESS' if status == 'SUCCESS' and completed.returncode == 0 else 'REJECTED'
    record['trajectory_points'] = tcs.get('points', [])
    record['layer5_state'] = (adv.get('assessment') or {}).get('state', 'NOT_ASSESSED')
    record['elapsed_ms'] = round((time.perf_counter()-started)*1000, 2)
    return record


class DemoHandler(BaseHTTPRequestHandler):
    dashboard = DashboardService()

    def send_json(self, status, obj):
        data = json.dumps(obj, default=str).encode()
        self.send_response(status)
        self.send_header('Content-Type', 'application/json; charset=utf-8')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = urlsplit(self.path).path
        if path == '/api/guide/health':
            return self.send_json(200, dict(status='ready',mode='ARCHIVED_OFFLINE_MOCK',
                runner_exists=RUNNER.exists(),runner_sha256=checksum(RUNNER) if RUNNER.exists() else None,
                source_telemetry='REBASED_ARCHIVED_FIXTURE',physical_flight=False,
                features=['real_layer1','archived_layer2','archived_layer3','mock_layer4','archived_layer5']))
        if path == '/api/guide/presets':
            return self.send_json(200, dict(presets=[dict(label=a,command=b) for a,b in PRESETS],
                                             scenarios=SCENARIOS))
        if path == '/api/guide/runs':
            with LOCK:
                rs=[dict(id=r['id'],command=r['command'],scenario=r['scenario'],status=r['status'],created_at=r['created_at']) for r in reversed(list(RUNS.values()))]
            return self.send_json(200,dict(runs=rs))
        if path.startswith('/api/guide/runs/'):
            item=path.rsplit('/',1)[-1]
            with LOCK: r=RUNS.get(item)
            return self.send_json(200,r) if r else self.send_json(404,{'error':'Unknown run'})
        if path == '/':
            self.send_response(302);self.send_header('Location','/guide.html');self.end_headers();return
        if path.startswith('/api/'):
            status,content_type,data = self.dashboard.get(self.path)
        else:
            status,content_type,data = self.dashboard.static(path)
        self.send_response(status)
        self.send_header('Content-Type',content_type)
        self.send_header('Content-Length',str(len(data)))
        self.send_header('Cache-Control','no-store')
        self.send_header('X-Content-Type-Options','nosniff')
        self.end_headers();self.wfile.write(data)

    def do_POST(self):
        if urlsplit(self.path).path != '/api/guide/run':
            return self.send_json(404,{'error':'Only the explicit guide-demo endpoint accepts POST'})
        try:
            length=int(self.headers.get('Content-Length','0'))
            if not 0<length<=MAX_BODY: return self.send_json(413,{'error':'Request size exceeded'})
            body=json.loads(self.rfile.read(length))
            if not isinstance(body,dict):raise ValueError('Object required')
            record=perform(body.get('command'),body.get('scenario','normal'))
            if body.get('research') is True:
                try:
                    from demo.research_extension import evaluate
                    record['research_annex'] = evaluate(record)
                except ImportError as exc:
                    record['research_annex'] = {'status':'UNAVAILABLE','authority':False,'reason':str(exc)}
        except (ValueError,TypeError) as err:
            return self.send_json(400,{'error':str(err)})
        except Exception as err:
            return self.send_json(503,{'error':str(err), 'boundary':'OFFLINE_DEMO_NOT_COMPLETED'})
        with LOCK:
            RUNS[record['id']]=record
            while len(RUNS)>MAX_RECORDS:RUNS.pop(next(iter(RUNS)))
        self.send_json(200,record)

    def log_message(self,*args):pass


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--port',type=int,default=8010)
    p.add_argument('--check',action='store_true',help='Run an offline end-to-end smoke test, no server')
    args=p.parse_args()
    if args.check:
        r=perform('GO TO WAYPOINT ALPHA')
        print(json.dumps({'status':r['status'],'layers':[(x['number'],x['status']) for x in r['layers']],
                          'runner_status':r.get('runner_status'),'layer5_state':r.get('layer5_state')},indent=2))
        return 0 if r['status']=='SUCCESS' else 1
    server=ThreadingHTTPServer(('127.0.0.1',args.port),DemoHandler)
    print(f'FYP offline guide demo: http://127.0.0.1:{args.port}/guide.html (mock only)',flush=True)
    try:server.serve_forever()
    except KeyboardInterrupt:pass
    finally:server.server_close()
    return 0


if __name__=='__main__':raise SystemExit(main())
