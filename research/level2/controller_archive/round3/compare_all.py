"""Nine-controller comparison on the same single-axis roll plant as pid_vs_indi.py (INDI-act kept as reference).
Plant/sensors/scenarios/metrics are imported from pid_vs_indi.py. Every controller sees only noisy/delayed phi, w (and measured
actuator torque for INDI) and knows only J_NOM. Each is tuned on the 'nominal' scenario only (same cost, same budget), then frozen.
Usage: python compare_all.py tune <names...> | eval <names...> | report"""
import numpy as np, json, sys, os, time
from scipy.linalg import solve_continuous_are, solve_discrete_are, expm
import pid_vs_indi as P
DT,N,J_NOM,TMAX=P.DT,P.N,P.J_NOM,P.TMAX
SCEN=dict(P.SCEN)
SCEN["gust_big"]=dict(J=1.0,noise=1,delay=1,fault=None,gust=(3.0,3.5,0.05))
SCEN["delay_16ms"]=dict(J=1.0,noise=1,delay=8,fault=None,gust=None)
EVAL=list(SCEN)
SCEN["t_nom"]=dict(SCEN["nominal"]); SCEN["t_gust"]=dict(J=1.0,noise=1,delay=1,fault=None,gust=(3.0,3.5,0.03)); SCEN["t_loe"]=dict(J=1.0,noise=1,delay=1,fault=(3.0,0.5),gust=None)
TUNE3=["t_nom","t_gust","t_loe"]
ref=P.ref; lp=P.lp; KA=P.KA
def sat(x): return float(np.clip(x,-1,1))
_cache={}
def cached(key,fn):
    if key not in _cache: _cache[key]=fn()
    return _cache[key]

# ---------- controllers: __call__(k,t,r,phi_m,w_m,tau_meas)->torque command [N m] ----------
class PID:
    def __init__(s,p): s.p=p; s.i=0; s.wf=0; s.wfp=0
    def __call__(s,k,t,r,phi,w,tm):
        e=np.clip(KA*(r-phi),-6,6)-w; s.i=np.clip(s.i+e*DT,-1,1)
        s.wf=lp(w,s.wf,60); d=-(s.wf-s.wfp)/DT; s.wfp=s.wf
        return s.p["kp"]*e+s.p["ki"]*s.i+s.p["kd"]*d
class INDI:
    def __init__(s,p): s.p=p; s.wf=0; s.wfp=0; s.tf=0
    def __call__(s,k,t,r,phi,w,tm):
        e=np.clip(KA*(r-phi),-6,6)-w
        s.wf=lp(w,s.wf,s.p["fc"]); a=(s.wf-s.wfp)/DT; s.wfp=s.wf; s.tf=lp(tm,s.tf,s.p["fc"])
        return s.tf+J_NOM*(s.p["kw"]*e-a)
A3=np.array([[0,1,0],[0,0,1],[0,0,0.]]); B2=np.array([[0],[0],[1.]]); B1=np.array([[0],[0],[1.]])
def hinf_try(Q,gam,r):
    try:
        X=solve_continuous_are(A3,np.hstack([B1,B2]),Q,np.diag([-gam**2,r]))
        if not np.all(np.isfinite(X)) or np.linalg.eigvalsh((X+X.T)/2).min()<-1e-9: return None
        K=B2.T@X/r
        if np.linalg.eigvals(A3-B2@K+B1@B1.T@X/gam**2).real.max()>=0: return None
        return K
    except Exception: return None
def design_fb(kind,p):
    Q=np.diag([p["qi"],p["qe"],p["qw"]]); r=1.0
    if kind=="lqg": K=B2.T@solve_continuous_are(A3,B2,Q,np.array([[r]]))/r
    else:
        lo,hi=1e-2,1e4
        if hinf_try(Q,hi,r) is None: raise ValueError("hinf infeasible")
        for _ in range(28):
            mid=np.sqrt(lo*hi)
            if hinf_try(Q,mid,r) is None: lo=mid
            else: hi=mid
        K=hinf_try(Q,hi*p["gf"],r); 
        if K is None: raise ValueError("hinf gf infeasible")
    Ts=DT; A=np.array([[1,Ts],[0,1]]); Bd=np.array([0.5*Ts*Ts,Ts])
    Qk=np.array([[Ts**4/4,Ts**3/2],[Ts**3/2,Ts**2]])*p["qd"]; Rk=np.diag([0.002**2,0.01**2])
    Pk=solve_discrete_are(A.T,np.eye(2),Qk,Rk); L=Pk@np.linalg.inv(Pk+Rk)
    return K.ravel(),A,Bd,L
class StateFB:   # LQG with integral action; or H-inf state-feedback gain + same Kalman estimator
    def __init__(s,kind,p):
        s.K,s.A,s.Bd,s.L=cached((kind,)+tuple(sorted(p.items())),lambda:design_fb(kind,p)); s.x=None; s.xi=0; s.vprev=0
    def __call__(s,k,t,r,phi,w,tm):
        y=np.array([phi,w])
        if s.x is None: s.x=y.copy()
        xp=s.A@s.x+s.Bd*s.vprev; s.x=xp+s.L@(y-xp)
        s.xi=np.clip(s.xi+(s.x[0]-r)*DT,-0.5,0.5)
        v=-(s.K@np.array([s.xi,s.x[0]-r,s.x[1]])); tau=J_NOM*v; s.vprev=np.clip(tau,-TMAX,TMAX)/J_NOM
        return tau
class SMC:
    def __init__(s,p): s.p=p
    def __call__(s,k,t,r,phi,w,tm):
        sl=w+s.p["lam"]*(phi-r); return J_NOM*(-s.p["lam"]*w-s.p["k"]*sat(sl/s.p["bl"]))
class MRAC:
    def __init__(s,p):
        wn=p["wn"]; z=0.9; s.Am=np.array([[0,1],[-wn**2,-2*z*wn]]); s.Bm=np.array([0,wn**2])
        Pm=cached(("lyap",wn),lambda:__import__("scipy.linalg",fromlist=["x"]).solve_continuous_lyapunov(s.Am.T,-np.eye(2)))
        s.PB=Pm[:,1]; s.th0=np.array([-wn**2,-2*z*wn,wn**2,0.0]); s.th=s.th0.copy(); s.xm=None; s.p=p
        s.G=np.array([p["gx"],p["gx"],p["gr"],p["gb"]])
    def __call__(s,k,t,r,phi,w,tm):
        x=np.array([phi,w])
        if s.xm is None: s.xm=x.copy()
        s.xm=s.xm+DT*(s.Am@s.xm+s.Bm*r); e=x-s.xm; eP=float(e@s.PB)
        reg=np.array([phi,w,r,1.0])
        s.th=s.th+DT*(-s.G*reg*eP-s.p["sig"]*s.G*(s.th-s.th0)); s.th=np.clip(s.th,s.th0-60,s.th0+60) if False else s.th
        return J_NOM*float(s.th@reg)
class L1:
    def __init__(s,p):
        wn=p["wn"]; z=0.9; s.wn=wn; s.z=z; s.Am=np.array([[0,1],[-wn**2,-2*z*wn]]); s.B=np.array([0,1.]); s.n=max(1,int(round(p["n"]))); Ts=s.n*DT
        Ph=np.linalg.inv(s.Am)@(expm(s.Am*Ts)-np.eye(2)); s.E=expm(s.Am*Ts); s.PB=Ph@s.B; s.p=p
        s.xh=None; s.sg=0.0; s.vad=0.0; s.rp=None
    def __call__(s,k,t,r,phi,w,tm):
        x=np.array([phi-r,w])
        if s.xh is None: s.xh=x.copy(); s.rp=r
        s.xh[0]-=(r-s.rp); s.rp=r
        if k%s.n==0:
            xt=s.xh-x; s.sg=-float(s.PB@(s.E@xt))/float(s.PB@s.PB)
        s.xh=s.xh+DT*(s.Am@s.xh+s.B*(s.vad+s.sg)); s.vad+=DT*s.p["wc"]*(-s.sg-s.vad)
        return J_NOM*(-s.wn**2*x[0]-2*s.z*s.wn*x[1]+s.vad)
class MPC:
    Tm=0.01; Nh=20
    def __init__(s,p):
        def build():
            Tm,Nh=s.Tm,s.Nh; A=np.array([[1,Tm],[0,1]]); B=np.array([0.5*Tm*Tm,Tm])
            Phi=np.zeros((2*Nh,2)); G=np.zeros((2*Nh,Nh)); Ap=np.eye(2)
            for j in range(Nh):
                Ap=A@Ap; Phi[2*j:2*j+2]=Ap
                for i in range(j+1): G[2*j:2*j+2,i]=np.linalg.matrix_power(A,j-i)@B
            q=np.tile([1.0,p["qw"]],Nh); q[-2:]*=10; Qb=np.diag(q)
            H=G.T@Qb@G+p["rho"]*np.eye(Nh); return Phi,G,Qb,H,float(np.linalg.eigvalsh(H).max())
        s.Phi,s.G,s.Qb,s.H,s.Lc=cached(("mpc",p["qw"],p["rho"]),build); s.p=p; s.U=np.zeros(s.Nh); s.d=0.0; s.v=0.0; s.wp=None
    def __call__(s,k,t,r,phi,w,tm):
        if k%5==0:
            if s.wp is not None:
                wpred=s.wp+s.Tm*(s.v+s.d); s.d=float(np.clip(s.d+s.p["Ld"]*(w-wpred)/s.Tm,-50,50))
            s.wp=w; x0=np.array([phi-r,w]); gvec=s.G.T@s.Qb@(s.Phi@x0+s.G@(s.d*np.ones(s.Nh)))
            lim=TMAX/J_NOM; U=np.clip(np.r_[s.U[1:],s.U[-1]],-lim,lim); Y=U.copy(); tt=1.0
            for _ in range(30):
                Un=np.clip(Y-(s.H@Y+gvec)/s.Lc,-lim,lim); t1=(1+np.sqrt(1+4*tt*tt))/2; Y=Un+((tt-1)/t1)*(Un-U); U=Un; tt=t1
            s.U=U; s.v=float(U[0])
        return J_NOM*s.v
class Fuzzy:
    C=np.array([-1,-.5,0,.5,1.]); O=(C[:,None]+C[None,:])/2
    def __init__(s,p): s.p=p; s.xi=0.0
    def mu(s,x): x=np.clip(x,-1,1); return np.maximum(0,1-np.abs(x-s.C)/0.5)
    def __call__(s,k,t,r,phi,w,tm):
        e=phi-r; s.xi=np.clip(s.xi+e*DT,-0.5,0.5)
        F=float(s.mu(s.p["ge"]*e)@s.O@s.mu(s.p["gd"]*w))
        return J_NOM*(-s.p["gu"]*F-s.p["ki"]*s.xi)
PPO_FILE="ppo_weights.npz"
class PPO:
    def __init__(s,p=None):
        W=np.load(os.path.join(os.path.dirname(os.path.abspath(__file__)),PPO_FILE)); s.W=[W[k] for k in ("W1","b1","W2","b2","W3","b3")]; s.xi=0.0; s.a=0.0
    def __call__(s,k,t,r,phi,w,tm):
        if k%5==0:
            e=phi-r; s.xi=np.clip(s.xi+e*0.01,-0.5,0.5); o=np.array([e*4,w/3,s.xi*5,s.a])
            h=np.tanh(o@s.W[0]+s.W[1]); h=np.tanh(h@s.W[2]+s.W[3]); s.a=float(np.clip((h@s.W[4]+s.W[5])[0],-1,1))
        return s.a*TMAX
def make(name,p):
    return {"pid":PID,"indi_act":INDI,"smc":SMC,"mrac":MRAC,"l1":L1,"mpc":MPC,"fuzzy":Fuzzy,"ppo":PPO}.get(name,None) and {"pid":PID,"indi_act":INDI,"smc":SMC,"mrac":MRAC,"l1":L1,"mpc":MPC,"fuzzy":Fuzzy,"ppo":PPO}[name](p) or StateFB(name,p)

def sim2(ctrl,sc,seed):
    S=SCEN[sc]; rng=np.random.default_rng(seed); J=J_NOM*S["J"]
    phi=w=ta=0.0; hist=[0.0]*(S["delay"]+1); out=np.zeros((N,4))
    for k in range(N):
        t=k*DT; eff=1.0
        if S["fault"] and t>=S["fault"][0]: eff=S["fault"][1]
        d=S["gust"][2] if (S["gust"] and S["gust"][0]<=t<S["gust"][1]) else 0.0
        phim=phi+rng.normal(0,0.002*S["noise"]); hist.append(w+rng.normal(0,0.01*S["noise"])); wm=hist.pop(0); tm=ta+rng.normal(0,0.002*S["noise"])
        tc=ctrl(k,t,ref(t),phim,wm,tm)
        tc=float(np.clip(tc,-TMAX,TMAX)) if np.isfinite(tc) else 0.0
        ta+=(eff*tc-ta)*DT/P.TAU_M; w+=(ta+d)/J*DT; phi+=w*DT; out[k]=(t,phi,ref(t),tc)
        if not np.isfinite(phi) or abs(phi)>1.5:
            out[k:,0]=np.arange(k,N)*DT; out[k:,1]=1.6; out[k:,2]=[ref(x*DT) for x in range(k,N)]; break
    return out
def cost(name,p,seeds=(1000,1001)):
    try:
        c=0
        for s in seeds:
            m=P.metrics(sim2(make(name,p),"nominal",s))
            if m["diverged"]: return 1e9
            c+=m["IAE_deg_s"]+3*m["overshoot_pct"]+300*m["cmd_rms"]
        return c/len(seeds)
    except Exception as ex: return 1e9
LOG,LIN="log","lin"
RANGES={"pid":dict(kp=(.005,1.0,LOG),ki=(0,1.0,LIN),kd=(0,.03,LIN)),"indi_act":dict(kw=(5,120,LIN),fc=(5,60,LIN)),
 "lqg":dict(qe=(10,5000,LOG),qw=(.1,200,LOG),qi=(.01,5000,LOG),qd=(.1,1000,LOG)),
 "hinf":dict(qe=(10,5000,LOG),qw=(.1,200,LOG),qi=(.01,5000,LOG),qd=(.1,1000,LOG),gf=(1.05,4,LIN)),
 "smc":dict(lam=(2,30,LIN),k=(5,400,LOG),bl=(.02,5,LOG)),
 "mrac":dict(wn=(4,30,LIN),gx=(.01,3000,LOG),gr=(.1,3000,LOG),gb=(.01,3000,LOG),sig=(0,1,LIN)),
 "l1":dict(wn=(4,30,LIN),wc=(1,300,LOG),n=(1,10,LIN)),
 "mpc":dict(qw=(.01,10,LOG),rho=(1e-5,1e-1,LOG),Ld=(0,.5,LIN)),
 "fuzzy":dict(ge=(1,10,LIN),gd=(.1,2,LIN),gu=(20,400,LOG),ki=(0,200,LIN))}
def samp(rng,rg): return {k:float(np.exp(rng.uniform(np.log(a),np.log(b))) if m==LOG else rng.uniform(a,b)) for k,(a,b,m) in rg.items()}
def tune(name,nr=200,nf=100,seed=7):
    rng=np.random.default_rng(seed); rg=RANGES[name]; best=(1e18,None)
    for _ in range(nr):
        p=samp(rng,rg); c=cost(name,p)
        if c<best[0]: best=(c,p)
    for _ in range(nf):
        p={k:float(np.clip(best[1][k]*rng.normal(1,0.15) if rg[k][2]==LOG else best[1][k]+rng.normal(0,0.1)*(rg[k][1]-rg[k][0]),rg[k][0],rg[k][1])) for k in best[1]}; c=cost(name,p)
        if c<best[0]: best=(c,p)
    return best
def load(f,d={}):
    return json.load(open(f)) if os.path.exists(f) else d
def agg(name,p,NS=30):
    res={}; tr={}
    for sc in EVAL:
        ms=[]
        for s in range(NS):
            o=sim2(make(name,p),sc,5000+s); ms.append(P.metrics(o))
            if s==0: tr[sc]=o[::5,1].astype(np.float32)
        a={"diverged_runs":sum(m["diverged"] for m in ms)}
        for key in ["IAE_deg_s","overshoot_pct","settle_s","peak_err_3to3p5_deg","settle2_s","IAE_3to6_deg_s","cmd_rms"]:
            v=np.array([m[key] for m in ms if not m["diverged"]],float)
            a[key]={"mean":float(np.nanmean(v)) if len(v) else None,"std":float(np.nanstd(v)) if len(v) else None}
        res[sc]=a
    return res,tr
def cost3(name,p,seed=2000):
    try:
        c=0
        for sc in TUNE3:
            m=P.metrics(sim2(make(name,p),sc,seed))
            if m["diverged"]: return 1e9
            c+=m["IAE_deg_s"]+3*m["overshoot_pct"]+300*m["cmd_rms"]
        return c/len(TUNE3)
    except Exception: return 1e9
def tune3(name,nr=200,nf=100,seed=7):
    global cost
    old=cost; cost=lambda n,p: cost3(n,p)
    try: return tune(name,nr,nf,seed)
    finally: cost=old
if __name__=="__main__":
    mode=sys.argv[1]; names=sys.argv[2:]
    if mode=="tune":
        G=load("gains_all.json")
        for n in names:
            t0=time.time(); c,p=tune(n); G=load("gains_all.json"); G[n]={"cost":c,"params":p}; json.dump(G,open("gains_all.json","w"),indent=1)
            print(n,"cost %.2f"%c,{k:round(v,4) for k,v in p.items()},"%.0fs"%(time.time()-t0),flush=True)
    if mode=="tune3":
        for n in names:
            t0=time.time(); c,p=tune3(n); G=load("gains_r3.json"); G[n]={"cost":c,"params":p}; json.dump(G,open("gains_r3.json","w"),indent=1)
            print(n,"cost3 %.2f"%c,{k:round(v,4) for k,v in p.items()},"%.0fs"%(time.time()-t0),flush=True)
    if mode=="eval3":
        PPO_FILE="ppo3_weights.npz"; G=load("gains_r3.json")
        for n in names:
            t0=time.time(); p={} if n=="ppo" else G[n]["params"]
            r,tr=agg(n,p); R=load("results_r3.json"); R[n]={"params":p,"scenarios":r}; json.dump(R,open("results_r3.json","w"),indent=1)
            np.savez(f"traces_r3_{n}.npz",**tr); print(n,"eval3 done %.0fs"%(time.time()-t0),flush=True)
    if mode=="eval":
        G=load("gains_all.json"); R=load("results_all.json")
        for n in names:
            t0=time.time()
            if n in("pid","indi_act"): p=json.load(open("results.json"))["gains"][n]
            elif n=="ppo": p={}
            else: p=G[n]["params"]
            r,tr=agg(n,p); R=load("results_all.json"); R[n]={"params":p,"scenarios":r}; json.dump(R,open("results_all.json","w"),indent=1)
            np.savez(f"traces_{n}.npz",**tr); print(n,"eval done %.0fs"%(time.time()-t0),flush=True)
