"""Summarize frozen predictions; resample whole recordings for uncertainty."""
from pathlib import Path
import json
import numpy as np
import pandas as pd
from sklearn.metrics import confusion_matrix
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

root=Path(__file__).resolve().parent/"results"
meta=json.loads((root/"metrics.json").read_text())
rng=np.random.default_rng(2026)
def scores(c):
    tn,fp,fn,tp=np.moveaxis(np.asarray(c,dtype=float),-1,0)
    with np.errstate(invalid="ignore",divide="ignore"):
        return np.stack([tp/(tp+fn),tn/(tn+fp),tp/(tp+fp),2*tp/(2*tp+fp+fn)],axis=-1)
rows=[]
for db in ("ltafdb","afdb"):
    for model in ("mlp","logistic"):
        df=pd.read_csv(root/f"{db}_{model}.csv",dtype={"record":str})
        parts=np.stack([confusion_matrix(g.label,g.prediction,labels=[0,1]).ravel() for _,g in df.groupby("record")])
        boot=parts[rng.integers(len(parts),size=(2000,len(parts)))].sum(axis=1)
        bounds=np.nanpercentile(scores(boot),[2.5,97.5],axis=0)
        for label,point,lo,hi in zip(["Sensitivity","Specificity","Precision","F1"],scores(parts.sum(axis=0)),*bounds):
            rows.append([db,model,label,point,lo,hi])
stats=pd.DataFrame(rows,columns=["dataset","model","metric","estimate","lower_95","upper_95"])
stats.to_csv(root/"performance.csv",index=False)
fig,ax=plt.subplots(figsize=(7,4))
for i,(label,g) in enumerate(stats[stats.metric=="F1"].groupby("model")):
    y=g.estimate.to_numpy(); x=np.arange(len(g))+(i-.5)*.18
    ax.errorbar(x,y,yerr=[np.maximum(0,y-g.lower_95),np.maximum(0,g.upper_95-y)],fmt="o",capsize=4,label=label)
ax.set_xticks([0,1],["External AFDB","Held-out LTAFDB"] if list(g.dataset)==["afdb","ltafdb"] else ["Held-out LTAFDB","External AFDB"])
ax.set_ylabel("Window-level AF F1");ax.set_ylim(0,1);ax.legend();fig.tight_layout();fig.savefig(root/"af-performance.png",dpi=180)
print(stats.to_string(index=False))
