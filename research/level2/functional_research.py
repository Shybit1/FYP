#!/usr/bin/env python3
"""Independent offline research runner; never invoked by mission execution."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import time

from consolidated_research import NAMES, SCENARIOS, ROUNDS, ARCHIVE, ROOT


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(round_name, controller, scenario, seed, health=False):
    import numpy as np
    from threadpoolctl import threadpool_limits
    if round_name not in ROUNDS or controller not in NAMES or scenario not in SCENARIOS:
        raise ValueError('Unknown research selection')
    if not 0 <= seed < 2**32:
        raise ValueError('Seed out of range')
    start = time.monotonic()
    folder = ARCHIVE / round_name
    result_path = folder / ROUNDS[round_name]
    params = json.loads(result_path.read_text())[controller]['params']
    source = folder / 'compare_all.py'
    sys.path.insert(0, str(ROOT / 'layer4'))
    spec = importlib.util.spec_from_file_location('offline_controller_' + round_name, source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.PPO_FILE = 'ppo3_weights.npz' if round_name == 'round3' else 'ppo_weights.npz'
    with threadpool_limits(limits=2):
        trace = module.sim2(module.make(controller, params), scenario, seed)
    if trace.shape != (module.N, 4) or not np.isfinite(trace).all():
        raise RuntimeError('Invalid numerical trace')
    metrics = module.P.metrics(trace)
    evidence = {'schema':'fyp.offline_research.v1','authority':False,
                'scope':'Independent synthetic single-axis simulation; no physical validation',
                'round':round_name,'controller':controller,'scenario':scenario,'seed':seed,
                'metrics':metrics,'columns':['time_s','roll_rad','reference_rad','commanded_torque_Nm'],
                'trace':trace.tolist(), 'sha256':{'controller_source':digest(source),
                'parameter_archive':digest(result_path),'plant':digest(ROOT/'layer4/pid_vs_indi.py')},
                'telemetry_compatibility':{'status':'INCOMPATIBLE','coupled':False,
                 'reason':'Roll trace lacks individual motor responses and three-axis rates'},
                'limitations':['Original simulator substitutes zero for nonfinite commands; finite trace is not proof of finite internal state.','Original metrics do not establish formal stability.','No mission execution or external transport.']}
    if controller == 'ppo':
        evidence['sha256']['ppo_weights'] = digest(folder / module.PPO_FILE)
    if health:
        evidence['independent_health'] = health_study(seed)
    evidence['runtime_s'] = time.monotonic() - start
    return evidence


def health_study(seed):
    import numpy as np
    import sklearn
    import joblib
    from threadpoolctl import threadpool_limits
    if sklearn.__version__ != '1.8.0':
        raise RuntimeError('Use the pinned research requirements for model compatibility')
    sys.path.insert(0,str(ROOT/'layer5'))
    import train_layer5 as h
    path = ROOT/'layer5/retrained/layer5_model.joblib'
    model = joblib.load(path)
    x,y = h.build(seed, 12, (0.005,0.025), (0.10,0.6))
    if x.shape[1] != model.n_features_in_ or not np.isfinite(x).all():
        raise RuntimeError('Invalid classifier features')
    with threadpool_limits(limits=2):
        pred = model.predict(x)
    threshold = json.loads((path.parent/'results.json').read_text())['baseline_threshold']
    base = h.threshold_baseline(x,threshold)
    return {'scope':'Separate synthetic episode generator; not derived from roll trace',
            'authority':False,'episodes':12,'windows':len(y),'seed':seed,
            'model_sha256':digest(path),'accuracy':float(np.mean(pred==y)),
            'threshold_detection_accuracy':float(np.mean(base==(y>0))),
            'class_counts':np.bincount(y,minlength=13).tolist(),
            'predicted_class_counts':np.bincount(pred,minlength=13).tolist()}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--round', choices=ROUNDS, default='round3')
    p.add_argument('--controller',choices=NAMES,default='pid')
    p.add_argument('--scenario',choices=SCENARIOS,default='nominal')
    p.add_argument('--seed',type=int,default=20261205)
    p.add_argument('--health',action='store_true')
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    result=run(a.round,a.controller,a.scenario,a.seed,a.health)
    a.output.parent.mkdir(parents=True,exist_ok=True)
    with a.output.open('x') as f:
        json.dump(result,f,indent=2,allow_nan=False)
    print(f'Independent research evidence: {a.output}; diverged={result["metrics"]["diverged"]}')

if __name__=='__main__':main()
