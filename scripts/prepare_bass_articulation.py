"""Build the real CC0 ghost, staccato and release sample bank."""
import argparse
import concurrent.futures
import hashlib
import json
import pathlib
import struct
import wave
from prepare_bass_multisample import acquire, ROOTS

def prepare(out, cache):
    spec = json.loads(pathlib.Path(__file__).with_name("bass_articulation_sources.json").read_text(encoding="utf-8"))
    samples = spec["samples"]
    expected = {(a, r, l, rr) for a, layers in ((5,2),(18,1),(20,1)) for r in ROOTS for l in range(layers) for rr in range(2)}
    if len(samples) != 64 or {(e["art"],e["root"],e["layer"],e["rr"]) for e in samples} != expected or len({e["sha"] for e in samples}) != 64:
        raise ValueError("invalid or duplicate articulation matrix")
    out.mkdir(parents=True,exist_ok=True)
    cache.mkdir(parents=True,exist_ok=True)
    base = f"https://raw.githubusercontent.com/{spec['repo']}/{spec['commit']}/"
    license_data = acquire(base+"license",cache/"license","1625c1793607996fcfc46420e8aa2f3d2b7efd1e")
    if b"CC0 1.0 Universal" not in license_data:
        raise ValueError("unexpected license")
    (out/"LICENSE-articulation.txt").write_bytes(license_data)
    def one(e):
        data = acquire(base+e["path"],cache/e["file"],e["sha"],e["size"])
        target = out/e["file"]
        target.write_bytes(data)
        with wave.open(str(target),"rb") as w:
            if (w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getcomptype()) != (1,3,44100,"NONE"):
                raise ValueError(f"unexpected audio format {target}")
            frames=w.getnframes()
            pcm=w.readframes(frames)
            if frames<1000 or len(pcm)!=frames*3:
                raise ValueError(f"invalid recording {target}")
        # Some original release WAVs count a zero alignment byte in the
        # data chunk length. Preserve every complete PCM frame and emit a
        # canonical RIFF header with the pad outside the data chunk.
        offset=12
        while offset+8<=len(data):
            tag,size=struct.unpack_from("<4sI",data,offset)
            if tag==b"data":
                raw=data[offset+8:offset+8+size]
                if raw not in (pcm,pcm+b"\0"):
                    raise ValueError(f"unexpected PCM alignment {target}")
                break
            offset+=8+size+(size&1)
        else:
            raise ValueError(f"missing PCM chunk {target}")
        body=b"WAVEfmt "+struct.pack("<IHHIIHH",16,1,1,44100,132300,3,24)+b"data"+struct.pack("<I",len(pcm))+pcm+(b"\0" if len(pcm)&1 else b"")
        canonical=b"RIFF"+struct.pack("<I",len(body))+body
        target.write_bytes(canonical)
        return {**e,"source_sha256":hashlib.sha256(data).hexdigest(),"sha256":hashlib.sha256(canonical).hexdigest(),"pcm_sha256":hashlib.sha256(pcm).hexdigest(),"frames":frames}
    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        result=list(pool.map(one,samples))
    if len({e["pcm_sha256"] for e in result})!=64:
        raise ValueError("duplicate articulation PCM")
    (out/"manifest-articulation.json").write_text(json.dumps({**spec,"samples":result},indent=2)+"\n",encoding="utf-8")
    print("G5.3: 64 distinct recorded articulations verified")

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--out",type=pathlib.Path,required=True)
    p.add_argument("--cache",type=pathlib.Path,required=True)
    a=p.parse_args()
    prepare(a.out,a.cache)
