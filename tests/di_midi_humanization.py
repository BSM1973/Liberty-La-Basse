"""G4.4 deterministic, bounded offline MIDI humanization; never changes DI evidence."""
import argparse
import copy
import hashlib
from pathlib import Path
import tempfile

import di_midi_expression as midi
import di_articulation_mapping as mapping
from di_articulation_qualification import require

SCHEMA=1


def template():
    return dict(schema=SCHEMA,seed=141,timing_ms=0,velocity_jitter=0,
                beat_accents=[],accent_window_ms=20)


def check(p):
    require(isinstance(p,dict) and set(p)==set(template()) and type(p["schema"]) is int
            and p["schema"]==SCHEMA and midi.integer(p["seed"],0,2**32-1)
            and midi.integer(p["timing_ms"],0,10) and midi.integer(p["velocity_jitter"],0,12)
            and midi.integer(p["accent_window_ms"],0,50),"invalid humanization settings")
    accents=p["beat_accents"]
    require(isinstance(accents,list) and len(accents)<=16 and
            all(midi.integer(x,-12,12) for x in accents),"invalid beat accent pattern")


def random_delta(seed,origin,domain,limit):
    if not limit:return 0
    data=f"G44:{seed}:{origin}:{domain}".encode("ascii")
    # Fixed SHA256 integer mapping independent of Python's random implementation.
    return int.from_bytes(hashlib.sha256(data).digest()[:8],"big")%(2*limit+1)-limit


def plan(report,raw,profile,overrides,h):
    check(h)
    settings,policy=mapping.compile_profile(profile)
    if overrides is not None:
        manual,bends=mapping.prepare_overrides(overrides,raw)
        settings["bends"]=bends;policy["manual"]=manual
    rate,duration,notes=midi.note_rows(report)
    bpm,_,vel,_,_,_,_,_,_,bends=midi.profile_check(settings,notes,policy["shared_keyswitches"])
    tempo=midi.rounded(60000000,bpm)
    tick=lambda source:midi.rounded(source*midi.PPQ*1000000,rate*256*tempo)
    active=bool(h["timing_ms"] or h["velocity_jitter"] or any(h["beat_accents"]))
    if not active:
        return {},dict(enabled=False,protected_count=0,changed_notes=0,rows=[],
                       max_abs_shift_ticks=0,max_abs_shift_ms=0.0,max_abs_velocity_delta=0)
    protected=midi.humanization_protection(report,rate,duration,notes,policy["manual"],bends)
    budget=midi.PPQ*h["timing_ms"]*1000//tempo
    accent_window=midi.PPQ*h["accent_window_ms"]*1000//tempo
    adjustments={};rows=[];last_end=0
    for i,n in enumerate(notes):
        o=n["origin"];start,end=tick(n["start_tick"]),tick(n["end_tick"])
        require(last_end<=start<end,"native timing collision; humanization refused")
        after=tick(notes[i+1]["start_tick"]) if i+1<len(notes) else tick(duration)
        base=max(1,min(127,midi.rounded(n["velocity"]*vel,100)))
        propose=shift=jitter=accent=delta=0
        reasons=sorted(protected[o])
        if not reasons:
            propose=random_delta(h["seed"],o,"time",budget)
            # Previous transformed end and next ORIGINAL start bound the current
            # choice. The next iteration uses this transformed end, so gaps
            # cannot be consumed twice. Include ambiguous notes as reservations.
            low=max(-budget,last_end-start,-start)
            high=min(budget,after-end,tick(duration)-end)
            require(low<=0<=high,"humanization reservation collision")
            shift=max(low,min(high,propose))
            jitter=random_delta(h["seed"],o,"velocity",h["velocity_jitter"])
            if h["beat_accents"]:
                beat=midi.rounded(start,midi.PPQ)
                if abs(start-beat*midi.PPQ)<=accent_window:
                    accent=h["beat_accents"][beat%len(h["beat_accents"])]
            delta=max(1,min(127,base+jitter+accent))-base
        if shift or delta:adjustments[o]=(shift,delta)
        rows.append(dict(origin=o,protected=reasons,proposed_shift_ticks=propose,
                         shift_ticks=shift,velocity_before=base,velocity_after=base+delta,
                         jitter=jitter,accent=accent,duration_ticks=end-start))
        last_end=end+shift
    maximum=max((abs(r["shift_ticks"]) for r in rows),default=0)
    return adjustments,dict(enabled=True,protected_count=sum(bool(r["protected"]) for r in rows),
                            changed_notes=len(adjustments),rows=rows,max_abs_shift_ticks=maximum,
                            max_abs_shift_ms=maximum*tempo/(midi.PPQ*1000),
                            max_abs_velocity_delta=max((abs(r["velocity_after"]-r["velocity_before"])
                                                         for r in rows),default=0))


def export(report,raw,profile,h,overrides=None,experimental=False):
    # First render validates the exact baseline, without humanization.
    baseline,a=mapping.mapped_export(report,raw,profile,overrides,experimental)
    adjustments,detail=plan(report,raw,profile,overrides,h)
    result,b=mapping.mapped_export(report,raw,profile,overrides,experimental,adjustments)
    for k in ("source_notes","exported_notes","ambiguous_skipped","mapped_articulations",
              "unmapped_articulations","manual_bend_points","mapping_decisions","manual_articulations","midi_events"):
        require(a.get(k)==b.get(k),"expression mapping changed: "+k)
    require(bool(adjustments) or result==baseline,"zero-change export not byte-identical")
    b.update(humanization_schema=SCHEMA,humanization_sha256=mapping.sha(mapping.canonical(h)),
             baseline_midi_sha256=mapping.sha(baseline),humanization=detail,
             acoustic_timing_unchanged=True,physical_latency_measured=False)
    return result,b,baseline


def stable_report():
    # Construct synthetic exact native-shaped input solely for logic tests.
    sr=48000;S=sr*256
    r=mapping.fake_report()
    notes=[dict(origin=i+1,start_tick=a,end_tick=b,pitch=p,velocity=v,ambiguous=amb,
                kind="no_vibrato_evidence")
           for i,(a,b,p,v,amb) in enumerate(((0,S//2,40,90,False),(S//2,S,42,1,False),
               (S+S//4,2*S,43,127,False),(2*S+S//4,3*S,45,90,True),
               (3*S+S//4,4*S,47,90,False)))]
    r.update(timeline_duration_ticks=5*S,timeline_notes=copy.deepcopy(notes),articulation_evidence=notes,
             timing_experiment_notes=[dict(pitch=n["pitch"],velocity=n["velocity"],
                  start_ms=n["start_tick"]*1000/S,end_ms=n["end_tick"]*1000/S) for n in notes],
             fusion_evidence=[],legato_evidence=[],unpitched_evidence=[])
    return r


def self_test():
    r=stable_report();raw=mapping.canonical(r);p=mapping.template();h=template()
    x,a,base=export(r,raw,p,h)
    assert x==base and not a["humanization"]["enabled"]
    h.update(timing_ms=10,velocity_jitter=12,beat_accents=[10,-8,0,6])
    x,a,base=export(r,raw,p,h)
    y,b,_=export(r,raw,p,h)
    assert x==y and a==b and x!=base
    # The same generated MIDI bytes are required on both CI platforms.
    assert mapping.sha(x)=="acdb678dc172f7c77746d8feb2ae6d05f9121d1ba54fa115d865a54be2b3cd29"
    rows=a["humanization"]["rows"]
    assert a["humanization"]["max_abs_shift_ms"]<=10 and a["humanization"]["max_abs_velocity_delta"]<=24
    assert a["humanization"]["protected_count"]==1 and rows[3]["protected"]==["ambiguous"]
    assert rows[3]["shift_ticks"]==0 and rows[3]["velocity_before"]==rows[3]["velocity_after"]
    assert all(1<=n["velocity_after"]<=127 for n in rows)
    adj,detail=plan(r,raw,p,None,h)
    assert adj and detail["changed_notes"]==len(adj)
    # Inspect the real renderer event list, including repeated-note adjacency.
    tempo,orig,_=midi.render(r)
    _,moved,_=midi.render(r,note_adjustments=adj)
    def spans(events):
        starts={};out=[]
        for t,_,status,pitch,v in events:
            if status==0x90:
                assert pitch not in starts
                starts[pitch]=(t,v)
            elif status==0x80:
                start,vel=starts.pop(pitch);out.append((pitch,start,t,vel))
        assert not starts
        return out
    old,new=spans(orig),spans(moved)
    assert len(old)==len(new)==4 and all(x[0]==y[0] and x[2]-x[1]==y[2]-y[1] for x,y in zip(old,new))
    assert all(x[2]<=y[1] for x,y in zip(new,new[1:]))
    h["seed"]+=1
    assert export(r,raw,p,h)[0]!=x
    # All notes in this report participate in articulation/gap evidence.
    r2=mapping.fake_report();raw2=mapping.canonical(r2)
    p2=mapping.template();p2.update(normal_keyswitch=10,switches={"vib":11,"legato":12},
          mapping={"vibrato":"vib","link_up":"legato"},percussion={"ghost_like":36})
    x,a,base=export(r2,raw2,p2,h,experimental=True)
    assert x==base and a["humanization"]["protected_count"]==2
    # Manual bend protects otherwise ordinary note and its exact curve.
    o=dict(schema=1,report_sha256=mapping.sha(raw),manual=[],bends=[dict(origin=1,tick=0,cents=50)])
    x,a,_=export(r,raw,p,h,o)
    assert "manual_bend" in a["humanization"]["rows"][0]["protected"]
    assert a["humanization"]["rows"][0]["shift_ticks"]==0
    p3=mapping.template();p3.update(normal_keyswitch=10,switches={"v":11},mapping={"vibrato":"v"})
    o=dict(schema=1,report_sha256=mapping.sha(raw),manual=[dict(origin=2,kind="vibrato")],bends=[])
    _,a,_=export(r,raw,p3,h,o,True)
    assert a["manual_articulations"]==[["vibrato",2]]
    assert "manual_articulation" in a["humanization"]["rows"][1]["protected"]
    assert a["humanization"]["rows"][1]["shift_ticks"]==0
    def reject(f):
        try:f()
        except ValueError:return
        raise AssertionError("unsafe humanization accepted")
    reject(lambda:midi.render(r2,note_adjustments={1:(1,0)}))
    reject(lambda:midi.render(r,note_adjustments={1:(100000,0)}))
    bad=copy.deepcopy(r);bad["fusion_evidence_incomplete"]=True
    reject(lambda:export(bad,mapping.canonical(bad),p,h))
    bad=copy.deepcopy(h);bad["timing_ms"]=11
    reject(lambda:export(r,raw,p,bad))
    assert mapping.canonical(r)==raw and mapping.canonical(r2)==raw2
    print("G4.4 deterministic bounded MIDI humanization PASS; generated report logic only")


def native_smoke(exe,folder):
    from di_resolution_stress import make_fixture
    folder.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        path=Path(tmp)/"steady.wav"
        make_fixture(path,48000,[(None,150,""),(45,500,""),(None,150,""),
                                (52,400,""),(None,150,"")])
        r=midi.native_report(exe.resolve(),path);raw=mapping.canonical(r)
        p=mapping.template();h=template();h.update(timing_ms=5,velocity_jitter=6,beat_accents=[8,0,0,0])
        data,a,base=export(r,raw,p,h)
        require(a["exported_notes"]>=1 and a["humanization"]["changed_notes"]>=1 and data!=base,
                "native ordinary notes humanization missing")
        require(data==export(r,raw,p,h)[0],"native humanization nondeterministic")
        path2=Path(tmp)/"vibrato.wav"
        make_fixture(path2,48000,[(None,150,""),(45,1200,"vibrato"),(None,80,""),(52,200,""),(None,150,"")])
        r2=midi.native_report(exe.resolve(),path2);raw2=mapping.canonical(r2)
        p2=mapping.template();p2.update(normal_keyswitch=10,switches={"vib":11},mapping={"vibrato":"vib"})
        d,b,baseline=export(r2,raw2,p2,h,experimental=True)
        require(any(k=="vibrato" for k,_ in b["mapped_articulations"]) and
                b["humanization"]["protected_count"]>=1,"native vibrato protection missing")
        for n in b["humanization"]["rows"]:
            if n["protected"]:
                require(n["shift_ticks"]==0 and n["velocity_before"]==n["velocity_after"],"protected note changed")
        for name,value in (("plain.mid",base),("humanized.mid",data),("humanized.json",mapping.canonical(a)),
                           ("vibrato.mid",d),("vibrato-baseline.mid",baseline),("vibrato.json",mapping.canonical(b))):
            (folder/name).write_bytes(value)
    print("G4.4 generated native humanization PASS; no physical qualification")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    action=parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--self-test",action="store_true")
    action.add_argument("--native-smoke",type=Path)
    action.add_argument("--init-humanization",type=Path)
    action.add_argument("--native-report",type=Path)
    parser.add_argument("--profile",type=Path)
    parser.add_argument("--humanization",type=Path)
    parser.add_argument("--overrides",type=Path)
    parser.add_argument("--experimental-articulations",action="store_true")
    parser.add_argument("--midi",type=Path)
    parser.add_argument("--audit",type=Path)
    parser.add_argument("--out",type=Path)
    a=parser.parse_args()
    if a.self_test:self_test();return
    if a.native_smoke:
        require(a.out,"--out required");native_smoke(a.native_smoke,a.out);return
    if a.init_humanization:
        midi.write_exclusive(a.init_humanization,mapping.canonical(template()));return
    require(a.profile and a.humanization and a.midi and a.audit,"--profile, --humanization, --midi and --audit required")
    require(a.midi.suffix.lower()==".mid" and a.audit.suffix.lower()==".json" and
            not a.midi.exists() and not a.audit.exists(),"new .mid and .json output paths required")
    p,_=mapping.read(a.profile);h,_=mapping.read(a.humanization);r,raw=mapping.read(a.native_report)
    o=mapping.read(a.overrides)[0] if a.overrides else None
    data,audit,_=export(r,raw,p,h,o,a.experimental_articulations)
    midi.write_exclusive(a.midi,data)
    try:midi.write_exclusive(a.audit,mapping.canonical(audit))
    except Exception:a.midi.unlink();raise
    print("Offline humanization export complete")


if __name__=="__main__":
    main()
