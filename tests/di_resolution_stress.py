"""Stress short-note/temporal resolution and vibrato, never physical DI certification."""
import argparse
import json
import math
import pathlib
import random
import struct
import tempfile
import wave
from di_benchmark import analyse, measure, validate_notes, require, timing
from di_heldout_phrases import overlap_metrics

MODES={"fixed120":120,"pruned":2,"recovery50":4,"recovery40":5}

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
    ]
    with tempfile.TemporaryDirectory() as tmp:
        root=pathlib.Path(tmp)
        for name,rate,channels,events,noise in scenarios:
            path=root/(name+".wav")
            ref,duration=make_fixture(path,rate,events,noise,channels)
            validate_notes(ref,duration,True)
            values={}
            for mode,id in MODES.items():
                native=analyse(args.exe.resolve(),path,id)
                require(native["sample_rate"]==rate and abs(native["duration_ms"]-duration)<=1,"input metadata")
                validate_notes(native["notes"],native["duration_ms"])
                values[mode]=native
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
                    rescued_frames=native["rescued_frames"],accepted_frames=native["recovery_accepted_frames"],timing=timing(native))
            rows.append(row)
    require(len(rows)==16,"stress coverage")
    totals={}
    for mode in MODES:
        items=[r["modes"][mode] for r in rows]
        totals[mode]={k:sum(v["metrics"][k] for v in items) for k in ("reference","predicted","true_positive","false_positive","false_negative","octave_errors")}
        totals[mode]["rescued_frames"]=sum(v["rescued_frames"] for v in items)
    report=dict(status="MEASURED_STRESS_SYNTHETIC_NOT_CERTIFIED",real_performed_phrase_status="NOT_TESTED",
                totals=totals,clips=rows)
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("DI_STRESS_SUMMARY",json.dumps(totals,sort_keys=True))
    for row in rows:
        print("DI_STRESS_CASE",json.dumps(row,sort_keys=True,allow_nan=False))
if __name__=="__main__":
    main()
