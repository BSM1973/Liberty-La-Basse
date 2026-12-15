"""Run generated audio through actual SUB-10 engine then test native timeline model."""
import argparse
import math
import subprocess
import tempfile
from pathlib import Path
from di_benchmark import require
from di_resolution_stress import make_fixture, dense_analyse

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe",required=True,type=Path)
    p.add_argument("--timeline",required=True,type=Path)
    a=p.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        for rate in (44100,48000,96000,192000):
            audio=Path(tmp)/("candidate-"+str(rate)+".wav")
            make_fixture(audio,rate,[(None,100,""),(45,300,""),(52,300,""),(None,180,"")])
            native=dense_analyse(a.exe.resolve(),audio,8)
            notes=native["timing_experiment_notes"]
            require(native["sample_rate"]==rate and [n["pitch"] for n in notes]==[45,52],"unexpected native fixture notes")
            scale=rate*256/1000
            tick=lambda ms:math.floor(ms*scale+.5)
            data=[f'{rate} {native["timeline_duration_ticks"]} {len(notes)}']
            data.extend(f'{tick(n["start_ms"])} {tick(n["end_ms"])} {n["pitch"]} {n["velocity"]}' for n in notes)
            result=subprocess.run([str(a.timeline.resolve())],input="\n".join(data)+"\n",
                capture_output=True,text=True,encoding="utf-8",timeout=30)
            require(result.returncode==0 and f"SUB10_TIMELINE_NATIVE_PASS {rate} 2" in result.stdout,
                    "candidate timeline integration QA failed: "+str(result.returncode)+" "+result.stderr)
            for check in ("GESTURES","GUI"):
                require(f"SUB10_PIANO_ROLL_{check}_PASS {rate} 2" in result.stdout.splitlines(),
                        f"missing piano roll {check} result at {rate} Hz")
            if rate==48000:
                for width in (776,1034,1292):
                    require(f"SUB10_PIANO_ROLL_PNG_PASS {width} 480" in result.stdout.splitlines(),
                            f"missing verified piano roll PNG at {width} px")
            print(result.stdout.strip())
    print("SUB10 TIMELINE BRIDGE QA PASS; GENERATED AUDIO ONLY; NO PRODUCTION ENABLEMENT")

if __name__=="__main__":
    main()
