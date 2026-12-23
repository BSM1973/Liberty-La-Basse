"""G5.10 native reference audio / immutable source audit, not human qualification."""
import argparse
import array
import hashlib
import json
import math
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

ROOT = pathlib.Path(__file__).resolve().parents[1]
BASE = "36742ccdac79239f1581cb826b9d1e149f83775e"
BASE_RUN = 51117266675
RATE, FRAMES = 48000, 108800
ARCHES = ("macOS-ARM64", "Windows-x64")
CASES = [f"art-{i}" for i in range(22)] + [f"preset-{i}" for i in range(5)]
AUX_CHECKS = ("scan", "host_midi_audio", "piano_roll_audio", "preview_audio",
              "mixer_pan_mute_solo", "fx_routing", "project_recall",
              "sample_rate_buffer", "stop_release", "subjective_sound")
ALLOWED_EDITS = {".github/workflows/build.yml", "tests/StyleUIQA.cpp"}
NEW_FILES = {"tests/bass_physical_qa.py", "docs/G510-SOUND-SOURCE-LOCK.json",
             "docs/G510-PHYSICAL-AUDIO-RC.md"}

def require(ok, message):
    if not ok:
        raise ValueError(message)

def sha(data):
    return hashlib.sha256(data).hexdigest()

def dump(path, obj):
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

def tree(rev):
    raw = subprocess.check_output(["git", "ls-tree", "-r", "-z", rev], cwd=ROOT)
    result = {}
    for entry in raw.split(b"\0"):
        if not entry:
            continue
        meta, name = entry.split(b"\t", 1)
        mode, kind, digest = meta.decode("ascii").split()
        require(kind == "blob", "Unexpected non-blob in lock")
        result[name.decode("utf-8")] = {"sha": digest, "mode": mode}
    return result

def source_lock(commit, recovery=False):
    lock = json.loads((ROOT / "docs/G510-SOUND-SOURCE-LOCK.json").read_text(encoding="utf-8"))
    require(lock["schema"] == 1 and lock["baseline_commit"] == BASE and
            lock["baseline_run"] == BASE_RUN and lock["physical_approval"] is False,
            "Invalid immutable baseline")
    require(set(lock["allowed_baseline_edits"]) == ALLOWED_EDITS, "Unexpected exemptions")
    base = tree(BASE)
    require(lock["files"] == {p: v for p, v in base.items() if p not in ALLOWED_EDITS},
            "Incomplete baseline lock")
    current = tree(commit)
    if recovery:
        historical = tree("498f56901d22337b88c1e9cc0e4f57079eeb50d7")
        require(set(historical) == set(base) | NEW_FILES, "Invalid historical G5.10 tree")
        for p, v in lock["files"].items():
            require(historical.get(p)==v, f"Historical G5.10 lock drift: {p}")
        additions={"Source/BassLocalPlayback.h","tests/BassLocalPlaybackQA.cpp","docs/G511-AUDIO-RECOVERY.md"}
        edits={"Source/Plugin.cpp","CMakeLists.txt","tests/StyleUIQA.cpp","tests/bass_physical_qa.py",".github/workflows/build.yml"}
        recovery_base=tree("070e1896bbbeb12accce0bcc0a4fda554ac89726")
        require(set(recovery_base)==set(historical)|additions,"Unexpected recovery baseline")
        for p,v in historical.items():
            if p not in edits: require(recovery_base.get(p)==v,f"Recovery baseline drift: {p}")
        additions2={"Source/BassGrooveBank.h","tests/BassGrooveBankQA.cpp","docs/G511-LIBRARY-GROOVES.md"}
        library_base=tree("ade9f344a51e98062465f4dd4f5f2ad4320a86fc")
        require(set(library_base)==set(recovery_base)|additions2,"Unexpected library baseline")
        for p,v in recovery_base.items():
            if p not in edits: require(library_base.get(p)==v,f"Library baseline drift: {p}")
        additions3={"docs/G511-SONG-ARTICULATION.md"}
        song_edits=edits|{"Source/BassLocalPlayback.h","tests/BassLocalPlaybackQA.cpp"}
        require(set(current)==set(library_base)|additions3,"Unexpected song articulation tree")
        for p,v in library_base.items():
            if p not in song_edits: require(current.get(p)==v,f"Unrelated song articulation change: {p}")
        for p,v in recovery_base.items():
            if p not in song_edits: require(current.get(p)==v,f"Unrelated library change: {p}")
        for p,v in historical.items():
            if p not in edits: require(current.get(p)==v,f"Unrelated recovery change: {p}")
        return len(lock["files"])-2
    require(set(current) == set(base) | NEW_FILES, "Unexpected file added/removed")
    for p, v in lock["files"].items():
        require(current.get(p) == v, f"Locked baseline changed: {p}")
    return len(lock["files"])

def samples(data):
    require(len(data) == FRAMES * 4, "Wrong PCM size")
    a = array.array("h")
    a.frombytes(data)
    if sys.byteorder != "little":
        a.byteswap()
    return a

def measure(data):
    a = samples(data)
    peak = max(abs(v) for v in a)
    require(peak >= 4 and peak <= 32114, "Silent or clipped reference")
    require(not any(a[:4800 * 2]), "Audio before note-on")
    require(not any(a[103200 * 2:]), "Nonzero audio after locked release deadline")
    return {"peak_pcm16": peak, "rms_pcm16": round(math.sqrt(sum(v*v for v in a)/len(a)),6),
            "pcm_sha256": sha(data)}

def compare_pcm(a, b):
    x, y = samples(a), samples(b)
    mx, square = 0, 0
    for u, v in zip(x, y):
        d = abs(u-v)
        mx = max(mx, d)
        square += d*d
    rms = math.sqrt(square/len(x))
    # No time shifting, normalization or frequency-domain substitution.
    require(mx <= 12 and rms <= 2, f"Cross-platform PCM drift: peak={mx}, RMS={rms:.4f}")
    return {"max_abs_delta_pcm16": mx, "rms_delta_pcm16": rms}

def vlq(n):
    out = [n & 127]
    while n >= 128:
        n >>= 7
        out.append((n & 127) | 128)
    return bytes(reversed(out))

def fixture(case):
    art = int(case.split("-")[1]) if case.startswith("art-") else 0
    first, second = (60, 62) if art == 14 else (40, 43) if art == 3 else (28, 33)
    if art in (8, 11):
        first, second = second, first
    track = b"\x00\xff\x51\x03\x07\xa1\x20"
    events = [(192, bytes((0x90, first, 100))), (672, bytes((0x90, second, 85))),
              (720, bytes((0x80, first, 0))), (1248, bytes((0x80, second, 0))),
              (4320, b"\xff\x2f\x00")]
    prev = 0
    for time, data in events:
        track += vlq(time-prev) + data
        prev = time
    return b"MThd" + struct.pack(">IHHH", 6, 0, 1, 960) + b"MTrk" + struct.pack(">I", len(track)) + track

def wav_write(path, data):
    with wave.open(str(path), "wb") as w:
        w.setparams((2, 2, RATE, FRAMES, "NONE", "not compressed"))
        w.writeframes(data)

def wav_read(path):
    require(path.stat().st_size <= FRAMES*4+4096, "Oversized WAV")
    with wave.open(str(path), "rb") as w:
        require(w.getparams()[:4] == (2, 2, RATE, FRAMES), "Reference WAV format mismatch")
        data = w.readframes(FRAMES)
    return data

def prepare(raw, folder, commit, arch):
    require(set(p.stem for p in raw.glob("*.pcm")) == set(CASES), "Missing or unexpected native reference")
    folder.mkdir(parents=True, exist_ok=True)
    records = {}
    for case in CASES:
        data = (raw / (case+".pcm")).read_bytes()
        record = measure(data)
        wav_write(folder/(case+".wav"), data)
        mid = fixture(case)
        (folder/(case+".mid")).write_bytes(mid)
        record["midi_sha256"] = sha(mid)
        records[case] = record
    require(len({records[f"preset-{i}"]["pcm_sha256"] for i in range(5)}) == 5,
            "Factory presets not distinct")
    require(records["preset-0"]["pcm_sha256"] == records["art-0"]["pcm_sha256"],
            "Neutral preset drift")
    dump(folder/"native-reference.json", {"schema": 1, "commit": commit, "architecture": arch,
         "source": "native_processor_factory_samples", "sample_rate": RATE, "frames": FRAMES,
         "physical_approval": False, "cases": records})
    dump(folder/"qualification.json", {"schema": 1, "commit": commit, "architecture": arch,
         "physical_approval": False, "host": None, "host_version": None, "format": None,
         "sample_rate": None, "buffer": None, "operator": None,
         "checks": {c: "NOT_TESTED" for c in CASES+list(AUX_CHECKS)}})
    shutil.copyfile(ROOT/"docs/G510-PHYSICAL-AUDIO-RC.md", folder/"LISEZ-MOI.md")
    print(f"G5.10 {arch}: {len(records)} audible native references; physical checks NOT_TESTED")

def audit(folder, arch, commit):
    meta = json.loads((folder/"native-reference.json").read_text(encoding="utf-8"))
    q = json.loads((folder/"qualification.json").read_text(encoding="utf-8"))
    require(meta["schema"] == q["schema"] == 1 and meta["commit"] == q["commit"] == commit
            and meta["architecture"] == q["architecture"] == arch, "Reference provenance mismatch")
    require(meta["physical_approval"] is False and q["physical_approval"] is False
            and meta["source"] == "native_processor_factory_samples"
            and meta["sample_rate"] == RATE and meta["frames"] == FRAMES, "Invalid native evidence")
    require(q["checks"] == {c:"NOT_TESTED" for c in CASES+list(AUX_CHECKS)}
            and all(q[k] is None for k in ("host","host_version","format","sample_rate","buffer","operator")),
            "CI must not claim physical evidence")
    require(set(meta["cases"]) == set(CASES), "Incomplete reference manifest")
    data = {}
    for case in CASES:
        pcm = wav_read(folder/(case+".wav"))
        record = measure(pcm)
        mid = (folder/(case+".mid")).read_bytes()
        require(mid == fixture(case), "MIDI fixture changed")
        record["midi_sha256"] = sha(mid)
        require(record == meta["cases"][case], f"Reference digest/measurement changed: {case}")
        data[case] = pcm
    require(len({sha(data[f"preset-{i}"]) for i in range(5)}) == 5, "Factory preset drift")
    require(data["art-0"] == data["preset-0"], "Neutral preset drift")
    return data

def final(mac, win, midi_report, report, commit, recovery=False):
    locked = source_lock(commit,recovery)
    midi = json.loads(midi_report.read_text(encoding="utf-8"))
    require(midi["commit"] == commit and midi["status"] == "AUTOMATED_G59_SOUND_CANDIDATE"
            and midi["physical_approval"] is False and midi["reference_byte_identical"] is True
            and midi["notarization_verified"] is False, "MIDI/binary audit not valid")
    require({x["architecture"] for x in midi["platforms"]} == set(ARCHES)
            and sum(len(x["binaries"]) for x in midi["platforms"]) == 5, "Binary audit incomplete")
    a,b = audit(mac, ARCHES[0], commit), audit(win, ARCHES[1], commit)
    cases = {case: {**compare_pcm(a[case], b[case]), "mac_pcm_sha256":sha(a[case]),
                    "windows_pcm_sha256":sha(b[case])} for case in CASES}
    dump(report, {"schema":1,"status":"AUTOMATED_G511_SONG_ARTICULATION_CANDIDATE" if recovery else "AUTOMATED_G510_SOUND_LOCK_CANDIDATE",
          "commit":commit,"baseline_commit":BASE,"baseline_run":BASE_RUN,"locked_baseline_files":locked,
          "native_reference_cases":cases,"midi_binary_audit_sha256":sha(midi_report.read_bytes()),
          "binary_platforms":midi["platforms"],"physical_approval":False,
          "commercial_release_authorized":False,"notarization_verified":False})
    print(f"G5.10: {locked} locked files, {len(cases)} native stereo comparisons, five binaries PASS; physical qualification pending")

def self_test():
    a = array.array("h",[0])*(FRAMES*2)
    a[9600] = 1000
    def raw(x):
        copy = array.array("h",x)
        if sys.byteorder != "little": copy.byteswap()
        return copy.tobytes()
    data=raw(a)
    require(measure(data)["peak_pcm16"] == 1000, "Metric self-test")
    require(compare_pcm(data,data)["max_abs_delta_pcm16"] == 0, "Identity")
    def reject(fn):
        try: fn()
        except ValueError: return
        raise AssertionError("Invalid fixture accepted")
    reject(lambda: measure(data[:-1]))
    reject(lambda: measure(bytes(len(data))))
    a[0]=1; reject(lambda: measure(raw(a))); a[0]=0
    a[206400]=1; reject(lambda: measure(raw(a))); a[206400]=0
    a[9600]=1020; reject(lambda: compare_pcm(data,raw(a)))
    with tempfile.TemporaryDirectory() as tmp:
        path=pathlib.Path(tmp)/"test.wav"
        wav_write(path,data);require(wav_read(path)==data,"WAV roundtrip")
    from midi_physical_qa import parse
    for case in CASES:
        notes=parse(fixture(case))
        require(len(notes)==2 and notes[0][3]==1920 and notes[1][4]==12480,"MIDI timing")
    print("G5.10 tooling self-test: PASS (synthetic only)")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test",action="store_true")
    p.add_argument("--prepare",type=pathlib.Path)
    p.add_argument("--raw",type=pathlib.Path)
    p.add_argument("--arch",choices=ARCHES)
    p.add_argument("--sha")
    p.add_argument("--verify-lock",action="store_true")
    p.add_argument("--recovery",action="store_true")
    for k in ("mac","win","midi-report","report"):
        p.add_argument("--"+k,type=pathlib.Path)
    a=p.parse_args()
    if a.self_test:
        self_test();return
    require(a.sha and re.fullmatch(r"[a-f0-9]{40}",a.sha),"Commit required")
    if a.verify_lock:
        print(f"G5.10 source lock: {source_lock(a.sha,a.recovery)} baseline files preserved")
    elif a.prepare and a.raw and a.arch:
        prepare(a.raw,a.prepare,a.sha,a.arch)
    elif a.mac and a.win and a.midi_report and a.report:
        final(a.mac,a.win,a.midi_report,a.report,a.sha,a.recovery)
    else:
        p.error("Supply preparation, lock verification, or final audit arguments")

if __name__=="__main__":
    main()
