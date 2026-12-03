"""Independent-from-development fixtures; not independently performed phrases.

Frozen detector settings, new generated sequences and previously unused
Growlybass round-robin recordings. Construction-time labels only.
"""
import argparse
import copy
import json
import math
import pathlib
import tempfile
import urllib.parse
from di_benchmark import measure, require, validate_notes
from di_controlled_phrases import run_case, decode_crop, make_tone
from di_isolated_reference import download_verified
from di_spectral_reference import analyse_wave

def overlap_metrics(ref,pred):
    # All positive-duration intersections, independent of onset matching.
    total_ref=sum(n["end_ms"]-n["start_ms"] for n in ref)
    total_pred=sum(n["end_ms"]-n["start_ms"] for n in pred)
    exact=wrong=octave=0.0
    for a in ref:
        for b in pred:
            overlap=max(0.0,min(a["end_ms"],b["end_ms"])-max(a["start_ms"],b["start_ms"]))
            if a["pitch"]==b["pitch"]:
                exact+=overlap
            else:
                wrong+=overlap
                if (a["pitch"]-b["pitch"])%12==0:
                    octave+=overlap
    return dict(reference_ms=total_ref,predicted_ms=total_pred,correct_pitch_ms=exact,
                wrong_pitch_ms=wrong,octave_error_ms=octave,
                missed_voiced_ms=max(0.0,total_ref-exact-wrong),
                spurious_voiced_ms=max(0.0,total_pred-exact-wrong),
                duration_f1=2*exact/(total_ref+total_pred) if total_ref+total_pred else None)

def self_test():
    def n(a,b,p):
        return dict(start_ms=a,end_ms=b,pitch=p)
    ref=[n(100,300,40)]
    pred=[n(0,50,40),n(100,180,40),n(180,230,28),n(230,260,41)]
    m=overlap_metrics(ref,pred)
    require(m["correct_pitch_ms"]==80 and m["wrong_pitch_ms"]==80 and m["octave_error_ms"]==50
            and m["missed_voiced_ms"]==40 and m["spurious_voiced_ms"]==50,"time-overlap metric")
    require(overlap_metrics([],[])["duration_f1"] is None,"empty overlap")
    require(overlap_metrics(ref,ref)["duration_f1"]==1,"perfect overlap")

def enrich(row):
    ref=row["reference"]
    modes={"fixed120":row["predicted"],"fixed100":row["candidate_predicted"],
           "adaptive120_80":row["adaptive_predicted"],"adaptive100_80":row["hybrid_predicted"],"recovery70":row["recovery_predicted"],"recovery50":row["short_predicted"]}
    row["duration_metrics"]={k:overlap_metrics(ref,v) for k,v in modes.items()}
    row["onset_tolerance_sensitivity"]={k:{str(t):measure(ref,v,t) for t in (25,50,75)} for k,v in modes.items()}
    return row

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",required=True,type=pathlib.Path)
    parser.add_argument("--report",required=True,type=pathlib.Path)
    args=parser.parse_args()
    self_test()
    rows=[]
    source_evidence=[]
    with tempfile.TemporaryDirectory() as tmp:
        root=pathlib.Path(tmp)
        scenarios=[
            ("held_short_mid_50",[(None,100,""),(45,50,"steady"),(52,220,"steady"),(None,180,"")]),
            ("held_short_low_50",[(None,100,""),(25,50,"steady"),(37,420,"steady"),(None,180,"")]),
            ("held_low_b_75",[(None,80,""),(23,75,"steady"),(35,400,"steady"),(None,200,"")]),
            ("held_octave_inside",[(40,350,"steady"),(28,75,"steady"),(40,350,"steady"),(None,180,"")]),
            ("held_reattack_gap_35",[(33,220,"steady"),(None,35,""),(33,220,"steady"),(None,180,"")]),
            ("held_vibrato_high",[(None,140,""),(48,850,"vibrato"),(None,160,"")]),
            ("held_ascending_semitones",[(38,140,"steady"),(39,140,"steady"),(40,140,"steady"),(None,160,"")]),
            ("held_silence",[(None,900,"")]),
        ]
        for name,events in scenarios:
            rows.append(enrich(run_case(args.exe.resolve(),root,name,events,make_tone,"heldout_generated")))
        manifest=json.loads(pathlib.Path(__file__).with_name("di-heldout-sources.json").read_text(encoding="utf-8"))
        sources={}
        for clip in manifest["clips"]:
            url="https://raw.githubusercontent.com/"+manifest["repository"]+"/"+manifest["revision"]+"/"+urllib.parse.quote(clip["path"],safe="/")
            payload=download_verified(url,clip["bytes"],clip["git_blob_sha1"])
            path=root/pathlib.PurePosixPath(clip["path"]).name
            path.write_bytes(payload)
            spectral=analyse_wave(path,clip["sfz_keycenter"])
            # Independent spectral evidence is required before assigning source pitch.
            expected=clip["sfz_keycenter"]-12
            require(spectral["reference_midi_if_lower_supported"]==expected,"heldout source pitch unresolved: "+clip["path"])
            sources[expected]=path
            source_evidence.append(dict(path=clip["path"],pitch=expected,spectral=spectral))
        require(set(sources)=={25,28,33,45},"heldout source coverage")
        provider=lambda pitch,ms,kind:decode_crop(sources[pitch],ms)
        montages=[
            ("held_di_octave_75",[(None,100,""),(33,75,""),(45,500,""),(None,180,"")]),
            ("held_di_descending",[(45,270,""),(33,380,""),(None,180,"")]),
            ("held_di_low_notes",[(25,240,""),(28,240,""),(33,240,""),(None,180,"")]),
            ("held_di_reattack_gap",[(None,100,""),(28,250,""),(None,80,""),(28,320,""),(None,180,"")]),
        ]
        for name,events in montages:
            rows.append(enrich(run_case(args.exe.resolve(),root,name,events,provider,"heldout_DI_montage")))
    require(len(rows)==12 and len({r["case"] for r in rows})==12,"heldout coverage")
    totals={}
    for source in ("heldout_generated","heldout_DI_montage"):
        group=[r for r in rows if r["source"]==source]
        totals[source]={}
        for mode in ("fixed120","fixed100","adaptive120_80","adaptive100_80","recovery70","recovery50"):
            duration={k:sum(r["duration_metrics"][mode][k] for r in group) for k in (
                "reference_ms","predicted_ms","correct_pitch_ms","wrong_pitch_ms","octave_error_ms","missed_voiced_ms","spurious_voiced_ms")}
            denom=duration["reference_ms"]+duration["predicted_ms"]
            duration["duration_f1"]=2*duration["correct_pitch_ms"]/denom if denom else None
            note={}
            for tol in ("25","50","75"):
                values=[r["onset_tolerance_sensitivity"][mode][tol] for r in group]
                note[tol]={k:sum(v[k] for v in values) for k in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")}
            totals[source][mode]=dict(duration=duration,note=note)
    report=dict(status="MEASURED_HELDOUT_CONTROLLED_NOT_CERTIFIED",real_performed_phrase_status="NOT_TESTED",
                source_evidence=source_evidence,totals=totals,clips=rows)
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("DI_HELDOUT_SUMMARY",json.dumps(totals,sort_keys=True))
    for row in rows:
        print("DI_HELDOUT_CASE",json.dumps(row,sort_keys=True,allow_nan=False))

if __name__=="__main__":
    main()
