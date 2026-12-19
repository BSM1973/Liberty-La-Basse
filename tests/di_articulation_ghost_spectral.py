"""G4.1 offline spectral/temporal review of recorded DI assemblies.
No note promotion, human performance score, or SUB-10 qualification.
"""
import argparse
from collections import Counter
import copy
import hashlib
import json
import math
from pathlib import Path

import di_articulation_ghost_context as ctx
import di_articulation_ghost_finger as finger
from di_articulation_qualification import KINDS, require, sha256
from di_articulation_ghost_investigation import rms

RATE,SCALE=ctx.RATE,ctx.SCALE
WINDOW=1024
FFT=2048
OFFSETS=(0,15,35,60)
BANDS=(30,200,400,800,1600,3200,6400,RATE/2+1)
HANN=tuple(.5-.5*math.cos(2*math.pi*i/(WINDOW-1)) for i in range(WINDOW))

def spectrum(x):
    """Hann-windowed, mean-removed radix-2 DFT, no third-party dependency."""
    require(len(x)==WINDOW,"invalid spectral window")
    mean=sum(x)/WINDOW
    z=[complex((v-mean)*w) for v,w in zip(x,HANN)]+[0j]*(FFT-WINDOW)
    j=0
    for i in range(1,FFT):
        bit=FFT>>1
        while j&bit: j^=bit; bit>>=1
        j^=bit
        if i<j: z[i],z[j]=z[j],z[i]
    step=2
    while step<=FFT:
        half=step//2
        roots=[complex(math.cos(-2*math.pi*k/step),math.sin(-2*math.pi*k/step)) for k in range(half)]
        for a in range(0,FFT,step):
            for k,w in enumerate(roots):
                u=z[a+k]; v=z[a+k+half]*w
                z[a+k]=u+v; z[a+k+half]=u-v
        step*=2
    power=[v.real*v.real+v.imag*v.imag for v in z[:FFT//2+1]]
    bins=[0.]* (len(BANDS)-1); centroid=0.; total=0.
    for k,e in enumerate(power):
        hz=k*RATE/FFT
        if hz<BANDS[0]: continue
        band=next(i for i in range(len(bins)) if BANDS[i]<=hz<BANDS[i+1])
        bins[band]+=e; centroid+=hz*e; total+=e
    if total<=1e-20: return None
    return dict(band_power=[round(e/total,6) for e in bins],
                high_800=round(sum(bins[3:])/total,6),centroid_hz=round(centroid/total,3))

def spectral_review(x,event,next_start):
    previous=event["morphology"]["decision"]
    if previous!="impulsive_muted_shape_review":
        return dict(decision="upstream_abstention",morphology_review=previous)
    p=event["peak_sample"]
    require(0<=p<next_start<=len(x),"invalid spectral bounds")
    windows=[]
    peak_level=rms(x[p:min(next_start,p+WINDOW)])
    if peak_level<.0005:
        return dict(decision="spectral_unavailable",morphology_review=previous,frames=[])
    for ms in OFFSETS:
        a=p+ctx.samples(ms); b=a+WINDOW
        row=dict(offset_ms=ms)
        if b>next_start:
            row.update(status="bounded_by_next_event")
        else:
            y=x[a:b]; level=rms(y)
            if level<max(.00025,peak_level*.03):
                row.update(status="low_energy")
            else:
                spec=spectrum(y)
                if spec is None: row.update(status="no_spectral_energy")
                else: row.update(status="available",relative_rms=round(level/peak_level,6),**spec)
        windows.append(row)
    required=windows[:3]
    if any(w["status"]!="available" for w in required):
        decision="spectral_unavailable"
    else:
        attack,early,late=(w["high_800"] for w in required)
        # Development-only margins, not fitted probabilities. Examine
        # persistent high-band energy, not pitch or absolute loudness.
        if attack>=.08 and late>=.05:
            decision="persistent_broadband_review"
        elif attack<=.06 and early<=.04 and late<=.012 and late-early<=.008:
            decision="low_band_decay_review"
        else:
            decision="spectral_ambiguous"
    return dict(decision=decision,morphology_review=previous,frames=windows)

def observe(x,events):
    rows=copy.deepcopy(events)
    for i,e in enumerate(rows):
        if "peak_sample" in e:
            bound=rows[i+1]["start_sample"] if i+1<len(rows) else len(x)
            e["spectral"]=spectral_review(x,e,bound)
    return rows

def audit(meta,events):
    return [dict(peak_sample=e["peak_sample"],**e["spectral"]) for e in events
            if "spectral" in e and meta["assembly_start_sample"]<=e["peak_sample"]<meta["assembly_end_sample"]]

def scope():
    return dict(schema=1,gate="G4.1-spectral-temporal-ghost-review",
                corpus_kind="assembled_recorded_di",complete_annotations=False,
                human_performance_certified=False,global_sub10_certified=False,
                production_enabled=False,experimental_review_only=True)

def transform(signal,variant):
    # Diagnostic nuisance transforms, not raw DI and not native DSP.
    # Quantize to PCM24 so the input hash is reproducible and meaningful.
    if variant=="half_gain":
        values=[round(v*SCALE)//2 for v in signal]
    elif variant in ("lowpass_700","lowpass_250"):
        # One-pole filter, integer arithmetic (coefficient 1/10,
        # approximately 740 Hz at 44.1 kHz). No floating-point drift.
        state=0; values=[]
        divisor=10 if variant=="lowpass_700" else 28
        for v in signal:
            state+=(round(v*SCALE)-state)//divisor
            values.append(state)
    else: raise ValueError("unknown transformation")
    raw=b"".join(v.to_bytes(3,"little",signed=True) for v in values)
    return raw,[v/SCALE for v in values]

def summarize(rows):
    return dict(qualification_blocked=True,
        base_review_counts=dict(Counter(e["decision"] for r in rows if r["assembly"].get("transform") is None
                                  for e in r["placement_review"])),
        control_low_band_collisions=[r["assembly"]["case"]+"/"+str(r["assembly"]["source_id"])+
                                     ("/"+r["assembly"]["transform"] if r["assembly"].get("transform") else "")
            for r in rows if "finger" in r["assembly"]["case"]
            and any(e["decision"]=="low_band_decay_review" for e in r["placement_review"])])

def identities():
    return dict(baseline_sha256=sha256(ctx.BASELINE),muted_manifest_sha256=sha256(ctx.MANIFEST),
                separation_manifest_sha256=sha256(finger.MANIFEST))

def evaluate(prior=None):
    inventory=ctx.source_inventory(); new=finger.inspect()
    inventory.update({c["id"]:(c,finger.MANIFEST.parent/c["file"]) for c in new})
    cache={}; rows=[]; stresses=[]
    if prior is not None:
        require(all(prior.get(k)==v for k,v in finger.scope().items())
                and all(prior.get(k)==v for k,v in identities().items())
                and len(prior["cases"])==29,"invalid prior scope")
        require(isinstance(prior["executable_sha256"],str) and len(prior["executable_sha256"])==64,
                "invalid prior executable")
    def add(meta,raw,x):
        index=len(rows)
        events=ctx.detect(x)
        for e in events: e["morphology"]=finger.morphology(x,e)
        if prior is not None:
            p=prior["cases"][index]
            require(p["assembly"]==meta and p["events"]==events,"prior evidence mismatch")
        spectral=observe(x,events)
        row=dict(assembly=meta,events=spectral,placement_review=audit(meta,spectral))
        if prior is not None:
            row.update({k:p[k] for k in ("origins","native_retained","native_retained_by_kind")})
        rows.append(row)
        # Same-source stress tests deliberately target an earlier mute and
        # the sharp-finger counterexample. No new independent performance.
        if ((meta["case"]=="muted_string" and meta["source_id"]=="swag-noise_muteda_rr1")
            or meta["case"]=="fingering_noise_abrupt_crop"):
            stresses.append((meta,x))
    for c in ctx.cases(): add(*ctx.assemble(c,inventory,cache))
    for c in new:
        variants=("full",) if c["source_label"]=="muted_string" else ("full","prepeak_crop","abrupt_crop")
        for v in variants: add(*finger.assemble_new(c,v,inventory,cache))
    for meta,x in stresses:
        for variant in ("half_gain","lowpass_700","lowpass_250"):
            raw,y=transform(x,variant)
            m=dict(meta,transform=variant,parent_pcm_sha256=meta["pcm_sha256"],pcm_sha256=hashlib.sha256(raw).hexdigest())
            ev=ctx.detect(y)
            for e in ev: e["morphology"]=finger.morphology(y,e)
            ev=observe(y,ev)
            rows.append(dict(assembly=m,events=ev,placement_review=audit(m,ev)))
    for c,path in inventory.values(): require(sha256(path)==c["sha256"],"source audio changed")
    return dict(**scope(),**identities(),executable_sha256=prior["executable_sha256"] if prior else None,
                cases=rows,summary=summarize(rows))

def compare(mac,win):
    expected=evaluate()
    for r in (mac,win):
        require(all(r.get(k)==v for k,v in scope().items()) and all(r.get(k)==v for k,v in identities().items())
                and [x["assembly"] for x in r["cases"]]==[x["assembly"] for x in expected["cases"]],
                "report provenance mismatch")
        require(r["summary"]==summarize(r["cases"]) and r["summary"]["qualification_blocked"] is True,
                "invalid summary")
        require(isinstance(r["executable_sha256"],str) and len(r["executable_sha256"])==64,"invalid executable identity")
    require(mac["executable_sha256"]!=win["executable_sha256"],"same executable")
    differences=[]
    for a,b in zip(mac["cases"],win["cases"]):
        label=a["assembly"]["case"]+"/"+str(a["assembly"]["source_id"])+"/"+str(a["assembly"].get("transform"))
        if a["events"]!=b["events"] or a["placement_review"]!=b["placement_review"]:
            differences.append(label+": spectral review")
        if a.get("native_retained_by_kind")!=b.get("native_retained_by_kind"):
            differences.append(label+": native count")
        if [(o["pitch"],o["kind"],o["reason"]) for o in a.get("origins",[])]!=[(o["pitch"],o["kind"],o["reason"]) for o in b.get("origins",[])]:
            differences.append(label+": origin identity")
        x,y=a.get("native_retained",[]),b.get("native_retained",[])
        if len(x)!=len(y): differences.append(label+": native candidate count")
        for u,v in zip(x,y):
            if any(u[k]!=v[k] for k in ("kind","first_origin","last_origin")) or any(
                abs(u[k]-v[k])*1000>tol*RATE*256 for k,tol in (("start_tick",2),("end_tick",2),("event_tick",1))):
                differences.append(label+": native candidate identity/drift")
    return dict(**scope(),**identities(),cross_platform_concordant=not differences,differences=differences,
                mac_summary=mac["summary"],windows_summary=win["summary"],
                mac_cases=mac["cases"],windows_cases=win["cases"])

def self_test():
    require(spectrum([0.]*WINDOW) is None,"silence creates spectrum")
    for hz,high in ((150,False),(1700,True)):
        x=[.1*math.sin(2*math.pi*hz*i/RATE) for i in range(WINDOW)]
        spec=spectrum(x)
        require(abs(sum(spec["band_power"])-1)<1e-5 and (spec["high_800"]>.95 if high else spec["high_800"]<.01),
                "spectral band geometry")
        require(spectrum([v*.5 for v in x])==spec,"gain-dependent normalized spectrum")
    r=evaluate()
    require(len(r["cases"])==41,"changed case coverage")
    for row in r["cases"]:
        print(row["assembly"]["case"],row["assembly"]["source_id"],row["assembly"].get("transform"),
              [(e["decision"],[w.get("high_800") for w in e.get("frames",[])]) for e in row["placement_review"]])
    # Explicit development regression assertions, not a held-out score.
    def decision(row):
        return [v["decision"] for v in row["placement_review"]]
    bases=[row for row in r["cases"] if row["assembly"].get("transform") is None]
    mutes=[row for row in bases if row["assembly"]["case"] in ("muted_string","muted_string_full")]
    require(len(mutes)==8 and all(decision(row)==["low_band_decay_review"] for row in mutes),
            "muted waveform review changed")
    target=[row for row in r["cases"] if row["assembly"]["source_id"]=="sep-noise_fingering_rr5"
            and row["assembly"]["case"]=="fingering_noise_abrupt_crop"]
    require({row["assembly"].get("transform"):decision(row) for row in target}==
            {None:["persistent_broadband_review"],"half_gain":["persistent_broadband_review"],
             "lowpass_700":["spectral_ambiguous"],"lowpass_250":["low_band_decay_review"]},
            "known finger stress behaviour changed")
    require(r["summary"]["control_low_band_collisions"]==
            ["fingering_noise_abrupt_crop/sep-noise_fingering_rr5/lowpass_250"],
            "known residual ambiguity changed")
    # Missing tail must abstain, never use a following note as evidence.
    test_event={"peak_sample":0,"morphology":{"decision":"impulsive_muted_shape_review"}}
    probe=[.03*math.sin(2*math.pi*120*i/RATE) for i in range(WINDOW*4)]
    require(spectral_review(probe,test_event,WINDOW)["decision"]=="spectral_unavailable",
            "truncated analysis promoted")
    mac=copy.deepcopy(r);mac["executable_sha256"]="a"*64
    for row in mac["cases"][:29]: row.update(origins=[],native_retained=[],native_retained_by_kind={k:0 for k in KINDS})
    win=copy.deepcopy(mac);win["executable_sha256"]="b"*64
    require(compare(mac,win)["cross_platform_concordant"],"same comparison")
    win["cases"][0]["native_retained_by_kind"]["ghost_like"]=1
    require(not compare(mac,win)["cross_platform_concordant"],"ignored disagreement")
    win["cases"][0]["assembly"]["pcm_sha256"]="0"*64
    try: compare(mac,win)
    except ValueError: pass
    else: raise AssertionError("altered assembly accepted")
    print("G4.1 spectral-temporal review PASS; qualification remains blocked",r["summary"])

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test",action="store_true"); p.add_argument("--prior",type=Path)
    p.add_argument("--compare",nargs=2,type=Path);p.add_argument("--report",type=Path)
    a=p.parse_args()
    if a.self_test: self_test();return
    require(a.report is not None and bool(a.prior)!=bool(a.compare),"choose evaluation or comparison")
    a.report.unlink(missing_ok=True)
    read=lambda p:json.loads(p.read_text(encoding="utf-8"))
    report=evaluate(read(a.prior)) if a.prior else compare(*(read(p) for p in a.compare))
    a.report.parent.mkdir(parents=True,exist_ok=True)
    a.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("G4.1 spectral-temporal review, no physical qualification")

if __name__=="__main__": main()
