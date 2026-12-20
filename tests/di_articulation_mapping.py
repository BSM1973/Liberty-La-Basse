"""G4.3 offline articulation profiles. No vendor mappings or physical claims."""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import re
import tempfile

import di_midi_expression as midi
from di_articulation_qualification import require

SCHEMA=1
ID=re.compile(r"[a-z0-9][a-z0-9_-]{0,47}")
MAX_JSON=16*1024*1024


def canonical(obj):
    return (json.dumps(obj,ensure_ascii=False,sort_keys=True,indent=2,allow_nan=False)+"\n").encode("utf-8")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def read(path):
    require(path.is_file() and path.stat().st_size<=MAX_JSON,"JSON missing or too large")
    raw=path.read_bytes()
    def unique(pairs):
        result={}
        for k,v in pairs:
            require(k not in result,"duplicate JSON key: "+k)
            result[k]=v
        return result
    return json.loads(raw.decode("utf-8-sig"),object_pairs_hook=unique,
                      parse_constant=lambda x:(_ for _ in ()).throw(ValueError("nonfinite JSON: "+x))),raw


def identifier(value):
    return isinstance(value,str) and ID.fullmatch(value) is not None


def label(value):
    return isinstance(value,str) and 1<=len(value)<=120 and value==value.strip() and all(c.isprintable() for c in value)


def template():
    return dict(schema=SCHEMA,id="generic-bass",revision=1,name="Basse MIDI générique",
                manufacturer="Non spécifié",instrument="Non spécifié",profile_status="user_configured_unverified",
                transport=dict(bpm=120,channel=1,velocity_percent=100,percussion_channel=10,
                               percussion_velocity=48,bend_range_semitones=2),
                normal_keyswitch=None,switches={},mapping={},percussion={},
                conflict_mode="abstain",priority=[])


def compile_profile(p):
    require(isinstance(p,dict) and set(p)==set(template()),"profile fields/schema mismatch")
    require(type(p["schema"]) is int and p["schema"]==SCHEMA and identifier(p["id"])
            and midi.integer(p["revision"],1,999999),"invalid profile identity")
    require(all(label(p[k]) for k in ("name","manufacturer","instrument")) and
            p["profile_status"]=="user_configured_unverified","invalid profile metadata/status")
    t=p["transport"]
    require(isinstance(t,dict) and set(t)==set(template()["transport"]),"invalid transport fields")
    switches,mapping,perc=p["switches"],p["mapping"],p["percussion"]
    require(isinstance(switches,dict) and len(switches)<=len(midi.PITCHED)
            and all(identifier(k) and midi.integer(v,0,127) for k,v in switches.items())
            and len(set(switches.values()))==len(switches),"invalid named keyswitches")
    require(isinstance(mapping,dict) and set(mapping)<=midi.PITCHED
            and all(isinstance(v,str) and v in switches for v in mapping.values())
            and set(mapping.values())==set(switches),"unknown/unused switch; illegal pitched mapping")
    require(isinstance(perc,dict) and set(perc)<=midi.UNPITCHED,"invalid percussion classes")
    keys={k:switches[v] for k,v in mapping.items()}
    mode,priority=p["conflict_mode"],p["priority"]
    require(mode in ("abstain","explicit_priority") and isinstance(priority,list)
            and all(isinstance(k,str) for k in priority),"invalid conflict policy")
    require((mode=="abstain" and priority==[]) or (mode=="explicit_priority" and bool(keys)
            and len(priority)==len(keys) and set(priority)==set(keys)),"priority must rank every mapped pitched class once")
    settings=dict(t,keyswitches=keys,normal_keyswitch=p["normal_keyswitch"],percussion_notes=perc)
    # A shared note is allowed only via one named target, not two accidentally identical keys.
    shared=len(keys)!=len(set(keys.values()))
    midi.profile_check(settings,[],allow_shared=shared)
    return settings,dict(shared_keyswitches=shared,priority=priority,manual={})


def prepare_overrides(o,report_raw):
    require(isinstance(o,dict) and set(o)=={"schema","report_sha256","manual","bends"}
            and type(o["schema"]) is int and o["schema"]==1 and o["report_sha256"]==sha(report_raw),
            "override is not bound to this exact report")
    require(isinstance(o["manual"],list) and len(o["manual"])<=1024 and isinstance(o["bends"],list),
            "invalid manual overrides")
    manual={}
    for row in o["manual"]:
        require(isinstance(row,dict) and set(row)=={"origin","kind"} and
                midi.integer(row["origin"],1,1024) and row["origin"] not in manual
                and isinstance(row["kind"],str) and row["kind"] in midi.PITCHED|{"normal"},
                "duplicate/unknown manual override")
        manual[row["origin"]]=row["kind"]
    return manual,o["bends"]


def mapped_export(report,report_raw,p,overrides=None,experimental=False,note_adjustments=None):
    settings,policy=compile_profile(p)
    if overrides is not None:
        manual,bends=prepare_overrides(overrides,report_raw)
        settings["bends"]=bends
        policy["manual"]=manual
    require(experimental or not(settings["keyswitches"] or settings["percussion_notes"] or policy["manual"]),
            "profile sends articulation messages; explicit experimental opt-in required")
    tempo,events,audit=midi.render(report,settings,experimental,policy if experimental else None,note_adjustments)
    data=midi.smf(tempo,events)
    audit.update(mapping_schema=SCHEMA,profile_id=p["id"],profile_revision=p["revision"],
                 profile_status=p["profile_status"],profile_sha256=sha(canonical(p)),
                 report_sha256=sha(report_raw),override_sha256=sha(canonical(overrides)) if overrides is not None else None,
                 midi_sha256=sha(data),physical_compatibility_verified=False)
    return data,audit


def save_profile(folder,p):
    compile_profile(p)
    folder.mkdir(parents=True,exist_ok=True)
    path=folder/(p["id"]+"-r"+str(p["revision"])+".json")
    # Exclusive publication: revisions cannot silently replace earlier configurations.
    midi.write_exclusive(path,canonical(p))
    return path


def list_profiles(folder):
    require(folder.is_dir(),"profile directory required")
    results=[]
    for path in sorted(folder.glob("*.json")):
        try:
            require(not path.is_symlink(),"profile symlink not supported")
            p,_=read(path);compile_profile(p)
            require(path.name==p["id"]+"-r"+str(p["revision"])+".json","profile filename mismatch")
            results.append(dict(file=path.name,id=p["id"],revision=p["revision"],
                                name=p["name"],instrument=p["instrument"],sha256=sha(canonical(p))))
        except (ValueError,OSError,TypeError):
            results.append(dict(file=path.name,status="invalid_profile"))
    return results


def fake_report():
    # Generated report structure exercises mapping collisions, NOT acoustic accuracy.
    sr=48000;S=sr*256
    n=lambda a,b,p,o,kind:dict(start_tick=a,end_tick=b,pitch=p,velocity=90,origin=o,ambiguous=False,kind=kind)
    notes=[n(0,S,40,1,"no_vibrato_evidence"),n(S,2*S,42,2,"vibrato")]
    r=dict(sample_rate=sr,timeline_ticks_per_sample=256,timeline_duration_ticks=3*S,timeline_notes=copy.deepcopy(notes),
           timing_experiment_notes=[dict(pitch=n["pitch"],velocity=n["velocity"],
               start_ms=n["start_tick"]*1000/S,end_ms=n["end_tick"]*1000/S) for n in notes],
           articulation_evidence=notes,slide_evidence=[],reattack_evidence=[],
           legato_evidence=[dict(kind="ascending_link",first_origin=1,last_origin=2,start_tick=S//2,
                                 end_tick=S+S//2,boundary_tick=S)],
           unpitched_evidence=[dict(kind="ghost_like",previous_origin=2,next_origin=0,
                                    start_tick=2*S,end_tick=3*S,peak_tick=5*S//2)],
           fusion_evidence_incomplete=False,fusion_evidence_strength_calibrated=False)
    for k in ("articulation_evidence","slide_evidence","reattack_evidence","legato_evidence","unpitched_evidence","fusion_evidence"):
        r[k+"_status"]="mono_offline"
        if k not in ("articulation_evidence","fusion_evidence"):r[k+"_truncated"]=False
    def row(kind,detector,index,a,b,start,end,event,strength):
        return dict(kind=kind,detector=detector,source_index=index,first_origin=a,last_origin=b,
                    start_tick=start,end_tick=end,event_tick=event,strength=strength,reason="retained",retained=True)
    r["fusion_evidence"]=[row("vibrato","vibrato",1,2,2,S,2*S,0,100),
                          row("link_up","legato",0,1,2,S//2,S+S//2,S,50),
                          row("ghost_like","unpitched",0,2,0,2*S,3*S,5*S//2,80)]
    return r


def self_test():
    r=fake_report();raw=canonical(r);before=sha(raw)
    p=template()
    plain,a=mapped_export(r,raw,p)
    assert a["exported_notes"]==2 and a["mapped_articulations"]==[]
    p.update(normal_keyswitch=10,switches={"vibrato":11,"legato":12},
             mapping={"vibrato":"vibrato","link_up":"legato"},percussion={"ghost_like":36})
    def reject(f):
        try:f()
        except (ValueError,TypeError,FileExistsError):return
        raise AssertionError("invalid input accepted")
    reject(lambda:mapped_export(r,raw,p))
    out,a=mapped_export(r,raw,p,experimental=True)
    assert a["mapping_decisions"][0]["reason"]=="keyswitch_conflict"
    assert a["mapped_articulations"]==[["ghost_like",5*48000*256//2]]
    p.update(conflict_mode="explicit_priority",priority=["link_up","vibrato"])
    out2,a=mapped_export(r,raw,p,experimental=True)
    assert ["link_up",2] in a["mapped_articulations"] and out2!=out
    # Lower heuristic strength does not reduce a user-defined priority.
    o=dict(schema=1,report_sha256=sha(raw),manual=[dict(origin=2,kind="vibrato")],bends=[])
    out3,a=mapped_export(r,raw,p,o,True)
    assert a["manual_articulations"]==[["vibrato",2]] and ["vibrato",2] not in a["mapped_articulations"]
    assert out3!=out2
    o["manual"][0]["kind"]="normal"
    _,a=mapped_export(r,raw,p,o,True)
    assert a["mapping_decisions"][0]["chosen"] is None
    o["report_sha256"]="0"*64;reject(lambda:mapped_export(r,raw,p,o,True))
    p.update(conflict_mode="abstain",priority=[],switches={"combined":11},
             mapping={"vibrato":"combined","link_up":"combined"})
    _,a=mapped_export(r,raw,p,experimental=True)
    assert a["mapping_decisions"][0]["reason"]=="explicit_shared_switch"
    q=copy.deepcopy(p);q["normal_keyswitch"]=11;reject(lambda:compile_profile(q))
    q=copy.deepcopy(p);q["switches"]["combined"]=40;reject(lambda:mapped_export(r,raw,q,experimental=True))
    q=copy.deepcopy(p);q["mapping"]["ghost_like"]="combined";reject(lambda:compile_profile(q))
    q=copy.deepcopy(p);q["profile_status"]="certified";reject(lambda:compile_profile(q))
    assert sha(canonical(r))==before
    with tempfile.TemporaryDirectory() as tmp:
        folder=Path(tmp)
        f=save_profile(folder,p)
        loaded,_=read(f)
        assert loaded==p and list_profiles(folder)[0]["sha256"]==sha(canonical(p))
        reject(lambda:save_profile(folder,p))
        p["revision"]=2;save_profile(folder,p)
        assert len(list_profiles(folder))==2
        bad=folder/"bad.json";bad.write_text('{"schema":1,"schema":2}',encoding="utf-8")
        assert list_profiles(folder)[0]["status"]=="invalid_profile"
    print("G4.3 mapping profiles/priority/manual/persistence PASS; generated report logic only")


def native_smoke(exe,folder):
    from di_resolution_stress import make_fixture
    folder.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        path=Path(tmp)/"vibrato.wav"
        make_fixture(path,48000,[(None,150,""),(45,1200,"vibrato"),(None,80,""),(52,200,""),(None,150,"")])
        r=midi.native_report(exe.resolve(),path);raw=canonical(r)
        p=template();p.update(normal_keyswitch=10,switches={"vib":11},mapping={"vibrato":"vib"})
        # The profile is saved and reloaded before the actual native export.
        saved=save_profile(Path(tmp)/"profiles",p);p,_=read(saved)
        data,a=mapped_export(r,raw,p,experimental=True)
        require(any(k=="vibrato" for k,_ in a["mapped_articulations"]),"native mapping missing")
        origin=next(o for k,o in a["mapped_articulations"] if k=="vibrato")
        correction=dict(schema=1,report_sha256=sha(raw),manual=[dict(origin=origin,kind="normal")],bends=[])
        corrected,b=mapped_export(r,raw,p,correction,True)
        require(corrected!=data and b["exported_notes"]==a["exported_notes"] and
                b["manual_articulations"]==[["normal",origin]],"manual override failed")
        for name,value in (("profile.json",canonical(p)),("mapped.mid",data),("mapped.json",canonical(a)),
                           ("override.mid",corrected),("override.json",canonical(b))):
            (folder/name).write_bytes(value)
    print("G4.3 generated native mapping bridge PASS; no physical qualification")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    action=parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--self-test",action="store_true")
    action.add_argument("--native-smoke",type=Path)
    action.add_argument("--init-profile",type=Path)
    action.add_argument("--validate-profile",type=Path)
    action.add_argument("--save-profile",type=Path)
    action.add_argument("--list-profiles",type=Path)
    action.add_argument("--native-report",type=Path)
    parser.add_argument("--registry",type=Path)
    parser.add_argument("--profile",type=Path)
    parser.add_argument("--overrides",type=Path)
    parser.add_argument("--experimental-articulations",action="store_true")
    parser.add_argument("--midi",type=Path)
    parser.add_argument("--audit",type=Path)
    parser.add_argument("--out",type=Path)
    a=parser.parse_args()
    if a.self_test:self_test();return
    if a.native_smoke:
        require(a.out,"--out required");native_smoke(a.native_smoke,a.out);return
    if a.init_profile:
        midi.write_exclusive(a.init_profile,canonical(template()));return
    if a.validate_profile:
        p,_=read(a.validate_profile);compile_profile(p);print(sha(canonical(p)));return
    if a.save_profile:
        require(a.registry,"--registry required");p,_=read(a.save_profile);print(save_profile(a.registry,p));return
    if a.list_profiles:
        print(json.dumps(list_profiles(a.list_profiles),ensure_ascii=True,indent=2));return
    require(a.profile and a.midi and a.audit,"--profile, --midi and --audit required")
    require(a.midi.suffix.lower()==".mid" and a.audit.suffix.lower()==".json" and
            not a.midi.exists() and not a.audit.exists(),"new .mid and .json output paths required")
    p,_=read(a.profile);r,raw=read(a.native_report)
    o=read(a.overrides)[0] if a.overrides else None
    data,audit=mapped_export(r,raw,p,o,a.experimental_articulations)
    midi.write_exclusive(a.midi,data)
    try:midi.write_exclusive(a.audit,canonical(audit))
    except Exception:a.midi.unlink();raise
    print("Offline experimental mapping export complete")


if __name__=="__main__":
    main()
