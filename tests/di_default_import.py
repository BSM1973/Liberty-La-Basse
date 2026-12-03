"""Verify the actual default AUDIO TRACKER import route in standard/preview builds."""
import argparse
import json
import math
import pathlib
import struct
import tempfile
import wave
from di_benchmark import analyse, require, validate_notes

def write_fixture(path,rate,channels,events):
    with wave.open(str(path),"wb") as w:
        w.setparams((channels,2,rate,0,"NONE","not compressed"))
        raw=bytearray()
        for pitch,ms in events:
            count=round(rate*ms/1000)
            for i in range(count):
                v=0 if pitch is None else round(12000*min(1,(i+1)/max(1,rate*.005),(count-i)/max(1,rate*.008))*math.sin(2*math.pi*440*2**((pitch-69)/12)*i/rate))
                raw.extend(struct.pack("<h",v))
                if channels==2:
                    raw.extend(struct.pack("<h",v//2))
        w.writeframes(raw)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",required=True,type=pathlib.Path)
    parser.add_argument("--expected",required=True,type=int,choices=(2,120))
    parser.add_argument("--report",required=True,type=pathlib.Path)
    args=parser.parse_args()
    rows=[]
    with tempfile.TemporaryDirectory() as tmp:
        root=pathlib.Path(tmp)
        scenarios=[
            ("low_b",44100,1,[(23,900),(None,150)],{23}),
            ("stereo_register",48000,2,[(28,300),(None,150),(45,450)],{28,45}),
            ("silence",16000,1,[(None,1000)],set()),
            ("repeat",16000,1,[(40,350),(None,150),(40,350)],{40}),
        ]
        for name,rate,channels,events,pitches in scenarios:
            path=root/(name+".wav")
            write_fixture(path,rate,channels,events)
            actual=analyse(args.exe.resolve(),path,-1,expected_default=args.expected)
            explicit=analyse(args.exe.resolve(),path,args.expected)
            for key in ("duration_ms","bin_ms","sample_rate","pitch_bins","notes","unpitched_candidates","short_frames_selected","short_frames_evaluated","rescued_frames"):
                require(actual[key]==explicit[key],"default route differs: "+name+" "+key)
            validate_notes(actual["notes"],actual["duration_ms"])
            require({n["pitch"] for n in actual["notes"]}==pitches,"pitch smoke test "+name)
            require(actual["rescued_frames"]==0 and actual["recovery_tried_frames"]==0,"recovery must be disabled")
            if name=="repeat":
                require(len(actual["notes"])==2,"reattack smoke test")
            rows.append(dict(case=name,expected_mode=args.expected,mode=actual["analysis_mode"],sample_rate=rate,channels=channels,notes=actual["notes"],equivalent=True))
    report=dict(status="PASS_DEFAULT_ROUTE_SYNTHETIC_ONLY",expected_mode=args.expected,checks=len(rows),clips=rows)
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+"\n",encoding="utf-8")
    print("DI_DEFAULT_IMPORT",json.dumps(report,sort_keys=True))
if __name__=="__main__":
    main()
