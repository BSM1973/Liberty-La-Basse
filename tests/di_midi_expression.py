"""G4.2 offline experimental Standard MIDI File renderer; no live MIDI/DSP changes.

Only source notes and explicitly enabled, validated fusion mappings are used.
Pitch contours are user-authored cents, never reconstructed from heuristic summaries.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import tempfile

from di_articulation_qualification import RATES, KINDS, extract_predictions, native_report, require

PPQ = 9600
PITCHED = set(KINDS) - {"ghost_like", "dead_like", "percussive_candidate"}
UNPITCHED = set(KINDS) - PITCHED


def integer(x, low, high):
    return type(x) is int and low <= x <= high


def rounded(n, d):
    return (2*n+d)//(2*d)


def note_rows(report):
    rate, duration = report.get("sample_rate"), report.get("timeline_duration_ticks")
    require(rate in RATES and type(rate) is int and integer(duration,256,rate*30*256)
            and duration%256==0 and report.get("timeline_ticks_per_sample")==256,
            "unsupported native timeline")
    # The G3 fusion origin IDs belong to timingTrial, NOT the earlier
    # timeline_notes. Use the exact integer origin table for both modes.
    bound=report.get("articulation_evidence_status")=="mono_offline"
    notes=report.get("articulation_evidence" if bound else "timeline_notes")
    require(isinstance(notes,list) and len(notes)<=1024,"invalid note list")
    last=0
    for i,n in enumerate(notes,1):
        require(n.get("origin")==i and type(n.get("origin")) is int
                and integer(n.get("start_tick"),last,duration-1)
                and integer(n.get("end_tick"),n["start_tick"]+1,duration)
                and integer(n.get("pitch"),0,127) and integer(n.get("velocity"),1,127)
                and type(n.get("ambiguous")) is bool,"invalid source note")
        last=n["end_tick"]
    if bound:
        import math
        timing=report.get("timing_experiment_notes")
        require(isinstance(timing,list) and len(timing)==len(notes),"timing origin count mismatch")
        for n,t in zip(notes,timing):
            require(n["pitch"]==t.get("pitch") and n["velocity"]==t.get("velocity"),"timing origin pitch/velocity mismatch")
            for coord in ("start","end"):
                ms=t.get(coord+"_ms")
                require(type(ms) in (int,float) and math.isfinite(ms) and
                        abs(ms*rate*256/1000-n[coord+"_tick"])<=1.01,"timing origin coordinate mismatch")
    return rate,duration,notes


def profile_check(profile,notes,allow_shared=False):
    require(isinstance(profile,dict) and set(profile)<={
        "bpm","channel","velocity_percent","keyswitches","normal_keyswitch",
        "percussion_channel","percussion_notes","percussion_velocity","bend_range_semitones","bends"},
        "unknown profile fields")
    bpm,channel,velocity=profile.get("bpm",120),profile.get("channel",1),profile.get("velocity_percent",100)
    require(integer(bpm,30,300) and integer(channel,1,16) and integer(velocity,1,200),"bad tempo/channel/velocity")
    keys,perc=profile.get("keyswitches",{}),profile.get("percussion_notes",{})
    require(isinstance(keys,dict) and set(keys)<=PITCHED and all(integer(v,0,127) for v in keys.values()),
            "invalid pitched keyswitch")
    normal=profile.get("normal_keyswitch")
    require((not keys and normal is None) or (bool(keys) and integer(normal,0,127)),"normal keyswitch required")
    assigned=list(keys.values())+([normal] if keys else [])
    require((allow_shared or len(assigned)==len(set(assigned))) and normal not in keys.values()
            and not set(assigned)&{n["pitch"] for n in notes},
            "keyswitch collision")
    pc,pv=profile.get("percussion_channel",10),profile.get("percussion_velocity",48)
    require(isinstance(perc,dict) and set(perc)<=UNPITCHED and all(integer(v,0,127) for v in perc.values())
            and len(set(perc.values()))==len(perc) and integer(pc,1,16) and integer(pv,1,127)
            and (not perc or pc!=channel),"invalid percussion mapping/channel")
    br=profile.get("bend_range_semitones",2)
    require(integer(br,1,24),"invalid bend range")
    bends=profile.get("bends",[])
    require(isinstance(bends,list) and len(bends)<=4096,"invalid pitch bend list")
    by_origin={}
    for point in bends:
        require(isinstance(point,dict) and set(point)=={"origin","tick","cents"}
                and integer(point["origin"],1,len(notes)) and integer(point["cents"],-br*100,br*100),
                "invalid pitch bend point")
        n=notes[point["origin"]-1]
        require(not n["ambiguous"] and integer(point["tick"],n["start_tick"],n["end_tick"]-1),
                "bend outside unambiguous source note")
        arr=by_origin.setdefault(point["origin"],[])
        require(not arr or point["tick"]>arr[-1]["tick"],"unordered or duplicate bend")
        arr.append(point)
    return bpm,channel,velocity,keys,normal,pc,perc,pv,br,by_origin


def humanization_protection(report,rate,duration,notes,manual,bends):
    # Require complete native fusion accounting even if acoustic export is off.
    # All positive evidence (including suppressed rows) protects its original
    # notes and gap neighbours. No inference from heuristic strength.
    extract_predictions(report,rate,duration//256)
    protected={n["origin"]:set() for n in notes}
    for n in notes:
        o=n["origin"]
        if n["ambiguous"]:protected[o].add("ambiguous")
        if o in manual:protected[o].add("manual_articulation")
        if o in bends:protected[o].add("manual_bend")
    for row in report["fusion_evidence"]:
        a,b=row["first_origin"],row["last_origin"]
        require(integer(a,0,len(notes)) and integer(b,0,len(notes)),"invalid humanization evidence origin")
        for n in notes:
            o=n["origin"]
            linked=(o==a or o==b or (a>0 and b>0 and a<=o<=b))
            overlaps=row["start_tick"]<n["end_tick"] and n["start_tick"]<row["end_tick"]
            if linked or overlaps:protected[o].add("acoustic_evidence")
    return protected


def render(report,profile=None,experimental=False,policy=None,note_adjustments=None):
    rate,duration,notes=note_rows(report)
    require(policy is None or isinstance(policy,dict) and set(policy)=={"shared_keyswitches","priority","manual"},
            "invalid mapping policy")
    shared,priority,manual=(False,[],{}) if policy is None else (
        policy["shared_keyswitches"],policy["priority"],policy["manual"])
    require(type(shared) is bool and isinstance(priority,list) and isinstance(manual,dict),"invalid mapping policy")
    bpm,ch,vel,keys,normal,pc,perc,pv,br,bends=profile_check({} if profile is None else profile,notes,shared)
    require(not priority or len(priority)==len(keys) and set(priority)==set(keys),"invalid explicit priority")
    require(not manual or keys and all(integer(o,1,len(notes)) and not notes[o-1]["ambiguous"]
            and k in set(keys)|{"normal"} for o,k in manual.items()),"invalid manual articulation override")
    require(policy is None or experimental,"mapping policy requires explicit experimental opt-in")
    require(experimental or not (keys or perc),"explicit experimental articulation opt-in required")
    tempo=rounded(60000000,bpm)
    tick=lambda source: rounded(source*PPQ*1000000,rate*256*tempo)
    adjustments={} if note_adjustments is None else note_adjustments
    require(isinstance(adjustments,dict),"invalid note adjustments")
    if adjustments:
        protection=humanization_protection(report,rate,duration,notes,manual,bends)
        max_shift=PPQ*10000//tempo
        require(all(integer(o,1,len(notes)) and not protection[o]
                    and isinstance(v,(list,tuple)) and len(v)==2
                    and integer(v[0],-max_shift,max_shift) and integer(v[1],-24,24)
                    for o,v in adjustments.items()),"unsafe humanization adjustment")
        last=0
        for n in notes:
            delta,_=adjustments.get(n["origin"],(0,0))
            begin,end=tick(n["start_tick"])+delta,tick(n["end_tick"])+delta
            require(last<=begin<end<=tick(duration),"humanization collision or out of bounds")
            last=end
    events=[]
    def emit(t,priority,status,a,b):
        events.append((t,priority,status,a,b))
    def bend(t,priority,cents):
        # Symmetric cents; positive rail is 8191, negative rail 8192.
        value=8192+(rounded(cents*8191,br*100) if cents>=0 else -rounded(-cents*8192,br*100))
        emit(t,priority,0xE0+ch-1,value&127,value>>7)
    audit={"schema":1,"mode":"offline_midi_expression","production_enabled":False,
           "human_performance_certified":False,"experimental_articulations":experimental,
           "sample_rate":rate,"ppq":PPQ,"tempo_us":tempo,"source_notes":len(notes),
           "exported_notes":0,"ambiguous_skipped":0,"mapped_articulations":[],
           "unmapped_articulations":[],"manual_bend_points":0}
    selected={}
    candidates={}
    hits=[]
    if experimental:
        retained,_=extract_predictions(report,rate,duration//256)
        for row in retained:
            kind=row["kind"]; a,b=row["first_origin"],row["last_origin"]
            start,end,event=row["start_tick"],row["end_tick"],row["event_tick"]
            if kind in PITCHED:
                require(integer(a,1,len(notes)) and integer(b,a,len(notes))
                        and start>=notes[a-1]["start_tick"] and end<=notes[b-1]["end_tick"],
                        "invalid pitched origin binding")
                origin=b if kind.startswith("link_") or kind=="reattack" else a
                if kind=="reattack" and a==b:
                    audit["unmapped_articulations"].append([kind,"no_distinct_note"]);continue
                if kind not in keys or any(n["ambiguous"] for n in notes[a-1:b]):
                    audit["unmapped_articulations"].append([kind,"unmapped_or_ambiguous"]);continue
                candidates.setdefault(origin,[]).append(kind)
            else:
                require(integer(a,0,len(notes)) and integer(b,0,len(notes)) and
                        (a==0 or start>=notes[a-1]["end_tick"]) and
                        (b==0 or end<=notes[b-1]["start_tick"]) and
                        (a==0 and b==1 or b==0 and a==len(notes) or a>0 and b==a+1
                         or a==b==0 and not notes),"invalid unpitched gap binding")
                if kind not in perc:
                    audit["unmapped_articulations"].append([kind,"unmapped"]);continue
                hits.append((kind,event,end))
    if policy is not None:
        audit["mapping_decisions"]=[]
        audit["manual_articulations"]=[]
    for origin in sorted(set(candidates)|set(manual)):
        kinds=candidates.get(origin,[])
        chosen=None
        if origin in manual:
            chosen=None if manual[origin]=="normal" else manual[origin]
            why="manual_override"
        elif len(kinds)==1:
            chosen=kinds[0];why="single_candidate"
        elif shared and len({keys[k] for k in kinds})==1:
            chosen=sorted(kinds)[0];why="explicit_shared_switch"
        elif priority and len(kinds)==len(set(kinds)):
            chosen=min(kinds,key=priority.index);why="explicit_priority"
        else:
            why="keyswitch_conflict"
        selected[origin]=chosen
        for kind in kinds:
            if kind!=chosen or why=="manual_override" or why=="keyswitch_conflict":
                audit["unmapped_articulations"].append([kind,why])
        if policy is not None:
            audit["mapping_decisions"].append(dict(origin=origin,candidates=sorted(kinds),
                                                    chosen=chosen,reason=why))
            if origin in manual:
                audit["manual_articulations"].append([manual[origin],origin])
    if bends:
        # RPN 0,0 pitch-bend sensitivity; null RPN after setup.
        for i,(cc,value) in enumerate(((101,0),(100,0),(6,br),(38,0),(101,127),(100,127))):
            emit(0,-20+i,0xB0+ch-1,cc,value)
    previous_end=0
    last_switch=None
    for n in notes:
        if n["ambiguous"]:
            audit["ambiguous_skipped"]+=1
            continue
        shift,velocity_delta=adjustments.get(n["origin"],(0,0))
        start,end=tick(n["start_tick"])+shift,tick(n["end_tick"])+shift
        require(start>=previous_end and end>start,"MIDI tick collision; no timing correction applied")
        previous_end=end
        origin=n["origin"]; kind=selected.get(origin)
        if keys:
            k=keys[kind] if kind else normal
            last_switch=k
            emit(start,3,0x90+ch-1,k,64)
            emit(start+1,0,0x80+ch-1,k,0)
            if kind and origin not in manual:
                audit["mapped_articulations"].append([kind,origin])
        points=bends.get(origin,[])
        if points:
            prior=-1
            for point in points:
                t=tick(point["tick"])
                require(start<=t<end and t>prior,"pitch bend tick collision")
                prior=t
                bend(t,2,point["cents"])
                audit["manual_bend_points"]+=1
            bend(end,1,0)
        base_velocity=max(1,min(127,rounded(n["velocity"]*vel,100)))
        emit(start,4,0x90+ch-1,n["pitch"],max(1,min(127,base_velocity+velocity_delta)))
        emit(end,0,0x80+ch-1,n["pitch"],0)
        audit["exported_notes"]+=1
    if keys and last_switch is not None and last_switch!=normal:
        emit(previous_end,3,0x90+ch-1,normal,64)
        emit(previous_end+1,0,0x80+ch-1,normal,0)
    # Gap events use a separately configured channel and explicit note numbers,
    # never invent a pitched bass note. Short fixed pulse limited to the evidence.
    occupied={}
    for kind,event,end in sorted(hits,key=lambda x:x[1]):
        start,stop=tick(event),min(tick(end),tick(event)+max(1,rounded(PPQ*10000,tempo)))
        pitch=perc[kind]
        if stop<=start or start<occupied.get(pitch,0):
            audit["unmapped_articulations"].append([kind,"percussion_collision"]);continue
        occupied[pitch]=stop
        emit(start,4,0x90+pc-1,pitch,pv);emit(stop,0,0x80+pc-1,pitch,0)
        audit["mapped_articulations"].append([kind,event])
    events.sort()
    audit["midi_events"]=len(events)
    return tempo,events,audit


def vlq(value):
    require(integer(value,0,0x0FFFFFFF),"invalid MIDI delta")
    data=[value&127]
    while value>=128:
        value>>=7;data.append((value&127)|128)
    return bytes(reversed(data))


def smf(tempo,events):
    track=bytearray(b"\x00\xff\x51\x03"+tempo.to_bytes(3,"big"))
    previous=0
    for t,_,status,a,b in events:
        track.extend(vlq(t-previous)+bytes((status,a,b)));previous=t
    track.extend(b"\x00\xff\x2f\x00")
    return b"MThd"+struct.pack(">IHHH",6,0,1,PPQ)+b"MTrk"+struct.pack(">I",len(track))+track


def write_exclusive(path,data):
    with path.open("xb") as f:
        f.write(data)


def self_test():
    rate=48000; S=rate*256
    n=lambda a,b,p,v,o,amb=False:dict(start_tick=a,end_tick=b,pitch=p,velocity=v,origin=o,ambiguous=amb)
    report=dict(sample_rate=rate,timeline_ticks_per_sample=256,timeline_duration_ticks=2*S,
                timeline_notes=[n(0,S,40,90,1),n(S,2*S,42,100,2)])
    tempo,events,audit=render(report)
    assert events==[(0,4,0x90,40,90),(19200,0,0x80,40,0),
                    (19200,4,0x90,42,100),(38400,0,0x80,42,0)]
    assert smf(tempo,events)[:14]==b"MThd"+struct.pack(">IHHH",6,0,1,PPQ)
    profile={"bends":[dict(origin=1,tick=0,cents=-200),dict(origin=1,tick=S//2,cents=200)]}
    _,e,a=render(report,profile)
    assert (0,2,0xE0,0,0) in e and (9600,2,0xE0,127,127) in e
    assert (19200,1,0xE0,0,64) in e and a["manual_bend_points"]==2
    assert e.index((19200,0,0x80,40,0))<e.index((19200,1,0xE0,0,64))<e.index((19200,4,0x90,42,100))
    for p,flag in (({"keyswitches":{"vibrato":12},"normal_keyswitch":13},False),
                   ({"keyswitches":{"vibrato":40},"normal_keyswitch":12},True),
                   ({"percussion_notes":{"ghost_like":36},"percussion_channel":1},True),
                   ({"bends":[dict(origin=1,tick=S,cents=0)]},False)):
        try: render(report,p,flag)
        except ValueError: pass
        else: raise AssertionError("invalid profile admitted")
    assert vlq(0)==b"\x00" and vlq(128)==b"\x81\x00" and vlq(16383)==b"\xff\x7f"
    # Explicit synthetic native-shaped evidence; no claim about acoustic detection.
    report["timeline_notes"][0]["end_tick"]=S//2
    for family,key in (("vibrato","articulation_evidence"),("slide","slide_evidence"),
                       ("legato","legato_evidence"),("reattack","reattack_evidence"),
                       ("unpitched","unpitched_evidence")):
        report[key]=[]
        report[key+"_status"]="mono_offline"
        if family!="vibrato":report[key+"_truncated"]=False
    report.update(fusion_evidence_status="mono_offline",fusion_evidence_incomplete=False,
                  fusion_evidence_strength_calibrated=False)
    report["articulation_evidence"]=[dict(report["timeline_notes"][0],kind="vibrato"),
                                    dict(report["timeline_notes"][1],kind="no_vibrato_evidence")]
    report["timing_experiment_notes"]=[dict(pitch=n["pitch"],velocity=n["velocity"],
                                            start_ms=n["start_tick"]*1000/S,end_ms=n["end_tick"]*1000/S)
                                        for n in report["articulation_evidence"]]
    report["timeline_notes"][0]["pitch"]=41  # earlier timeline intentionally differs
    report["unpitched_evidence"]=[dict(kind="ghost_like",previous_origin=1,next_origin=2,
                                      start_tick=S//2,end_tick=S,peak_tick=3*S//4)]
    def raw(kind,detector,a,b,start,end,event):
        return dict(kind=kind,detector=detector,source_index=0,first_origin=a,last_origin=b,
                    start_tick=start,end_tick=end,event_tick=event,strength=80,reason="retained",retained=True)
    report["fusion_evidence"]=[raw("vibrato","vibrato",1,1,0,S//2,0),
                               raw("ghost_like","unpitched",1,2,S//2,S,3*S//4)]
    p={"keyswitches":{"vibrato":12},"normal_keyswitch":13,"percussion_notes":{"ghost_like":36}}
    _,e,a=render(report,p,True)
    assert (0,3,0x90,12,64) in e and (19200,3,0x90,13,64) in e and (0,4,0x90,40,90) in e
    assert (14400,4,0x99,36,48) in e and a["exported_notes"]==2
    report["fusion_evidence"][1].update(retained=False,reason="duplicate")
    _,e,a=render(report,p,True)
    assert not any(x[2]==0x99 for x in e)
    report["fusion_evidence_incomplete"]=True
    try:render(report,p,True)
    except ValueError:pass
    else:raise AssertionError("incomplete evidence accepted")
    # Default path never consumes evidence and never creates events for ghosts.
    _,e,a=render(report)
    assert len(e)==4 and a["mapped_articulations"]==[]
    print("G4.2 offline MIDI expression self-test PASS")


def native_smoke(exe,folder):
    from di_resolution_stress import make_fixture
    from di_slide_origin import make_slide
    from di_unpitched_origin import make_fixture as make_unpitched
    folder.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp)
        cases=[
            ("vibrato",lambda p:make_fixture(p,48000,[(None,150,""),(45,1200,"vibrato"),(None,80,""),(52,200,""),(None,150,"")]),
             {"keyswitches":{"vibrato":12},"normal_keyswitch":13}),
            ("slide_up",lambda p:make_slide(p,48000,40,44,glide=True),
             {"keyswitches":{"slide_up":12},"normal_keyswitch":13}),
            ("ghost_like",lambda p:make_unpitched(p,48000,"ghost_like"),
             {"percussion_notes":{"ghost_like":36}})
        ]
        for kind,generate,profile in cases:
            path=root/(kind+".wav")
            generate(path)
            report=native_report(exe.resolve(),path)
            base_t,base_e,base_a=render(report)
            tempo,events,audit=render(report,profile,True)
            require(base_a["exported_notes"]>=1 and audit["exported_notes"]==base_a["exported_notes"]
                    and any(k==kind for k,_ in audit["mapped_articulations"]),"native mapping missing: "+kind)
            preserved=[e for e in events if (e[2]&15)==0 and e[3] not in (12,13)]
            require(preserved==base_e,"expressive export changed base notes")
            for name,value in (("plain.mid",smf(base_t,base_e)),("expressive.mid",smf(tempo,events)),
                               ("audit.json",(json.dumps(audit,indent=2)+"\n").encode())):
                (folder/(kind+"-"+name)).write_bytes(value)
    print("G4.2 generated native bridge PASS; no physical qualification")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test",action="store_true")
    parser.add_argument("--native-smoke",type=Path)
    parser.add_argument("--native-report",type=Path)
    parser.add_argument("--profile",type=Path)
    parser.add_argument("--experimental-articulations",action="store_true")
    parser.add_argument("--midi",type=Path)
    parser.add_argument("--audit",type=Path)
    parser.add_argument("--out",type=Path)
    args=parser.parse_args()
    if args.self_test:
        self_test();return
    if args.native_smoke:
        require(args.out,"--out required");native_smoke(args.native_smoke,args.out);return
    require(args.native_report and args.midi and args.audit,"native report, MIDI and audit required")
    require(args.midi.suffix.lower()==".mid" and args.audit.suffix.lower()==".json" and
            not args.midi.exists() and not args.audit.exists(),"new .mid and .json output paths required")
    raw=args.native_report.read_bytes()
    profile=args.profile.read_bytes() if args.profile else b"{}"
    tempo,events,audit=render(json.loads(raw),json.loads(profile),args.experimental_articulations)
    midi=smf(tempo,events)
    audit.update(native_report_sha256=hashlib.sha256(raw).hexdigest(),
                 profile_sha256=hashlib.sha256(profile).hexdigest(),midi_sha256=hashlib.sha256(midi).hexdigest())
    # No overwrites; if audit cannot be saved, remove the newly created MIDI.
    write_exclusive(args.midi,midi)
    try:write_exclusive(args.audit,(json.dumps(audit,indent=2)+"\n").encode())
    except Exception:
        args.midi.unlink();raise
    print("MIDI export complete; experimental offline use only")


if __name__=="__main__":
    main()
