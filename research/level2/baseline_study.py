#!/usr/bin/env python3
"""Isolated reproducibility study of existing synthetic research experiments."""
import argparse
import json
from pathlib import Path
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def evaluate():
    import numpy as np
    import sklearn
    import joblib
    from sklearn.metrics import f1_score
    from threadpoolctl import threadpool_limits
    sys.path.insert(0, str(ROOT / 'layer4'))
    sys.path.insert(0, str(ROOT / 'layer5'))
    import pid_vs_indi as control
    import train_layer5 as health

    if sklearn.__version__ != '1.8.0':
        raise RuntimeError('Retrained model requires scikit-learn 1.8.0; use research/requirements.txt')
    gains = json.loads((ROOT / 'layer4/results.json').read_text())['gains']
    seeds = [20261205, 20261206, 20261207]
    roll = {}
    for scenario in control.SCEN:
        roll[scenario] = {}
        for kind, params in gains.items():
            runs = [control.metrics(control.sim(kind, params, scenario, s)) for s in seeds]
            roll[scenario][kind] = {
                'runs':len(runs),'diverged_runs':sum(r['diverged'] for r in runs),
                'mean':{k:float(np.mean([r[k] for r in runs])) for k in runs[0] if k != 'diverged'},
                'std':{k:float(np.std([r[k] for r in runs])) for k in runs[0] if k != 'diverged'},
            }
    # Only load the trusted model shipped by the existing research integration.
    model = joblib.load(ROOT / 'layer5/retrained/layer5_model.joblib')
    archive = json.loads((ROOT / 'layer5/retrained/results.json').read_text())
    threshold = archive['baseline_threshold']
    health_results = {}
    for name, seed, noise, severity in [
        ('same_range', 20261208, (0.005,0.025), (0.10,0.6)),
        ('shifted', 20261209, (0.03,0.04), (0.08,0.2)),
    ]:
        x,y = health.build(seed,40,noise,severity)
        if x.shape[1] != model.n_features_in_ or not np.isfinite(x).all():
            raise RuntimeError('Unexpected model input schema or non-finite features')
        with threadpool_limits(limits=2):
            pred = model.predict(x)
        base = health.threshold_baseline(x,threshold)
        healthy = y == 0
        fault = ~healthy
        health_results[name] = {
            'seed':seed,'episodes':40,'windows':len(y),
            'class_counts':np.bincount(y,minlength=13).tolist(),
            'classifier_accuracy':float(np.mean(pred==y)),
            'classifier_macro_f1_all_classes':float(f1_score(y,pred,labels=list(range(13)),average='macro',zero_division=0)),
            'classifier_detection_f1':float(f1_score(fault,pred>0,zero_division=0)),
            'threshold_detection_f1':float(f1_score(fault,base,zero_division=0)),
            'classifier_false_alarm_rate':float(np.mean(pred[healthy]>0)),
            'threshold_false_alarm_rate':float(np.mean(base[healthy]>0)),
            'classifier_fault_localization_accuracy':float(np.mean(pred[fault]==y[fault])),
        }
    return {'scope':'Independent synthetic experiments only; no closed-loop integration or flight validation',
            'numpy':np.__version__,'scikit_learn':sklearn.__version__,
            'roll_seeds':seeds,'roll':roll,'health':health_results,
            'limitations':['Fixed gains, single-axis roll; no demonstrated online adaptation',
                           'Fresh episode seeds but same synthetic generator, not independent physical data',
                           'Small pilot samples; windows within an episode are correlated',
                           'No model retraining or tuning; no L4-to-L5 telemetry mapping']}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',type=Path,required=True)
    args=p.parse_args()
    start=time.monotonic()
    data=evaluate()
    data['runtime_s']=round(time.monotonic()-start,3)
    args.output.parent.mkdir(parents=True,exist_ok=True)
    # Never overwrite an earlier experiment record.
    with args.output.open('x') as f:
        json.dump(data,f,indent=2,allow_nan=False)
    print(f'Independent baseline evidence: {args.output} ({data["runtime_s"]} s)')

if __name__=='__main__':
    main()
