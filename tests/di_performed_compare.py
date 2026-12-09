"""Compare two local performed DI reports. No audio or identities are uploaded."""
import argparse
import copy
import json
import math
import re
from pathlib import Path
from di_benchmark import require

MODES=("recovery","timing_experiment")
TOLERANCES=("10","20","35","50")
COUNTS=("reference","predicted","true_positive","false_positive","false_negative","octave_errors")
BOUNDS=("robust_within_10_ms","possibly_within_10_ms","unmatched_reference","unmatched_prediction")

def index(report):
    require(report.get("status")=="PERFORMED_DI_MEASURED_NOT_CERTIFIED","performed report required")
    ident=report["identity"]
    for field,n in (("candidate_commit_declared",40),("manifest_sha256",64),("executable_sha256",64)):
        require(isinstance(ident.get(field),str) and re.fullmatch("[0-9a-f]{"+str(n)+"}",ident[field]) is not None,"invalid identity: "+field)
    require(ident.get("platform") in ("Darwin","Windows"),"unsupported platform")
    require(isinstance(ident.get("machine"),str) and bool(ident["machine"]),"missing architecture")
    rows={}
    for c in report["clips"]:
        require(isinstance(c["id"],str) and c["id"] not in rows,"duplicate clip ID")
        require(c["split"] in ("development","heldout"),"invalid split")
        require(re.fullmatch(r"[0-9a-f]{64}",c["sha256"]) is not None,"invalid audio hash")
        rows[c["id"]]=c
    require(bool(rows),"empty report")
    return ident,rows

def metrics(row,mode):
    m=row["modes"][mode]; result={}
    for t in TOLERANCES:
        values=m["timing"][t]
        for k in COUNTS:
            v=values[k]
            require(type(v) is int and v>=0,"invalid note count")
            result[t+"/"+k]=v
        require(values["true_positive"]+values["false_negative"]==values["reference"],"reference counts inconsistent")
        require(values["true_positive"]+values["false_positive"]==values["predicted"],"prediction counts inconsistent")
    for k in BOUNDS:
        v=m["timing_details"][k]
        require(type(v) is int and v>=0,"invalid uncertainty count")
        result["bounds/"+k]=v
    v=m["pitched_onsets_in_unpitched_intervals"]
    require(type(v) is int and v>=0,"invalid unpitched onset count")
    result["unpitched_onsets"]=v
    return result

def signed(row,mode):
    errors={}
    for e in row["modes"][mode]["timing_details"]["signed_errors"]:
        i=e["reference_index"]; j=e["prediction_index"]
        require(type(i) is int and i>=0 and type(j) is int and j>=0 and i not in errors,"invalid match indices")
        a,b=e["onset_error_ms"],e["offset_error_ms"]
        require(type(a) in (float,int) and type(b) in (float,int) and math.isfinite(a) and math.isfinite(b),"invalid signed error")
        errors[i]=(j,e["pitch"],a,b)
    return errors

def compare(left,right):
    li,lr=index(left); ri,rr=index(right)
    require({li["platform"],ri["platform"]}=={"Darwin","Windows"},"one macOS and one Windows report required")
    if li["platform"]=="Windows":
        li,ri,lr,rr=ri,li,rr,lr
    for field in ("candidate_commit_declared","manifest_sha256"):
        require(li[field]==ri[field],"different "+field)
    require(set(lr)==set(rr),"different clip sets")
    differences=[]; totals={s:{"clips":0,"clips_with_differences":0} for s in ("development","heldout")}
    for id in sorted(lr):
        a,b=lr[id],rr[id]
        for field in ("sha256","split","sample_rate","strings","techniques","annotation_uncertainty_ms","pcm"):
            require(a[field]==b[field],"different clip metadata: "+field)
        totals[a["split"]]["clips"]+=1
        modes={}
        for mode in MODES:
            x,y=metrics(a,mode),metrics(b,mode)
            require(all(x[t+"/reference"]==y[t+"/reference"] for t in TOLERANCES),"different reference note count")
            delta={k:y[k]-x[k] for k in x if x[k]!=y[k]}
            sa,sb=signed(a,mode),signed(b,mode)
            common=set(sa)&set(sb)
            matched=[i for i in common if sa[i][:2]==sb[i][:2]]
            changed_pairs=len(common)-len(matched)
            onset=max((abs(sa[i][2]-sb[i][2]) for i in matched),default=None)
            offset=max((abs(sa[i][3]-sb[i][3]) for i in matched),default=None)
            if delta or set(sa)!=set(sb) or changed_pairs or (onset or 0)>1e-6 or (offset or 0)>1e-6:
                modes[mode]=dict(count_delta_windows_minus_macos=delta,changed_pair_indices=changed_pairs,
                    only_macos_matches=len(set(sa)-set(sb)),only_windows_matches=len(set(sb)-set(sa)),
                    max_onset_difference_ms=onset,max_offset_difference_ms=offset)
        if modes:
            totals[a["split"]]["clips_with_differences"]+=1
            differences.append(dict(clip_id=id,split=a["split"],modes=modes))
    return dict(status="CROSS_PLATFORM_DIAGNOSTIC_NOT_CERTIFIED",candidate_commit_declared=li["candidate_commit_declared"],
        manifest_sha256=li["manifest_sha256"],platforms={"macOS":li,"Windows":ri},by_split=totals,
        differences=differences,agreement=(not differences),
        note="Agreement is not accuracy or proof of provenance. Empty held-out coverage is not tested.")

def self_test():
    timing={t:dict(reference=1,predicted=1,true_positive=1,false_positive=0,false_negative=0,octave_errors=0) for t in TOLERANCES}
    mode=dict(timing=timing,timing_details=dict(robust_within_10_ms=1,possibly_within_10_ms=1,unmatched_reference=0,unmatched_prediction=0,
        signed_errors=[dict(reference_index=0,prediction_index=0,pitch=40,onset_error_ms=1,offset_error_ms=2)]),pitched_onsets_in_unpitched_intervals=0)
    row=dict(id="fixture",split="heldout",sha256="b"*64,sample_rate=48000,strings=4,techniques=["fingerstyle"],annotation_uncertainty_ms=0,pcm={"frames":4800},
        modes={m:copy.deepcopy(mode) for m in MODES})
    a=dict(status="PERFORMED_DI_MEASURED_NOT_CERTIFIED",identity=dict(platform="Darwin",machine="arm64",candidate_commit_declared="a"*40,manifest_sha256="b"*64,executable_sha256="c"*64),clips=[row])
    b=copy.deepcopy(a); b["identity"].update(platform="Windows",machine="AMD64",executable_sha256="d"*64)
    require(compare(a,b)["agreement"] and compare(b,a)["agreement"],"identical fixture rejected")
    b["clips"][0]["modes"]["timing_experiment"]["timing_details"]["signed_errors"][0]["onset_error_ms"]=3
    r=compare(a,b)
    require(not r["agreement"] and r["differences"][0]["modes"]["timing_experiment"]["max_onset_difference_ms"]==2,"timing discrepancy missed")
    b["identity"]["manifest_sha256"]="e"*64
    try:
        compare(a,b)
    except ValueError as exc:
        require(str(exc)=="different manifest_sha256","wrong rejection")
    else:
        raise AssertionError("different manifest accepted")
    print("CROSS PLATFORM COMPARATOR SELF TEST PASS; SYNTHETIC REPORTS ONLY")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test",action="store_true")
    p.add_argument("--macos",type=Path); p.add_argument("--windows",type=Path); p.add_argument("--report",type=Path)
    a=p.parse_args()
    if a.self_test:
        self_test(); return
    require(all((a.macos,a.windows,a.report)),"two input reports and output required")
    require(a.report.resolve() not in (a.macos.resolve(),a.windows.resolve()),"output must not overwrite inputs")
    result=compare(json.loads(a.macos.read_text(encoding="utf-8")),json.loads(a.windows.read_text(encoding="utf-8")))
    a.report.parent.mkdir(parents=True,exist_ok=True)
    with a.report.open("x",encoding="utf-8") as f:
        json.dump(result,f,indent=2,allow_nan=False); f.write("\n")
    print("CROSS PLATFORM DIAGNOSTIC WRITTEN; NOT CERTIFIED")

if __name__=="__main__":
    main()
