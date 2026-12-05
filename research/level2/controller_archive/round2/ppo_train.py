"""PPO in pure numpy (no torch offline). Policy: MLP 4-64-64-1 (tanh), Gaussian, learned log-std; separate value MLP. 
Policy runs at 100 Hz (zero-order hold over 5 plant steps of 2 ms). Observation: [4*e_meas, w_meas/3, 5*xi, a_prev].
Training distribution (domain randomisation, deliberately MILD): J x U(0.85,1.15), sensor delay 1-3 steps, noise x U(1,2),
actuator effectiveness U(0.85,1), random gust <=0.01 Nm. NOT in training: 40% LOE fault, gusts >=0.02 Nm, J+30%, delay>3 steps, noise x3.
Usage: python ppo_train.py <n_iters>   (resumes from ppo_ckpt.npz)"""
import numpy as np, sys, os, time
DT=0.002; J_NOM=0.01; TMAX=0.1; TAU_M=0.03; B=64; TP=500; DEC=5
R3=os.environ.get("R3")=="1"; EFF_LO=.5 if R3 else .85; GMAX=.04 if R3 else .01
CK="ppo3_ckpt.npz" if R3 else "ppo_ckpt.npz"; WF="ppo3_weights.npz" if R3 else "ppo_weights.npz"
rng=np.random.default_rng(0)
class VEnv:
    def reset(s,rng):
        s.rng=rng; s.J=J_NOM*rng.uniform(.85,1.15,B); s.delay=rng.integers(1,4,B); s.nz=rng.uniform(1,2,B); s.eff=rng.uniform(EFF_LO,1,B)
        s.A=np.deg2rad(rng.uniform(5,25,B))*rng.choice([-1,1],B); s.ton=rng.uniform(.5,2,B); s.toff=s.ton+rng.uniform(1.5,2.5,B)
        s.ga=rng.uniform(0,GMAX,B)*rng.choice([-1,1],B); s.g0=rng.uniform(1,3.5,B); s.g1=s.g0+rng.uniform(.3,1,B)
        s.phi=np.zeros(B); s.w=np.zeros(B); s.ta=np.zeros(B); s.hist=np.zeros((8,B)); s.kk=0; s.xi=np.zeros(B); s.a=np.zeros(B); s.idx=np.arange(B)
        return s.obs()
    def refv(s,t): return np.where((t>=s.ton)&(t<s.toff),s.A,0.0)
    def obs(s):
        t=s.kk*DT; phim=s.phi+s.rng.normal(0,.002,B)*s.nz; wm=s.hist[(s.kk-s.delay)%8,s.idx]+s.rng.normal(0,.01,B)*s.nz
        e=phim-s.refv(t); s.xi=np.clip(s.xi+e*DT*DEC,-.5,.5)
        return np.stack([e*4,wm/3,s.xi*5,s.a],1)
    def step(s,a):
        tc=np.clip(a,-1,1)*TMAX; da=a-s.a; s.a=np.clip(a,-1,1)
        for _ in range(DEC):
            t=s.kk*DT; d=np.where((t>=s.g0)&(t<s.g1),s.ga,0.0)
            s.ta+=(s.eff*tc-s.ta)*DT/TAU_M; s.w+=(s.ta+d)/s.J*DT; s.phi+=s.w*DT; s.kk+=1; s.hist[s.kk%8]=s.w
        e=np.rad2deg(s.phi-s.refv(s.kk*DT)); r=-.2*np.abs(e)-.3*np.clip(da,-2,2)**2-.05*s.a**2
        return s.obs(),r
def init(i,o,rng): return rng.normal(0,np.sqrt(1/i),(i,o))
def mlp_init(rng,out_scale=.01):
    return [init(4,64,rng),np.zeros(64),init(64,64,rng),np.zeros(64),init(64,1,rng)*out_scale*10,np.zeros(1)]
def fwd(W,x):
    h1=np.tanh(x@W[0]+W[1]); h2=np.tanh(h1@W[2]+W[3]); return h1,h2,(h2@W[4]+W[5])[:,0]
def bwd(W,x,h1,h2,dout):
    g=[0]*6; d=dout[:,None]; g[4]=h2.T@d; g[5]=d.sum(0); dh2=(d@W[4].T)*(1-h2**2)
    g[2]=h1.T@dh2; g[3]=dh2.sum(0); dh1=(dh2@W[2].T)*(1-h1**2); g[0]=x.T@dh1; g[1]=dh1.sum(0); return g
class Adam:
    def __init__(s,ps,lr): s.m=[np.zeros_like(p) for p in ps]; s.v=[np.zeros_like(p) for p in ps]; s.t=0; s.lr=lr
    def step(s,ps,gs):
        s.t+=1
        for i,(p,g) in enumerate(zip(ps,gs)):
            s.m[i]=.9*s.m[i]+.1*g; s.v[i]=.999*s.v[i]+.001*g*g
            p-= s.lr*(s.m[i]/(1-.9**s.t))/(np.sqrt(s.v[i]/(1-.999**s.t))+1e-8)
if __name__=="__main__":
    n_it=int(sys.argv[1]); ck=CK
    if os.path.exists(ck):
        Z=np.load(ck); Wp=[Z[f"p{i}"] for i in range(6)]; Wv=[Z[f"v{i}"] for i in range(6)]; logstd=np.array([float(Z["ls"])]); it0=int(Z["it"]); rr=np.random.default_rng(int(Z["it"])+100)
    else: Wp=mlp_init(rng,0.1); Wv=mlp_init(rng,1.0); logstd=np.array([-1.0]); it0=0; rr=np.random.default_rng(1)
    op=Adam(Wp+[logstd],3e-4); ov=Adam(Wv,1e-3); env=VEnv(); t0=time.time()
    for it in range(it0,it0+n_it):
        o=env.reset(rr); O=np.zeros((TP,B,4)); Ac=np.zeros((TP,B)); LP=np.zeros((TP,B)); R=np.zeros((TP,B)); V=np.zeros((TP+1,B))
        for t in range(TP):
            _,_,mu=fwd(Wp,o); sd=np.exp(logstd[0]); a=mu+sd*rr.standard_normal(B)
            LP[t]=-.5*((a-mu)/sd)**2-logstd[0]-.9189; O[t]=o; Ac[t]=a; V[t]=fwd(Wv,o)[2]
            o,R[t]=env.step(a)
        V[TP]=fwd(Wv,o)[2]; adv=np.zeros((TP,B)); last=0
        for t in reversed(range(TP)):
            dl=R[t]+.99*V[t+1]-V[t]; last=dl+.99*.95*last; adv[t]=last
        ret=adv+V[:TP]; Of=O.reshape(-1,4); Af=Ac.reshape(-1); LPf=LP.reshape(-1); ADV=adv.reshape(-1); RET=ret.reshape(-1); ADV=(ADV-ADV.mean())/(ADV.std()+1e-8)
        M=len(Af)
        for ep in range(8):
            perm=rr.permutation(M)
            for mb in np.array_split(perm,8):
                x=Of[mb]; h1,h2,mu=fwd(Wp,x); sd=np.exp(logstd[0]); lp=-.5*((Af[mb]-mu)/sd)**2-logstd[0]-.9189
                ratio=np.exp(lp-LPf[mb]); A_=ADV[mb]; act=((A_>0)&(ratio<1.2))|((A_<0)&(ratio>.8))
                coef=-(A_*ratio*act)/len(mb)           # dL/dlogp
                dmu=coef*(Af[mb]-mu)/sd**2; dls=(coef*(((Af[mb]-mu)/sd)**2-1)).sum()-0.003
                gp=bwd(Wp,x,h1,h2,dmu)+[np.array([dls])]; op.step(Wp+[logstd],gp)
                logstd[0]=np.clip(logstd[0],-2.5,0.0)
                g1,g2,v=fwd(Wv,x); gv=bwd(Wv,x,g1,g2,(v-RET[mb])/len(mb)); ov.step(Wv,gv)
        if it%10==0 or it==it0+n_it-1: print(f"it {it} mean_ep_return {R.sum(0).mean():.1f} std {np.exp(logstd[0]):.3f} t={time.time()-t0:.0f}s",flush=True)
        np.savez(ck,it=it+1,ls=logstd[0],**{f"p{i}":Wp[i] for i in range(6)},**{f"v{i}":Wv[i] for i in range(6)})
        np.savez(WF,**{k:Wp[i] for i,k in enumerate(("W1","b1","W2","b2","W3","b3"))})
        if time.time()-t0>255: print("time budget reached at it",it); break
