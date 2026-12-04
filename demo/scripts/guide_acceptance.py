#!/usr/bin/env python3
"""Repeatable offline guide-demo acceptance, not full flight/production acceptance."""
from __future__ import annotations
import hashlib
import json
import platform
import statistics
import time
from datetime import datetime, timezone
from pathlib import Path

from demo.guide_demo import perform, RUNNER

ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'demo/results/guide_acceptance'
SUCCESS=['GO TO WAYPOINT ALPHA','CLIMB TO 250 METERS AGL','DESCEND TO 50 METERS AGL',
         'LOITER FOR 30 SECONDS AT 100 METERS AGL','ABORT MISSION']
REJECTIONS=[('CLIMB TO 100 METERS','normal'),('FORMATION WEDGE','normal'),
            ('GO TO WAYPOINT ALPHA','critical_missing'),('GO TO WAYPOINT ALPHA','critical_stale'),
            ('GO TO WAYPOINT ALPHA','source_mismatch'),('GO TO WAYPOINT ALPHA','validation_rejection')]
WARNINGS=['warning_missing','warning_stale']


def main():
    records=[]
    for cmd in SUCCESS:
        for i in range(4):
            r=perform(cmd)
            passed=(r['status']=='SUCCESS' and len(r['layers'])==5 and
                    [s['status'] for s in r['layers']]==['SUCCESS','SUCCESS','SUCCESS','SUCCESS','ASSESSED'] and
                    len(r['trajectory_points'])>0 and r['physical_flight_authority'] is False)
            records.append(dict(command=cmd,scenario='normal',repetition=i+1,
                                observed=r['status'],expected='SUCCESS',passed=passed,
                                elapsed_ms=r['elapsed_ms'],points=len(r['trajectory_points']),layer5_state=r.get('layer5_state')))
    for cmd,sc in REJECTIONS:
        for i in range(2):
            r=perform(cmd,sc)
            passed=(r['status']=='REJECTED' and r['layers'][3]['status']=='NOT_EXECUTED')
            records.append(dict(command=cmd,scenario=sc,repetition=i+1,
                                observed=r['status'],expected='REJECTED',passed=passed,
                                elapsed_ms=r['elapsed_ms'],failure=r.get('runner_failure')))
    for sc in WARNINGS:
        for i in range(3):
            r=perform('GO TO WAYPOINT ALPHA',sc)
            pitch=next((s for s in r['layers'][-1]['data']['assessment']['signals'] if s['signal_id']=='pitch_deg'),{}) if r['status']=='SUCCESS' else {}
            passed=(r['status']=='SUCCESS' and r['layers'][-1]['status']=='ASSESSED' and
                    pitch.get('status') in ('MISSING','UNAVAILABLE','STALE'))
            records.append(dict(command=r['command'],scenario=sc,repetition=i+1,
                                observed=r['status'],expected='SUCCESS_WITH_WARNING',passed=passed,
                                elapsed_ms=r['elapsed_ms'],pitch_status=pitch.get('status')))
    times=[r['elapsed_ms'] for r in records];ok=sum(bool(r['passed']) for r in records)
    result=dict(schema='guide_mock_acceptance.v1',created_utc=datetime.now(timezone.utc).isoformat(),
                sample_count=len(records),passed=ok,failed=len(records)-ok,
                median_wall_ms=statistics.median(times),max_wall_ms=max(times),min_wall_ms=min(times),
                runner_sha256=hashlib.sha256(RUNNER.read_bytes()).hexdigest(),
                python=platform.python_version(),platform=platform.platform(),
                execution_boundary='Layer1 source + archived runner for L2/L3/L5 + mock L4 + rebased archived canonical telemetry. NO production Layer4 adapter, no SITL, no hardware.',
                cases=records)
    OUT.mkdir(parents=True,exist_ok=True)
    (OUT/'acceptance.json').write_text(json.dumps(result,indent=2)+'\n')
    lines=['# Guide Demo Acceptance', '',f"- Passed: **{ok}/{len(records)}** constructed offline trials.",
           f"- Median elapsed: **{result['median_wall_ms']:.2f} ms** on this host (wall time, not flight latency).",
           '- Path: Layer 1 source → archived C++ Layers 2/3 → mock Layer 4 → archived Layer 5 on replayed canonical fixture.',
           '- No full production readiness, flight-controller authority, fresh source build, SITL or real telemetry.',
           '', '| Command/scenario | Expected | Observed | Passed |', '|---|---|---|:---:|']
    for r in records:
        lines.append(f"| {r['command']} / {r['scenario']} | {r['expected']} | {r['observed']} | {'✓' if r['passed'] else '✗'} |")
    (OUT/'acceptance.md').write_text('\n'.join(lines)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k!='cases'},indent=2))
    return 0 if ok==len(records) else 1

if __name__=='__main__':raise SystemExit(main())
