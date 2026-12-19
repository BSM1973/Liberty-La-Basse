"""G4.1 experimental PCM review, not a production classifier or scored reference."""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import wave

from di_articulation_public_recorded import MANIFEST as BASELINE, inspect as inspect_base, scope as baseline_scope
from di_articulation_qualification import KINDS, extract_predictions, native_report, require, sha256

MANIFEST = Path(__file__).resolve().parent / "fixtures/g41-swagbass-di/manifest.json"

def inspect():
    raw = MANIFEST.read_bytes()
    require(b"\r" not in raw, "manifest must be LF")
    data = json.loads(raw)
    require(data["schema"] == 1 and data["corpus_kind"] == "direct_muted_exploratory"
            and data["complete_annotations"] is False, "wrong scope")
    clips = data["clips"]
    require(Counter(c["source_label"] for c in clips) ==
            {"muted_string":4,"muted_slap":1,"fingering_noise":2}, "changed coverage")
    require(len({c["id"] for c in clips}) == len({c["sha256"] for c in clips}) == 7, "duplicate clip")
    for c in clips:
        require(c["confirmed_direct"] is True and c["license"] == "CC0-1.0"
                and Path(c["file"]).name == c["file"], "invalid metadata")
        b = (MANIFEST.parent/c["file"]).read_bytes()
        require(hashlib.sha256(b).hexdigest() == c["sha256"] and
                hashlib.sha1(f"blob {len(b)}\0".encode()+b).hexdigest() == c["git_blob_sha1"], "invalid audio hash")
        with wave.open(str(MANIFEST.parent/c["file"]), "rb") as w:
            require((w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getnframes()) ==
                    (1,3,44100,c["frames"]) and c["sample_rate"]==44100 and c["sample_width"]==3
                    and 256 <= c["frames"] <= 30*44100, "invalid PCM geometry")
            require(len(w.readframes(c["frames"]))==3*c["frames"], "truncated PCM")
    return clips

def pcm(path):
    with wave.open(str(path),"rb") as w:
        b=w.readframes(w.getnframes())
    return [int.from_bytes(b[i:i+3],"little",signed=True)/8388608 for i in range(0,len(b),3)]

def rms(x):
    return math.sqrt(sum(v*v for v in x)/len(x)) if x else 0.

def periodic(x, rate):
    # Mean-centred correlation; no pitch is assigned. No zero-padding.
    if len(x)<round(rate*.055) or rms(x)<.00025:
        return None
    best=0.
    for lag in range(round(rate/700),min(round(rate/30),len(x)//2)+1):
        a,b=x[:-lag],x[lag:]
        n=len(a)
        aa=sum(v*v for v in a)-sum(a)**2/n
        bb=sum(v*v for v in b)-sum(b)**2/n
        ab=sum(u*v for u,v in zip(a,b))-sum(a)*sum(b)/n
        if aa*bb>1e-14:
            best=max(best,min(1.,ab/math.sqrt(aa*bb)))
    return round(best,5)

def describe(samples, origins):
    # Independent peak-neighbourhood review, even inside a pitched origin.
    # This is not a segmentation of a full phrase; no synthetic padding.
    dec=4; rate=44100/dec
    x=[sum(samples[i:i+dec])/dec for i in range(0,len(samples)-dec+1,dec)]
    width=round(rate*.005); hop=round(rate*.002)
    env=[rms(x[i:i+width]) for i in range(0,len(x)-width+1,hop)]
    if not env or max(env)<.0005:
        return {"review":"insufficient_signal"}
    peak=max(range(len(env)),key=env.__getitem__); level=env[peak]
    threshold=max(.00025,level*.1)
    # Allow up to 4 ms of dropout, but do not merge distant events.
    a=b=peak
    for direction in (-1,1):
        pos=peak; last=peak
        while 0<=pos+direction<len(env):
            pos+=direction
            if env[pos]>=threshold: last=pos
            elif abs(pos-last)>2: break
        if direction<0: a=last
        else: b=last
    start=a*hop; end=b*hop+width; center=peak*hop+width//2
    duration=1000*(end-start)/rate
    early=x[center:min(len(x),center+round(rate*.025))]
    tail=x[center+round(rate*.055):center+round(rate*.115)]
    # A missing tail is not evidence of decay.
    ratio=rms(tail)/max(level,1e-12) if len(tail)>=round(rate*.055) else None
    tail_period=periodic(tail,rate)
    early_period=periodic(x[start:min(len(x),start+round(rate*.070))],rate)
    rough=sum((v-u)**2 for u,v in zip(early,early[1:]))/max(sum(v*v for v in early),1e-12)
    start_tick=start*dec*256; end_tick=end*dec*256; peak_tick=center*dec*256
    overlap=[o["origin"] for o in origins if o["start_tick"]<end_tick and o["end_tick"]>start_tick]
    # Conservative, provisional triage. Quiet string attacks and noise may
    # satisfy the same descriptors. Never infer playing intent or a pitch.
    if ratio is None:
        review="boundary_or_tail_unavailable"
    elif duration>150 or ratio>.35:
        review="sustained_or_long"
    elif duration<12:
        review="very_short"
    elif tail_period is not None and tail_period>=.80 and ratio>.08:
        review="ringing_tail"
    else:
        review="compact_transient_context_required"
    return dict(review=review, edge_censored=a==0 or b==len(env)-1, start_tick=start_tick,end_tick=end_tick,peak_tick=peak_tick,
                duration_ms=round(duration,4),peak_rms=round(level,7),
                tail_ratio=None if ratio is None else round(ratio,5),
                early_periodicity=early_period,tail_periodicity=tail_period,
                attack_roughness=round(rough,5),overlapping_origins=overlap,
                peak_inside_origin=any(o["start_tick"]<=peak_tick<o["end_tick"] for o in origins))

def scope():
    return dict(schema=1,gate="G4.1-ghost-investigation",complete_annotations=False,
                human_performance_certified=False,global_sub10_certified=False,
                production_enabled=False,experimental_review_only=True)

def evaluate(exe, baseline):
    old=inspect_base(); new=inspect()
    require(all(baseline.get(k)==v for k,v in baseline_scope().items()) and
            baseline["manifest_sha256"]==sha256(BASELINE) and baseline["evaluated"] is True
            and baseline["complete_annotations"] is False
            and [c["source"] for c in baseline["clips"]]==old,"invalid baseline identity")
    exe_hash=sha256(exe)
    require(exe_hash==baseline["executable_sha256"],"baseline executable mismatch")
    rows=[]
    for c,path in [(c,BASELINE.parent/c["file"]) for c in old]+[(c,MANIFEST.parent/c["file"]) for c in new]:
        if c in old:
            prior=next(r for r in baseline["clips"] if r["source"]==c)
            origins=prior["origins"]; counts=prior["retained_by_kind"]
        else:
            report=native_report(exe.resolve(),path)
            preds,_=extract_predictions(report,c["sample_rate"],c["frames"])
            origins=report["articulation_evidence"]
            counts={k:sum(p["kind"]==k for p in preds) for k in KINDS}
        rows.append(dict(source=c,origins=origins,retained_by_kind=counts,
                         acoustic=describe(pcm(path),origins)))
        require(sha256(path)==c["sha256"],"audio changed")
    require(exe_hash==sha256(exe),"executable changed")
    return dict(**scope(),executable_sha256=exe_hash,manifest_sha256=sha256(MANIFEST),
                baseline_sha256=sha256(BASELINE),clips=rows)

def compare(mac,win):
    sources=inspect_base()+inspect()
    for r in (mac,win):
        require(all(r.get(k)==v for k,v in scope().items()) and
                r["manifest_sha256"]==sha256(MANIFEST) and r["baseline_sha256"]==sha256(BASELINE)
                and [c["source"] for c in r["clips"]]==sources,"invalid report identity")
    require(mac["executable_sha256"]!=win["executable_sha256"],"same executable")
    differences=[]
    for a,b in zip(mac["clips"],win["clips"]):
        ident=a["source"]["id"]
        # Acoustic features depend only on original PCM, not detector choices.
        keys=set(a["acoustic"])|set(b["acoustic"])
        for k in sorted(keys):
            x,y=a["acoustic"].get(k),b["acoustic"].get(k)
            if isinstance(x,float) and isinstance(y,float):
                same=abs(x-y)<=1e-5
            else:
                same=x==y
            if not same: differences.append(ident+": "+k)
        if a["retained_by_kind"]!=b["retained_by_kind"]:
            differences.append(ident+": native retained counts")
        if [(o["pitch"],o["kind"],o["reason"]) for o in a["origins"]] != [(o["pitch"],o["kind"],o["reason"]) for o in b["origins"]]:
            differences.append(ident+": origin identity")
    return dict(**scope(),cross_platform_concordant=not differences,differences=differences,
                manifest_sha256=sha256(MANIFEST),baseline_sha256=sha256(BASELINE),
                mac_clips=mac["clips"],windows_clips=win["clips"])

def self_test():
    old=inspect_base(); new=inspect()
    require(describe([0.]*4410,[])["review"]=="insufficient_signal","silence")
    reviews=Counter()
    for c in old+new:
        path=(BASELINE if c in old else MANIFEST).parent/c["file"]
        desc=describe(pcm(path),[])
        reviews[desc["review"]]+=1
        if desc["review"]=="insufficient_signal":
            print(c["id"],"insufficient_signal (abstention)")
            continue
        require(desc["start_tick"]<=desc["peak_tick"]<desc["end_tick"],"invalid signal window")
        print(c["id"],desc["review"],desc["duration_ms"],desc["tail_ratio"],desc["early_periodicity"],desc["tail_periodicity"],"edge_censored="+str(desc["edge_censored"]))
        fake=[dict(origin=1,start_tick=0,end_tick=c["frames"]*256)]
        inside=describe(pcm(path),fake)
        require(inside["peak_inside_origin"] and inside["overlapping_origins"]==[1]
                and all(inside[k]==v for k,v in desc.items() if k not in ("overlapping_origins","peak_inside_origin")),
                "origin changes acoustic evidence")
    require(reviews=={"sustained_or_long":5,"ringing_tail":1,"compact_transient_context_required":4,
                      "very_short":2,"insufficient_signal":1},"changed exploratory PCM outcomes")
    # Test the comparison's identity and discrepancy logic using invented
    # native summaries only. These are not measurements of detection.
    import copy
    rows=[dict(source=c,origins=[],retained_by_kind={k:0 for k in KINDS},
               acoustic={"review":"insufficient_signal"}) for c in old+new]
    mac=dict(**scope(),executable_sha256="a"*64,manifest_sha256=sha256(MANIFEST),
             baseline_sha256=sha256(BASELINE),clips=rows)
    win=copy.deepcopy(mac); win["executable_sha256"]="b"*64
    require(compare(mac,win)["cross_platform_concordant"],"same report comparison")
    win["clips"][0]["acoustic"]["review"]="very_short"
    require(not compare(mac,win)["cross_platform_concordant"],"difference ignored")
    win["manifest_sha256"]="f"*64
    try:
        compare(mac,win)
    except ValueError:
        pass
    else:
        raise AssertionError("incorrect manifest accepted")
    print("G4.1 real recorded PCM diagnostics PASS; no native recognition or human qualification measured locally")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test",action="store_true")
    p.add_argument("--exe",type=Path); p.add_argument("--baseline",type=Path)
    p.add_argument("--compare",nargs=2,type=Path); p.add_argument("--report",type=Path)
    a=p.parse_args()
    if a.self_test: self_test(); return
    require(a.report is not None and bool(a.exe)==bool(a.baseline) and bool(a.exe)!=bool(a.compare),"choose evaluation or comparison")
    a.report.unlink(missing_ok=True)
    read=lambda path:json.loads(path.read_text(encoding="utf-8"))
    result=evaluate(a.exe,read(a.baseline)) if a.exe else compare(*(read(p) for p in a.compare))
    a.report.parent.mkdir(parents=True,exist_ok=True)
    a.report.write_text(json.dumps(result,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("G4.1 ghost investigation: diagnostic only")

if __name__=="__main__": main()
