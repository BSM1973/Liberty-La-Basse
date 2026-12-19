"""Experimental, offline contextual review on assembled recorded DI excerpts.
Assembly placement is used for audit only, never by the detector.
Not a live bass performance, latency measurement or classification ground truth.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import tempfile
import wave

from di_articulation_ghost_investigation import (
    BASELINE, MANIFEST, inspect_base, inspect, pcm, rms, periodic, describe,
)
from di_articulation_qualification import KINDS, extract_predictions, native_report, require, sha256

RATE = 44100
SCALE = 8388608
HOP = 88
WIDTH = 220
def samples(ms):
    return round(RATE*ms/1000)

def source_inventory():
    old,new=inspect_base(),inspect()
    return {c["id"]:(c,root.parent/c["file"])
            for root,clips in ((BASELINE,old),(MANIFEST,new)) for c in clips}

# Explicit development cases, not held-out or independently annotated.
# Full muted and fingering clips: retain original attack and decay. Crop
# sustained/scrape controls deliberately; apply a 15ms tail fade only to
# cropped material. No pitch shifting, compression or synthesized notes.
def cases():
    direct = inspect()
    items = [(c["id"],c["source_label"],1,8,0) for c in direct]
    items += [(direct[0]["id"],"muted_string_loud",1,1,0),
              (direct[0]["id"],"muted_string_quiet",1,16,0),
              (direct[0]["id"],"muted_string_no_context",1,4,0),
              ("growlybass-2","short_pitched_control",1,4,90),
              ("growlybass-2","quiet_short_pitched_control",1,16,90),
              ("growlybass-4","scrape_control",1,4,300),
              (direct[5]["id"],"gain_matched_fingering_control",16,1,250),
              (direct[5]["id"],"short_fingering_control",16,1,90),
              (None,"silence_control",1,1,0)]
    return items

def assemble(case, inventory, cache):
    ident,label,num,den,crop=case
    def excerpt(key, limit=0, offset=0):
        if key not in cache:
            cache[key]=[round(v*SCALE) for v in pcm(inventory[key][1])]
        x=cache[key][samples(offset):]
        if not limit or len(x)<=samples(limit): return x[:]
        x=x[:samples(limit)]
        fade=samples(min(15,limit))
        for i in range(fade):
            x[-fade+i]=x[-fade+i]*(fade-1-i)//fade
        return x
    # Deliberately use known recorded DI notes at two levels as references.
    # Absolute placement is NOT sent to the contextual detector.
    left=excerpt("growlybass-2",400)
    right=excerpt("growlybass-3",400)
    if label=="muted_string_no_context":
        left=[0]*len(left); right=[0]*len(right)
    offset=300 if label=="gain_matched_fingering_control" else 330 if label=="short_fingering_control" else 0
    middle=[0]*samples(250) if ident is None else [v*num//den for v in excerpt(ident,crop,offset)]
    out=[0]*samples(100)+left+[0]*samples(100)
    start=len(out); out+=middle; end=len(out)
    out += [0]*samples(100)+right+[0]*samples(150)
    require(max(map(abs,out))<SCALE,"clipped assembly")
    raw=b"".join(v.to_bytes(3,"little",signed=True) for v in out)
    meta=dict(case=label,source_id=ident,gain_num=num,gain_den=den,crop_ms=crop,crop_offset_ms=offset,
              assembly_start_sample=start,assembly_end_sample=end,frames=len(out),
              pcm_sha256=hashlib.sha256(raw).hexdigest())
    return meta,raw,[v/SCALE for v in out]

def detect(x):
    """Scan all samples, distinguish sustained context and short attacks.
    Returns review hypotheses only. No timing or label from assembly.
    """
    if len(x)<WIDTH: return []
    env=[rms(x[i:i+WIDTH]) for i in range(0,len(x)-WIDTH+1,HOP)]
    low=max(.00025,max(env)*.004)
    spans=[]; i=0
    while i<len(env):
        if env[i]<low: i+=1; continue
        a=b=i; i+=1
        while i<len(env) and i-b<=4:
            if env[i]>=low: b=i
            i+=1
        start,end=a*HOP,min(len(x),b*HOP+WIDTH)
        # Reunite fragmented decay within 35ms: an isolated low-amplitude
        # late ring must not be reclassified as a new independent attack.
        # This is intentionally conservative for fast repeated ghost notes.
        if spans and start-spans[-1][1]<=samples(35):
            spans[-1]=(spans[-1][0],end)
        else:
            spans.append((start,end))
    rows=[]
    for a,b in spans:
        # Examine the peak at its native elapsed time, not relative to a
        # hidden label. Bound the window before the next detected attack.
        idx=len(rows)
        last=spans[idx-1][1] if idx else 0
        nxt=spans[idx+1][0] if idx+1<len(spans) else len(x)
        lo=max(last,a-samples(20)); hi=min(nxt,b+samples(120))
        d=describe(x[lo:hi],[])
        if "peak_tick" not in d:
            rows.append(dict(start_sample=a,end_sample=b,review="insufficient_signal"))
            continue
        peak=lo+d["peak_tick"]//256
        # Long stable reference only, with adequate mid-note evidence.
        mid=(a+b)//2; half=samples(40)
        steady=x[mid-half:mid+half] if b-a>=samples(160) else []
        # decimation is for correlation cost only
        dec=[sum(steady[j:j+4])/4 for j in range(0,len(steady)-3,4)]
        ref_period=periodic(dec,RATE/4)
        ref_level=rms(steady)
        reference=ref_period is not None and ref_period>=.85 and ref_level>=.012
        rows.append(dict(start_sample=a,end_sample=b,peak_sample=peak,
                         duration_ms=d["duration_ms"],peak_rms=d["peak_rms"],
                         tail_ratio=d["tail_ratio"],early_periodicity=d["early_periodicity"],
                         tail_periodicity=d["tail_periodicity"],edge_censored=d["edge_censored"],
                         reference_rms=round(ref_level,7),reference_periodicity=ref_period,
                         reference=reference,review="reference" if reference else "unresolved"))
    for i,r in enumerate(rows):
        if r["review"]!="unresolved": continue
        before=next((v for v in reversed(rows[:i]) if v.get("reference") and
                     r["start_sample"]-v["end_sample"]<=samples(400)),None)
        after=next((v for v in rows[i+1:] if v.get("reference") and
                    v["start_sample"]-r["end_sample"]<=samples(400)),None)
        ratio=None if before is None or after is None else r["peak_rms"]/min(before["reference_rms"],after["reference_rms"])
        r.update(context_ratio=None if ratio is None else round(ratio,5),
                 context_before=None if before is None else before["start_sample"],
                 context_after=None if after is None else after["start_sample"])
        duration=r["duration_ms"]; tail=r["tail_ratio"]
        if r["edge_censored"] or tail is None:
            decision="boundary_or_tail_unavailable"
        elif duration>150 or tail>.35:
            decision="long_or_sustained"
        elif r["early_periodicity"] is not None and r["early_periodicity"]>=.92:
            decision="tonal_veto"
        elif r["tail_periodicity"] is not None and r["tail_periodicity"]>=.90 and tail>.08:
            decision="ringing_veto"
        elif ratio is None:
            decision="context_unavailable"
        elif ratio<.025:
            decision="weak_or_noise"
        elif ratio>.5:
            decision="strong_transient_review"
        elif tail>.15:
            decision="decay_uncertain"
        elif duration<6:
            decision="too_short"
        else:
            # Even with two neighbouring voiced references the evidence
            # cannot establish ghost-note intent. Never promote to MIDI.
            decision="short_muted_context_review" if duration<12 else "muted_context_review"
        r["review"]=decision
    return rows

def audit(meta, rows):
    # Source-placement overlap only, no timing accuracy / true labels.
    return [dict(peak_sample=r.get("peak_sample"),review=r["review"])
            for r in rows if r.get("peak_sample") is not None and
            meta["assembly_start_sample"]<=r["peak_sample"]<meta["assembly_end_sample"]]

def review_summary(rows):
    # Source labels are construction metadata, not human truth. Expose
    # collisions explicitly rather than calling this a false-positive rate.
    controls=[r["assembly"]["case"] for r in rows if "control" in r["assembly"]["case"]
              and any(v["review"] in ("muted_context_review","short_muted_context_review")
                      for v in r["placement_review"])]
    return dict(control_review_collisions=controls,qualification_blocked=True)

def scope():
    return dict(schema=1,gate="G4.1-contextual-ghost-development",
                corpus_kind="assembled_recorded_di",complete_annotations=False,
                human_performance_certified=False,global_sub10_certified=False,
                production_enabled=False,experimental_review_only=True)

def evaluate(exe=None):
    inventory=source_inventory(); cache={}; rows=[]
    exe_hash=sha256(exe) if exe else None
    with tempfile.TemporaryDirectory() as tmp:
        for index,c in enumerate(cases()):
            meta,raw,signal=assemble(c,inventory,cache)
            events=detect(signal)
            row=dict(assembly=meta,events=events,placement_review=audit(meta,events))
            if exe:
                path=Path(tmp)/f"context-{index}.wav"
                with wave.open(str(path),"wb") as w:
                    w.setparams((1,3,RATE,0,"NONE","not compressed"))
                    w.writeframes(raw)
                report=native_report(exe.resolve(),path)
                preds,_=extract_predictions(report,RATE,meta["frames"])
                row.update(origins=report["articulation_evidence"],
                           native_retained_by_kind={k:sum(p["kind"]==k for p in preds) for k in KINDS},
                           native_retained=preds)
            rows.append(row)
    if exe: require(sha256(exe)==exe_hash,"executable changed")
    for c,path in inventory.values(): require(sha256(path)==c["sha256"],"source changed")
    return dict(**scope(),executable_sha256=exe_hash,baseline_sha256=sha256(BASELINE),
                muted_manifest_sha256=sha256(MANIFEST),cases=rows,summary=review_summary(rows))

def compare(mac,win):
    expected=evaluate()
    for r in (mac,win):
        require(all(r.get(k)==v for k,v in scope().items()) and
                all(r[k]==expected[k] for k in ("baseline_sha256","muted_manifest_sha256")) and
                [x["assembly"] for x in r["cases"]]==[x["assembly"] for x in expected["cases"]],
                "report provenance mismatch")
        require(r["summary"]==review_summary(r["cases"]) and r["summary"]["qualification_blocked"] is True, "changed review scope")
        require(isinstance(r["executable_sha256"],str) and len(r["executable_sha256"])==64,
                "missing executable identity")
    require(mac["executable_sha256"]!=win["executable_sha256"],"same executable")
    differences=[]
    for a,b in zip(mac["cases"],win["cases"]):
        label=a["assembly"]["case"]+"/"+str(a["assembly"]["source_id"])
        if a["events"]!=b["events"] or a["placement_review"]!=b["placement_review"]:
            differences.append(label+": context")
        if a["native_retained_by_kind"]!=b["native_retained_by_kind"]:
            differences.append(label+": native count")
        if [(o["pitch"],o["kind"],o["reason"]) for o in a["origins"]]!=[(o["pitch"],o["kind"],o["reason"]) for o in b["origins"]]:
            differences.append(label+": native origin")
        for a_event,b_event in zip(a["native_retained"],b["native_retained"]):
            if any(a_event[k]!=b_event[k] for k in ("kind","first_origin","last_origin")):
                differences.append(label+": native candidate identity")
            elif any(abs(a_event[k]-b_event[k])*1000>tol*RATE*256
                     for k,tol in (("start_tick",2),("end_tick",2),("event_tick",1))):
                differences.append(label+": native candidate drift")
        if len(a["native_retained"])!=len(b["native_retained"]):
            differences.append(label+": native candidate length")
    return dict(**scope(),cross_platform_concordant=not differences,differences=differences,
                baseline_sha256=expected["baseline_sha256"],muted_manifest_sha256=expected["muted_manifest_sha256"],
                mac_executable_sha256=mac["executable_sha256"],windows_executable_sha256=win["executable_sha256"],
                mac_cases=mac["cases"],windows_cases=win["cases"],
                mac_summary=mac["summary"],windows_summary=win["summary"])

def self_test():
    require(detect([0.]*RATE)==[],"silence generated review")
    report=evaluate()
    require(len(report["cases"])==16,"wrong assembly coverage")
    for row in report["cases"]:
        print(row["assembly"]["case"],row["assembly"]["source_id"],row["placement_review"])
    by_label={r["assembly"]["case"]:r for r in report["cases"] if r["assembly"]["case"] not in ("muted_string","fingering_noise")}
    def reviews(label): return [r["review"] for r in by_label[label]["placement_review"]]
    require(reviews("silence_control")==[], "silent placement produced hypothesis")
    require(reviews("muted_string_no_context")==["context_unavailable"], "missing context promoted")
    require(reviews("muted_string_quiet")==["muted_context_review"], "quiet contextual review lost")
    require(reviews("muted_string_loud")==["strong_transient_review"], "loud transient promoted")
    require(reviews("quiet_short_pitched_control")==["tonal_veto"], "quiet pitched note promoted")
    require(reviews("short_pitched_control")==["tonal_veto"], "pitched note promoted")
    require(report["summary"]["control_review_collisions"]==["short_fingering_control"],"known ambiguous control changed")
    require(reviews("gain_matched_fingering_control")==["long_or_sustained"], "long fingering shape changed")
    for row in report["cases"]:
        if row["assembly"]["case"]=="muted_string":
            require(len(row["placement_review"])==1 and row["placement_review"][0]["review"]
                    in ("muted_context_review","short_muted_context_review"),"muted review lost")
    # Comparison tests use synthetic native metadata only, never a claim
    # about the real native executable.
    mac=copy.deepcopy(report); mac["executable_sha256"]="a"*64
    for row in mac["cases"]: row.update(origins=[],native_retained=[],native_retained_by_kind={k:0 for k in KINDS})
    win=copy.deepcopy(mac); win["executable_sha256"]="b"*64
    require(compare(mac,win)["cross_platform_concordant"],"same comparison")
    win["cases"][0]["native_retained_by_kind"]["ghost_like"]=1
    require(not compare(mac,win)["cross_platform_concordant"],"ignored disagreement")
    win["cases"][0]["assembly"]["pcm_sha256"]="0"*64
    try: compare(mac,win)
    except ValueError: pass
    else: raise AssertionError("altered assembly accepted")
    print("G4.1 contextual development checks PASS; no physical qualification")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test",action="store_true")
    p.add_argument("--exe",type=Path); p.add_argument("--compare",nargs=2,type=Path)
    p.add_argument("--report",type=Path)
    a=p.parse_args()
    if a.self_test: self_test(); return
    require(a.report is not None and bool(a.exe)!=bool(a.compare),"choose evaluation or comparison")
    a.report.unlink(missing_ok=True)
    read=lambda p: json.loads(p.read_text(encoding="utf-8"))
    report=evaluate(a.exe) if a.exe else compare(*(read(p) for p in a.compare))
    a.report.parent.mkdir(parents=True,exist_ok=True)
    a.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("G4.1 contextual report saved; exploratory review only")

if __name__=="__main__": main()
