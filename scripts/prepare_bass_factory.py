"""Reproducibly prepare original CC0 FreePats Yamaha RBX WAVs for embedding."""
import argparse, hashlib, json, pathlib, shutil, tempfile, urllib.request, wave
import py7zr
SOURCES = {
    "finger": ("FingerBassYR", "7a8075f8560c0f397283b221e35139473a2517a6fc427beed4f3fffa0619333d"),
    "pick": ("PickedBassYR", "ba301f87e5e677d486d0c112950006531523479e54b891aef21dc71b754a0e3a"),
}
ROOT = "https://github.com/freepats/electric-bass-YR/releases/download/2019-09-30/"
NAMES = ["E","F","F#","G","G#","A","A#","B","C","C#","D","D#"]
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def prepare(out, cache):
    out.mkdir(parents=True, exist_ok=True)
    cache.mkdir(parents=True, exist_ok=True)
    result = []
    for mode,(name,digest) in SOURCES.items():
        archive=cache/(mode+".7z")
        if not archive.exists():
            temp=archive.with_suffix(".tmp")
            with urllib.request.urlopen(ROOT+name+"-SFZ%2BWAV-20190930.7z",timeout=60) as response, temp.open("wb") as target:
                shutil.copyfileobj(response,target)
            if sha(temp)!=digest: raise ValueError("archive SHA-256 mismatch")
            temp.replace(archive)
        if sha(archive)!=digest: raise ValueError("archive SHA-256 mismatch: "+mode)
        with tempfile.TemporaryDirectory() as d:
            base=pathlib.Path(d)
            with py7zr.SevenZipFile(archive) as z:
                # The archive is pinned; additionally reject traversal and symlinks.
                for entry in z.list():
                    p=pathlib.PurePosixPath(entry.filename)
                    if p.is_absolute() or ".." in p.parts or getattr(entry,"is_symlink",False): raise ValueError("unsafe archive entry")
                z.extractall(base)
            folder=base/(name+" SFZ+WAV-20190930")
            if "CC0" not in (folder/"LICENSE.txt").read_text(encoding="utf-8"): raise ValueError("missing CC0 license")
            shutil.copyfile(folder/"LICENSE.txt",out/("LICENSE-"+mode+".txt"))
            shutil.copyfile(folder/"README.txt",out/("README-"+mode+".txt"))
            for note,stem in enumerate(NAMES+(["E2"] if mode=="pick" else []),28):
                source=folder/"samples"/mode/(stem+".wav")
                with wave.open(str(source),"rb") as w:
                    if (w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getcomptype()) != (1,3,44100,"NONE") or not 44100 < w.getnframes() < 441000: raise ValueError("unexpected WAV "+str(source))
                    count=w.getnframes()
                target=out/f"{mode}_{note}.wav"
                shutil.copyfile(source,target)
                result.append({"file":target.name,"root":note,"technique":mode,"frames":count,"sha256":sha(target)})
    (out/"manifest.json").write_text(json.dumps({"license":"CC0-1.0","instrument":"Yamaha RBX","author":"Andrea Biasior","release":"2019-09-30","samples":result},indent=2)+"\n",encoding="utf-8")
    print("G5.1: verified",len(result),"original mono 24-bit / 44.1 kHz recordings")
if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("--out",type=pathlib.Path,required=True);p.add_argument("--cache",type=pathlib.Path,required=True);a=p.parse_args();prepare(a.out,a.cache)
