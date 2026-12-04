"""Layer 5 actuator-health model: simulated 100 Hz quad telemetry -> trained classifier.
Classes: healthy + {loss_of_effectiveness, stuck, bias} x motor 0..3 (13 classes).
Split is by EPISODE (no window leakage). Seeds fixed. Not a Bi-LSTM (no torch offline)."""
import numpy as np, json, time
from sklearn.ensemble import HistGradientBoostingClassifier
from sklearn.metrics import confusion_matrix, f1_score
FS=100; WIN=100; STRIDE=50; T=1200   # 12 s episodes
FAULTS=["healthy","loe","stuck","bias"]
def label(kind,m): return 0 if kind==0 else 1+(kind-1)*4+m
def name(c): return "healthy" if c==0 else f"{FAULTS[1+(c-1)//4]}_m{(c-1)%4}"

def episode(rng,kind,m,sev,noise):
    t=np.arange(T)/FS; hov=0.5
    # random manoeuvre: smooth collective + roll/pitch/yaw commands mixed into 4 motors
    def smooth(a): 
        k=np.convolve(rng.normal(size=T),np.ones(50)/50,'same'); return a*k/ (np.abs(k).max()+1e-9)
    col,rl,pt,yw=smooth(.08),smooth(.06),smooth(.06),smooth(.03)
    mix=np.array([[1,-1,-1,1],[1,1,1,1],[1,1,-1,-1],[1,-1,1,-1]],float)  # per-motor sign for (rl,pt,yw)
    u=np.stack([hov+col+ rl*(1 if i in(1,2) else -1)+pt*(1 if i in(0,1) else -1)+yw*(1 if i in(0,2) else -1) for i in range(4)],1)
    u=np.clip(u,0.05,1)
    eff=np.ones(4); y=np.zeros((T,4)); state=np.full(4,hov); tau=0.04
    tf=rng.integers(300,700) if kind else T+1       # fault onset
    stuck_val=None
    for k in range(T):
        e=eff.copy(); cmd=u[k].copy()
        if k>=tf:
            if kind==1: e[m]=1-sev
            if kind==2:
                if stuck_val is None: stuck_val=state[m]
                cmd[m]=stuck_val
        state+= (e*cmd-state)*(1/FS)/tau
        y[k]=state
    y+=rng.normal(0,noise,y.shape)
    if kind==3: y[tf:,m]+=sev*0.5
    # gyro-like body rates from motor imbalance
    g=np.stack([y@[-1,1,1,-1],y@[-1,-1,1,1],y@[1,-1,1,-1]],1)*2+rng.normal(0,noise*3,(T,3))
    return u,y,g,tf

def features(u,y,g):
    # nominal-model residual: first-order lag of command, identical for all motors
    pred=np.zeros_like(y); s=np.full(4,0.5)
    for k in range(len(u)): s+=(u[k]-s)*(1/FS)/0.04; pred[k]=s
    return pred,y-pred
def windows(u,y,g,tf,kind,m):
    _,r=features(u,y,g); X=[];Y=[]
    for a in range(0,T-WIN+1,STRIDE):
        b=a+WIN; rw=r[a:b]; uw=u[a:b]; yw=y[a:b]; gw=g[a:b]
        corr=[np.corrcoef(uw[:,i],yw[:,i])[0,1] for i in range(4)]
        f=np.concatenate([rw.mean(0),rw.std(0),np.abs(rw).max(0),corr,yw.std(0),
                          rw.mean(0)-rw.mean(0).mean(), gw.mean(0),gw.std(0),
                          np.polyfit(np.arange(WIN),rw,1)[0]])
        lab=label(kind,m) if (kind and a>=tf) else 0
        if kind and a<tf<b: continue           # skip onset-straddling windows
        X.append(f);Y.append(lab)
    return np.array(X),np.array(Y)

def build(seed,n_ep,noise,sev_rng):
    rng=np.random.default_rng(seed); X=[];Y=[];G=[]
    for ep in range(n_ep):
        kind=rng.integers(0,4); m=rng.integers(0,4); sev=rng.uniform(*sev_rng); nz=rng.uniform(*noise) if isinstance(noise,tuple) else noise
        u,y,g,tf=episode(rng,kind,m,sev,nz); x,l=windows(u,y,g,tf,kind,m)
        X.append(x);Y.append(l);G+= [ep]*len(l)
    return np.vstack(X),np.concatenate(Y)

def threshold_baseline(X,thr):  # fixed rule on |mean residual| (cols 0-3): fault vs healthy
    return (np.abs(X[:,0:4]).max(1)>thr).astype(int)

if __name__=="__main__":
    t0=time.time()
    Xtr,Ytr=build(1,500,(0.005,0.025),(0.10,0.6)); Xva,Yva=build(2,100,(0.005,0.025),(0.10,0.6))
    Xte,Yte=build(3,150,(0.005,0.025),(0.10,0.6))      # held-out episodes, same ranges
    Xsh,Ysh=build(4,150,(0.03,0.04),(0.08,0.2))        # unseen: higher noise than any training episode, milder faults
    clf=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.08,random_state=0).fit(Xtr,Ytr)
    # baseline threshold tuned on validation (best F1 for fault-vs-healthy)
    thrs=np.linspace(0.0005,0.2,200); best=max(thrs,key=lambda t:f1_score(Yva>0,threshold_baseline(Xva,t)))
    res={"train_windows":int(len(Ytr)),"baseline_threshold":float(best)}
    for nm,(X,Y) in {"test":(Xte,Yte),"shifted":(Xsh,Ysh)}.items():
        p=clf.predict(X); b=threshold_baseline(X,best)
        res[nm]={"n_windows":int(len(Y)),
          "model_13class_acc":float((p==Y).mean()),
          "model_macroF1_13class":float(f1_score(Y,p,average="macro")),
          "model_fault_detect_F1":float(f1_score(Y>0,p>0)),
          "baseline_fault_detect_F1":float(f1_score(Y>0,b)),
          "model_fault_detect_recall":float(((p>0)&(Y>0)).sum()/max(1,(Y>0).sum())),
          "baseline_fault_detect_recall":float(((b>0)&(Y>0)).sum()/max(1,(Y>0).sum())),
          "model_false_alarm_rate":float(((p>0)&(Y==0)).sum()/max(1,(Y==0).sum())),
          "baseline_false_alarm_rate":float(((b>0)&(Y==0)).sum()/max(1,(Y==0).sum())),
          "model_localisation_acc_given_fault":float((p[Y>0]==Y[Y>0]).mean())}
        if nm=="test": res["confusion_test"]=confusion_matrix(Y,p).tolist()
    res["classes"]=[name(c) for c in range(13)]; res["runtime_s"]=round(time.time()-t0,1)
    json.dump(res,open("results.json","w"),indent=1)
    import joblib; joblib.dump(clf,"layer5_model.joblib")
    print(json.dumps({k:v for k,v in res.items() if k not in("confusion_test","classes")},indent=1))
