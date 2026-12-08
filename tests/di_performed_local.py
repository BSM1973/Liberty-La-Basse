"""Local QA for authorized, independently annotated, performed bass DI phrases.

No audio is downloaded or embedded. Manifest: {"clips":[{"id":"...", "audio":"take.wav",
"sha256":"...", "rights":"...", "performer":"...", "annotation_method":"...",
"annotation_uncertainty_ms":5, "notes":[{"start_ms":100,"end_ms":200,"pitch":40}],
"unpitched_intervals":[{"start_ms":300,"end_ms":340,"kind":"ghost"}]}]}.
All timestamps are milliseconds relative to the original audio.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
from di_benchmark import measure, require, validate_notes
from di_resolution_stress import dense_analyse

def evaluate(ref, pred, unpitched, duration):
    validate_notes(ref,duration,True)
    validate_notes(pred,duration)
    for i in unpitched:
        require(i["kind"] in ("ghost","dead_note","noise","silence"),"unpitched label")
        a,b=i["start_ms"],i["end_ms"]
        require(math.isfinite(a) and math.isfinite(b) and 0<=a<b<=duration,"invalid unpitched interval")
        require(not any(n["start_ms"]<b and n["end_ms"]>a for n in ref),"unpitched reference overlaps pitched note")
    return dict(timing={str(t):measure(ref,pred,t) for t in (10,20,35,50)},
                pitched_onsets_in_unpitched_intervals=sum(any(i["start_ms"]<=n["start_ms"]<i["end_ms"] for i in unpitched) for n in pred))

def self_test():
    ref=[dict(start_ms=100,end_ms=180,pitch=40)]
    pred=[dict(start_ms=115,end_ms=185,pitch=40),dict(start_ms=220,end_ms=240,pitch=43)]
    result=evaluate(ref,pred,[dict(start_ms=210,end_ms=250,kind="ghost")],300)
    require(result["timing"]["10"]["true_positive"]==0 and result["timing"]["20"]["true_positive"]==1,"timing evaluator self test")
    require(result["pitched_onsets_in_unpitched_intervals"]==1,"unpitched evaluator self test")
    print("REAL DI EVALUATOR SELF TEST PASS; NO PERFORMED AUDIO MEASURED")

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test",action="store_true")
    parser.add_argument("--exe",type=Path)
    parser.add_argument("--manifest",type=Path)
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    if args.self_test:
        self_test()
        return
    require(all((args.exe,args.manifest,args.report)),"exe, manifest and report required")
    root=args.manifest.resolve().parent
    clips=json.loads(args.manifest.read_text(encoding="utf-8"))["clips"]
    require(isinstance(clips,list) and len(clips)>0,"no authorized performed clips")
    rows=[]; seen=set()
    for clip in clips:
        for field in ("id","rights","performer","annotation_method","audio"):
            require(isinstance(clip[field],str) and bool(clip[field].strip()),"missing "+field)
        require(clip["id"] not in seen,"duplicate clip ID");seen.add(clip["id"])
        uncertainty=clip["annotation_uncertainty_ms"]
        require(type(uncertainty) in (int,float) and math.isfinite(uncertainty) and uncertainty>=0,"annotation uncertainty")
        path=(root/clip["audio"]).resolve()
        require(path.is_relative_to(root) and path.is_file(),"local authorized audio required")
        require(hashlib.sha256(path.read_bytes()).hexdigest()==clip["sha256"].lower(),"audio hash mismatch")
        native=dense_analyse(args.exe.resolve(),path,8)
        duration=native["duration_ms"]
        ref=clip["notes"];unpitched=clip.get("unpitched_intervals",[])
        require(bool(ref or unpitched),"empty annotations")
        modes={"recovery":native["short_recovery_notes"]}
        require("timing_experiment_notes" in native,"absolute timing candidate missing")
        modes["timing_experiment"]=native["timing_experiment_notes"]
        require([(n["pitch"],n["velocity"]) for n in modes["recovery"]]==[(n["pitch"],n["velocity"]) for n in modes["timing_experiment"]],"candidate changed note identity")
        rows.append(dict(id=clip["id"],performer=clip["performer"],rights=clip["rights"],
                         annotation_method=clip["annotation_method"],annotation_uncertainty_ms=uncertainty,
                         sha256=clip["sha256"],duration_ms=duration,
                         modes={k:evaluate(ref,v,unpitched,duration) for k,v in modes.items()}))
    totals={mode:{str(t):{key:sum(row["modes"][mode]["timing"][str(t)][key] for row in rows) for key in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")} for t in (10,20,35,50)} for mode in ("recovery","timing_experiment")}
    report=dict(status="PERFORMED_DI_MEASURED_NOT_CERTIFIED",clips=rows,totals=totals,
                note="Manifest metadata is supplied by the operator. Rights and annotation accuracy need independent review; no universal certification is implied.")
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("DI_PERFORMED_LOCAL_REPORT",json.dumps(report,allow_nan=False))

if __name__=="__main__":
    main()
