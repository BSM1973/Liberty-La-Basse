"""Exercise the actual evaluator CLI and native executable with generated audio only."""
import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from di_benchmark import require
from di_resolution_stress import make_fixture
from di_performed_compare import compare

def run(args,success=True):
    p=subprocess.run([sys.executable,str(Path(__file__).with_name("di_performed_local.py")),*args],
                     capture_output=True,text=True,encoding="utf-8",timeout=600)
    require((p.returncode==0)==success,"unexpected evaluator outcome: "+p.stderr[-2000:])
    return p

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",required=True,type=Path)
    args=parser.parse_args()
    exe=args.exe.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        folder=Path(tmp); clips=[]
        for i,rate in enumerate((44100,48000,96000,192000)):
            audio=folder/("fixture-"+str(rate)+".wav")
            notes,duration=make_fixture(audio,rate,[(None,100,""),(45,300,""),(52,300,""),(None,180,"")])
            clips.append(dict(id="fixture"+str(i),audio=audio.name,performer="synthetic"+str(i),session="synthetic"+str(i),
                instrument="synthetic",rights="generated fixture only",sha256=hashlib.sha256(audio.read_bytes()).hexdigest(),
                source_type="synthetic_smoke",permission="generated_test_fixture",split="development" if i%2==0 else "heldout",
                strings=4,sample_rate=rate,techniques=["mixed"],annotation_method="generated event reference",
                annotation_uncertainty_ms=0,annotation_independent=True,notes=notes,
                unpitched_intervals=[dict(start_ms=0,end_ms=100,kind="silence"),dict(start_ms=700,end_ms=duration,kind="silence")]))
        manifest=folder/"manifest.json"; report=folder/"report.json"
        manifest.write_text(json.dumps(dict(schema=2,clips=clips)),encoding="utf-8")
        base=["--manifest",str(manifest)]
        rejected=run(base+["--validate-only"],False)
        require("explicit performed DI authorization required" in rejected.stderr,"wrong synthetic rejection")
        intake=json.loads(run(base+["--validate-only","--synthetic-smoke"]).stdout)
        require(intake["status"]=="SYNTHETIC_INTAKE_ONLY","incorrect intake status")
        require(all(intake["coverage"][s]["clips"]==2 for s in ("development","heldout")),"coverage mismatch")
        run(base+["--synthetic-smoke","--exe",str(exe),"--candidate-sha","0"*40,"--report",str(report)])
        r=json.loads(report.read_text(encoding="utf-8"))
        require(r["status"]=="SYNTHETIC_NATIVE_SMOKE_NOT_PERFORMED","incorrect report status")
        require(len(r["clips"])==4 and {c["sample_rate"] for c in r["clips"]}=={44100,48000,96000,192000},"rate coverage")
        require(r["identity"]["executable_sha256"]==hashlib.sha256(exe.read_bytes()).hexdigest(),"executable digest mismatch")
        for mode in ("recovery","timing_experiment"):
            require(r["totals"][mode]["50"]["reference"]==8,"reference count")
            require(r["totals"][mode]["50"]["true_positive"]==8,"native fixture recognition regression")
        try:
            compare(r,r)
        except ValueError as exc:
            require(str(exc)=="performed report required","unexpected comparison rejection")
        else:
            raise AssertionError("synthetic report accepted as performed evidence")
        print("NATIVE DI PIPELINE SMOKE PASS; 4 GENERATED WAVS, 8 NOTES, NO PERFORMED AUDIO")

if __name__=="__main__":
    main()
