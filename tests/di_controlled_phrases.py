"""Controlled phrase diagnostics: generated tones and assembled real samples.

Event times are construction boundaries, not independent human annotations.
No production detector modification and no acoustic certification.
"""
import argparse
import collections
import json
import math
import pathlib
import struct
import tempfile
import urllib.parse
import wave
from di_benchmark import analyse, measure, require, validate_notes, timing, timing_summary, require_equivalent_hybrid
from di_isolated_reference import download_verified
from di_attack_experiment import compare_isolated

RATE=16000

def samples(ms):
    return round(ms*RATE/1000)

def make_tone(pitch, ms, kind="steady"):
    count=samples(ms)
    phase=0.0
    data=[]
    for i in range(count):
        t=i/RATE
        cents=35*math.sin(2*math.pi*5*t) if kind=="vibrato" else 0
        hz=440*2**((pitch-69+cents/100)/12)
        phase+=2*math.pi*hz/RATE
        fade=min(1,(i+1)/samples(5),(count-i)/samples(8))
        data.append(fade*(0.38*math.sin(phase)+0.13*math.sin(2*phase)+0.06*math.sin(3*phase)))
    return data

def decode_crop(path, ms):
    with wave.open(str(path),"rb") as w:
        channels,width,rate=w.getnchannels(),w.getsampwidth(),w.getframerate()
        require(channels in (1,2) and width in (2,3,4) and rate>=8000,"unsupported PCM")
        n=min(w.getnframes(),math.ceil(ms*rate/1000)+2)
        raw=w.readframes(n)
    stride=channels*width
    require(len(raw)==n*stride and n>=2,"short source data")
    tracks=[[int.from_bytes(raw[i+c*width:i+(c+1)*width],"little",signed=True)
             for i in range(0,len(raw),stride)] for c in range(channels)]
    signal=max(tracks,key=lambda ch:sum(v*v for v in ch))
    count=samples(ms)
    require((count-1)*rate/RATE<n-1,"source too short")
    peak=max(abs(v) for v in signal)
    require(peak>0,"silent source")
    out=[]
    for i in range(count):
        pos=i*rate/RATE
        j=int(pos)
        a=pos-j
        value=((1-a)*signal[j]+a*signal[j+1])*.55/peak
        fade=min(1,(i+1)/samples(3),(count-i)/samples(8))
        out.append(value*fade)
    return out

def assemble(events, provider):
    audio=[]
    ref=[]
    for pitch,ms,kind in events:
        start=len(audio)*1000/RATE
        if pitch is None:
            audio.extend([0.0]*samples(ms))
        else:
            data=provider(pitch,ms,kind)
            require(len(data)==samples(ms),"event length mismatch")
            audio.extend(data)
            row=dict(start_ms=start,end_ms=len(audio)*1000/RATE,pitch=pitch)
            if kind=="vibrato":
                row["hint"]=2
            ref.append(row)
    validate_notes(ref,len(audio)*1000/RATE,True)
    return audio,ref

def run_case(exe, root, name, events, provider, source):
    audio,ref=assemble(events,provider)
    path=root/(name+".wav")
    with wave.open(str(path),"wb") as w:
        w.setparams((1,2,RATE,0,"NONE","not compressed"))
        w.writeframes(b"".join(struct.pack("<h",round(max(-1,min(1,v))*32767)) for v in audio))
    native=analyse(exe,path)
    pred=native["notes"]
    validate_notes(pred,native["duration_ms"])
    candidate=analyse(exe,path,100)
    validate_notes(candidate["notes"],candidate["duration_ms"])
    require(candidate["duration_ms"]==native["duration_ms"],"candidate duration mismatch")
    adaptive=analyse(exe,path,0)
    validate_notes(adaptive["notes"],adaptive["duration_ms"])
    require(adaptive["duration_ms"]==native["duration_ms"],"adaptive duration mismatch")
    hybrid=analyse(exe,path,1)
    validate_notes(hybrid["notes"],hybrid["duration_ms"])
    require(hybrid["duration_ms"]==native["duration_ms"],"hybrid duration mismatch")
    pruned=analyse(exe,path,2)
    require_equivalent_hybrid(hybrid,pruned)
    recovery=analyse(exe,path,3)
    validate_notes(recovery["notes"],recovery["duration_ms"])
    require(recovery["duration_ms"]==native["duration_ms"],"recovery duration mismatch")
    short=analyse(exe,path,4)
    validate_notes(short["notes"],short["duration_ms"])
    require(short["duration_ms"]==native["duration_ms"],"short recovery duration mismatch")
    for j,(before,after) in enumerate(zip(pruned["pitch_bins"],short["pitch_bins"])):
        if before[0]>0 and before[1]>=90 and before[2]>=1000*10**(-52/20):
            require(before==after,"short recovery changed visible bin "+str(j))
    # The isolation experiment must never be enabled for phrase scopes.
    guarded=compare_isolated(pred,ref[-1]["pitch"] if ref else None,"controlled_phrase")
    require(not guarded["changed"] and guarded["candidate_notes"]==pred,"phrase guard violated")
    # Explicit stress diagnostic: show what could happen if an isolated-note
    # assumption were incorrectly applied to a known multi-note phrase.
    unsafe=compare_isolated(pred,ref[-1]["pitch"] if ref else None,"four_string_direct_isolated")
    return dict(case=name,source=source,bin_ms=native["bin_ms"],reference=ref,
                predicted=pred,metrics=measure(ref,pred,50),
                candidate_window_ms=100,candidate_predicted=candidate["notes"],
                candidate_metrics=measure(ref,candidate["notes"],50),
                candidate_unpitched=len(candidate["unpitched_candidates"]),
                adaptive_predicted=adaptive["notes"],adaptive_metrics=measure(ref,adaptive["notes"],50),
                adaptive_short_frames=adaptive["short_frames_selected"],adaptive_unpitched=len(adaptive["unpitched_candidates"]),
                hybrid_predicted=hybrid["notes"],hybrid_metrics=measure(ref,hybrid["notes"],50),
                hybrid_short_frames=hybrid["short_frames_selected"],hybrid_unpitched=len(hybrid["unpitched_candidates"]),
                pruned_equivalent=True,hybrid_evaluations=hybrid["short_frames_evaluated"],pruned_evaluations=pruned["short_frames_evaluated"],
                recovery_predicted=recovery["notes"],recovery_metrics=measure(ref,recovery["notes"],50),
                recovered_frames=recovery["rescued_frames"],recovery_unpitched=len(recovery["unpitched_candidates"]),
                short_predicted=short["notes"],short_metrics=measure(ref,short["notes"],50),short_unpitched=len(short["unpitched_candidates"]),
                short_recovery_counters={k:short[k] for k in ("recovery_tried_frames","recovery_accepted_frames","rescued_frames")},
                recovery70_counters={k:recovery[k] for k in ("recovery_tried_frames","recovery_accepted_frames","rescued_frames")},
                timings={key:timing(value) for key,value in (("fixed120",native),("fixed100",candidate),("adaptive120_80",adaptive),("adaptive100_80",hybrid),("pruned",pruned),("recovery70",recovery),("recovery50",short))},
                unpitched_candidates=len(native["unpitched_candidates"]),
                guarded_unchanged=True,misapplied_isolation_would_change=unsafe["changed"],
                misapplied_metrics=measure(ref,unsafe["candidate_notes"],50))

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",required=True,type=pathlib.Path)
    parser.add_argument("--report",required=True,type=pathlib.Path)
    args=parser.parse_args()
    exe=args.exe.resolve()
    rows=[]
    with tempfile.TemporaryDirectory() as tmp:
        root=pathlib.Path(tmp)
        scenarios=[
            ("fast_octave_50",[(28,50,"steady"),(40,900,"steady"),(None,200,"")]),
            ("fast_octave_100",[(28,100,"steady"),(40,900,"steady"),(None,200,"")]),
            ("descending_octave",[(40,350,"steady"),(28,450,"steady"),(None,200,"")]),
            ("same_pitch_reattack",[(33,350,"steady"),(33,350,"steady"),(None,200,"")]),
            ("same_pitch_silence",[(33,300,"steady"),(None,150,""),(33,300,"steady"),(None,200,"")]),
            ("low_b_high_c",[(23,450,"steady"),(None,150,""),(48,450,"steady"),(None,200,"")]),
            ("vibrato",[(None,100,""),(40,1000,"vibrato"),(None,200,"")]),
            ("silence_only",[(None,1400,"")]),
        ]
        for name,events in scenarios:
            rows.append(run_case(exe,root,name,events,make_tone,"generated_waveform"))
        manifest=json.loads(pathlib.Path(__file__).with_name("di-isolated-reference.json").read_text(encoding="utf-8"))
        sources={}
        for clip in manifest["clips"]:
            if clip["path"] not in ("sustain/e2_f_rr1.wav","sustain/a2_f_rr1.wav","sustain/a3_f_rr1.wav"):
                continue
            url="https://raw.githubusercontent.com/"+manifest["repository"]+"/"+manifest["revision"]+"/"+urllib.parse.quote(clip["path"],safe="/")
            payload=download_verified(url,clip["bytes"],clip["git_blob_sha1"])
            path=root/pathlib.PurePosixPath(clip["path"]).name
            path.write_bytes(payload)
            # Independently supported lower register from run 47055794783.
            sources[clip["sfz_keycenter"]-12]=path
        require(set(sources)=={28,33,45},"source coverage")
        provider=lambda pitch,ms,kind:decode_crop(sources[pitch],ms)
        montages=[
            ("di_short_octave",[(33,50,""),(45,900,""),(None,200,"")]),
            ("di_octave",[(33,350,""),(45,350,""),(None,200,"")]),
            ("di_reattack",[(28,350,""),(28,350,""),(None,200,"")]),
            ("di_silence",[(28,300,""),(None,150,""),(33,300,""),(None,200,"")]),
        ]
        for name,events in montages:
            rows.append(run_case(exe,root,name,events,provider,"assembled_DI_samples"))
    require(len(rows)==12 and len({r["case"] for r in rows})==12,"case coverage")
    totals={}
    for source in ("generated_waveform","assembled_DI_samples"):
        group=[r for r in rows if r["source"]==source]
        keys=("reference","predicted","true_positive","false_positive","false_negative","octave_errors")
        totals[source]=dict(cases=len(group),**{k:sum(r["metrics"][k] for r in group) for k in keys})
        totals[source]["candidate_100ms"]={k:sum(r["candidate_metrics"][k] for r in group) for k in keys}
        totals[source]["candidate_adaptive"]={k:sum(r["adaptive_metrics"][k] for r in group) for k in keys}
        totals[source]["candidate_hybrid"]={k:sum(r["hybrid_metrics"][k] for r in group) for k in keys}
        totals[source]["candidate_recovery"]={k:sum(r["recovery_metrics"][k] for r in group) for k in keys}
        totals[source]["candidate_short"]={k:sum(r["short_metrics"][k] for r in group) for k in keys}
        totals[source]["short_recovery_counters"]={k:sum(r["short_recovery_counters"][k] for r in group) for k in ("recovery_tried_frames","recovery_accepted_frames","rescued_frames")}
        totals[source]["recovery70_counters"]={k:sum(r["recovery70_counters"][k] for r in group) for k in ("recovery_tried_frames","recovery_accepted_frames","rescued_frames")}
        totals[source]["pruning"]={k:sum(r[k] for r in group) for k in ("hybrid_evaluations","pruned_evaluations","recovered_frames")}
        totals[source]["timings"]={key:timing_summary([r["timings"][key] for r in group]) for key in ("fixed120","fixed100","adaptive120_80","adaptive100_80","pruned","recovery70","recovery50")}
    report=dict(status="MEASURED_CONTROLLED_NOT_CERTIFIED",real_performed_phrase_status="NOT_TESTED",
                onset_tolerance_ms=50,guarded_cases=len(rows),totals=totals,clips=rows)
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("DI_PHRASE_SUMMARY",json.dumps(totals,sort_keys=True))
    for row in rows:
        print("DI_PHRASE_CASE",json.dumps(row,sort_keys=True,allow_nan=False))

if __name__=="__main__":
    main()
