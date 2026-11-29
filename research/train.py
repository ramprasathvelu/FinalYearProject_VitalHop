"""Train on recording-disjoint splits and evaluate the frozen model on AFDB."""
from pathlib import Path
import ctypes, json
import numpy as np
import wfdb
from scipy.signal import resample_poly
from sklearn.preprocessing import StandardScaler
from sklearn.neural_network import MLPClassifier
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import confusion_matrix, f1_score, average_precision_score
from sklearn.utils.class_weight import compute_sample_weight
from threadpoolctl import threadpool_limits

ROOT=Path(__file__).resolve().parent
OUT=ROOT/"results"
OUT.mkdir(exist_ok=True)
main=ROOT.parent/"firmware/monitor/main"
lib=ctypes.CDLL(str(ROOT/"data/features.dll"))
extract=lib.rhythm_features
extract.argtypes=[np.ctypeslib.ndpointer(np.int16,flags="C_CONTIGUOUS"),np.ctypeslib.ndpointer(np.float32,flags="C_CONTIGUOUS")]
analyze=lib.rhythm_analyze
analyze.argtypes=[*extract.argtypes,np.ctypeslib.ndpointer(np.int32,flags="C_CONTIGUOUS"),ctypes.POINTER(ctypes.c_int)]
seed=2026
rng=np.random.default_rng(seed)
replays={}
def unpack(db,name):
    base=str(ROOT/"data"/db/name)
    h=wfdb.rdheader(base)
    a=wfdb.rdann(base,"atr")
    beats=a.sample[np.isin(a.symbol,list("NLRBAaJSVrFejnE/fQ"))]
    tp=fp=fn=0
    changes=[(s,t.strip().strip(chr(0))) for s,t in zip(a.sample,a.aux_note) if t.startswith("(")]
    positions=np.arange(0,h.sig_len-int(30*h.fs)+1,int(5*h.fs))
    # Uniform deterministic subsample for a bounded training/evaluation workload.
    positions=positions[np.linspace(0,len(positions)-1,min(384,len(positions)),dtype=int)]
    record=wfdb.rdrecord(base,channels=[0],physical=False)
    samples=record.d_signal[:,0]
    rows=[]; rejected=0; mixed=0
    times=np.array([p for p,_ in changes])
    for start in positions:
        end=start+int(30*h.fs)
        idx=np.searchsorted(times,start,side="right")-1
        if idx<0 or (idx+1<len(times) and times[idx+1]<end) or changes[idx][1] not in ("(N","(AFIB"):
            mixed+=1
            continue
        window=samples[start:end]
        if int(h.fs)!=128:
            window=resample_poly(window.astype(float),128,int(h.fs)).round()
        x=np.ascontiguousarray(window,dtype=np.int16)
        features=np.zeros(6,np.float32)
        detected=np.empty(150,np.int32); number=ctypes.c_int()
        usable=analyze(x,features,detected,ctypes.byref(number))
        if len(beats):
            left,right=np.searchsorted(beats,[start,end])
            reference=(beats[left:right]-start)*128/h.fs
            j=k=0
            while j<number.value and k<len(reference):
                delta=detected[j]-reference[k]
                if delta < -19: fp+=1; j+=1
                elif delta > 19: fn+=1; k+=1
                else: tp+=1; j+=1; k+=1
            fp+=number.value-j; fn+=len(reference)-k
        if usable:
            label=int(changes[idx][1]=="(AFIB")
            rows.append([name,label,*features.tolist()])
            if db=="ltafdb" and name in splits["test"] and label not in replays:
                replays[label]=(x.copy(),features.copy(),name,int(start))
        else: rejected+=1
    return rows,dict(record=name,eligible=len(rows)+rejected,abstained=rejected,excluded=mixed,beat_tp=tp,beat_fp=fp,beat_fn=fn)

def load(db,names):
    rows=[]; coverage=[]
    for n in names:
        data,counts=unpack(db,n)
        rows.extend(data); coverage.append(counts)
    return np.array([r[2:] for r in rows]),np.array([r[1] for r in rows]),[r[0] for r in rows],coverage

names=(ROOT/"data/ltafdb/RECORDS").read_text().split()
rng.shuffle(names)
splits={"train":names[:58],"validation":names[58:71],"test":names[71:]}
(OUT/"splits.json").write_text(json.dumps(splits,indent=2))
x,y,_,tc=load("ltafdb",splits["train"])
v,vy,_,vc=load("ltafdb",splits["validation"])
scale=StandardScaler().fit(x)
x=scale.transform(x); v=scale.transform(v)
baseline=LogisticRegression(class_weight="balanced",random_state=seed).fit(x,y)
model=MLPClassifier(hidden_layer_sizes=(8,),solver="adam",random_state=seed,batch_size=128)
weights=compute_sample_weight("balanced",y)
best=-1; stale=0
import copy
with threadpool_limits(limits=1):
    for epoch in range(150):
        model.partial_fit(x,y,classes=[0,1],sample_weight=weights)
        score=average_precision_score(vy,model.predict_proba(v)[:,1])
        if score>best+0.0001:
            best=score; frozen=copy.deepcopy(model); stale=0
        else: stale+=1
        if stale>=12: break
def threshold(m):
    pred=m.predict_proba(v)[:,1]
    return float(max(np.linspace(.05,.95,91),key=lambda t:f1_score(vy,pred>=t)))
cut=threshold(frozen); base_cut=threshold(baseline)
def array(name,values):
    vals=np.asarray(values).ravel()
    return "static const float "+name+"[] = {"+",".join(format(float(z),".9e")+"f" for z in vals)+"};\n"
header="#pragma once\n#define AF_MODEL_VERSION 1\n"
for k,vals in dict(center=scale.mean_,spread=scale.scale_,w1=frozen.coefs_[0],b1=frozen.intercepts_[0],w2=frozen.coefs_[1],b2=frozen.intercepts_[1],cutoff=[cut]).items(): header+=array(k,vals)
(main/"af_model.h").write_text(header)
metrics={"seed":seed,"coverage_train":tc,"coverage_validation":vc,"threshold":cut,"logistic_threshold":base_cut}
for db,records in [("ltafdb",splits["test"]),("afdb",[r for r in (ROOT/"data/afdb/RECORDS").read_text().split() if r not in ("00735","03665")])]:
    tx,ty,ids,cov=load(db,records)
    if db=="ltafdb" and len(replays)==2:
        vectors="#pragma once\n"
        fixture=[]
        for label,(raw,features,record,offset) in sorted(replays.items()):
            vectors+="static const int16_t replay_"+str(label)+"[3840]={"+",".join(map(str,raw))+"};\n"
            fixture.append(dict(label=label,record=record,offset=offset,features=features.tolist(),
                                score=float(frozen.predict_proba(scale.transform([features]))[0,1])))
        (main/"af_replay.h").write_text(vectors)
        (OUT/"replay.json").write_text(json.dumps(fixture,indent=2))
    results={"coverage":cov}
    for name,m,t in [("mlp",frozen,cut),("logistic",baseline,base_cut)]:
        scores=m.predict_proba(scale.transform(tx))[:,1]
        pred=scores>=t
        results[name]={"confusion_TN_FP_FN_TP":confusion_matrix(ty,pred,labels=[0,1]).ravel().tolist(),"f1":f1_score(ty,pred)}
        np.savetxt(OUT/f"{db}_{name}.csv",np.column_stack([ids,ty,scores,pred.astype(int)]),fmt="%s",delimiter=",",header="record,label,score,prediction",comments="")
    metrics[db]=results
    (OUT/"metrics.json").write_text(json.dumps(metrics,indent=2))
print(json.dumps({db:metrics[db]["mlp"] for db in ("ltafdb","afdb")}))
