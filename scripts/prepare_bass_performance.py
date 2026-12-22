"""G5.4: verify licensed real slap/pop and picked-muted recordings, without synthesis."""
import argparse, concurrent.futures, hashlib, io, json, pathlib, urllib.request, wave, zipfile
from prepare_bass_multisample import acquire, blob_id

MUTE_ROOTS=(28,34,40,46,52,58,64)
JON_REPO="J0rgeSerran0/Decent-Sampler-Samples"
JON_COMMIT="32a404c81b312c65573adb4b9684ebd8ad9bdd1b"
JON_PATH="Samples/Others/DS/Jonpv%20Slap%20Bass.dslibrary"
JON_BLOB="828f992464b83a66779a14e71f280eff8325cef6"
JON_SIZE=7567952
CREDIT="""Jonpv Slap Bass — recorded by the original author (Jonpv), public domain dedication:
https://www.reddit.com/r/Bitwig/comments/e5jt15/slap_bass_multisample_96mb_3x_round_robin_sampled/
The original author identifies B0–C#2 as thumb slaps, D2–F3 as pops.
Source conversion: J0rgeSerran0/Decent-Sampler-Samples, pinned commit 32a404c81b312c65573adb4b9684ebd8ad9bdd1b.
Only recorded WAV audio is used; preset, artwork, layout and other assets are not copied.
The conversion contains one take per pitch, no independent velocity layers or alternate takes.

Pastabass — Space Coyote (recording), D. Smolken / Karoryfer Samples (editing and mapping).
CC0-1.0, https://github.com/sfzinstruments/karoryfer.pastabass
Tagliatelle: picked, muted, flatwound Squier Bass VI. Muting hand is not specified; no independently certified palm-mute or dead-note takes.
"""

def jon_archive(cache):
    if not cache.exists():
        url=f"https://raw.githubusercontent.com/{JON_REPO}/{JON_COMMIT}/{JON_PATH}"
        with urllib.request.urlopen(url,timeout=90) as response:
            data=response.read(JON_SIZE+1)
        if len(data)!=JON_SIZE or blob_id(data)!=JON_BLOB:
            raise ValueError("unexpected slap/pop archive")
        cache.write_bytes(data)
    data=cache.read_bytes()
    if len(data)!=JON_SIZE or blob_id(data)!=JON_BLOB: raise ValueError("slap/pop Git blob mismatch")
    return data

def verify(data):
    with wave.open(io.BytesIO(data),"rb") as w:
        if (w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getcomptype())!=(1,2,44100,"NONE"):
            raise ValueError("unexpected original performance WAV")
        frames=w.getnframes();pcm=w.readframes(frames)
        if frames<1000 or len(pcm)!=frames*2:raise ValueError("invalid PCM")
    return {"frames":frames,"sha256":hashlib.sha256(data).hexdigest(),"pcm_sha256":hashlib.sha256(pcm).hexdigest()}

def prepare(out,cache):
    out.mkdir(parents=True,exist_ok=True);cache.mkdir(parents=True,exist_ok=True)
    spec=json.loads(pathlib.Path(__file__).with_name("bass_muted_sources.json").read_text(encoding="utf-8"))
    samples=spec["samples"]
    if len(samples)!=42 or {(e["root"],e["layer"],e["rr"]) for e in samples}!={(r,l,rr) for r in MUTE_ROOTS for l in range(3) for rr in range(2)} or len({e["sha"] for e in samples})!=42:
        raise ValueError("invalid muted sample manifest")
    base=f"https://raw.githubusercontent.com/{spec['repo']}/{spec['commit']}/"
    lic=acquire(base+"LICENSE",cache/"mute-license","0e259d42c996742e9e3cba14c677129b2c1b6311")
    if b"CC0 1.0 Universal" not in lic:raise ValueError("unexpected muted license")
    (out/"LICENSE-muted.txt").write_bytes(lic)
    (out/"CREDITS-performance.txt").write_text(CREDIT,encoding="utf-8")
    def mute(e):
        data=acquire(base+e["path"],cache/e["file"],e["sha"],e["size"])
        meta=verify(data)
        (out/e["file"]).write_bytes(data)
        return {**e,**meta,"source":"Pastabass"}
    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        result=list(pool.map(mute,samples))
    archive=jon_archive(cache/"jon.dslibrary")
    with zipfile.ZipFile(io.BytesIO(archive)) as z:
        # Only known audio members, no preset/artwork extraction or execution.
        for root in range(28,54):
            member=f"Jonpv Slap Bass/Samples/SlapBass{root:03}.wav"
            info=z.getinfo(member)
            if info.file_size!=352844:raise ValueError("unexpected source sample size")
            data=z.read(info);meta=verify(data);art=2 if root<=37 else 3
            file=f"perf_{art}_{root}.wav"
            (out/file).write_bytes(data)
            result.append({"file":file,"root":root,"art":art,"layer":0,"rr":0,"member":member,**meta,"source":"Jonpv public domain conversion"})
    if len(result)!=68 or len({e["pcm_sha256"] for e in result})!=68:
        raise ValueError("missing or duplicate performance recordings")
    manifest={"muted_source":{k:v for k,v in spec.items() if k!="samples"},"slap_pop_source":{"repo":JON_REPO,"commit":JON_COMMIT,"path":JON_PATH,"blob":JON_BLOB,"archive_sha256":hashlib.sha256(archive).hexdigest(),"license":"public domain"},"samples":result}
    (out/"manifest-performance.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf-8")
    print("G5.4: 68 distinct performance recordings verified")

if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("--out",type=pathlib.Path,required=True);p.add_argument("--cache",type=pathlib.Path,required=True);a=p.parse_args();prepare(a.out,a.cache)
