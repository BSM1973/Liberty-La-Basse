"""G4.1 multi-evidence audit, including a different DI instrument.
No calibrated probability, physical qualification, or production promotion.
"""
import argparse
from collections import Counter
import copy
import hashlib
import json
import math
from pathlib import Path
import struct
import tempfile
import wave

import di_articulation_ghost_context as ctx
import di_articulation_ghost_finger as finger
import di_articulation_ghost_spectral as spectral
import di_articulation_ghost_adaptive as adapt
from di_articulation_ghost_investigation import rms
from di_articulation_qualification import KINDS, extract_predictions, native_report, require, sha256

RATE,SCALE=ctx.RATE,ctx.SCALE
MANIFEST=Path(__file__).resolve().parent/"fixtures/g41-fashionbass-di/manifest.json"

def float_pcm(raw):
    """Strict reader for the original mono IEEE_FLOAT32_LE source format."""
    require(len(raw)>=12 and raw[:4]==b"RIFF" and raw[8:12]==b"WAVE"
            and struct.unpack_from("<I",raw,4)[0]+8==len(raw),"invalid RIFF")
    pos=12; fmt=None; data=None
    while pos+8<=len(raw):
        kind,n=struct.unpack_from("<4sI",raw,pos); a=pos+8; b=a+n
        require(b<=len(raw),"truncated chunk")
        if kind==b"fmt ":
            require(fmt is None and n>=16,"invalid fmt")
            fmt=struct.unpack_from("<HHIIHH",raw,a)
        if kind==b"data":
            require(data is None and n%4==0,"invalid data")
            data=raw[a:b]
        pos=b+n%2
    require(pos==len(raw) and fmt==(3,1,RATE,4*RATE,4,32) and data is not None,"unsupported format")
    x=[v[0] for v in struct.iter_unpack("<f",data)]
    require(256<=len(x)<=RATE*30 and all(math.isfinite(v) and abs(v)<=2 for v in x),"invalid float PCM")
    return x

def inspect():
    raw=MANIFEST.read_bytes();require(b"\r" not in raw,"manifest must use LF")
    data=json.loads(raw)
    require(data["schema"]==1 and data["corpus_kind"]=="direct_external_instrument_exploratory"
            and data["complete_annotations"] is False,"invalid scope")
    clips=data["clips"]
    require(Counter(c["source_label"] for c in clips)=={"muted_string":4,"fingering_noise":3,"muted_strum":1}
            and len({c["id"] for c in clips})==len({c["sha256"] for c in clips})==8,"changed coverage")
    result=[]
    for c in clips:
        require(c["confirmed_direct"] is True and c["license"]=="CC0-1.0"
                and c["format"]=="IEEE_FLOAT32_LE" and c["sample_rate"]==RATE and c["sample_width"]==4
                and Path(c["file"]).name==c["file"],"invalid source")
        path=MANIFEST.parent/c["file"]; b=path.read_bytes()
        require(hashlib.sha256(b).hexdigest()==c["sha256"] and
                hashlib.sha1(f"blob {len(b)}\0".encode()+b).hexdigest()==c["git_blob_sha1"],"source hash mismatch")
        x=float_pcm(b);require(len(x)==c["frames"],"changed geometry")
        result.append((c,x))
    return result

def assemble_external(c,x,variant,inv,cache):
    # Gain-match the source by maximum 5 ms RMS. Float sources are not
    # clipped on read; scale before PCM24 conversion. Original blobs remain
    # unchanged. Source categories and crop coordinates are audit-only.
    w=ctx.samples(5)
    peak=max(range(0,len(x)-w+1,ctx.samples(1)),key=lambda i:sum(v*v for v in x[i:i+w]))
    gain=max(1,min(64000,round(.020/max(rms(x[peak:peak+w]),1e-10)*1000)))
    offset=0; length=len(x)
    if variant=="prepeak_crop":
        offset=max(0,peak-ctx.samples(40));length=min(ctx.samples(100),len(x)-offset)
    elif variant=="abrupt_crop":
        offset=peak;length=min(ctx.samples(90),len(x)-offset)
    elif variant=="compact_crop":
        length=min(ctx.samples(250),len(x))
    values=[round(v*gain*SCALE/1000) for v in x[offset:offset+length]]
    if variant!="full":
        fade=min(ctx.samples(15),len(values))
        for i in range(fade):values[-fade+i]=values[-fade+i]*(fade-1-i)//fade
    require(max(map(abs,values))<SCALE,"conversion would clip")
    local=dict(cache);local[c["id"]]=values
    meta,raw,signal=ctx.assemble((c["id"],c["source_label"]+"_"+variant,1,1,0),inv,local)
    meta.update(source_format=c["format"],source_gain_num=gain,source_gain_den=1000,
                source_crop_offset_samples=offset,source_crop_frames=length,source_sha256=c["sha256"],
                instrument_group="fashionbass",variant=variant)
    return meta,raw,signal

def analyze(x):
    ev=ctx.detect(x)
    for e in ev:e["morphology"]=finger.morphology(x,e)
    return adapt.observe(x,spectral.observe(x,ev))

def native_state(event,row):
    if "native_retained" not in row:return "not_evaluated"
    p=event.get("peak_sample")
    if p is None:return "not_applicable"
    # Contradictory pitched origins are not erased. Absence of a native
    # articulation is not positive corroboration and not a scored miss.
    if any(o["start_tick"]<=p*256<o["end_tick"] for o in row["origins"]):
        return "pitched_origin_conflict"
    a,b=event["start_sample"]*256,event["end_sample"]*256
    if any(v["kind"] in ("ghost_like","dead_like","percussive_candidate")
           and a<=v["event_tick"]<b for v in row["native_retained"]):
        return "unpitched_native_evidence"
    return "no_native_corroboration"

def fuse(e,row):
    """Conjunctive audit of previous decisions, not a vote of independent models."""
    t=e.get("morphology",{});s=e.get("spectral",{});a=e.get("adaptive",{})
    checks={
        "context":e.get("review") in finger.SEED_REVIEWS and e.get("context_before") is not None
                  and e.get("context_after") is not None and e.get("context_before")!=e.get("context_after"),
        "temporal":t.get("decision")=="impulsive_muted_shape_review" and t.get("rise_10_ms",99)<=12
                   and t.get("span_to_peak_ms",99)<=18,
        "spectral":s.get("decision")=="low_band_decay_review" and
                   len(s.get("frames",[]))>=3 and all(f["status"]=="available" for f in s["frames"][:3]),
        "adaptive":a.get("decision")=="conditional_muted_review" and a.get("index_is_probability") is False
                   and a.get("bandwidth_index",0)>=.8 and a.get("evidence_index",0)>=.10,
    }
    native=native_state(e,row)
    if native=="pitched_origin_conflict" and all(checks.values()):decision="native_conflict_abstention"
    elif all(checks.values()):decision="experimental_muted_consensus"
    elif a.get("decision")=="conditional_broadband_review":decision="broadband_review"
    else:decision="insufficient_or_conflicting_evidence"
    return dict(decision=decision,checks=checks,native_state=native,
                upstream_context=e.get("review"),upstream_morphology=t.get("decision"),
                upstream_spectral=s.get("decision"),upstream_adaptive=a.get("decision"),
                human_reference_available=False,production_promotion_allowed=False)

def audit(row):
    m=row["assembly"];events=row["events"]
    return [dict(peak_sample=e["peak_sample"],**e["multi"]) for e in events if "multi" in e
            and m["assembly_start_sample"]<=e["peak_sample"]<m["assembly_end_sample"]]

def scope():
    return dict(schema=1,gate="G4.1-multi-evidence-validation",corpus_kind="assembled_recorded_di",
                complete_annotations=False,human_performance_certified=False,global_sub10_certified=False,
                production_enabled=False,experimental_review_only=True,index_is_probability=False)

def identities():return dict(**adapt.identities(),external_manifest_sha256=sha256(MANIFEST))

def summary(rows):
    def collisions(group):
        return [r["assembly"]["case"]+"/"+str(r["assembly"]["source_id"])+"/"+str(r["assembly"].get("transform"))
                +"/"+str(r["assembly"].get("context_variant")) for r in group
                if "finger" in r["assembly"]["case"] and any(e["decision"]=="experimental_muted_consensus"
                                                             for e in r["placement_review"])]
    ext=rows[51:]
    return dict(qualification_blocked=True,development_collisions=collisions(rows[:51]),
                external_collisions=collisions(ext),
                external_reviews=dict(Counter(e["decision"] for r in ext for e in r["placement_review"])),
                external_source_count=8,independent_player_qualification=False,
                external_context_reviews=dict(Counter(e["upstream_context"] for r in ext for e in r["placement_review"])),
                external_muted_source_observations=[
                    dict(source_id=r["assembly"]["source_id"],variant=r["assembly"]["variant"],
                         decisions=[e["decision"] for e in r["placement_review"]])
                    for r in ext if r["assembly"]["case"].startswith("muted_string")
                    and not r["assembly"].get("transform")])

def evaluate(exe=None,prior=None):
    old=adapt.evaluate()
    if prior is not None:
        require(all(prior.get(k)==v for k,v in adapt.scope().items()) and
                all(prior.get(k)==v for k,v in adapt.identities().items()) and len(prior["cases"])==51,
                "invalid prior scope")
        require(isinstance(prior["executable_sha256"],str) and len(prior["executable_sha256"])==64,"invalid executable")
        if exe:require(sha256(exe)==prior["executable_sha256"],"prior executable mismatch")
    rows=[]
    for i,r in enumerate(old["cases"]):
        row=copy.deepcopy(r)
        if prior is not None:
            p=prior["cases"][i];require(p["assembly"]==r["assembly"] and p["events"]==r["events"],"prior evidence mismatch")
            if i<29:row.update({k:p[k] for k in ("native_retained","native_retained_by_kind","origins")})
        rows.append(row)
    inv=ctx.source_inventory();cache={};new=inspect();stresses=[]
    with tempfile.TemporaryDirectory() as tmp:
        for c,x in new:
            variants=("full","prepeak_crop","abrupt_crop") if c["source_label"]=="fingering_noise" else ("full","compact_crop")
            for variant in variants:
                m,raw,signal=assemble_external(c,x,variant,inv,cache)
                row=dict(assembly=m,events=analyze(signal))
                if exe:
                    path=Path(tmp)/f"external-{len(rows)}.wav"
                    with wave.open(str(path),"wb") as w:
                        w.setparams((1,3,RATE,0,"NONE","not compressed"));w.writeframes(raw)
                    report=native_report(exe.resolve(),path)
                    preds,_=extract_predictions(report,RATE,m["frames"])
                    row.update(origins=report["articulation_evidence"],native_retained=preds,
                               native_retained_by_kind={k:sum(p["kind"]==k for p in preds) for k in KINDS})
                rows.append(row)
                if c["id"] in ("fashion-noise_mutedc_rr1","fashion-noise_fingeringc_rr1") and variant in (
                    "full" if c["source_label"]=="muted_string" else "abrupt_crop",):
                    stresses.append((m,signal))
        for m,x in stresses:
            for v in ("half_gain","lowpass_250"):
                raw,y=spectral.transform(x,v)
                meta=dict(m,transform=v,parent_pcm_sha256=m["pcm_sha256"],pcm_sha256=hashlib.sha256(raw).hexdigest())
                rows.append(dict(assembly=meta,events=analyze(y)))
    for row in rows:
        for e in row["events"]:
            if "peak_sample" in e:e["multi"]=fuse(e,row)
        row["placement_review"]=audit(row)
    if exe:require(sha256(exe)==prior["executable_sha256"],"executable changed")
    for c,_ in new:require(sha256(MANIFEST.parent/c["file"])==c["sha256"],"source changed")
    return dict(**scope(),**identities(),executable_sha256=prior["executable_sha256"] if prior else None,
                cases=rows,summary=summary(rows))

def compare(mac,win,expected=None):
    if expected is None:expected=evaluate()
    for r in (mac,win):
        require(all(r.get(k)==v for k,v in scope().items()) and all(r.get(k)==v for k,v in identities().items()) and
                [x["assembly"] for x in r["cases"]]==[x["assembly"] for x in expected["cases"]],"report identity mismatch")
        require(r["summary"]==summary(r["cases"]) and r["summary"]["qualification_blocked"] is True,"invalid summary")
        require(isinstance(r["executable_sha256"],str) and len(r["executable_sha256"])==64,"invalid executable")
    require(mac["executable_sha256"]!=win["executable_sha256"],"same executable")
    differences=[]
    for a,b in zip(mac["cases"],win["cases"]):
        m=a["assembly"];label=m["case"]+"/"+str(m["source_id"])+"/"+str(m.get("transform"))+"/"+str(m.get("context_variant"))
        if a["events"]!=b["events"] or a["placement_review"]!=b["placement_review"]:differences.append(label+": evidence")
        if a.get("native_retained_by_kind")!=b.get("native_retained_by_kind"):differences.append(label+": native count")
        if [(o["pitch"],o["kind"],o["reason"]) for o in a.get("origins",[])]!=[(o["pitch"],o["kind"],o["reason"]) for o in b.get("origins",[])]:differences.append(label+": native origin")
        x,y=a.get("native_retained",[]),b.get("native_retained",[])
        if len(x)!=len(y):differences.append(label+": native candidate count")
        for u,v in zip(x,y):
            if any(u[k]!=v[k] for k in ("kind","first_origin","last_origin")) or any(
                abs(u[k]-v[k])*1000>tol*RATE*256 for k,tol in (("start_tick",2),("end_tick",2),("event_tick",1))):
                differences.append(label+": native candidate identity/drift")
    return dict(**scope(),**identities(),cross_platform_concordant=not differences,differences=differences,
                mac_summary=mac["summary"],windows_summary=win["summary"],
                mac_cases=mac["cases"],windows_cases=win["cases"])

def self_test():
    r=evaluate()
    require(len(r["cases"])==74,"changed test coverage")
    for row in r["cases"][51:]:
        m=row["assembly"];print(m["case"],m["source_id"],m.get("transform"),
                               [(e["decision"],e["checks"]) for e in row["placement_review"]])
    require(all(e["production_promotion_allowed"] is False for row in r["cases"] for e in row["placement_review"]),
            "production promotion")
    require(r["summary"]["development_collisions"],"known development counterexample hidden")
    # Assert a native overlap forces abstention on a real review structure.
    row=next(row for row in r["cases"] if any(e["decision"]=="experimental_muted_consensus" for e in row["placement_review"]))
    e=next(e for e in row["events"] if e.get("multi",{}).get("decision")=="experimental_muted_consensus")
    p=e["peak_sample"]*256
    conflict=dict(origins=[{"start_tick":p-256,"end_tick":p+256}],native_retained=[])
    require(fuse(e,conflict)["decision"]=="native_conflict_abstention","native conflict promoted")
    # Freeze the preprocessing and existing thresholds across the second
    # instrument. These are source-category observations, not a held-out
    # human qualification or a sensitivity/specificity score.
    external=r["cases"][51:]
    compact=[row for row in external if row["assembly"]["case"]=="muted_string_compact_crop"]
    require(len(compact)==4 and
            [row["assembly"]["source_id"] for row in compact if any(
                e["decision"]=="experimental_muted_consensus" for e in row["placement_review"])]
                ==["fashion-noise_mutedg_rr2","fashion-noise_mutedd_rr3"],"external coverage changed")
    require(not r["summary"]["external_collisions"],"external finger consensus changed")
    require(all(e["upstream_morphology"]=="gradual_attack_noise_review"
                for row in external if row["assembly"]["case"]=="fingering_noise_prepeak_crop"
                for e in row["placement_review"]),"gradual finger observation changed")
    # Reject corrupt/truncated float data and a nonfinite sample.
    clip=inspect()[0][0]; raw=(MANIFEST.parent/clip["file"]).read_bytes()
    broken=bytearray(raw); at=broken.index(b"data")+8; broken[at:at+4]=struct.pack("<f",float("nan"))
    for bad in (raw[:-1],bytes(broken)):
        try:float_pcm(bad)
        except ValueError:pass
        else:raise AssertionError("invalid float source accepted")
    mac=copy.deepcopy(r);mac["executable_sha256"]="a"*64
    win=copy.deepcopy(mac);win["executable_sha256"]="b"*64
    require(compare(mac,win,r)["cross_platform_concordant"],"same comparison")
    win["cases"][0]["native_retained_by_kind"]={"ghost_like":1}
    require(not compare(mac,win,r)["cross_platform_concordant"],"ignored disagreement")
    win["cases"][0]["assembly"]["pcm_sha256"]="0"*64
    try:compare(mac,win,r)
    except ValueError:pass
    else:raise AssertionError("altered assembly accepted")
    print("G4.1 multi-evidence review PASS; qualification remains blocked",r["summary"])

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("--self-test",action="store_true")
    p.add_argument("--prior",type=Path);p.add_argument("--exe",type=Path)
    p.add_argument("--compare",nargs=2,type=Path);p.add_argument("--report",type=Path)
    a=p.parse_args()
    if a.self_test:self_test();return
    require(a.report is not None and bool(a.prior)!=bool(a.compare) and bool(a.exe)==bool(a.prior),"choose evaluation or comparison")
    a.report.unlink(missing_ok=True)
    read=lambda p:json.loads(p.read_text(encoding="utf-8"))
    report=evaluate(a.exe,read(a.prior)) if a.prior else compare(*(read(p) for p in a.compare))
    a.report.parent.mkdir(parents=True,exist_ok=True)
    a.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("G4.1 multi-evidence review; no physical qualification")

if __name__=="__main__":main()
