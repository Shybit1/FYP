"""Sensitivity sweeps with gains frozen from results.json: (a) sensor delay, (b) remaining actuator effectiveness after fault, (c) gust amplitude."""
import json,numpy as np, pid_vs_indi as P
R=json.load(open("results.json")); G=R["gains"]; out={}
def run(sc,kinds=("pid","indi_act","indi_cmd"),n=10):
    r={}
    for k in kinds:
        ms=[P.metrics(P.sim(k,G[k],"X",9000+s)) for s in range(n)]
        ok=[m for m in ms if not m["diverged"]]
        r[k]={"diverged":len(ms)-len(ok),"overshoot_pct":float(np.mean([m["overshoot_pct"] for m in ok])) if ok else None,
              "peak_err_deg":float(np.mean([m["peak_err_3to3p5_deg"] for m in ok])) if ok else None,
              "IAE_3to6":float(np.mean([m["IAE_3to6_deg_s"] for m in ok])) if ok else None}
    return r
base=dict(J=1.0,noise=1,delay=1,fault=None,gust=None)
for d in [1,4,8,12,16,20]:
    P.SCEN["X"]={**base,"delay":d}; out[f"delay_{d*2}ms"]=run("X")
for e in [0.6,0.4,0.25,0.15]:
    P.SCEN["X"]={**base,"fault":(3.0,e)}; out[f"eff_{e}"]=run("X")
for a in [0.02,0.05,0.08]:
    P.SCEN["X"]={**base,"gust":(3.0,3.5,a)}; out[f"gust_{a}Nm"]=run("X")
json.dump(out,open("sensitivity.json","w"),indent=1)
for k,v in out.items():
    print(k,{c:(m["diverged"],None if m["overshoot_pct"] is None else round(m["overshoot_pct"],1),None if m["peak_err_deg"] is None else round(m["peak_err_deg"],2),None if m["IAE_3to6"] is None else round(m["IAE_3to6"],2)) for c,m in v.items()})
