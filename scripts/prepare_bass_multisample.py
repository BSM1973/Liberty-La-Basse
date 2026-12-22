"""Pin original Karoryfer CC0 recordings by Git blob content and SFZ pitch mapping."""
import argparse
import concurrent.futures
import hashlib
import json
import pathlib
import time
import urllib.request
import wave

MANIFEST = pathlib.Path(__file__).with_name("bass_multisample_sources.json")
ROOTS = (28, 33, 38, 43, 47, 53, 58, 63)

def blob_id(data):
    return hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest()

def acquire(url, cache, digest, size=None):
    if not cache.exists():
        for attempt in range(3):
            try:
                with urllib.request.urlopen(url, timeout=60) as response:
                    data = response.read(2_000_000)
                if blob_id(data) != digest or (size is not None and len(data) != size):
                    raise ValueError(f"Git blob mismatch: {url}")
                cache.write_bytes(data)
                break
            except (OSError, ValueError):
                if attempt == 2:
                    raise
                time.sleep(2**attempt)
    data = cache.read_bytes()
    if blob_id(data) != digest or (size is not None and len(data) != size):
        raise ValueError(f"corrupt cached Git blob: {cache}")
    return data

def prepare(out, cache):
    spec = json.loads(MANIFEST.read_text(encoding="utf-8"))
    samples = spec["samples"]
    expected = {(t, r, l, rr) for t, layers in (("finger", 4), ("pick", 2))
                for r in ROOTS for l in range(layers) for rr in range(2)}
    if {(e["touch"], e["root"], e["layer"], e["rr"]) for e in samples} != expected or len(samples) != 96:
        raise ValueError("invalid multisample matrix")
    if len({e["sha"] for e in samples}) != 96:
        raise ValueError("duplicate recording")
    out.mkdir(parents=True, exist_ok=True)
    cache.mkdir(parents=True, exist_ok=True)
    base = f"https://raw.githubusercontent.com/{spec['repo']}/{spec['commit']}/"
    license_data = acquire(base+"license", cache/"license", "1625c1793607996fcfc46420e8aa2f3d2b7efd1e")
    if b"CC0 1.0 Universal" not in license_data:
        raise ValueError("unexpected license")
    (out/"LICENSE-multisample.txt").write_bytes(license_data)
    def one(e):
        data = acquire(base+e["path"], cache/e["file"], e["sha"], e["size"])
        target = out/e["file"]
        target.write_bytes(data)
        with wave.open(str(target), "rb") as w:
            if (w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getcomptype()) != (1, 3, 44100, "NONE"):
                raise ValueError(f"unexpected audio format {target}")
            frames = w.getnframes()
            pcm = w.readframes(frames)
            if frames < 44100 or len(pcm) != frames*3:
                raise ValueError(f"invalid recording {target}")
        return {**e, "sha256": hashlib.sha256(data).hexdigest(),
                "pcm_sha256": hashlib.sha256(pcm).hexdigest(), "frames": frames}
    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        result = list(pool.map(one, samples))
    if len({e["pcm_sha256"] for e in result}) != 96:
        raise ValueError("duplicated PCM in velocity or RR matrix")
    (out/"manifest-multisample.json").write_text(json.dumps({**spec, "samples":result}, indent=2)+"\n", encoding="utf-8")
    print("G5.2: 96 distinct original CC0 recordings verified")
if __name__ == "__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--out",type=pathlib.Path,required=True)
    p.add_argument("--cache",type=pathlib.Path,required=True)
    a=p.parse_args()
    prepare(a.out,a.cache)
