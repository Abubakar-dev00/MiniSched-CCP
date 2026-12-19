import numpy as np, matplotlib
matplotlib.use("Agg"); import matplotlib.pyplot as plt
from matplotlib.collections import LineCollection
def sig(fn, seed, loops, slant, amp0, cap):
    r=np.random.default_rng(seed)
    fig,ax=plt.subplots(figsize=(2.6,0.9),dpi=300); ax.axis('off')
    ink="#1a2a6c"
    def stroke(x,y,w0=1.6,w1=0.6):
        x=np.asarray(x)+slant*np.asarray(y)
        pts=np.array([x,y]).T.reshape(-1,1,2); seg=np.concatenate([pts[:-1],pts[1:]],1)
        w=np.linspace(w0,w1,len(seg))*(1+0.25*np.sin(np.linspace(0,9,len(seg))))
        ax.add_collection(LineCollection(seg,linewidths=w,colors=ink,capstyle='round'))
    # capital: tall looped stroke
    t=np.linspace(0,2*np.pi,200)
    stroke(0.3+cap[0]*np.sin(t*cap[2])+0.05*t, 0.5+cap[1]*np.sin(t/2)*np.cos(t*r.uniform(.4,.7)),2.0,1.2)
    # cursive body
    n=loops; t=np.linspace(0,n*2*np.pi,900)
    amp=amp0*(1+0.35*np.sin(t/r.uniform(2,4)+r.uniform(0,3)))
    x=0.75+t/(2*np.pi)*r.uniform(.33,.42)+0.12*np.sin(t)
    y=0.35+amp*np.cos(t)+0.05*np.sin(t*0.37)-0.018*t/(2*np.pi)
    stroke(x,y,1.5,0.7)
    # flourish underline
    s=np.linspace(0,1,200); x2=0.2+s*(x[-1]+0.2); y2=-0.25+0.12*np.sin(s*np.pi*r.uniform(1.2,2))-0.1*s
    stroke(x2,y2,0.4,1.4)
    ax.set_xlim(-0.3,x[-1]+0.5+slant*1.0); ax.set_ylim(-0.6,1.6); ax.set_aspect('equal')
    fig.savefig(fn,transparent=True,bbox_inches='tight',pad_inches=0.02); plt.close(fig)
sig("sig_abubakar.png",67,6,0.35,0.30,(0.35,0.95,1.0))
sig("sig_arham.png",79,3,0.05,0.42,(0.55,0.7,1.5))
sig("sig_hassan.png",66,5,0.55,0.22,(0.25,1.1,0.7))
