"""G4.1 experimental attack morphology on assembled recorded DI.
No playing intention, physical qualification, production activation or scores.
"""
import argparse
from collections import Counter
import copy
import hashlib
import json
from pathlib import Path
import tempfile
import wave

import di_articulation_ghost_context as ctx
from di_articulation_qualification import KINDS, extract_predictions, native_report, require, sha256
from di_articulation_ghost_investigation import pcm, rms

MANIFEST=Path(__file__).resolve().parent/"fixtures/g41-swagbass-separation/manifest.json"
SEED_REVIEWS={"muted_context_review","short_muted_context_review"}
RATE,SCALE=ctx.RATE,ctx.SCALE

def inspect():
    raw=MANIFEST.read_bytes()
    require(b"\r" not in raw,"manifest must use LF")
    data=json.loads(raw)
    require(data["schema"]==1 and data["corpus_kind"]=="direct_muted_separation_exploratory"
            and data["complete_annotations"] is False,"invalid scope")
    clips=data["clips"]
    require(Counter(c["source_label"] for c in clips)=={"muted_string":4,"fingering_noise":3}
            and len({c["id"] for c in clips})==len({c["sha256"] for c in clips})==7,"changed coverage")
    for c in clips:
        require(c["confirmed_direct"] is True and c["license"]=="CC0-1.0"
                and Path(c["file"]).name==c["file"],"invalid source")
        path=MANIFEST.parent/c["file"]; b=path.read_bytes()
        require(hashlib.sha256(b).hexdigest()==c["sha256"] and
                hashlib.sha1(f"blob {len(b)}\0".encode()+b).hexdigest()==c["git_blob_sha1"],"source hash mismatch")
        with wave.open(str(path),"rb") as w:
            require((w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getnframes())==
                    (1,3,RATE,c["frames"]) and c["sample_rate"]==RATE and c["sample_width"]==3
                    and 256<=c["frames"]<=RATE*30,"bad PCM geometry")
            require(len(w.readframes(c["frames"]))==3*c["frames"],"truncated PCM")
    require(not set(c["sha256"] for c in clips)&set(c["sha256"] for c,_ in ctx.source_inventory().values()),
            "duplicate earlier take")
    return clips

def morphology(signal, event):
    """Apply a fixed, conservative morphology review to contextual hypotheses.
    Only signal and prior context are passed; never a source label or crop offset.
    """
    if event["review"] not in SEED_REVIEWS:
        return {"decision":"not_context_candidate","context_review":event["review"]}
    a,p,b=(event[k] for k in ("start_sample","peak_sample","end_sample"))
    require(0<=a<=p<b<=len(signal),"invalid candidate window")
    width,hop=ctx.samples(2),ctx.samples(1)
    lo=max(0,a-ctx.samples(8)); hi=min(b,p+ctx.samples(5))
    env=[(i,rms(signal[i:i+width])) for i in range(lo,hi-width+1,hop)]
    if not env or hi-lo<width or lo==0:
        return {"decision":"attack_unavailable","context_review":event["review"]}
    peak=max(v for _,v in env)
    if peak<.0005:
        return {"decision":"attack_unavailable","context_review":event["review"]}
    # Threshold relative to the local peak, rather than a gain-based cutoff.
    i_peak=next(i for i,v in env if v==peak)
    i10=next(i for i,v in env if v>=peak*.10)
    i50=next(i for i,v in env if v>=peak*.50)
    rise=(i_peak-i10)*1000/RATE
    rise50=(i_peak-i50)*1000/RATE
    onset_to_peak=(p-a)*1000/RATE
    if i10==lo:
        decision="attack_unavailable"
    elif rise>=22 or onset_to_peak>=30:
        decision="gradual_attack_noise_review"
    elif rise<=12 and onset_to_peak<=18:
        decision="impulsive_muted_shape_review"
    else:
        decision="attack_shape_ambiguous"
    return dict(decision=decision,context_review=event["review"],
                rise_10_ms=round(rise,4),rise_50_ms=round(rise50,4),
                span_to_peak_ms=round(onset_to_peak,4))

def assemble_new(c, variant, inventory, cache):
    ident=c["id"]
    if ident not in cache: cache[ident]=[round(v*SCALE) for v in pcm(inventory[ident][1])]
    source=cache[ident]
    # The original recorded sample is unmodified on disk. Build a controlled
    # challenge at comparable level; explicit cut around recorded peak tests
    # how a manufactured sharp boundary can defeat a rise-time hypothesis.
    width=ctx.samples(5)
    peak_pos=max(range(0,len(source)-width+1,ctx.samples(1)),
                 key=lambda i:sum(v*v for v in source[i:i+width]))
    offset=0; length=len(source); num,den=1,8
    if c["source_label"]=="fingering_noise":
        peak_rms=rms([v/SCALE for v in source[peak_pos:peak_pos+width]])
        # target ~0.018 peak RMS but cap gain, preserve very weak samples.
        num=max(1,min(64,round(.018/max(peak_rms,1e-10)))); den=1
        if variant=="prepeak_crop":
            offset=max(0,peak_pos-ctx.samples(40)); length=min(ctx.samples(100),len(source)-offset)
        elif variant=="abrupt_crop":
            offset=peak_pos; length=min(ctx.samples(90),len(source)-offset)
    middle=source[offset:offset+length]
    if variant!="full":
        fade=min(ctx.samples(15),len(middle))
        for i in range(fade): middle[-fade+i]=middle[-fade+i]*(fade-1-i)//fade
    # Reuse the unchanged prior assembler for musical neighbours only, not
    # for ground truth. Override a private temporary cache with selected PCM.
    local=dict(cache); local[ident]=middle
    name=c["source_label"]+"_"+variant
    meta,raw,signal=ctx.assemble((ident,name,num,den,0),inventory,local)
    meta.update(source_crop_offset_samples=offset,source_crop_frames=length,
                variant=variant,source_sha256=c["sha256"])
    return meta,raw,signal

def audit(meta, events):
    return [dict(peak_sample=e["peak_sample"],**e["morphology"])
            for e in events if "peak_sample" in e and
            meta["assembly_start_sample"]<=e["peak_sample"]<meta["assembly_end_sample"]]

def scope():
    return dict(schema=1,gate="G4.1-ghost-finger-separation",
                corpus_kind="assembled_recorded_di",complete_annotations=False,
                human_performance_certified=False,global_sub10_certified=False,
                production_enabled=False,experimental_review_only=True)

def summarize(rows):
    return dict(qualification_blocked=True,
                finger_shape_collisions=[r["assembly"]["case"]+"/"+str(r["assembly"]["source_id"])
                    for r in rows if "finger" in r["assembly"]["case"] and any(
                    e["decision"]=="impulsive_muted_shape_review" for e in r["placement_review"])],
                decision_counts=dict(Counter(e["decision"] for r in rows for e in r["placement_review"])))

def evaluate(exe=None,prior=None):
    old_inventory=ctx.source_inventory(); new=inspect()
    inventory=dict(old_inventory)
    inventory.update({c["id"]:(c,MANIFEST.parent/c["file"]) for c in new})
    cache={}; rows=[]; exe_hash=sha256(exe) if exe else None
    if exe:
        require(all(prior.get(k)==v for k,v in ctx.scope().items()) and
                prior["executable_sha256"]==exe_hash and prior["baseline_sha256"]==sha256(ctx.BASELINE)
                and prior["muted_manifest_sha256"]==sha256(ctx.MANIFEST)
                and len(prior["cases"])==len(ctx.cases()),"prior report mismatch")
    with tempfile.TemporaryDirectory() as tmp:
        def add(meta,raw,signal,previous=None):
            events=ctx.detect(signal)
            if previous is not None:
                require(previous["assembly"]==meta and previous["events"]==events,"prior contextual evidence differs")
            for event in events:
                event["morphology"]=morphology(signal,event)
            row=dict(assembly=meta,events=events,placement_review=audit(meta,events))
            if exe:
                if previous is not None:
                    row.update({k:previous[k] for k in ("origins","native_retained","native_retained_by_kind")})
                else:
                    path=Path(tmp)/f"sep-{len(rows)}.wav"
                    with wave.open(str(path),"wb") as w:
                        w.setparams((1,3,RATE,0,"NONE","not compressed")); w.writeframes(raw)
                    report=native_report(exe.resolve(),path)
                    preds,_=extract_predictions(report,RATE,meta["frames"])
                    row.update(origins=report["articulation_evidence"],native_retained=preds,
                               native_retained_by_kind={k:sum(p["kind"]==k for p in preds) for k in KINDS})
            rows.append(row)
        for i,c in enumerate(ctx.cases()):
            add(*ctx.assemble(c,inventory,cache),prior["cases"][i] if exe else None)
        for c in new:
            variants=("full",) if c["source_label"]=="muted_string" else ("full","prepeak_crop","abrupt_crop")
            for variant in variants: add(*assemble_new(c,variant,inventory,cache))
    if exe: require(sha256(exe)==exe_hash,"executable changed")
    for c,path in inventory.values(): require(sha256(path)==c["sha256"],"source changed")
    return dict(**scope(),executable_sha256=exe_hash,baseline_sha256=sha256(ctx.BASELINE),
                muted_manifest_sha256=sha256(ctx.MANIFEST),separation_manifest_sha256=sha256(MANIFEST),
                cases=rows,summary=summarize(rows))

def compare(mac,win):
    expected=evaluate()
    for r in (mac,win):
        require(all(r.get(k)==v for k,v in scope().items()) and
                all(r[k]==expected[k] for k in ("baseline_sha256","muted_manifest_sha256","separation_manifest_sha256"))
                and [x["assembly"] for x in r["cases"]]==[x["assembly"] for x in expected["cases"]],
                "report provenance mismatch")
        require(r["summary"]==summarize(r["cases"]) and r["summary"]["qualification_blocked"] is True,"invalid summary")
        require(isinstance(r["executable_sha256"],str) and len(r["executable_sha256"])==64,"invalid identity")
    require(mac["executable_sha256"]!=win["executable_sha256"],"same executable")
    diffs=[]
    for a,b in zip(mac["cases"],win["cases"]):
        label=a["assembly"]["case"]+"/"+str(a["assembly"]["source_id"])
        if a["events"]!=b["events"] or a["placement_review"]!=b["placement_review"]: diffs.append(label+": review")
        if a["native_retained_by_kind"]!=b["native_retained_by_kind"]: diffs.append(label+": native count")
        if [(o["pitch"],o["kind"],o["reason"]) for o in a["origins"]]!=[(o["pitch"],o["kind"],o["reason"]) for o in b["origins"]]:
            diffs.append(label+": origin")
        if len(a["native_retained"])!=len(b["native_retained"]): diffs.append(label+": candidate count")
        for x,y in zip(a["native_retained"],b["native_retained"]):
            if any(x[k]!=y[k] for k in ("kind","first_origin","last_origin")) or any(
                    abs(x[k]-y[k])*1000>tol*RATE*256 for k,tol in (("start_tick",2),("end_tick",2),("event_tick",1))):
                diffs.append(label+": candidate identity or drift")
    return dict(**scope(),cross_platform_concordant=not diffs,differences=diffs,
                mac_summary=mac["summary"],windows_summary=win["summary"],
                mac_cases=mac["cases"],windows_cases=win["cases"])

def self_test():
    r=evaluate()
    require(len(r["cases"])==29,"changed development coverage")
    for row in r["cases"]: print(row["assembly"]["case"],row["assembly"]["source_id"],row["placement_review"])
    old=[x for x in r["cases"] if x["assembly"]["case"]=="short_fingering_control"]
    require(len(old)==1 and [x["decision"] for x in old[0]["placement_review"]]==["gradual_attack_noise_review"],
            "known ambiguous finger control not distinguished")
    for row in r["cases"]:
        if row["assembly"]["case"]=="muted_string":
            require([e["decision"] for e in row["placement_review"]]==["impulsive_muted_shape_review"],"prior muted shape lost")
    for row in r["cases"]:
        label=row["assembly"]["case"]
        if label=="muted_string_full":
            require([e["decision"] for e in row["placement_review"]]==["impulsive_muted_shape_review"],
                    "supplemental muted review changed")
        if label=="fingering_noise_prepeak_crop":
            require([e["decision"] for e in row["placement_review"]]==["gradual_attack_noise_review"],
                    "supplemental gradual finger review changed")
    # Preserve the counter-example, never hide it behind a green build.
    require(r["summary"]["finger_shape_collisions"]==
            ["fingering_noise_abrupt_crop/sep-noise_fingering_rr5"],"known collision changed")
    mac=copy.deepcopy(r); mac["executable_sha256"]="a"*64
    for row in mac["cases"]: row.update(origins=[],native_retained=[],native_retained_by_kind={k:0 for k in KINDS})
    win=copy.deepcopy(mac); win["executable_sha256"]="b"*64
    require(compare(mac,win)["cross_platform_concordant"],"same comparison")
    win["cases"][0]["native_retained_by_kind"]["ghost_like"]=1
    require(not compare(mac,win)["cross_platform_concordant"],"ignored disagreement")
    win["cases"][0]["assembly"]["pcm_sha256"]="0"*64
    try: compare(mac,win)
    except ValueError: pass
    else: raise AssertionError("altered assembly accepted")
    print("G4.1 finger separation diagnostic PASS; qualification remains blocked")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test",action="store_true"); p.add_argument("--exe",type=Path)
    p.add_argument("--prior",type=Path); p.add_argument("--compare",nargs=2,type=Path); p.add_argument("--report",type=Path)
    a=p.parse_args()
    if a.self_test: self_test(); return
    require(a.report is not None and bool(a.exe)==bool(a.prior) and bool(a.exe)!=bool(a.compare),"choose evaluation or comparison")
    a.report.unlink(missing_ok=True)
    read=lambda p:json.loads(p.read_text(encoding="utf-8"))
    result=evaluate(a.exe,read(a.prior)) if a.exe else compare(*(read(p) for p in a.compare))
    a.report.parent.mkdir(parents=True,exist_ok=True)
    a.report.write_text(json.dumps(result,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("G4.1 ghost finger separation exploratory report")

if __name__=="__main__": main()
