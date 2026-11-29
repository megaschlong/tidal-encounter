import numpy as np, sys, json
from orbit_coverage import coverage
seed=int(sys.argv[1]); rng=np.random.default_rng(seed)
def rand_el():
    el=[]
    for k in range(14):
        if k<11:   Q=rng.uniform(1.6,2.4); q=rng.uniform(0.22,0.50)
        elif k<13: Q=rng.uniform(1.0,1.45); q=rng.uniform(0.35,0.6)
        else:      Q=rng.uniform(2.2,2.5); q=rng.uniform(0.6,0.85)
        el.append([Q,q,rng.uniform(-0.22,0.22),rng.uniform(0,2*np.pi),rng.uniform(0,2*np.pi),rng.uniform(0,1)])
    return el
lim=[(1.6,2.4,0.22,0.50)]*11+[(1.0,1.45,0.35,0.6)]*2+[(2.2,2.5,0.6,0.85)]
def score(el,h):
    r=coverage(el,hours=h); return r['both']-0.6*r['near']+0.1*min(r['left'],r['right']), r
best=None
for _ in range(24):
    el=rand_el(); s,r=score(el,1.5)
    if best is None or s>best[0]: best=(s,el,r)
s,el,r=best; s,r=score(el,2.5)
for it in range(140):
    c=[list(e) for e in el]; k=rng.integers(14); j=rng.integers(6)
    lo=lim[k]
    if j==0: c[k][0]=float(np.clip(c[k][0]+rng.normal(0,0.12),lo[0],lo[1]))
    elif j==1: c[k][1]=float(np.clip(c[k][1]+rng.normal(0,0.05),lo[2],lo[3]))
    elif j==2: c[k][2]=float(np.clip(c[k][2]+rng.normal(0,0.06),-0.25,0.25))
    elif j==3: c[k][3]=float((c[k][3]+rng.normal(0,0.8))%(2*np.pi))
    elif j==4: c[k][4]=float((c[k][4]+rng.normal(0,0.8))%(2*np.pi))
    else: c[k][5]=float((c[k][5]+rng.normal(0,0.2))%1)
    s2,r2=score(c,2.5)
    if s2>s: s,el,r=s2,c,r2
rf=coverage(el,hours=8.0,verbose=True)
json.dump(dict(seed=seed,train=r,test=rf,el=el),open(f'opt{seed}.json','w'))
print(seed, round(s,3), 'test both',round(rf['both'],3),'L',round(rf['left'],3),'R',round(rf['right'],3),'near',round(rf['near'],3),'single',round(rf['single'],2))
