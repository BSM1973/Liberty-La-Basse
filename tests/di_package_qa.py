"""Package the standard native DI QA executable and local tools; never include private recordings."""
import argparse
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT=pathlib.Path(__file__).resolve().parents[1]
def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--arch",required=True,choices=("macOS-ARM64","Windows-x64"))
    p.add_argument("--sha",required=True)
    p.add_argument("--out",required=True,type=pathlib.Path)
    a=p.parse_args()
    if not re.fullmatch(r"[a-f0-9]{40}",a.sha):
        raise ValueError("expected full candidate SHA")
    exe_name="StyleUIQA.exe" if a.arch=="Windows-x64" else "StyleUIQA"
    exe=ROOT/"build"/"StyleUIQA_artefacts"/"Release"/exe_name
    if not exe.is_file():
        raise FileNotFoundError(exe)
    a.out.mkdir(parents=True,exist_ok=True)
    archive=a.out.resolve()/("La-Basse-DI-QA-"+a.arch+".tar.gz")
    with tempfile.TemporaryDirectory() as tmp:
        base=pathlib.Path(tmp)
        stage=base/"La-Basse-DI-QA"
        stage.mkdir()
        (stage/"bin").mkdir(); (stage/"tests").mkdir()
        binary=stage/"bin"/exe_name
        shutil.copy2(exe,binary)
        binary.chmod(0o755)
        for f in sorted((ROOT/"tests").glob("di_*.py")):
            shutil.copy2(f,stage/"tests"/f.name)
        shutil.copy2(ROOT/"tests"/"di-performed-manifest.template.json",stage/"manifest.template.json")
        shutil.copy2(ROOT/"tests"/"di-independent-manifest.template.json",stage/"independent-manifest.template.json")
        shutil.copy2(ROOT/"docs"/"qa-g4-performed-articulation.md",stage/"G41-PROTOCOL.md")
        shutil.copy2(ROOT/"docs"/"qa-g42-midi-expression.md",stage/"G42-MIDI-EXPRESSION.md")
        shutil.copy2(ROOT/"docs"/"qa-g43-articulation-mapping.md",stage/"G43-ARTICULATION-MAPPING.md")
        shutil.copy2(ROOT/"docs"/"qa-g44-midi-humanization.md",stage/"G44-MIDI-HUMANIZATION.md")
        shutil.copy2(ROOT/"docs"/"qa-sub10-absolute-precision.md",stage/"PROTOCOL.md")
        guide=(
            "LIBERTY LA BASSE - LOCAL DI QA ONLY\n"
            "Not a commercial plugin installer or a real-performance certification.\n"
            "Requires Python 3.12. The macOS executable may require local approval.\n"
            "Do not publish private WAV files or annotations.\n\n"
            "From the extracted directory, check the tool with:\n"
            "python tests/di_performed_local.py --self-test\n"
            "python tests/di_performed_native_smoke.py --exe bin/"+exe_name+"\n\n"
            "Copy manifest.template.json beside your authorized WAV recordings outside the kit.\n"
            "Populate it with independent annotations and permissions according to PROTOCOL.md.\n"
            "Then run (replace local paths):\n"
            "python tests/di_performed_local.py --validate-only --manifest /path/manifest.json\n"
            "python tests/di_performed_local.py --exe bin/"+exe_name+
            " --candidate-sha "+a.sha+" --manifest /path/manifest.json --report /path/report.json\n"
            "The same candidate and manifest are needed on both platforms.\n"
            "Before annotation, inventory private captured WAVs with tests/di_articulation_acquire.py --capture-dir /path/corpus --report /path/inventory.json.\n"
            "For independent articulation admission use independent-manifest.template.json, G41-PROTOCOL.md, and tests/di_articulation_independent.py.\n"
            "No real recordings or measured performed results are included.\n")
        (stage/"README.txt").write_text(guide,encoding="utf-8")
        metadata=dict(status="QA_ONLY_NOT_CERTIFIED",candidate_commit=a.sha,architecture=a.arch,
                      workflow_run=os.environ.get("GITHUB_RUN_ID"),standard_build=True,
                      files={f.relative_to(stage).as_posix():digest(f) for f in sorted(stage.rglob("*")) if f.is_file()})
        (stage/"BUILD-IDENTITY.json").write_text(json.dumps(metadata,indent=2)+"\n",encoding="utf-8")
        with tarfile.open(archive,"w:gz") as tar:
            tar.add(stage,arcname=stage.name)
        # Re-extract the produced archive, check all file digests, then run the
        # actual generated-audio pipeline from the distributable package.
        unpack=base/"unpacked"; unpack.mkdir()
        with tarfile.open(archive,"r:gz") as tar:
            tar.extractall(unpack,filter="data")
        kit=unpack/stage.name
        for rel,expected in metadata["files"].items():
            if digest(kit/rel)!=expected:
                raise ValueError("archive digest mismatch: "+rel)
        subprocess.run([sys.executable,str(kit/"tests"/"di_performed_native_smoke.py"),
                        "--exe",str(kit/"bin"/exe_name)],cwd=kit,check=True,timeout=900)
    print("DI QA PACKAGE SMOKE PASS",archive.name,digest(archive))
if __name__=="__main__":
    main()
