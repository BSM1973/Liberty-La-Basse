"""Verify original Fashionbass DI noises and convert float WAVs to PCM24."""
import argparse
import hashlib
import json
import math
import pathlib
import struct
import wave
from prepare_bass_multisample import acquire

SPEC=pathlib.Path(__file__).with_name("bass_noise_sources.json")

def convert(raw):
    if raw[:4]!=b"RIFF" or raw[8:12]!=b"WAVE" or struct.unpack_from("<I",raw,4)[0]+8!=len(raw):
        raise ValueError("invalid WAV container")
    fmt=pcm=None
    i=12
    while i+8<=len(raw):
        tag,n=struct.unpack_from("<4sI",raw,i);i+=8
        if i+n>len(raw): raise ValueError("truncated chunk")
        if tag==b"fmt ":fmt=struct.unpack_from("<HHIIHH",raw,i)
        if tag==b"data":pcm=raw[i:i+n]
        i+=n+(n&1)
    if fmt!=(3,1,44100,176400,4,32) or pcm is None or len(pcm)%4:
        raise ValueError("expected float32 mono 44.1 kHz")
    frames=len(pcm)//4
    if not 22050<=frames<=44100:raise ValueError("unexpected noise duration")
    out=bytearray()
    for (x,) in struct.iter_unpack("<f",pcm):
        if not math.isfinite(x) or abs(x)>1:raise ValueError("invalid sample")
        out.extend(int(max(-8388608,min(8388607,round(x*8388608)))).to_bytes(3,"little",signed=True))
    return bytes(out),frames

def prepare(out, cache):
    spec=json.loads(SPEC.read_text(encoding="utf-8"))
    samples=spec["samples"]
    if len(samples)!=10 or {(e["kind"],e["rr"]) for e in samples}!={(k,r) for k in ("contact","fret") for r in range(5)}:
        raise ValueError("invalid noise bank")
    out.mkdir(parents=True,exist_ok=True);cache.mkdir(parents=True,exist_ok=True)
    base=f"https://raw.githubusercontent.com/{spec['repo']}/{spec['commit']}/"
    license_data=acquire(base+"LICENSE",cache/"LICENSE",spec["license_blob"],7048)
    if b"CC0 1.0 Universal" not in license_data:raise ValueError("license mismatch")
    (out/"LICENSE-noise.txt").write_bytes(license_data)
    result=[]
    for e in samples:
        raw=acquire(base+e["path"],cache/e["file"],e["sha"],e["size"])
        pcm,frames=convert(raw)
        target=out/e["file"]
        with wave.open(str(target),"wb") as w:
            w.setparams((1,3,44100,0,"NONE","not compressed"));w.writeframes(pcm)
        result.append({**e,"frames":frames,"source_sha256":hashlib.sha256(raw).hexdigest(),
            "pcm_sha256":hashlib.sha256(pcm).hexdigest(),"wav_sha256":hashlib.sha256(target.read_bytes()).hexdigest()})
    if len({e["pcm_sha256"] for e in result})!=10:raise ValueError("duplicate recording")
    (out/"manifest-noise.json").write_text(json.dumps({**spec,"copyright":"2014 Karoryfer Lecolds / D. Smolken","conversion":"float32 mono to PCM24, no normalization","samples":result},indent=2)+"\n",encoding="utf-8")
    print("G5.7: 10 distinct original DI noises verified")
if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--out",type=pathlib.Path,required=True)
    p.add_argument("--cache",type=pathlib.Path,required=True)
    a=p.parse_args();prepare(a.out,a.cache)
