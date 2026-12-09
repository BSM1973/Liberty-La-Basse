"""Local QA for authorized, independently annotated, performed bass DI phrases.

No audio is downloaded or embedded. See docs/qa-sub10-absolute-precision.md
for schema 2 and the local-only manifest template.
All timestamps are milliseconds relative to the original audio.
"""
import argparse
import hashlib
import json
import math
import re
import statistics
import platform
import io
import wave
from pathlib import Path
from di_benchmark import match, measure, require, validate_notes
from di_resolution_stress import dense_analyse

RATES=(44100,48000,96000,192000)
TECHNIQUES=("fingerstyle","pick","slap","pop","reattack","slide","legato","vibrato","ghost","dead_note","silence","mixed")
MODES=("recovery","timing_experiment")

def validate_manifest(data, synthetic=False):
    require(data.get("schema")==2,"performed DI manifest schema 2 required")
    clips=data.get("clips")
    require(isinstance(clips,list) and clips,"no authorized performed clips")
    ids=set(); hashes=set(); splits={}
    for c in clips:
        for field in ("id","audio","performer","session","instrument","annotation_method","rights"):
            require(isinstance(c.get(field),str) and bool(c[field].strip()),"missing "+field)
        for field in ("id","performer","session","instrument"):
            require(re.fullmatch(r"[A-Za-z0-9_-]{1,80}",c[field]) is not None,"use pseudonymous identifiers: "+field)
        require(c["id"] not in ids,"duplicate clip ID"); ids.add(c["id"])
        digest=c.get("sha256","")
        require(isinstance(digest,str) and re.fullmatch(r"[0-9a-fA-F]{64}",digest) is not None,"invalid audio SHA256")
        digest=digest.lower()
        require(digest not in hashes,"duplicate audio hash"); hashes.add(digest)
        if synthetic:
            require(c.get("source_type")=="synthetic_smoke" and c.get("permission")=="generated_test_fixture","synthetic fixture required")
        else:
            require(c.get("source_type")=="performed_di" and c.get("permission")=="commercial_evaluation_authorized","explicit performed DI authorization required")
        require(c.get("split") in ("development","heldout"),"invalid split")
        for key in (("performer",c["performer"]),("session",c["session"])):
            require(splits.setdefault(key,c["split"])==c["split"],"performer/session leakage across splits")
        require(type(c.get("strings")) is int and c["strings"] in (4,5,6),"invalid string count")
        require(type(c.get("sample_rate")) is int and c["sample_rate"] in RATES,"unsupported declared sample rate")
        tags=c.get("techniques")
        require(isinstance(tags,list) and tags and all(t in TECHNIQUES for t in tags) and len(set(tags))==len(tags),"invalid technique tags")
        u=c.get("annotation_uncertainty_ms")
        require(type(u) in (int,float) and math.isfinite(u) and u>=0,"annotation uncertainty")
        require(c.get("annotation_independent") is True,"independent annotation declaration required")
    return clips

def inspect_pcm(source, declared_rate):
    """Read the actual WAV header and payload; no conversion or resampling."""
    with wave.open(source, "rb") as wav:
        require(wav.getnchannels()==1,"performed DI must be mono")
        require(wav.getcomptype()=="NONE" and wav.getsampwidth() in (2,3,4),"16/24/32-bit integer PCM required")
        require(wav.getframerate()==declared_rate,"WAV sample rate differs from manifest")
        frames=wav.getnframes()
        require(frames>0,"empty WAV")
        remaining=frames
        while remaining:
            count=min(remaining,65536)
            require(len(wav.readframes(count))==count*wav.getsampwidth(),"truncated WAV payload")
            remaining-=count
        return dict(frames=frames, sample_width_bytes=wav.getsampwidth(), duration_ms=1000*frames/declared_rate)

def timing_details(ref,pred,uncertainty):
    pairs=match(ref,pred,lambda r,p:r["pitch"]==p["pitch"] and abs(r["start_ms"]-p["start_ms"])<=50)
    errors=[dict(reference_index=i,prediction_index=j,pitch=ref[i]["pitch"],
                 onset_error_ms=pred[j]["start_ms"]-ref[i]["start_ms"],
                 offset_error_ms=pred[j]["end_ms"]-ref[i]["end_ms"]) for i,j in pairs]
    absolute=[abs(e["onset_error_ms"]) for e in errors]
    # Independent one-to-one matching at each uncertainty-adjusted tolerance.
    # The 50-ms diagnostic assignment must not determine these counts.
    robust=match(ref,pred,lambda r,p:r["pitch"]==p["pitch"] and abs(r["start_ms"]-p["start_ms"])+uncertainty<=10)
    possible=match(ref,pred,lambda r,p:r["pitch"]==p["pitch"] and abs(r["start_ms"]-p["start_ms"])<=10+uncertainty)
    return dict(matched_within_50_ms=len(pairs),signed_errors=errors,
                onset_bias_ms=statistics.mean(e["onset_error_ms"] for e in errors) if errors else None,
                onset_max_abs_ms=max(absolute) if absolute else None,
                robust_within_10_ms=len(robust),
                possibly_within_10_ms=len(possible),
                unmatched_reference=len(ref)-len(pairs),unmatched_prediction=len(pred)-len(pairs))

def evaluate(ref, pred, unpitched, duration, uncertainty=0):
    validate_notes(ref,duration,True)
    validate_notes(pred,duration)
    for i in unpitched:
        require(i["kind"] in ("ghost","dead_note","noise","silence"),"unpitched label")
        a,b=i["start_ms"],i["end_ms"]
        require(math.isfinite(a) and math.isfinite(b) and 0<=a<b<=duration,"invalid unpitched interval")
        require(not any(n["start_ms"]<b and n["end_ms"]>a for n in ref),"unpitched reference overlaps pitched note")
    return dict(timing={str(t):measure(ref,pred,t) for t in (10,20,35,50)},
                timing_details=timing_details(ref,pred,uncertainty),
                pitched_onsets_in_unpitched_intervals=sum(any(i["start_ms"]<=n["start_ms"]<i["end_ms"] for i in unpitched) for n in pred))

def self_test():
    ref=[dict(start_ms=100,end_ms=180,pitch=40)]
    pred=[dict(start_ms=115,end_ms=185,pitch=40),dict(start_ms=220,end_ms=240,pitch=43)]
    result=evaluate(ref,pred,[dict(start_ms=210,end_ms=250,kind="ghost")],300)
    require(result["timing"]["10"]["true_positive"]==0 and result["timing"]["20"]["true_positive"]==1,"timing evaluator self test")
    require(result["pitched_onsets_in_unpitched_intervals"]==1,"unpitched evaluator self test")
    require(timing_details(ref,pred,5)["possibly_within_10_ms"]==1,"uncertainty boundary")
    require(timing_details(ref,pred,5)["robust_within_10_ms"]==0,"uncertainty false certification")
    # Repeated pitch: a broad-window assignment can displace an otherwise exact match.
    repeated_ref=[dict(start_ms=100,end_ms=110,pitch=40),dict(start_ms=125,end_ms=135,pitch=40)]
    repeated_pred=[dict(start_ms=100,end_ms=110,pitch=40),dict(start_ms=125,end_ms=135,pitch=40)]
    require(timing_details(repeated_ref,repeated_pred,0)["robust_within_10_ms"]==2,"independent tight matching")
    far=[dict(start_ms=155,end_ms=165,pitch=40)]
    require(timing_details(ref,far,45)["possibly_within_10_ms"]==1,"possible match beyond diagnostic window")
    require(timing_details(ref,pred,11)["robust_within_10_ms"]==0,"uncertainty exceeds tolerance")
    # Header/payload fixtures only; not performed recordings.
    for channels,rate,accepted in ((1,48000,True),(2,48000,False),(1,44100,False)):
        fixture=io.BytesIO()
        with wave.open(fixture,"wb") as w:
            w.setparams((channels,2,rate,0,"NONE","not compressed"))
            w.writeframes(b"\x00"*(channels*2*48))
        fixture.seek(0)
        try:
            metadata=inspect_pcm(fixture,48000)
        except ValueError:
            require(not accepted,"valid WAV rejected")
        else:
            require(accepted and metadata["frames"]==48,"invalid WAV accepted")
    clip=dict(id="take1",audio="take1.wav",performer="p1",session="s1",instrument="b1",
              rights="authorization-ref",sha256="a"*64,source_type="performed_di",
              permission="commercial_evaluation_authorized",split="development",strings=4,
              sample_rate=48000,techniques=["fingerstyle"],annotation_method="manual",
              annotation_uncertainty_ms=5,annotation_independent=True)
    require(len(validate_manifest(dict(schema=2,clips=[clip])))==1,"manifest valid")
    for bad in (dict(clip,id="take2",split="heldout",sha256="b"*64),
                dict(clip,id="take2"),dict(clip,id="take2",sha256="b"*64,permission="unknown")):
        try:
            validate_manifest(dict(schema=2,clips=[clip,bad]))
        except ValueError:
            pass
        else:
            raise AssertionError("invalid manifest accepted")
    # Temporary synthetic WAV exercises intake only, not musical recognition.
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        folder=Path(tmp); audio=folder/"take.wav"
        with wave.open(str(audio),"wb") as w:
            w.setparams((1,2,48000,0,"NONE","not compressed"))
            w.writeframes(b"\x00"*4800*2)
        sample=dict(clip,audio=audio.name,sha256=hashlib.sha256(audio.read_bytes()).hexdigest(),
                    notes=[],unpitched_intervals=[dict(start_ms=0,end_ms=100,kind="silence")])
        manifest=folder/"manifest.json"
        manifest.write_text(json.dumps(dict(schema=2,clips=[sample])),encoding="utf-8")
        coverage=preflight_corpus(manifest)
        require(coverage["development"]["clips"]==1 and coverage["heldout"]["clips"]==0,"coverage counts")
        require(coverage["heldout"]["missing_rates"]==list(RATES),"missing heldout rates")
        sample["sha256"]="b"*64
        manifest.write_text(json.dumps(dict(schema=2,clips=[sample])),encoding="utf-8")
        try:
            preflight_corpus(manifest)
        except ValueError as exc:
            require(str(exc)=="audio hash mismatch","unexpected failure in hash rejection test")
        else:
            raise AssertionError("incorrect audio hash accepted")
    # Synthetic file identities only; do not certify candidate provenance.
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        folder=Path(tmp); manifest=folder/"manifest.json"; exe=folder/"fixture.bin"
        manifest.write_bytes(b"{}"); exe.write_bytes(b"fixture")
        first=evidence_identity(manifest,exe,"a"*40)
        require(first["candidate_commit_declared"]=="a"*40,"candidate identity")
        require(first["manifest_sha256"]==hashlib.sha256(b"{}").hexdigest(),"manifest hash")
        exe.write_bytes(b"changed")
        require(evidence_identity(manifest,exe,"a"*40)["executable_sha256"]!=first["executable_sha256"],"executable identity changed")
        try:
            evidence_identity(manifest,exe,"short")
        except ValueError as exc:
            require(str(exc)=="full lowercase candidate commit SHA required","unexpected SHA rejection")
        else:
            raise AssertionError("short candidate SHA accepted")
    print("REAL DI EVALUATOR SELF TEST PASS; NO PERFORMED AUDIO MEASURED")

def preflight_corpus(manifest, synthetic=False):
    root=manifest.resolve().parent
    clips=validate_manifest(json.loads(manifest.read_text(encoding="utf-8")),synthetic)
    counts={s:{"clips":0,"notes":0,"performers":set(),"rates":set(),"techniques":set()} for s in ("development","heldout")}
    for clip in clips:
        path=(root/clip["audio"]).resolve()
        require(path.is_relative_to(root) and path.is_file(),"local authorized audio required")
        require(hashlib.sha256(path.read_bytes()).hexdigest()==clip["sha256"].lower(),"audio hash mismatch")
        pcm=inspect_pcm(str(path),clip["sample_rate"])
        notes=clip["notes"]; unpitched=clip.get("unpitched_intervals",[])
        require(bool(notes or unpitched),"empty annotations")
        evaluate(notes,[],unpitched,pcm["duration_ms"],clip["annotation_uncertainty_ms"])
        row=counts[clip["split"]]
        row["clips"]+=1; row["notes"]+=len(notes)
        row["performers"].add(clip["performer"]); row["rates"].add(clip["sample_rate"])
        row["techniques"].update(clip["techniques"])
    return {s:dict(clips=r["clips"],notes=r["notes"],performers=len(r["performers"]),
                   missing_rates=sorted(set(RATES)-r["rates"]),missing_techniques=sorted(set(TECHNIQUES)-r["techniques"]))
            for s,r in counts.items()}

def evidence_identity(manifest, exe, candidate_sha):
    require(isinstance(candidate_sha,str) and re.fullmatch(r"[0-9a-f]{40}",candidate_sha) is not None,
            "full lowercase candidate commit SHA required")
    require(exe.is_file(),"native executable required")
    return dict(candidate_commit_declared=candidate_sha,
                manifest_sha256=hashlib.sha256(manifest.read_bytes()).hexdigest(),
                executable_sha256=hashlib.sha256(exe.read_bytes()).hexdigest(),
                platform=platform.system(),machine=platform.machine(),
                python_version=platform.python_version())

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test",action="store_true")
    parser.add_argument("--synthetic-smoke",action="store_true",help="Generated fixture only; never performed evidence")
    parser.add_argument("--validate-only",action="store_true",help="Local corpus preflight; no engine evaluation")
    parser.add_argument("--exe",type=Path)
    parser.add_argument("--manifest",type=Path)
    parser.add_argument("--report",type=Path)
    parser.add_argument("--candidate-sha",help="Full Git commit SHA of the candidate built by the operator")
    args=parser.parse_args()
    if args.self_test:
        self_test()
        return
    if args.validate_only:
        require(args.manifest is not None,"manifest required")
        print(json.dumps(dict(status="SYNTHETIC_INTAKE_ONLY" if args.synthetic_smoke else "INTAKE_CHECK_ONLY_NOT_CERTIFIED",coverage=preflight_corpus(args.manifest,args.synthetic_smoke)),allow_nan=False))
        return
    require(all((args.exe,args.manifest,args.report)),"exe, manifest and report required")
    identity=evidence_identity(args.manifest,args.exe,args.candidate_sha)
    root=args.manifest.resolve().parent
    clips=validate_manifest(json.loads(args.manifest.read_text(encoding="utf-8")),args.synthetic_smoke)
    require(args.report.resolve()!=args.manifest.resolve(),"report must not overwrite manifest")
    require(args.report.resolve()!=args.exe.resolve(),"report must not overwrite executable")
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
        require(args.report.resolve()!=path,"report must not overwrite audio")
        pcm=inspect_pcm(str(path),clip["sample_rate"])
        native=dense_analyse(args.exe.resolve(),path,8)
        require(native["sample_rate"]==clip["sample_rate"],"native sample rate differs from manifest")
        require(abs(native["duration_ms"]-pcm["duration_ms"])<=1,"native analysis duration differs from original WAV")
        duration=native["duration_ms"]
        ref=clip["notes"];unpitched=clip.get("unpitched_intervals",[])
        require(bool(ref or unpitched),"empty annotations")
        modes={"recovery":native["short_recovery_notes"]}
        require("timing_experiment_notes" in native,"absolute timing candidate missing")
        modes["timing_experiment"]=native["timing_experiment_notes"]
        require([(n["pitch"],n["velocity"]) for n in modes["recovery"]]==[(n["pitch"],n["velocity"]) for n in modes["timing_experiment"]],"candidate changed note identity")
        rows.append(dict(id=clip["id"],performer=clip["performer"],session=clip["session"],instrument=clip["instrument"],
                         split=clip["split"],strings=clip["strings"],sample_rate=clip["sample_rate"],techniques=clip["techniques"],
                         annotation_method=clip["annotation_method"],annotation_uncertainty_ms=uncertainty,
                         sha256=clip["sha256"],duration_ms=duration,pcm=pcm,
                         modes={k:evaluate(ref,v,unpitched,duration,uncertainty) for k,v in modes.items()}))
    totals={mode:{str(t):{key:sum(row["modes"][mode]["timing"][str(t)][key] for row in rows) for key in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")} for t in (10,20,35,50)} for mode in ("recovery","timing_experiment")}
    def group(group_rows):
        if not group_rows:
            return dict(clips=0,status="NOT_TESTED")
        return dict(clips=len(group_rows),status="MEASURED_NOT_CERTIFIED",
                    uncertainty_bounds={m:{k:sum(r["modes"][m]["timing_details"][k] for r in group_rows)
                    for k in ("robust_within_10_ms","possibly_within_10_ms","unmatched_reference","unmatched_prediction")} for m in MODES},
                    unpitched_onsets={m:sum(r["modes"][m]["pitched_onsets_in_unpitched_intervals"] for r in group_rows) for m in MODES},
                    modes={m:{str(t):{k:sum(r["modes"][m]["timing"][str(t)][k] for r in group_rows)
                    for k in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")}
                    for t in (10,20,35,50)} for m in MODES})
    require(evidence_identity(args.manifest,args.exe,args.candidate_sha)==identity,"evaluation inputs changed during run")
    report=dict(status="SYNTHETIC_NATIVE_SMOKE_NOT_PERFORMED" if args.synthetic_smoke else "PERFORMED_DI_MEASURED_NOT_CERTIFIED",identity=identity,clips=rows,totals=totals,
                by_split={s:group([r for r in rows if r["split"]==s]) for s in ("development","heldout")},
                heldout_by_rate={str(rate):group([r for r in rows if r["split"]=="heldout" and r["sample_rate"]==rate]) for rate in RATES},
                heldout_by_technique={t:group([r for r in rows if r["split"]=="heldout" and t in r["techniques"]]) for t in TECHNIQUES},
                note="Manifest metadata is supplied by the operator. Rights and annotation accuracy need independent review; no universal certification is implied.")
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("DI_PERFORMED_LOCAL_REPORT_WRITTEN; clips:",len(rows),"; NOT CERTIFIED")

if __name__=="__main__":
    main()
