#!/usr/bin/env python3
"""Read-only research evidence browser. All results are offline and non-authoritative."""
import argparse
import hashlib
import html
import json
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
ARCHIVE = HERE / 'controller_archive'
ROUNDS = {'round2': 'results_all.json', 'round3': 'results_r3.json'}
NAMES = {'pid':'PID','indi_act':'INDI','lqg':'LQG','hinf':'H∞','smc':'SMC','l1':'L1','mrac':'MRAC','mpc':'MPC','fuzzy':'Fuzzy','ppo':'PPO'}
SCENARIOS = ('nominal','gust','loe40','J+30_delay','noise_x3','gust_big','delay_16ms')
METRICS = ('IAE_deg_s','overshoot_pct','settle_s','peak_err_3to3p5_deg','settle2_s','IAE_3to6_deg_s','cmd_rms')

def read(path):
    return json.loads(path.read_text())

def collect():
    rounds = {}
    for name, filename in ROUNDS.items():
        path = ARCHIVE / name / filename
        data = read(path)
        if set(data) != set(NAMES):
            raise ValueError(f'{name}: controller inventory mismatch')
        for controller, record in data.items():
            if set(record['scenarios']) != set(SCENARIOS):
                raise ValueError(f'{name}/{controller}: scenario inventory mismatch')
            for sc, values in record['scenarios'].items():
                if type(values['diverged_runs']) is not int or not 0 <= values['diverged_runs'] <= 30:
                    raise ValueError('Invalid divergence count')
                for metric in METRICS:
                    for key in ('mean','std'):
                        v = values[metric][key]
                        if v is not None and (not isinstance(v,(int,float)) or not math.isfinite(v)):
                            raise ValueError(f'Nonfinite metric: {name}/{controller}/{sc}/{metric}')
        rounds[name] = {'source':str(path.relative_to(ROOT)), 'sha256':hashlib.sha256(path.read_bytes()).hexdigest(), 'reported_seeds_per_scenario':30, 'controllers':data}
    return {'mode':'ARCHIVED_OFFLINE_RESEARCH', 'authority':False, 'coupled_plant':False,
            'rounds':rounds, 'pid_indi':read(ROOT/'layer4/results.json'),
            'health_original':read(ROOT/'layer5/results.json'),
            'health_retrained':read(ROOT/'layer5/retrained/results.json'),
            'pilot':read(HERE/'pilot_baseline.json')}

def render(data):
    esc = lambda s: html.escape(str(s))
    rows=[]
    for round_name, rd in data['rounds'].items():
        for name, rec in rd['controllers'].items():
            for sc, metrics in rec['scenarios'].items():
                cells = ''.join('<td>'+('—' if metrics[m]['mean'] is None else f"{metrics[m]['mean']:.4f} ± {metrics[m]['std']:.4f}" if metrics[m]['std'] is not None else f"{metrics[m]['mean']:.4f}")+'</td>' for m in METRICS)
                rows.append(f'<tr data-round="{esc(round_name)}" data-controller="{esc(name)}" data-scenario="{esc(sc)}"><td>{esc(round_name)}</td><td>{esc(NAMES[name])}</td><td>{esc(sc)}</td>{cells}<td>{metrics["diverged_runs"]}</td></tr>')
    def options(values):
        return '<option value="">All</option>'+''.join(f'<option value="{esc(k)}">{esc(v)}</option>' for k,v in values)
    health = data['health_retrained']
    healthrows=[]
    for name, rec in health.items():
        if isinstance(rec,dict) and 'model_13class_acc' in rec:
            healthrows.append('<tr><td>'+esc(name)+'</td>'+''.join(f'<td>{100*rec[k]:.2f}%</td>' for k in ('model_13class_acc','model_fault_detect_F1','baseline_fault_detect_F1','model_false_alarm_rate','baseline_false_alarm_rate'))+'</tr>')
    return '''<!doctype html><html lang="en"><meta charset="utf-8"><title>Offline research evidence</title><style>
body{font:15px system-ui;margin:2rem;color:#172b42;background:#f4f7fb}h1,h2{color:#173e66}section{background:white;padding:1.2rem;margin:1rem 0;border-radius:8px}table{border-collapse:collapse;width:100%;font-size:13px}th,td{text-align:left;padding:8px;border-bottom:1px solid #dce4ee}th{background:#173e66;color:white}label{margin-right:1rem}select{padding:6px} .scroll{overflow:auto}.note{border-left:5px solid #bd7d16;padding:12px;background:#fff5df} </style>
<h1>Level 2 · Offline research evidence</h1><p class="note">Archived simulation statistics, not fresh measurements. No flight authority, shared plant, or mission-trajectory tracking. The health classifier uses independent synthetic telemetry.</p><section><h2>Controller comparison</h2><p>Mean ± population standard deviation, reported 30 seeds per scenario. Divergence counts shown separately. PPO uses a separate training budget; control effort and sensor access differ.</p>''' + '<label>Round <select id="round">'+options((x,x) for x in ROUNDS)+'</select></label><label>Controller <select id="controller">'+options(NAMES.items())+'</select></label><label>Scenario <select id="scenario">'+options((x,x) for x in SCENARIOS)+'</select></label><div class="scroll"><table><thead><tr><th>Round</th><th>Controller</th><th>Scenario</th>'+''.join('<th>'+esc(m)+'</th>' for m in METRICS)+'<th>Diverged</th></tr></thead><tbody>'+''.join(rows)+'''</tbody></table></div></section><section><h2>Layer 5 · Retrained classifier archive</h2><table><thead><tr><th>Split</th><th>Accuracy</th><th>AI detection F1</th><th>Threshold F1</th><th>AI false alarms</th><th>Threshold false alarms</th></tr></thead><tbody>'''+''.join(healthrows)+'''</tbody></table><p>Distribution shift remains a limitation; no real-world validation.</p></section><section><h2>Evidence boundaries</h2><p>Round 2 and Round 3 use a single-axis plant. H∞ is state feedback with a Kalman estimator. PPO training overlaps some evaluation conditions. Reported absence of divergence is not a stability proof. Original archives are unchanged.</p></section><script>const ids=['round','controller','scenario'];function filter(){for(const r of document.querySelectorAll('tr[data-round]'))r.hidden=ids.some(k=>document.getElementById(k).value&&document.getElementById(k).value!==r.dataset[k]);}for(const k of ids)document.getElementById(k).addEventListener('change',filter);</script></html>'''

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output-dir',type=Path,required=True)
    a=p.parse_args(); data=collect(); a.output_dir.mkdir(parents=True,exist_ok=True)
    for name in ('evidence.json','index.html'):
        if (a.output_dir/name).exists(): raise FileExistsError(a.output_dir/name)
    (a.output_dir/'evidence.json').write_text(json.dumps(data,indent=2,allow_nan=False))
    (a.output_dir/'index.html').write_text(render(data))
    print(f'Offline evidence: {a.output_dir / "index.html"}')
if __name__=='__main__':main()
