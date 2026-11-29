import numpy as np, sys, json
G=0.032; MC=3.0; BC=0.40
CAM_D=2.75; ZOOM=1.08; INC=0.28
SIMRATE=0.095

def acc(p):
    r2=(p*p).sum(-1,keepdims=True)+BC*BC
    return -G*MC*p/(r2*np.sqrt(r2))
def phi(r): return -G*MC/np.sqrt(r*r+BC*BC)

def init(el):
    # el rows: apo, peri, incl, node, argperi, phase(0..1)
    n=len(el); P=np.zeros((n,3)); V=np.zeros((n,3)); T=np.zeros(n)
    for k,(Q,q,inc,node,arg,ph) in enumerate(el):
        L=np.sqrt(2*(phi(Q)-phi(q))/(1/q**2-1/Q**2))
        # orbit basis: reference plane is x-z (normal y)
        ex=np.array([np.cos(node),0,np.sin(node)])          # line of nodes
        ez=np.array([-np.sin(node),0,np.cos(node)])
        ny=np.array([0,1,0.])
        e2=np.cos(inc)*ez+np.sin(inc)*ny                     # in-plane, perpendicular to nodes
        a=np.cos(arg)*ex+np.sin(arg)*e2                      # apocentre direction
        b=-np.sin(arg)*ex+np.cos(arg)*e2
        P[k]=a*Q; V[k]=b*(L/Q)
        # radial period by integration (apocentre to apocentre), as the engine does
        p=P[k].copy(); v=V[k].copy(); dt=0.01; t=0; rprev=Q; outb=False
        while t<600:
            v+=acc(p)*dt; p+=v*dt; t+=dt
            r=np.linalg.norm(p)
            if (not outb) and r>rprev: outb=True
            elif outb and r<rprev: break
            rprev=r
        T[k]=t
        # advance by phase
        steps=int(ph*T[k]/dt); p=P[k].copy(); v=V[k].copy()
        for _ in range(steps):
            v+=acc(p)*dt; p+=v*dt
        P[k]=p; V[k]=v
    return P,V,T

def simulate(el, hours=3.0, sample=4.0, speed=1.0, camMin=20.0):
    P,V,T=init(el)
    dt=0.016; nsamp=int(hours*3600/sample)
    sub=max(1,int(round(sample*SIMRATE*speed/dt))); dts=sample*SIMRATE*speed/sub
    out=np.zeros((nsamp,len(el),3))
    for s in range(nsamp):
        for _ in range(sub):
            V+=acc(P)*dts*0.5; P+=V*dts; V+=acc(P)*dts*0.5
        out[s]=P
    return out,T

def project(pos, t, camMin=20.0, speed=1.0):
    a=2*np.pi*t*speed/(60*camMin)
    back=np.stack([np.sin(a)*np.cos(INC),np.sin(a)*np.sin(INC),np.cos(a)],-1)
    back/=np.linalg.norm(back,axis=-1,keepdims=True)
    right=np.cross(np.array([0,1,0.]),back); right/=np.linalg.norm(right,axis=-1,keepdims=True)
    down=np.cross(back,right)
    d=CAM_D-(pos*back[:,None,:]).sum(-1)
    persp=CAM_D/np.maximum(d,0.3)
    sx=(pos*right[:,None,:]).sum(-1)*persp*ZOOM
    sy=(pos*down[:,None,:]).sum(-1)*persp*ZOOM
    return sx,sy,d

def coverage(el, hours=3.0, verbose=False):
    sample=4.0
    pos,T=simulate(el,hours,sample)
    t=(np.arange(pos.shape[0])+1)*sample
    sx,sy,d=project(pos,t)
    # span canvas 11520x2160, scale 2160 px/unit
    px=5760+sx*2160; py=1080+sy*2160
    ok=(d>1.0)&(py>160)&(py<2000)
    L=ok&(px>200)&(px<3640); M=ok&(px>3840)&(px<7680); R=ok&(px>7880)&(px<11320)
    nl=L.sum(1); nr=R.sum(1); nm=M.sum(1)
    both=((nl>0)&(nr>0)).mean()
    # single-screen mode: scale 2121.5, 3840x2160
    px1=1920+sx*2121.5; py1=1080+sy*2121.5
    S=ok&(px1>100)&(px1<3740)&(py1>100)&(py1<2060)
    near=(d<1.0).mean()
    res=dict(both=float(both), left=float((nl>0).mean()), right=float((nr>0).mean()), meanL=float(nl.mean()), meanR=float(nr.mean()),
             meanM=float(nm.mean()), single=float(S.sum(1).mean()), single0=float((S.sum(1)==0).mean()), near=float(near), T=[round(float(x)/SIMRATE/60,1) for x in T])
    if verbose:
        res['perSat']=[round(float(x),2) for x in (L|R).mean(0)]
    return res

if __name__=="__main__":
    rng=np.random.default_rng(int(sys.argv[1]) if len(sys.argv)>1 else 1)
    best=None
    for trial in range(int(sys.argv[2]) if len(sys.argv)>2 else 30):
        el=[]
        for k in range(14):
            if k<11:
                Q=rng.uniform(1.55,2.35); q=rng.uniform(0.22,0.50)
            elif k<13:
                Q=rng.uniform(1.0,1.45); q=rng.uniform(0.35,0.6)
            else:
                Q=rng.uniform(2.3,2.6); q=rng.uniform(0.6,0.9)
            inc=rng.uniform(-0.2,0.2); node=rng.uniform(0,2*np.pi); arg=rng.uniform(0,2*np.pi); ph=rng.uniform(0,1)
            el.append((Q,q,inc,node,arg,ph))
        r=coverage(el,hours=1.5)
        score=r['both']
        if best is None or score>best[0]: best=(score,el,r); print(trial,round(score,3),{k:(round(v,3) if not isinstance(v,list) else v) for k,v in r.items() if k!='T'},flush=True)
    json.dump([list(map(float,e)) for e in best[1]],open(sys.argv[3] if len(sys.argv)>3 else '/dev/null','w'))
