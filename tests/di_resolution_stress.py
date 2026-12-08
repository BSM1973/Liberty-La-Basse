"""Stress short-note/temporal resolution and vibrato, never physical DI certification."""
import argparse
import json
import math
import pathlib
import random
import struct
import subprocess
import tempfile
import wave
from di_benchmark import analyse, measure, validate_notes, require, timing, match
from di_heldout_phrases import overlap_metrics

MODES={"fixed120":120,"pruned":2,"recovery50":4,"recovery40":5,"dense_blocks":6,"dense_guarded":7,"dense_fast":8}

def dense_analyse(exe,path,mode=6):
    guarded=mode>=7
    proc=subprocess.run([str(exe),"--analyse-di",str(path.resolve()),{6:"dense",7:"denseguarded",8:"densefast"}[mode]],capture_output=True,text=True,encoding="utf-8",timeout=120)
    require(proc.returncode==0,"dense import failed: "+path.name)
    result=json.loads(proc.stdout)
    require(result["analysis_mode"]=={6:"adaptive_blocks_qa",7:"adaptive_blocks_guarded_qa",8:"adaptive_blocks_fast_qa"}[mode],"dense mode")
    require(result["timeline_self_test"] is True and result["timeline_ticks_per_sample"]==256,"timeline model self-test")
    require(result["timeline_state_roundtrip"] is True and result["timeline_viewport_verified"] is True,"timeline state/viewport qualification")
    require(type(result["timeline_state_bytes"]) is int and result["timeline_state_bytes"]>0,"timeline serialized state size")
    require(result["timeline_midi_bridge_notes"]==(len(result["notes"]) if result["timeline_midi_bridge_eligible"] else 0),"MIDI bridge accounting")
    require(result["timeline_song_editor_verified"]==result["timeline_midi_bridge_eligible"],"native transfer qualification")
    timeline=result["timeline_notes"]
    require(len(timeline)==len(result["notes"]),"timeline note count")
    scale=result["sample_rate"]*256/1000
    last=0
    for k,(n,original) in enumerate(zip(timeline,result["notes"])):
        require(type(n["start_tick"]) is int and type(n["end_tick"]) is int and last<=n["start_tick"]<n["end_tick"]<=result["timeline_duration_ticks"],"timeline bounds")
        require(abs(n["start_tick"]-original["start_ms"]*scale)<=.501 and abs(n["end_tick"]-original["end_ms"]*scale)<=.501,"timeline exact time")
        require(n["origin"]==k+1 and n["pitch"]==original["pitch"] and n["velocity"]==original["velocity"] and n["ambiguous"]==original["boundary_clipped"] and n["manual_art"]==-1,"timeline provenance")
        last=n["end_tick"]
    require(1<=result["blocks"]<=20 and result["frames"]==256*result["blocks"],"dense block bounds")
    require(0<result["max_bin_ms"]<=8.0,"dense time resolution")
    require(result["seam_merges"]==result["ambiguous_seam_merges"],"seam ambiguity accounting")
    require(result["supported_seam_merges"]==(result["seam_merges"] if guarded else 0),"seam evidence accounting")
    for key in ("seam_energy_vetoes","seam_context_vetoes"):
        require(type(result[key]) is int and 0<=result[key]<=result["blocks"]-1,"invalid seam veto count")
        require(guarded or result[key]==0,"unexpected veto")
    for key in ("analysis_wall_ms","analysis_process_cpu_ms","peak_process_resident_bytes"):
        value=result[key]
        require(value is None or (type(value) in (float,int) and math.isfinite(value) and value>=0),"invalid "+key)
    require(result["analysis_wall_ms"] is not None,"missing elapsed time")
    return result

def make_fixture(path,rate,events,noise=0.0,channels=1):
    ref=[]
    rng=random.Random(137)
    offset=0
    with wave.open(str(path),"wb") as w:
        w.setparams((channels,2,rate,0,"NONE","not compressed"))
        for pitch,ms,kind in events:
            count=round(ms*rate/1000)
            if pitch is not None:
                row=dict(start_ms=offset*1000/rate,end_ms=(offset+count)*1000/rate,pitch=pitch)
                if kind=="vibrato":
                    row["hint"]=2
                ref.append(row)
            data=bytearray()
            phase=0.0
            for j in range(count):
                v=0.0
                if pitch is not None:
                    cents=40*math.sin(2*math.pi*5*j/rate) if kind=="vibrato" else 0
                    phase+=2*math.pi*440*2**((pitch-69+cents/100)/12)/rate
                    gain=min(1,(j+1)/(rate*.004),(count-j)/(rate*.006))
                    v=gain*(.38*math.sin(phase)+.09*math.sin(2*phase))
                elif kind=="impulse" and j<round(.003*rate):
                    v=.5*(1-j/max(1,.003*rate))*rng.uniform(-1,1)
                v+=noise*rng.uniform(-1,1)
                sample=round(32767*max(-1,min(1,v)))
                data.extend(struct.pack("<h",sample))
                if channels==2:
                    data.extend(struct.pack("<h",sample//2))
            w.writeframesraw(data)
            offset+=count
    return ref,offset*1000/rate

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",required=True,type=pathlib.Path)
    parser.add_argument("--report",required=True,type=pathlib.Path)
    args=parser.parse_args()
    rows=[]
    timing_trials=[]
    def record_timing(name,ref,duration,native):
        baseline=native["short_recovery_notes"]
        candidate=native["timing_experiment_notes"]
        validate_notes(candidate,duration)
        require([(n["pitch"],n["velocity"]) for n in candidate]==[(n["pitch"],n["velocity"]) for n in baseline],"timing changed note identity: "+name)
        errors=[]
        for i,j in match(ref,candidate,lambda r,p:r["pitch"]==p["pitch"] and abs(r["start_ms"]-p["start_ms"])<=50):
            errors.append(dict(pitch=ref[i]["pitch"],reference_start_ms=ref[i]["start_ms"],onset_error_ms=candidate[j]["start_ms"]-ref[i]["start_ms"],offset_error_ms=candidate[j]["end_ms"]-ref[i]["end_ms"]))
        timing_trials.append(dict(case=name,rate=native["sample_rate"],signed_errors=errors,baseline={str(t):measure(ref,baseline,t) for t in (10,20,35,50)},candidate={str(t):measure(ref,candidate,t) for t in (10,20,35,50)}))
    # Distinct controlled stress cases: nominal event timing, not annotated performances.
    scenarios=[
        ("mid_50_44100",44100,1,[(None,100,""),(45,50,""),(52,300,""),(None,180,"")],0),
        ("mid_75_48000",48000,2,[(None,100,""),(45,75,""),(52,300,""),(None,180,"")],0),
        ("mid_100_96000",96000,1,[(None,100,""),(45,100,""),(52,300,""),(None,180,"")],0),
        ("high_50_192000",192000,1,[(None,100,""),(57,50,""),(64,300,""),(None,180,"")],0),
        ("low_75_44100",44100,1,[(None,100,""),(23,75,""),(35,400,""),(None,180,"")],0),
        ("low_100_48000",48000,1,[(None,100,""),(28,100,""),(40,400,""),(None,180,"")],0),
        ("long_2s",16000,1,[(None,1000,""),(45,50,""),(52,300,""),(None,650,"")],0),
        ("long_8s",16000,1,[(None,4000,""),(45,50,""),(52,300,""),(None,3650,"")],0),
        ("long_16s",16000,1,[(None,8000,""),(45,50,""),(52,300,""),(None,7650,"")],0),
        ("long_30s",16000,1,[(None,15000,""),(45,50,""),(52,300,""),(None,14650,"")],0),
        ("vibrato_44100",44100,1,[(None,150,""),(45,1200,"vibrato"),(None,150,"")],0),
        ("vibrato_96000",96000,1,[(None,150,""),(52,1200,"vibrato"),(None,150,"")],0),
        ("steady_negative",48000,1,[(None,150,""),(45,1200,""),(None,150,"")],0),
        ("noise_only",16000,1,[(None,1000,"")],.02),
        ("unpitched_impulse",48000,1,[(None,300,""),(None,100,"impulse"),(None,600,"")],0),
        ("near_noise_note",44100,1,[(None,150,""),(45,150,""),(None,150,""),(52,350,""),(None,150,"")],.02),
        ("seam_sustain",16000,1,[(None,900,""),(40,1400,""),(None,700,"")],0),
        ("seam_octave",16000,1,[(None,1000,""),(40,500,""),(52,500,""),(None,1000,"")],0),
        ("seam_repeat",16000,1,[(None,1000,""),(40,480,""),(None,40,""),(40,480,""),(None,1000,"")],0),
        ("seam_silence",16000,1,[(None,3000,"")],0),
        ("seam_gap_5",16000,1,[(None,1000,""),(40,497.5,""),(None,5,""),(40,497.5,""),(None,1000,"")],0),
        ("seam_gap_10",16000,1,[(None,1000,""),(40,495,""),(None,10,""),(40,495,""),(None,1000,"")],0),
        ("seam_gap_20",16000,1,[(None,1000,""),(40,490,""),(None,20,""),(40,490,""),(None,1000,"")],0),
        ("seam_repeat_no_gap",16000,1,[(None,1000,""),(40,500,""),(40,500,""),(None,1000,"")],0),
        ("seam_vibrato",44100,1,[(None,900,""),(45,1400,"vibrato"),(None,700,"")],0),
        ("long_dense_30s",16000,1,[(40+2*(j%3),350,"") if j%2==0 else (None,150,"") for j in range(120)],0),
    ]
    with tempfile.TemporaryDirectory() as tmp:
        root=pathlib.Path(tmp)
        for name,rate,channels,events,noise in scenarios:
            path=root/(name+".wav")
            ref,duration=make_fixture(path,rate,events,noise,channels)
            validate_notes(ref,duration,True)
            values={}
            for mode,id in MODES.items():
                native=dense_analyse(args.exe.resolve(),path,id) if id in (6,7,8) else analyse(args.exe.resolve(),path,id)
                require(native["sample_rate"]==rate and abs(native["duration_ms"]-duration)<=1,"input metadata")
                validate_notes(native["notes"],native["duration_ms"])
                values[mode]=native
            for key in ("notes","timeline_notes","frames","blocks","seam_merges","seam_energy_vetoes","seam_context_vetoes"):
                require(values["dense_guarded"][key]==values["dense_fast"][key],"cached correlation changed results: "+name+" "+key)
            base=values["pruned"]
            for mode in ("recovery50","recovery40"):
                other=values[mode]
                # Exact default visibility threshold: 55 + floor(88*40/100) = 90.
                for before,after in zip(base["pitch_bins"],other["pitch_bins"]):
                    if before[0]>0 and before[1]>=90 and before[2]>=1000*10**(-52/20):
                        require(before==after,"recovery changed visible bin: "+name)
            row=dict(case=name,rate=rate,channels=channels,duration_ms=duration,bin_ms=base["bin_ms"],reference=ref,modes={})
            for mode,native in values.items():
                notes=native["notes"]
                row["modes"][mode]=dict(notes=notes,metrics=measure(ref,notes,50),duration=overlap_metrics(ref,notes),
                    rescued_frames=native.get("rescued_frames",0),accepted_frames=native.get("recovery_accepted_frames",0),timing=timing(native),
                    peak_process_resident_bytes=native.get("peak_process_resident_bytes"),
                    analysis_blocks=native.get("blocks",1),analysis_frames=native.get("frames",256),max_bin_ms=native.get("max_bin_ms",native.get("bin_ms")),
                    ambiguous_seam_merges=native.get("ambiguous_seam_merges",0),supported_seam_merges=native.get("supported_seam_merges",0),
                    seam_energy_vetoes=native.get("seam_energy_vetoes",0),seam_context_vetoes=native.get("seam_context_vetoes",0),
                    boundary_clipped_notes=sum(n.get("boundary_clipped",False) for n in notes),
                    context_hints=[dict(origin=n["origin"],hint=n["context_hint"],score=n["context_score"],ambiguous=n["ambiguous"]) for n in native.get("timeline_notes",[]) if n["ambiguous"]],
                    timeline_verified=native.get("timeline_self_test",False),timeline_state_roundtrip=native.get("timeline_state_roundtrip",False),
                    timeline_state_bytes=native.get("timeline_state_bytes",0),timeline_viewport_verified=native.get("timeline_viewport_verified",False),
                    timeline_midi_bridge_eligible=native.get("timeline_midi_bridge_eligible",False),timeline_midi_bridge_notes=native.get("timeline_midi_bridge_notes",0),timeline_song_editor_verified=native.get("timeline_song_editor_verified",False))
            exp=values["dense_fast"]
            recovered=exp["short_recovery_notes"]
            record_timing(name,ref,duration,exp)
            validate_notes(recovered,exp["duration_ms"])
            require(len(recovered)==len(exp["notes"])+exp["short_recovered_count"],"short recovery accounting")
            for n in exp["notes"]:
                require(any(all(r[k]==n[k] for k in ("start_ms","end_ms","pitch","velocity")) for r in recovered),"short recovery mutated base note")
            row["short_recovery"]=dict(metrics=measure(ref,recovered,50),duration=overlap_metrics(ref,recovered),notes=recovered,
                added=exp["short_recovered_count"],cpu_ms=exp["short_recovery_cpu_ms"],wall_ms=exp["short_recovery_wall_ms"],peak_process_resident_bytes=exp["short_recovery_peak_resident_bytes"])
            rows.append(row)
        # Separate held-out reattack suite, keeping the historical 99-note
        # comparison unchanged. Positions avoid the 1500 ms core boundary.
        reattacks=[]
        for rate in (16000,44100,48000):
            for onset in (500,850,1700,2100):
                path=root/("reattack_"+str(rate)+"_"+str(onset)+".wav")
                events=[(None,onset,""),(40,200,""),(40,200,""),(None,3000-onset-400,"")]
                ref,duration=make_fixture(path,rate,events)
                validate_notes(ref,duration,True)
                base=dense_analyse(args.exe.resolve(),path,8)
                trial=base["short_recovery_notes"]
                record_timing(path.stem,ref,duration,base)
                validate_notes(base["notes"],duration)
                validate_notes(trial,duration)
                require(len(trial)==len(base["notes"])+base["short_recovered_count"],"reattack recovery accounting")
                for n in base["notes"]:
                    require(any(all(r[k]==n[k] for k in ("start_ms","end_ms","pitch","velocity")) for r in trial),"reattack baseline mutation")
                reattacks.append(dict(rate=rate,onset_ms=onset,reattack_ms=onset+200,
                    baseline=measure(ref,base["notes"],50),recovery=measure(ref,trial,50),
                    notes=trial,added=base["short_recovered_count"]))
        require(len(reattacks)==12,"reattack coverage")
        repeated=[]
        for rate in (16000,44100,96000):
            for rest in (0,10,30,60):
                name=f"repeat_gap_{rate}_{rest}"
                path=root/(name+".wav")
                ref,duration=make_fixture(path,rate,[(None,100,""),(40,150,""),(None,rest,""),(40,150,""),(None,180,"")])
                base=dense_analyse(args.exe.resolve(),path,8)
                trial=base["short_recovery_notes"]
                record_timing(path.stem,ref,duration,base)
                validate_notes(trial,duration)
                repeated.append(dict(case=name,reference=ref,notes=trial,metrics=measure(ref,trial,50)))
        require(len(repeated)==12,"repeat diagnostic coverage")
        print("DI_REPEAT_GAP",json.dumps(repeated,sort_keys=True,allow_nan=False))
        # New held-out diagnostics, distinct from the original tuning corpus.
        # Mixed register, phrase direction, rests, noise and stereo.
        heldout=[]
        for rate in (16000,44100,96000):
            for channels in (1,2):
                for variant,events,noise in (
                    ("ascending",[(None,100,""),(28,85,""),(40,55,""),(45,180,""),(52,70,""),(None,180,"")],0.008),
                    ("descending",[(None,120,""),(57,65,""),(50,90,""),(45,160,""),(33,110,""),(None,140,"")],0.012),
                    ("repeat_rest",[(None,100,""),(40,150,""),(40,150,""),(None,30,""),(43,75,""),(43,180,"vibrato"),(None,120,"")],0.005),
                ):
                    name=f"{variant}_{rate}_{channels}ch"
                    path=root/(name+".wav")
                    ref,duration=make_fixture(path,rate,events,noise,channels)
                    validate_notes(ref,duration,True)
                    base=dense_analyse(args.exe.resolve(),path,8)
                    trial=base["short_recovery_notes"]
                    record_timing(path.stem,ref,duration,base)
                    validate_notes(trial,duration)
                    require(len(trial)==len(base["notes"])+base["short_recovered_count"],"heldout accounting: "+name)
                    for n in base["notes"]:
                        require(any(all(r[k]==n[k] for k in ("start_ms","end_ms","pitch","velocity")) for r in trial),"heldout baseline mutation: "+name)
                    heldout.append(dict(case=name,reference=ref,baseline=measure(ref,base["notes"],50),
                        recovery=measure(ref,trial,50),duration=overlap_metrics(ref,trial),notes=trial,
                        added=base["short_recovered_count"],wall_ms=base["short_recovery_wall_ms"],
                        cpu_ms=base["short_recovery_cpu_ms"],peak_process_resident_bytes=base["short_recovery_peak_resident_bytes"]))
        require(len(heldout)==18,"heldout coverage")
        # Additional independent diagnostics, excluded from the fixed regression corpus.
        extended=[]
        for rate in (48000,192000):
            for pitch in (23,28,33):
                for ms in (75,100):
                    name=f"extended_low_{rate}_{pitch}_{ms}"
                    path=root/(name+".wav")
                    ref,duration=make_fixture(path,rate,[(None,100,""),(pitch,ms,""),(pitch+12,180,""),(None,30,""),(pitch,150,""),(None,100,"")],0.008,2)
                    base=dense_analyse(args.exe.resolve(),path,8)
                    trial=base["short_recovery_notes"]
                    record_timing(path.stem,ref,duration,base)
                    validate_notes(trial,duration)
                    require(len(trial)==len(base["notes"])+base["short_recovered_count"],"extended recovery accounting")
                    extended.append(dict(case=name,reference=ref,notes=trial,metrics=measure(ref,trial,50)))
        require(len(extended)==12,"extended low-register coverage")

        # Separate new diagnostic corpus, not part of the tuning gate.
        low_transitions=[]
        for rate in (44100,48000,96000):
            for pitch in (23,28,33,35):
                name=f"low_transition_{rate}_{pitch}"
                path=root/(name+".wav")
                ref,duration=make_fixture(path,rate,[(None,100,""),(pitch,85,""),(pitch+12,55,""),(pitch+17,180,""),(None,180,"")],0.006,2)
                base=dense_analyse(args.exe.resolve(),path,8)
                trial=base["short_recovery_notes"]
                record_timing(path.stem,ref,duration,base)
                validate_notes(trial,duration)
                require(len(trial)==len(base["notes"])+base["short_recovered_count"],"low transition accounting")
                low_transitions.append(dict(case=name,reference=ref,notes=trial,metrics=measure(ref,trial,50)))
        require(len(low_transitions)==12,"low transition coverage")
        descending=[]
        for rate in (44100,48000,96000,192000):
            for pitch in (23,28,33):
                name=f"descending_low_{rate}_{pitch}"
                path=root/(name+".wav")
                ref,duration=make_fixture(path,rate,[(None,100,""),(pitch+17,160,""),(pitch+12,65,""),(pitch,100,""),(None,180,"")],0.006,2)
                base=dense_analyse(args.exe.resolve(),path,8)
                trial=base["short_recovery_notes"]
                record_timing(path.stem,ref,duration,base)
                validate_notes(trial,duration)
                require(len(trial)==len(base["notes"])+base["short_recovered_count"],"descending recovery accounting")
                for n in base["notes"]:
                    require(any(all(q[k]==n[k] for k in ("start_ms","end_ms","pitch","velocity")) for q in trial),"descending baseline mutation")
                descending.append(dict(case=name,reference=ref,notes=trial,metrics=measure(ref,trial,50)))
        require(len(descending)==12,"descending coverage")
        varied=[]
        for rate in (44100,48000,96000,192000):
            for pitch in (24,29,34):
                for direction in (1,-1):
                    name=f"varied_{rate}_{pitch}_{direction}"
                    path=root/(name+".wav")
                    seq=[(pitch,92,""),(pitch+7,70,""),(pitch+12,145,"")]
                    if direction<0:
                        seq=list(reversed(seq))
                    ref,duration=make_fixture(path,rate,[(None,137,"")]+seq+[(None,211,"")],0.011,1)
                    base=dense_analyse(args.exe.resolve(),path,8)
                    trial=base["short_recovery_notes"]
                    record_timing(path.stem,ref,duration,base)
                    validate_notes(trial,duration)
                    require(len(trial)==len(base["notes"])+base["short_recovered_count"],"varied recovery accounting")
                    for n in base["notes"]:
                        require(any(all(q[k]==n[k] for k in ("start_ms","end_ms","pitch","velocity")) for q in trial),"varied baseline mutation")
                    varied.append(dict(case=name,reference=ref,notes=trial,metrics=measure(ref,trial,50)))
        require(len(varied)==24,"varied phrase coverage")
        negative=[]
        for rate in (44100,48000,96000,192000):
            for noise in (0.008,0.025,0.04):
                name=f"negative_{rate}_{noise}"
                path=root/(name+".wav")
                ref,duration=make_fixture(path,rate,[(None,140,""),(None,100,"impulse"),(None,420,"")],noise,2)
                base=dense_analyse(args.exe.resolve(),path,8)
                trial=base["short_recovery_notes"]
                record_timing(path.stem,ref,duration,base)
                validate_notes(trial,duration)
                require(len(trial)==len(base["notes"])+base["short_recovered_count"],"negative recovery accounting")
                negative.append(dict(case=name,reference=ref,notes=trial,metrics=measure(ref,trial,50)))
        require(len(negative)==12,"negative coverage")
        articulation=[]
        for rate in (44100,48000,96000,192000):
            for pitch in (28,40,52):
                for variant,events in (
                    ("vibrato",[(None,110,""),(pitch,450,"vibrato"),(pitch+5,95,""),(None,180,"")]),
                    ("reattack",[(None,110,""),(pitch,115,""),(pitch,115,""),(pitch+7,155,""),(None,180,"")]),
                ):
                    name=f"articulation_{rate}_{pitch}_{variant}"
                    path=root/(name+".wav")
                    ref,duration=make_fixture(path,rate,events,0.008,2)
                    base=dense_analyse(args.exe.resolve(),path,8)
                    trial=base["short_recovery_notes"]
                    record_timing(path.stem,ref,duration,base)
                    validate_notes(trial,duration)
                    require(len(trial)==len(base["notes"])+base["short_recovered_count"],"articulation recovery accounting")
                    for n in base["notes"]:
                        require(any(all(q[k]==n[k] for k in ("start_ms","end_ms","pitch","velocity")) for q in trial),"articulation baseline mutation")
                    articulation.append(dict(case=name,reference=ref,notes=trial,metrics=measure(ref,trial,50)))
        require(len(articulation)==24,"articulation coverage")
        reattack_varied=[]
        for rate in (44100,48000,96000,192000):
            for pitch in (28,40,52):
                for first_ms,second_ms in ((85,140),(140,85)):
                    name=f"reattack_varied_{rate}_{pitch}_{first_ms}"
                    path=root/(name+".wav")
                    ref,duration=make_fixture(path,rate,[(None,123,""),(pitch,first_ms,""),(pitch,second_ms,""),(pitch+5,170,""),(None,180,"")],0.012,1)
                    base=dense_analyse(args.exe.resolve(),path,8)
                    trial=base["short_recovery_notes"]
                    record_timing(path.stem,ref,duration,base)
                    validate_notes(trial,duration)
                    require(len(trial)==len(base["notes"])+base["short_recovered_count"],"varied reattack accounting")
                    for n in base["notes"]:
                        require(any(all(q[k]==n[k] for k in ("start_ms","end_ms","pitch","velocity")) for q in trial),"varied reattack baseline mutation")
                    reattack_varied.append(dict(case=name,reference=ref,baseline=base["notes"],notes=trial,metrics=measure(ref,trial,50)))
        require(len(reattack_varied)==24,"varied reattack coverage")

        repeated_triples=[]
        for rate in (44100,48000,96000,192000):
            for pitch in (40,52,57):
                for durations in ((75,115,90),(115,75,90)):
                    name=f"triple_{rate}_{pitch}_{durations[0]}"
                    path=root/(name+".wav")
                    events=[(None,137,"")]+[(pitch,ms,"") for ms in durations]+[(pitch+3,160,""),(None,180,"")]
                    ref,duration=make_fixture(path,rate,events,0.010,2)
                    base=dense_analyse(args.exe.resolve(),path,8)
                    trial=base["short_recovery_notes"]
                    record_timing(path.stem,ref,duration,base)
                    validate_notes(trial,duration)
                    require(len(trial)==len(base["notes"])+base["short_recovered_count"],"triple recovery accounting")
                    repeated_triples.append(dict(case=name,reference=ref,baseline=base["notes"],notes=trial,metrics=measure(ref,trial,50)))
        require(len(repeated_triples)==24 and sum(r["metrics"]["reference"] for r in repeated_triples)==96,"true triple coverage")

        repeated_quads=[]
        for rate in (44100,48000,96000,192000):
            for pitch in (40,52,57):
                for durations in ((65,85,110,75),(110,65,75,85)):
                    name=f"quad_{rate}_{pitch}_{durations[0]}"
                    path=root/(name+".wav")
                    events=[(None,141,"")]+[(pitch,ms,"") for ms in durations]+[(pitch+3,155,""),(None,180,"")]
                    ref,duration=make_fixture(path,rate,events,0.010,2)
                    base=dense_analyse(args.exe.resolve(),path,8)
                    trial=base["short_recovery_notes"]
                    record_timing(path.stem,ref,duration,base)
                    validate_notes(trial,duration)
                    require(len(trial)==len(base["notes"])+base["short_recovered_count"],"quad recovery accounting")
                    repeated_quads.append(dict(case=name,reference=ref,baseline=base["notes"],notes=trial,metrics=measure(ref,trial,50)))
        require(len(repeated_quads)==24 and sum(r["metrics"]["reference"] for r in repeated_quads)==120,"quad coverage")







    require(len(rows)==26,"stress coverage")
    totals={}
    for mode in MODES:
        items=[r["modes"][mode] for r in rows]
        totals[mode]={k:sum(v["metrics"][k] for v in items) for k in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")}
        totals[mode]["rescued_frames"]=sum(v["rescued_frames"] for v in items)
        totals[mode]["analysis_frames"]=sum(v["analysis_frames"] for v in items)
        totals[mode]["ambiguous_seam_merges"]=sum(v["ambiguous_seam_merges"] for v in items)
        totals[mode]["boundary_clipped_notes"]=sum(v["boundary_clipped_notes"] for v in items)
        for key in ("supported_seam_merges","seam_energy_vetoes","seam_context_vetoes"):
            totals[mode][key]=sum(v[key] for v in items)
        totals[mode]["wall_total_ms"]=sum(v["timing"]["wall_ms"] for v in items)
        cpu=[v["timing"]["process_cpu_ms"] for v in items if v["timing"]["process_cpu_ms"] is not None]
        resident=[v["peak_process_resident_bytes"] for v in items if v["peak_process_resident_bytes"] is not None]
        totals[mode]["cpu_total_ms"]=sum(cpu) if cpu else None
        totals[mode]["peak_process_resident_bytes"]=max(resident) if resident else None
    trial=[r["short_recovery"] for r in rows]
    short_totals={k:sum(v["metrics"][k] for v in trial) for k in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")}
    short_totals["added"]=sum(v["added"] for v in trial)
    short_totals["wall_total_ms"]=sum(v["wall_ms"] for v in trial)
    cpu=[v["cpu_ms"] for v in trial if v["cpu_ms"] is not None]
    resident=[v["peak_process_resident_bytes"] for v in trial if v["peak_process_resident_bytes"] is not None]
    short_totals["cpu_total_ms"]=sum(cpu) if cpu else None
    short_totals["peak_process_resident_bytes"]=max(resident) if resident else None
    # Freeze the measured #90 result as a regression gate, not a claim
    # of accuracy on the independent held-out phrases or real recordings.
    require(short_totals["reference"]==99 and short_totals["true_positive"]==99 and short_totals["false_positive"]==0 and short_totals["octave_errors"]==0,"historical short recovery regression")
    require(sum(r["recovery"]["true_positive"] for r in reattacks)==24 and sum(r["recovery"]["false_positive"] for r in reattacks)==0,"off-seam reattack regression")
    heldout_totals={k:sum(r["recovery"][k] for r in heldout) for k in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")}
    report=dict(status="MEASURED_STRESS_SYNTHETIC_NOT_CERTIFIED",real_performed_phrase_status="NOT_TESTED",
                totals=totals,short_recovery_totals=short_totals,clips=rows,off_seam_reattacks=reattacks,
                independent_heldout=heldout,independent_heldout_totals=heldout_totals)
    # Measure onset sensitivity rather than treating a 50 ms match as exact.
    for row in heldout:
        row["onset_tolerance"]={str(t):measure(row["reference"],row["notes"],t) for t in (10,20,30,50)}
    tolerance_totals={str(t):{k:sum(r["onset_tolerance"][str(t)][k] for r in heldout) for k in ("true_positive","false_positive","false_negative","octave_errors")} for t in (10,20,30,50)}
    # Freeze the measured block 119 improvement on the controlled held-out corpus.
    require(heldout_totals["reference"]==72 and heldout_totals["true_positive"]==72 and heldout_totals["false_positive"]==0 and heldout_totals["octave_errors"]==0,"block 119 heldout regression")
    require(tolerance_totals["10"]["true_positive"]>=30,"block 119 strict onset regression")
    report["independent_onset_tolerance"]=tolerance_totals
    # Match each predicted note at most once, using the existing 50 ms tolerance.
    signed=[]
    for row in heldout:
        available=list(row["notes"])
        for ref in row["reference"]:
            candidates=[n for n in available if n["pitch"]==ref["pitch"] and abs(n["start_ms"]-ref["start_ms"])<=50]
            if not candidates:
                continue
            n=min(candidates,key=lambda x:abs(x["start_ms"]-ref["start_ms"]))
            available.remove(n)
            signed.append(dict(case=row["case"],pitch=ref["pitch"],onset_ms=n["start_ms"]-ref["start_ms"],offset_ms=n["end_ms"]-ref["end_ms"]))
    # Keep unmatched notes explicit, with nearest same-pitch evidence for diagnosis.
    misses=[]
    for row in heldout:
        available=list(row["notes"])
        for ref in row["reference"]:
            candidates=[n for n in available if n["pitch"]==ref["pitch"] and abs(n["start_ms"]-ref["start_ms"])<=50]
            if candidates:
                available.remove(min(candidates,key=lambda n:abs(n["start_ms"]-ref["start_ms"])))
            else:
                nearest=min((n for n in row["notes"] if n["pitch"]==ref["pitch"]),key=lambda n:abs(n["start_ms"]-ref["start_ms"]),default=None)
                misses.append(dict(case=row["case"],reference=ref,nearest_same_pitch=nearest))
    report["unmatched_reference_notes"]=misses
    report["repeat_gap_diagnostics"]=repeated
    require(sum(r["metrics"]["true_positive"] for r in extended)==36 and sum(r["metrics"]["false_positive"] for r in extended)==0 and sum(r["metrics"]["octave_errors"] for r in extended)==0,"extended low-register regression")
    report["extended_low_register"]=extended
    # Report results even when a regression rejects the experimental candidate.
    print("DI_ASCENDING_PRE_GATE",json.dumps(low_transitions,sort_keys=True,allow_nan=False))
    print("DI_DESCENDING_PRE_GATE",json.dumps(descending,sort_keys=True,allow_nan=False))
    # Keep unmatched transition notes visible even when the candidate fails its gate.
    transition_errors=[]
    for direction, cases in (("ascending",low_transitions),("descending",descending)):
        for row in cases:
            available=list(row["notes"])
            for ref in row["reference"]:
                candidates=[n for n in available if n["pitch"]==ref["pitch"] and abs(n["start_ms"]-ref["start_ms"])<=50]
                if not candidates:
                    transition_errors.append(dict(direction=direction,case=row["case"],reference=ref,matched=False))
                    continue
                chosen=min(candidates,key=lambda n:abs(n["start_ms"]-ref["start_ms"]))
                available.remove(chosen)
                transition_errors.append(dict(direction=direction,case=row["case"],reference=ref,matched=True,onset_error_ms=chosen["start_ms"]-ref["start_ms"],offset_error_ms=chosen["end_ms"]-ref["end_ms"]))
    matched=[r for r in transition_errors if r["matched"]]
    require(len(matched)==72,"transition timing coverage")
    timing_summary={}
    for key in ("onset_error_ms","offset_error_ms"):
        values=sorted(abs(r[key]) for r in matched)
        timing_summary[key]=dict(mae=sum(values)/len(values),p95=values[math.ceil(.95*len(values))-1],maximum=values[-1],within_5_ms=sum(x<=5 for x in values),within_10_ms=sum(x<=10 for x in values))
    report["transition_timing_summary"]=timing_summary
    print("DI_TRANSITION_TIMING_SUMMARY",json.dumps(timing_summary,sort_keys=True,allow_nan=False))
    report["transition_note_errors"]=transition_errors
    print("DI_TRANSITION_NOTE_ERRORS",json.dumps(transition_errors,sort_keys=True,allow_nan=False))
    # Retain the independent transition baseline while exploring recovery changes.
    require(sum(r["metrics"]["reference"] for r in low_transitions)==36 and sum(r["metrics"]["true_positive"] for r in low_transitions)==36 and sum(r["metrics"]["false_positive"] for r in low_transitions)==0 and sum(r["metrics"]["octave_errors"] for r in low_transitions)==0,"low transition regression")
    require(sum(r["metrics"]["true_positive"] for r in repeated)==24 and sum(r["metrics"]["false_positive"] for r in repeated)==0,"repeat gap regression")
    # Separate per-phrase processing cost from recognition quality.
    performance={}
    for name in ("wall_ms","cpu_ms","peak_process_resident_bytes"):
        values=[r[name] for r in heldout if r[name] is not None]
        require(all(math.isfinite(v) and v>=0 for v in values),"invalid recovery performance "+name)
        performance[name]=dict(count=len(values),median=sorted(values)[len(values)//2] if values else None,maximum=max(values) if values else None)
        if name!="peak_process_resident_bytes":
            performance[name]["total"]=sum(values) if values else None
    report["heldout_recovery_performance"]=performance
    print("DI_HELDOUT_RECOVERY_PERFORMANCE",json.dumps(performance,sort_keys=True,allow_nan=False))
    require(sum(r["metrics"]["reference"] for r in descending)==36 and sum(r["metrics"]["true_positive"] for r in descending)==36 and sum(r["metrics"]["false_positive"] for r in descending)==0 and sum(r["metrics"]["octave_errors"] for r in descending)==0,"descending transition regression")
    report["varied_diagnostics"]=varied
    print("DI_VARIED_CORPUS",json.dumps(varied,sort_keys=True,allow_nan=False))
    require(sum(r["metrics"]["reference"] for r in varied)==72 and sum(r["metrics"]["true_positive"] for r in varied)==72 and sum(r["metrics"]["false_positive"] for r in varied)==0 and sum(r["metrics"]["octave_errors"] for r in varied)==0,"varied corpus regression")
    report["negative_diagnostics"]=negative
    print("DI_NEGATIVE_CORPUS",json.dumps(negative,sort_keys=True,allow_nan=False))
    require(all(r["metrics"]["false_positive"]==0 for r in negative),"negative corpus false positive")
    report["reattack_varied_diagnostics"]=reattack_varied
    print("DI_REATTACK_VARIED",json.dumps(reattack_varied,sort_keys=True,allow_nan=False))
    rt={k:sum(r["metrics"][k] for r in reattack_varied) for k in ("reference","true_positive","false_positive","octave_errors")}
    require(rt["reference"]==72 and rt["true_positive"]==72 and rt["false_positive"]==0 and rt["octave_errors"]==0,"asymmetric reattack regression")
    report["true_triple_diagnostics"]=repeated_triples
    print("DI_TRUE_TRIPLE",json.dumps(repeated_triples,sort_keys=True,allow_nan=False))
    tt={k:sum(r["metrics"][k] for r in repeated_triples) for k in ("reference","true_positive","false_positive","octave_errors")}
    require(tt["reference"]==96 and tt["true_positive"]==96 and tt["false_positive"]==0 and tt["octave_errors"]==0,"true triple regression")
    report["true_quad_diagnostics"]=repeated_quads
    print("DI_TRUE_QUAD",json.dumps(repeated_quads,sort_keys=True,allow_nan=False))
    quad_totals={k:sum(r["metrics"][k] for r in repeated_quads) for k in ("reference","true_positive","false_positive","octave_errors")}
    print("DI_QUAD_SUMMARY",json.dumps(quad_totals,sort_keys=True))
    by_pitch={}
    for pitch in sorted({r["reference"][0]["pitch"] for r in repeated_quads}):
        pitch_rows=[r for r in repeated_quads if r["reference"][0]["pitch"]==pitch]
        by_pitch[str(pitch)]={str(tol):{k:sum(m[k] for m in [measure(r["reference"],r["notes"],tol) for r in pitch_rows]) for k in ("reference","true_positive","false_positive","octave_errors")} for tol in (10,20,35,50)}
    # Report unmatched reference events explicitly, without changing pass criteria.
    misses=[]
    for row in repeated_quads:
        remaining=list(row["notes"])
        for expected in row["reference"]:
            eligible=[n for n in remaining if n["pitch"]==expected["pitch"] and abs(n["start_ms"]-expected["start_ms"])<=50]
            if eligible:
                remaining.remove(min(eligible,key=lambda n:abs(n["start_ms"]-expected["start_ms"])))
            else:
                misses.append(dict(case=row["case"],reference=expected,baseline=row["baseline"],candidate=row["notes"]))
    report["quad_unmatched_reference_diagnostics"]=misses
    print("DI_QUAD_UNMATCHED_REFERENCE",json.dumps(misses,sort_keys=True,allow_nan=False))
    report["quad_by_pitch_tolerance"]=by_pitch
    timing_totals={str(t):{k:sum(measure(r["reference"],r["notes"],t)[k] for r in repeated_quads) for k in ("reference","true_positive","false_positive","false_negative","octave_errors")} for t in (10,20,35,50)}
    report["quad_timing_totals"]=timing_totals
    print("DI_QUAD_TIMING_TOTALS",json.dumps(timing_totals,sort_keys=True))
    require(timing_totals["20"]["true_positive"]>=76,"QUAD 20 ms timing regression")
    print("DI_QUAD_BY_PITCH_TOLERANCE",json.dumps(by_pitch,sort_keys=True))
    require(by_pitch["40"]["50"]["true_positive"]>=36 and by_pitch["52"]["50"]["true_positive"]==40 and by_pitch["57"]["50"]["true_positive"]==40,"quad register regression")
    require(quad_totals["reference"]==120 and quad_totals["true_positive"]==120 and quad_totals["false_positive"]==0 and quad_totals["octave_errors"]==0,"ZERO FALSE POSITIVE: QUAD 120/120 required")
    require(all(by_pitch[p]["35"]["true_positive"]==40 and by_pitch[p]["35"]["false_positive"]==0 and by_pitch[p]["35"]["octave_errors"]==0 for p in ("40","52","57")),"ZERO FALSE POSITIVE: each QUAD register must pass at 35 ms")
    report["articulation_diagnostics"]=articulation
    print("DI_ARTICULATION_CORPUS",json.dumps(articulation,sort_keys=True,allow_nan=False))
    for variant, expected, floor in (("vibrato",24,24),("reattack",36,36)):
        cases=[r for r in articulation if r["case"].endswith("_"+variant)]
        require(len(cases)==12,"articulation subgroup coverage")
        totals={k:sum(r["metrics"][k] for r in cases) for k in ("reference","true_positive","false_positive","octave_errors")}
        require(totals["reference"]==expected and totals["true_positive"]>=floor and totals["false_positive"]==0 and totals["octave_errors"]==0,"articulation recognition regression: "+variant)
    report["descending_transition_diagnostics"]=descending
    print("DI_DESCENDING_TRANSITIONS",json.dumps(descending,sort_keys=True,allow_nan=False))
    report["low_transition_diagnostics"]=low_transitions
    print("DI_LOW_TRANSITIONS",json.dumps(low_transitions,sort_keys=True,allow_nan=False))
    print("DI_EXTENDED_LOW_REGISTER",json.dumps(extended,sort_keys=True,allow_nan=False))
    print("DI_UNMATCHED_REFERENCE",json.dumps(misses,sort_keys=True,allow_nan=False))
    report["signed_boundary_errors"]=signed
    print("DI_SIGNED_BOUNDARIES",json.dumps(signed,sort_keys=True,allow_nan=False))
    print("DI_TRANSIENT_TOLERANCE",json.dumps(tolerance_totals,sort_keys=True))
    print("DI_INDEPENDENT_HELDOUT_SUMMARY",json.dumps(heldout_totals,sort_keys=True))
    for row in heldout:
        print("DI_INDEPENDENT_HELDOUT_CASE",json.dumps(row,sort_keys=True,allow_nan=False))
    print("DI_SHORT_RECOVERY_SUMMARY",json.dumps(short_totals,sort_keys=True))
    for row in reattacks:
        print("DI_OFF_SEAM_REATTACK",json.dumps(row,sort_keys=True,allow_nan=False))
    timing_groups={}
    for group in ("quad","all","negative","articulation","triple","extended_low","low_transition","descending_low"):
        cases=[r for r in timing_trials if group=="all" or r["case"].startswith(group+"_")]
        timing_groups[group]={kind:{str(t):{k:sum(r[kind][str(t)][k] for r in cases) for k in ("reference","true_positive","false_positive","false_negative","octave_errors")} for t in (10,20,35,50)} for kind in ("baseline","candidate")}
    report["timing_experiment"]=timing_groups
    report["timing_experiment_cases"]=timing_trials
    print("DI_TIMING_EXPERIMENT",json.dumps(timing_groups,sort_keys=True))
    for row in timing_trials:
        print("DI_TIMING_EXPERIMENT_CASE",json.dumps(row,sort_keys=True))
    require(timing_groups["quad"]["candidate"]["35"]["true_positive"]==120 and timing_groups["quad"]["candidate"]["35"]["false_positive"]==0,"timing candidate QUAD 35 ms regression")
    for t in ("10","20"):
        require(timing_groups["quad"]["candidate"][t]["true_positive"]==120 and timing_groups["quad"]["candidate"][t]["false_positive"]==0 and timing_groups["quad"]["candidate"][t]["octave_errors"]==0,"SUB-10 QUAD regression at "+t+" ms")
    by_rate={}
    for rate in (44100,48000,96000,192000):
        selected=[r for r in timing_trials if r["case"].startswith("quad_") and r["rate"]==rate]
        require(len(selected)==6,"QUAD sample-rate coverage")
        by_rate[str(rate)]={str(t):{k:sum(r["candidate"][str(t)][k] for r in selected) for k in ("reference","true_positive","false_positive","false_negative","octave_errors")} for t in (10,20,35,50)}
    report["quad_timing_by_rate"]=by_rate
    print("DI_SUB10_QUAD_BY_RATE",json.dumps(by_rate,sort_keys=True))
    for rate,results in by_rate.items():
        for t,m in results.items():
            require(m["reference"]==30 and m["true_positive"]==30 and m["false_positive"]==0 and m["octave_errors"]==0,"SUB-10 sample-rate regression: "+rate+" / "+t)
    require(len(timing_trials)==236 and len({r["case"] for r in timing_trials})==236,"COMBINED corpus coverage regression")
    for t in ("10","20","35","50"):
        m=timing_groups["all"]["candidate"][t]
        require(m["reference"]==747 and m["true_positive"]==747 and m["false_positive"]==0 and m["false_negative"]==0 and m["octave_errors"]==0,"ABSOLUTE PRECISION regression "+t)
        n=timing_groups["negative"]["candidate"][t]
        require(n["reference"]==0 and n["false_positive"]==0,"COMBINED negative-control regression "+t)
    for t,floor in (("10",747),("20",747),("35",747),("50",747)):
        require(timing_groups["all"]["candidate"][t]["true_positive"]>=floor,"COMBINED aggregate timing regression "+t)
    require(timing_groups["all"]["candidate"]["50"]["false_positive"]==0 and timing_groups["all"]["candidate"]["50"]["octave_errors"]==0,"COMBINED recognition regression")
    require(timing_groups["extended_low"]["candidate"]["10"]["true_positive"]>=36 and timing_groups["articulation"]["candidate"]["10"]["true_positive"]==60,"COMBINED subgroup regression")
    require(timing_groups["descending_low"]["candidate"]["10"]["true_positive"]==36 and timing_groups["low_transition"]["candidate"]["10"]["true_positive"]==36,"COMBINED transition subgroup regression")
    require(timing_groups["triple"]["candidate"]["10"]["true_positive"]==96 and timing_groups["triple"]["candidate"]["10"]["false_positive"]==0,"TRIPLE SUB-10 regression")
    require(all(r["candidate"]["50"]["true_positive"]>=r["baseline"]["50"]["true_positive"] and r["candidate"]["50"]["false_positive"]<=r["baseline"]["50"]["false_positive"] and r["candidate"]["50"]["octave_errors"]<=r["baseline"]["50"]["octave_errors"] for r in timing_trials),"timing candidate per-case recognition regression")
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("DI_STRESS_SUMMARY",json.dumps(totals,sort_keys=True))
    for row in rows:
        print("DI_STRESS_CASE",json.dumps(row,sort_keys=True,allow_nan=False))
if __name__=="__main__":
    main()
