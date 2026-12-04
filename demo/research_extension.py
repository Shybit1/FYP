"""Opt-in, offline research annex. No mission control or authorization output.
The two experiments use independent synthetic plants, not the mission trajectory.
"""
from pathlib import Path
import json
import time
import numpy as np
from research.layer4 import pid_vs_indi as l4
from research.layer5 import train_layer5 as l5

ROOT = Path(__file__).resolve().parents[1] / 'research'


def evaluate(record):
    base = {'mode': 'INDEPENDENT_SYNTHETIC_RESEARCH', 'authority': False,
            'mission_id': record['id'], 'coupled_plant': False,
            'trajectory_tracking': False, 'status': 'NOT_EXECUTED'}
    if record['status'] != 'SUCCESS':
        return dict(base, reason='Existing offline pipeline rejected mission')
    start = time.perf_counter()
    try:
        import joblib
        import sklearn
        from threadpoolctl import threadpool_limits
        if sklearn.__version__ != '1.8.0':
            raise RuntimeError('Research model requires scikit-learn 1.8.0')
        gains = json.loads((ROOT/'layer4/results.json').read_text())['gains']
        # Reproduce the supplied fixed-reference roll benchmark, not mission guidance.
        control = {k: l4.metrics(l4.sim(k, gains[k], 'nominal', 5000)) for k in gains}
        # The independently simulated four-motor episode is not L4 output.
        u,y,g,tf = l5.episode(np.random.default_rng(194), 0, 0, 0.2, 0.015)
        X,Y = l5.windows(u,y,g,tf,0,0)
        if X.shape[1] != 34 or not np.isfinite(X).all():
            raise RuntimeError('Invalid synthetic feature matrix')
        with threadpool_limits(limits=2):
            model = joblib.load(ROOT/'layer5/retrained/layer5_model.joblib')
            p = model.predict(X)
        return dict(base, status='COMPLETED',
                    layer4={'source':'fixed-reference independent single-axis benchmark', 'metrics':control,
                            'online_parameter_adaptation':False, 'seed':5000},
                    layer5={'source':'independent synthetic healthy episode, not Layer 4 or aircraft telemetry',
                            'model':'HistGradientBoostingClassifier; retrained sklearn 1.8.0',
                            'windows':len(p), 'predictions':[l5.name(int(c)) for c in p],
                            'expected':'healthy', 'healthy_fraction':float((p==Y).mean()),'seed':194},
                    elapsed_ms=round((time.perf_counter()-start)*1000,2))
    except Exception as exc:
        return dict(base,status='UNAVAILABLE',reason=f'{type(exc).__name__}: {exc}')
