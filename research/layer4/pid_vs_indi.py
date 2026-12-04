"""PID vs INDI attitude (roll) control comparison. Single-axis rigid body, 500 Hz, numpy only.
Plant: J*wdot = tau_act + d(t); phi_dot = w; tau_act first-order lag of eff*tau_cmd; saturation +-TMAX.
Controller knows J_NOM and G=1/J_NOM only. Gains tuned on 'nominal' only, then frozen for all scenarios.
INDI: tau = tau_f + J_NOM*(a_des - a_f)  with a_des = KW*(w_ref - w). Two variants:
  indi_act : tau_f = low-passed *measured* actuator torque (ESC/RPM feedback assumed)
  indi_cmd : tau_f = low-passed *commanded* torque (no actuator feedback)"""
import numpy as np, json
DT=0.002; T=6.0; N=int(T/DT); J_NOM=0.01; TMAX=0.1; TAU_M=0.03
def lp(x,y,fc): a=DT/(DT+1/(2*np.pi*fc)); return y+a*(x-y)

SCEN={ # name: dict(Jscale, noise, delay_steps, eff_after(t_fault), gust(t0,t1,amp))
 "nominal":   dict(J=1.0,noise=1,delay=1,fault=None,gust=None),
 "gust":      dict(J=1.0,noise=1,delay=1,fault=None,gust=(3.0,3.5,0.02)),
 "loe40":     dict(J=1.0,noise=1,delay=1,fault=(3.0,0.6),gust=None),
 "J+30_delay":dict(J=1.3,noise=1,delay=4,fault=None,gust=None),
 "noise_x3":  dict(J=1.0,noise=3,delay=1,fault=None,gust=None)}
def ref(t): return np.deg2rad(20.0) if 1.0<=t<3.5 else 0.0

def sim(kind,p,sc,seed):
    S=SCEN[sc]; rng=np.random.default_rng(seed); J=J_NOM*S["J"]
    phi=w=tau_act=0.0; i_int=0.0; w_f=0.0; w_f_prev=0.0; tau_f=0.0; w_meas_hist=[0.0]*(S["delay"]+1)
    dprev=0.0; tau_cmd=0.0
    out=np.zeros((N,4))
    for k in range(N):
        t=k*DT
        eff=1.0
        if S["fault"] and t>=S["fault"][0]: eff=S["fault"][1]
        d=0.0
        if S["gust"] and S["gust"][0]<=t<S["gust"][1]: d=S["gust"][2]
        # sensors
        phi_m=phi+rng.normal(0,0.002*S["noise"]); w_meas_hist.append(w+rng.normal(0,0.01*S["noise"])); w_m=w_meas_hist.pop(0)
        tau_m=tau_act+rng.normal(0,0.002*S["noise"])
        # outer loop
        w_ref=np.clip(KA*(ref(t)-phi_m),-6,6); e=w_ref-w_m
        if kind=="pid":
            i_int=np.clip(i_int+e*DT,-1,1)
            w_f=lp(w_m,w_f,60); dterm=-(w_f-w_f_prev)/DT; w_f_prev=w_f
            tau_cmd=p["kp"]*e+p["ki"]*i_int+p["kd"]*dterm
        else:
            w_f=lp(w_m,w_f,p["fc"]); a_f=(w_f-w_f_prev)/DT; w_f_prev=w_f
            tau_f=lp(tau_m if kind=="indi_act" else tau_cmd,tau_f,p["fc"])
            tau_cmd=tau_f+J_NOM*(p["kw"]*e-a_f)
        tau_cmd=np.clip(tau_cmd,-TMAX,TMAX)
        # plant
        tau_act+=(eff*tau_cmd-tau_act)*DT/TAU_M
        wdot=(tau_act+d)/J; w+=wdot*DT; phi+=w*DT
        out[k]=(t,phi,ref(t),tau_cmd)
        if abs(phi)>1.5: out[k:]= (np.arange(k,N)[:,None]*DT)*[1,0,0,0]+[0,phi,0,tau_cmd]; out[k:,2]=[ref(x*DT) for x in range(k,N)]; break
    return out

def metrics(o):
    t,phi,r,u=o.T; err=np.rad2deg(phi-r); diverged=bool(np.abs(phi).max()>1.4)
    m=(t>=1)&(t<3.0); tgt=np.deg2rad(20)
    os_=max(0,(phi[m].max()-tgt)/tgt*100)
    # first step settle: last time outside 2% band within 1-3 s
    out=np.where(np.abs(phi[m]-tgt)>0.02*tgt)[0]; settle=float(t[m][out[-1]]-1.0) if len(out) else 0.0
    w1=(t>=3.0)&(t<3.5); peak=float(np.abs(err[w1]).max())           # peak error while gust/fault acts, ref held at 20 deg
    # second step (20 -> 0 at 3.5): time until permanently within 1 deg
    w2=t>=3.5; o2=np.where(np.abs(err[w2])>1.0)[0]; settle2=float(t[w2][o2[-1]]-3.5) if len(o2) else 0.0
    return dict(diverged=diverged,IAE_deg_s=float(np.abs(err).sum()*DT),overshoot_pct=float(os_),settle_s=settle,
                peak_err_3to3p5_deg=peak,settle2_s=settle2,IAE_3to6_deg_s=float(np.abs(err[t>=3.0]).sum()*DT),
                cmd_rms=float(np.sqrt((u**2).mean())))

def cost(kind,p):
    c=0
    for s in range(3):
        o=sim(kind,p,"nominal",1000+s); mt=metrics(o)
        if mt["diverged"]: return 1e9
        c+=mt["IAE_deg_s"]+3*mt["overshoot_pct"]+300*mt["cmd_rms"]
    return c/3
KA=8.0  # outer angle P gain fixed and identical for all controllers: only the inner rate loop differs
RANGES={"pid":dict(kp=(0.005,0.4),ki=(0,1.0),kd=(0,0.03)),
        "indi_act":dict(kw=(5,120),fc=(5,60)),"indi_cmd":dict(kw=(5,120),fc=(5,60))}
def tune(kind,n=250,seed=7):
    rng=np.random.default_rng(seed); best=(1e18,None)
    for _ in range(n):
        p={k:float(rng.uniform(*v)) for k,v in RANGES[kind].items()}; c=cost(kind,p)
        if c<best[0]: best=(c,p)
    # local refinement
    for _ in range(n//2):
        p={k:float(np.clip(best[1][k]*rng.normal(1,0.1),*RANGES[kind][k])) for k in best[1]}; c=cost(kind,p)
        if c<best[0]: best=(c,p)
    return best

if __name__=="__main__":
    tuned={k:tune(k) for k in RANGES}
    print({k:(round(v[0],2),{a:round(b,3) for a,b in v[1].items()}) for k,v in tuned.items()})
    res={"gains":{k:v[1] for k,v in tuned.items()},"tuning_cost":{k:v[0] for k,v in tuned.items()},"scenarios":{}}
    NS=30
    for sc in SCEN:
        res["scenarios"][sc]={}
        for kind in RANGES:
            ms=[metrics(sim(kind,tuned[kind][1],sc,5000+s)) for s in range(NS)]
            agg={"diverged_runs":sum(m["diverged"] for m in ms)}
            for key in ["IAE_deg_s","overshoot_pct","settle_s","peak_err_3to3p5_deg","settle2_s","IAE_3to6_deg_s","cmd_rms"]:
                v=np.array([m[key] for m in ms if not m["diverged"]],float)
                agg[key]={"mean":float(np.nanmean(v)) if len(v) else None,"std":float(np.nanstd(v)) if len(v) else None}
            res["scenarios"][sc][kind]=agg
    json.dump(res,open("results.json","w"),indent=1)
    import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
    fig,ax=plt.subplots(len(SCEN),1,figsize=(8,13),sharex=True)
    for a,sc in zip(ax,SCEN):
        for kind,col in zip(RANGES,["tab:red","tab:blue","tab:green"]):
            o=sim(kind,tuned[kind][1],sc,5000); a.plot(o[:,0],np.rad2deg(o[:,1]),col,label=kind,lw=1.2)
        a.plot(o[:,0],np.rad2deg(o[:,2]),"k--",lw=.8,label="ref"); a.set_ylabel("roll [deg]"); a.set_title(sc,fontsize=9,loc="left")
    ax[0].legend(ncol=4,fontsize=8); ax[-1].set_xlabel("time [s]"); plt.tight_layout(); plt.savefig("pid_vs_indi.png",dpi=130)
    for sc,d in res["scenarios"].items():
        print(sc)
        for k,v in d.items():
            f=lambda key:("%.2f"%v[key]["mean"]) if v[key]["mean"] is not None else "n/a"
            print("  %-9s div=%d IAE=%s OS=%s peak=%s settle2=%s IAE3-6=%s cmd=%s"%(k,v["diverged_runs"],f("IAE_deg_s"),f("overshoot_pct"),f("peak_err_3to3p5_deg"),f("settle2_s"),f("IAE_3to6_deg_s"),f("cmd_rms")))
