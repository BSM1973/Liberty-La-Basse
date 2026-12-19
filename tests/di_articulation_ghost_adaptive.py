"""G4.1 QA-only adaptive evidence reliability; not a calibrated probability."""
import argparse
from collections import Counter
import copy
import hashlib
import json
from pathlib import Path
import wave

import di_articulation_ghost_context as ctx
import di_articulation_ghost_finger as finger
import di_articulation_ghost_spectral as spectral
from di_articulation_ghost_investigation import pcm, rms
from di_articulation_qualification import KINDS, require, sha256

RATE,SCALE=ctx.RATE,ctx.SCALE
MANIFEST=Path(__file__).resolve().parent/"fixtures/g41-swagbass-context/manifest.json"

def inspect():
    raw=MANIFEST.read_bytes()
    require(b"\r" not in raw,"manifest must use LF")
    data=json.loads(raw)
    require(data["schema"]==1 and data["corpus_kind"]=="direct_context_reference_exploratory"
            and data["complete_annotations"] is False,"invalid scope")
    clips=data["clips"]
    require(len(clips)==len({c["id"] for c in clips})==len({c["sha256"] for c in clips})==2,"changed coverage")
    for c in clips:
        require(c["source_label"]=="sustained" and c["confirmed_direct"] is True and c["license"]=="CC0-1.0"
                and Path(c["file"]).name==c["file"],"invalid source")
        path=MANIFEST.parent/c["file"]; b=path.read_bytes()
        require(hashlib.sha256(b).hexdigest()==c["sha256"] and
                hashlib.sha1(f"blob {len(b)}\0".encode()+b).hexdigest()==c["git_blob_sha1"],"source hash mismatch")
        with wave.open(str(path),"rb") as w:
            require((w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getnframes())==
                    (1,3,RATE,c["frames"]) and c["sample_rate"]==RATE and c["sample_width"]==3
                    and 256<=c["frames"]<=RATE*30,"bad PCM geometry")
            require(len(w.readframes(c["frames"]))==3*c["frames"],"truncated PCM")
    return clips

def clamp(x): return max(0.,min(1.,x))

def reference_spectrum(x,r):
    # The spectrum of the detected neighbouring note is evidence of
    # available bandwidth, not proof of a shared instrument or EQ.
    p=r["peak_sample"]; mid=(r["start_sample"]+r["end_sample"])//2
    if not (r["start_sample"]<=p and p+spectral.WINDOW<=r["end_sample"]
            and mid+spectral.WINDOW<=r["end_sample"]): return None
    a=x[p:p+spectral.WINDOW]; b=x[mid:mid+spectral.WINDOW]
    if min(rms(a),rms(b))<.003:return None
    attack,steady=spectral.spectrum(a),spectral.spectrum(b)
    if attack is None or steady is None:return None
    return dict(reference_start=r["start_sample"],attack_high_800=attack["high_800"],
                attack_centroid_hz=attack["centroid_hz"],steady_high_800=steady["high_800"])

def adaptive(x,event,refs):
    prev=event["spectral"]["decision"]
    result=dict(upstream_review=prev,decision="upstream_abstention",evidence_index=None,
                index_is_probability=False)
    if prev not in ("low_band_decay_review","persistent_broadband_review","spectral_ambiguous"):return result
    # Match the context actually used by the earlier detector. No placement,
    # label, expected source identity or filter setting is passed here.
    before,after=event.get("context_before"),event.get("context_after")
    evidence=[reference_spectrum(x,refs[k]) for k in (before,after) if k in refs]
    if before==after or len(evidence)!=2 or any(e is None for e in evidence):
        return dict(result,decision="reference_unavailable")
    # Positive observability in at least one nearby periodic note is
    # necessary, but not sufficient. Both notes may naturally be dark.
    # Require the three observations on the SAME reference.
    indices=[min(clamp(e["attack_high_800"]/.10),
                 clamp(e["attack_centroid_hz"]/400),
                 clamp(e["steady_high_800"]/.01)) for e in evidence]
    bandwidth=max(indices)
    result.update(reference_evidence=evidence,bandwidth_index=round(bandwidth,5))
    if bandwidth<.8:
        return dict(result,decision="bandwidth_limited_abstention")
    if prev=="spectral_ambiguous":return dict(result,decision="spectral_ambiguity_abstention")
    frames=event["spectral"]["frames"][:3]
    if len(frames)!=3 or any(f["status"]!="available" for f in frames):
        return dict(result,decision="spectral_unavailable")
    a,b,c=(f["high_800"] for f in frames)
    if prev=="low_band_decay_review":
        margin=min(clamp((.06-a)/.06),clamp((.04-b)/.04),clamp((.012-c)/.012),
                   clamp((.008-(c-b))/.008))
    else:
        margin=min(clamp((a-.08)/.08),clamp((c-.05)/.05))
    index=min(bandwidth,margin)
    result.update(spectral_margin_index=round(margin,5),evidence_index=round(index,5))
    if index<.10:return dict(result,decision="small_margin_abstention")
    return dict(result,decision="conditional_muted_review" if prev=="low_band_decay_review"
                else "conditional_broadband_review")

def observe(x,events):
    rows=copy.deepcopy(events)
    refs={r["start_sample"]:r for r in rows if r.get("reference")}
    for r in rows:
        if "spectral" in r:r["adaptive"]=adaptive(x,r,refs)
    return rows

def audit(meta,events):
    return [dict(peak_sample=e["peak_sample"],**e["adaptive"]) for e in events
            if "adaptive" in e and meta["assembly_start_sample"]<=e["peak_sample"]<meta["assembly_end_sample"]]

def scope():
    return dict(schema=1,gate="G4.1-adaptive-spectral-reliability",corpus_kind="assembled_recorded_di",
                complete_annotations=False,human_performance_certified=False,global_sub10_certified=False,
                production_enabled=False,experimental_review_only=True,index_is_probability=False)

def identities():return dict(**spectral.identities(),context_manifest_sha256=sha256(MANIFEST))

def summary(rows):
    return dict(qualification_blocked=True,
        base_review_counts=dict(Counter(e["decision"] for r in rows[:41] for e in r["placement_review"])),
        control_conditional_collisions=[r["assembly"]["case"]+"/"+str(r["assembly"]["source_id"])+
                     "/"+str(r["assembly"].get("transform"))+"/"+str(r["assembly"].get("context_variant"))
            for r in rows if "finger" in r["assembly"]["case"] and any(
                e["decision"]=="conditional_muted_review" for e in r["placement_review"])])

def pcm_hash(x):
    return hashlib.sha256(b"".join(round(v*SCALE).to_bytes(3,"little",signed=True) for v in x)).hexdigest()

def evaluate(prior=None):
    inv=ctx.source_inventory(); new=finger.inspect(); alt=inspect()
    inv.update({c["id"]:(c,finger.MANIFEST.parent/c["file"]) for c in new})
    inv.update({c["id"]:(c,MANIFEST.parent/c["file"]) for c in alt})
    require(len({c["sha256"] for c,_ in inv.values()})==22,"duplicate or absent source")
    cache={};rows=[];stresses=[];target=[]
    if prior is not None:
        require(all(prior.get(k)==v for k,v in spectral.scope().items()) and
                all(prior.get(k)==v for k,v in spectral.identities().items()) and
                len(prior["cases"])==41,"invalid prior scope")
        require(isinstance(prior["executable_sha256"],str) and len(prior["executable_sha256"])==64,"invalid executable")
    def add(meta,raw,x):
        index=len(rows)
        events=ctx.detect(x)
        for e in events:e["morphology"]=finger.morphology(x,e)
        events=spectral.observe(x,events)
        if prior is not None and index<41:
            p=prior["cases"][index]
            require(p["assembly"]==meta and p["events"]==events,"prior evidence mismatch")
        events=observe(x,events)
        row=dict(assembly=meta,events=events,placement_review=audit(meta,events))
        if prior is not None and index<29: row.update({k:p[k] for k in ("origins","native_retained","native_retained_by_kind")})
        rows.append(row)
    for c in ctx.cases():
        m,raw,x=ctx.assemble(c,inv,cache);add(m,raw,x)
        if m["case"]=="muted_string" and m["source_id"]=="swag-noise_muteda_rr1":
            stresses.append((m,x)); target.append((m,x))
    for c in new:
        for v in ("full",) if c["source_label"]=="muted_string" else ("full","prepeak_crop","abrupt_crop"):
            m,raw,x=finger.assemble_new(c,v,inv,cache);add(m,raw,x)
            if v=="abrupt_crop":
                stresses.append((m,x))
                if c["id"]=="sep-noise_fingering_rr5":target.append((m,x))
    for m,x in stresses:
        for v in ("half_gain","lowpass_700","lowpass_250"):
            raw,y=spectral.transform(x,v)
            meta=dict(m,transform=v,parent_pcm_sha256=m["pcm_sha256"],pcm_sha256=hashlib.sha256(raw).hexdigest())
            add(meta,raw,y)
    # New stress cases: replace only the neighbouring reference excerpts
    # with real DI references, or alter the central signal only. Labels and
    # placement are visible only to this assembly code and the audit.
    first,last=[c["id"] for c in alt]
    def reference(key):
        if key not in cache:cache[key]=[round(v*SCALE) for v in pcm(inv[key][1])]
        x=cache[key][:ctx.samples(400)]
        fade=ctx.samples(15)
        require(len(x)==ctx.samples(400),"reference too short")
        for i in range(fade):x[-fade+i]=x[-fade+i]*(fade-1-i)//fade
        return [v/SCALE for v in x]
    for m,x in target:
        for name,left,right in (("dark_pair","growlybass-2","growlybass-2"),
                                ("bright_pair","growlybass-3","growlybass-3"),
                                ("swagbass_pair",first,last)):
            y=list(x); a=ctx.samples(100); b=m["assembly_end_sample"]+ctx.samples(100)
            y[a:a+ctx.samples(400)]=reference(left); y[b:b+ctx.samples(400)]=reference(right)
            require(max(map(abs,y))<1,"clipped reference")
            meta=dict(m,context_variant=name,reference_source_ids=[left,right],
                      parent_pcm_sha256=m["pcm_sha256"],pcm_sha256=pcm_hash(y))
            add(meta,None,y)
        for v in ("lowpass_700","lowpass_250"):
            y=list(x); a,b=m["assembly_start_sample"],m["assembly_end_sample"]
            _,y[a:b]=spectral.transform(y[a:b],v)
            meta=dict(m,context_variant="local_filter",transform=v,parent_pcm_sha256=m["pcm_sha256"],pcm_sha256=pcm_hash(y))
            add(meta,None,y)
    for c,path in inv.values():require(sha256(path)==c["sha256"],"source audio changed")
    return dict(**scope(),**identities(),executable_sha256=prior["executable_sha256"] if prior else None,
                cases=rows,summary=summary(rows))

def compare(mac,win,expected=None):
    if expected is None:expected=evaluate()
    for r in (mac,win):
        require(all(r.get(k)==v for k,v in scope().items()) and all(r.get(k)==v for k,v in identities().items()) and
                [x["assembly"] for x in r["cases"]]==[x["assembly"] for x in expected["cases"]],"report provenance mismatch")
        require(r["summary"]==summary(r["cases"]) and r["summary"]["qualification_blocked"] is True,"invalid summary")
        require(isinstance(r["executable_sha256"],str) and len(r["executable_sha256"])==64,"invalid executable")
    require(mac["executable_sha256"]!=win["executable_sha256"],"same executable")
    diffs=[]
    for a,b in zip(mac["cases"],win["cases"]):
        label=a["assembly"]["case"]+"/"+str(a["assembly"]["source_id"])+"/"+str(a["assembly"].get("transform"))+"/"+str(a["assembly"].get("context_variant"))
        if a["events"]!=b["events"] or a["placement_review"]!=b["placement_review"]:diffs.append(label+": review")
        if a.get("native_retained_by_kind")!=b.get("native_retained_by_kind"):diffs.append(label+": native count")
        if [(o["pitch"],o["kind"],o["reason"]) for o in a.get("origins",[])]!=[(o["pitch"],o["kind"],o["reason"]) for o in b.get("origins",[])]:diffs.append(label+": native origin")
        x,y=a.get("native_retained",[]),b.get("native_retained",[])
        if len(x)!=len(y):diffs.append(label+": native candidate count")
        for u,v in zip(x,y):
            if any(u[k]!=v[k] for k in ("kind","first_origin","last_origin")) or any(
                abs(u[k]-v[k])*1000>tol*RATE*256 for k,tol in (("start_tick",2),("end_tick",2),("event_tick",1))):
                diffs.append(label+": native candidate identity/drift")
    return dict(**scope(),**identities(),cross_platform_concordant=not diffs,differences=diffs,
                mac_summary=mac["summary"],windows_summary=win["summary"],
                mac_cases=mac["cases"],windows_cases=win["cases"])

def self_test():
    r=evaluate()
    require(len(r["cases"])==51,"changed test coverage")
    for row in r["cases"]:
        m=row["assembly"];print(m["case"],m["source_id"],m.get("transform"),m.get("context_variant"),
                             [(e["decision"],e.get("bandwidth_index"),e.get("evidence_index")) for e in row["placement_review"]])
    def select(source,transform=None,context=None):
        rows=[row for row in r["cases"] if row["assembly"]["source_id"]==source
              and row["assembly"]["case"] in ("muted_string","fingering_noise_abrupt_crop")
              and row["assembly"].get("transform")==transform and row["assembly"].get("context_variant")==context]
        require(len(rows)==1,"missing stress case")
        return [v["decision"] for v in rows[0]["placement_review"]]
    mute="swag-noise_muteda_rr1"; noise="sep-noise_fingering_rr5"
    require(select(mute)==["conditional_muted_review"],"original muted review lost")
    require(select(noise)==["conditional_broadband_review"],"broadband review lost")
    require(select(noise,"half_gain")==["conditional_broadband_review"],"gain robustness lost")
    for source in (mute,noise):
        require(select(source,"lowpass_250")==["bandwidth_limited_abstention"],"global dark signal promoted")
        require(select(source,None,"dark_pair")==["bandwidth_limited_abstention"],"dark references promoted")
        require(select(source,None,"swagbass_pair")==["upstream_abstention"],"reference veto lost")
    require(select(noise,"lowpass_700")==["spectral_ambiguity_abstention"],"uncertain spectrum promoted")
    require(r["summary"]["control_conditional_collisions"]==
            ["fingering_noise_abrupt_crop/sep-noise_fingering_rr5/lowpass_250/local_filter"],
            "known local-filter ambiguity changed")
    blank=adaptive([],{"spectral":{"decision":"low_band_decay_review"}},{})
    require(blank["decision"]=="reference_unavailable" and blank["evidence_index"] is None,
            "missing references promoted")
    require(all(v["index_is_probability"] is False for row in r["cases"] for v in row["placement_review"]),
            "heuristic index described as probability")
    mac=copy.deepcopy(r);mac["executable_sha256"]="a"*64
    for row in mac["cases"][:29]:row.update(origins=[],native_retained=[],native_retained_by_kind={k:0 for k in KINDS})
    win=copy.deepcopy(mac);win["executable_sha256"]="b"*64
    require(compare(mac,win,r)["cross_platform_concordant"],"same comparison")
    win["cases"][0]["native_retained_by_kind"]["ghost_like"]=1
    require(not compare(mac,win,r)["cross_platform_concordant"],"ignored disagreement")
    win["cases"][0]["assembly"]["pcm_sha256"]="0"*64
    try:compare(mac,win,r)
    except ValueError:pass
    else:raise AssertionError("altered assembly accepted")
    print("G4.1 adaptive spectral review PASS; qualification remains blocked",r["summary"])

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test",action="store_true");p.add_argument("--prior",type=Path)
    p.add_argument("--compare",nargs=2,type=Path);p.add_argument("--report",type=Path)
    a=p.parse_args()
    if a.self_test:self_test();return
    require(a.report is not None and bool(a.prior)!=bool(a.compare),"choose evaluation or comparison")
    a.report.unlink(missing_ok=True)
    read=lambda p:json.loads(p.read_text(encoding="utf-8"))
    report=evaluate(read(a.prior)) if a.prior else compare(*(read(p) for p in a.compare))
    a.report.parent.mkdir(parents=True,exist_ok=True)
    a.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("G4.1 adaptive review, no physical qualification")

if __name__=="__main__":main()
