"""Verify one original CC0 bass harmonic and deterministically downmix its stereo DI."""
import argparse
import hashlib
import io
import json
import pathlib
import struct
import wave
from prepare_bass_multisample import acquire

REPO = "cleary/samples-flbass"
COMMIT = "f0c5f4ee19c2825060a5d5bfda9508f601e81b20"
SOURCE = "14_c4_harmonic.wav"
BLOB = "45e798e27c152eb2e0b387dbcaef23c9a75c9b59"
LICENSE = "0e259d42c996742e9e3cba14c677129b2c1b6311"

def prepare(out, cache):
    out.mkdir(parents=True, exist_ok=True)
    cache.mkdir(parents=True, exist_ok=True)
    base = f"https://raw.githubusercontent.com/{REPO}/{COMMIT}/"
    original = acquire(base+SOURCE, cache/SOURCE, BLOB, 600534)
    license_data = acquire(base+"LICENSE", cache/"LICENSE", LICENSE, 7048)
    if b"CC0 1.0 Universal" not in license_data:
        raise ValueError("unexpected license")
    with wave.open(io.BytesIO(original), "rb") as wav:
        if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate(), wav.getcomptype(), wav.getnframes()) != (2, 2, 44100, "NONE", 150059):
            raise ValueError("unexpected source format")
        pcm = wav.readframes(wav.getnframes())
    if len(pcm) != 150059*4:
        raise ValueError("truncated source PCM")
    mono = bytearray()
    for left,right in struct.iter_unpack("<hh",pcm):
        mono.extend(struct.pack("<h",(left+right)//2))
    target = out/"harmonic_60.wav"
    with wave.open(str(target),"wb") as wav:
        wav.setparams((1,2,44100,0,"NONE","not compressed"))
        wav.writeframes(mono)
    (out/"LICENSE-harmonics.txt").write_bytes(license_data)
    manifest = dict(repo=REPO, commit=COMMIT, copyright="2021 Bernard Gray",
        license="CC0-1.0", license_blob=LICENSE, source=SOURCE, source_blob=BLOB,
        original_sha256=hashlib.sha256(original).hexdigest(),
        pcm_sha256=hashlib.sha256(mono).hexdigest(), wav_sha256=hashlib.sha256(target.read_bytes()).hexdigest(),
        root=60, target_range=[54,64], layers=1, takes=1, transform="stereo mean to mono PCM16")
    (out/"manifest-harmonics.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf-8")
    print("G5.6: one verified original harmonic recording (C4), mono conversion")
if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--out",type=pathlib.Path,required=True)
    p.add_argument("--cache",type=pathlib.Path,required=True)
    a=p.parse_args()
    prepare(a.out,a.cache)
