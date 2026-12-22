"""G4.11 immutable MIDI candidate evidence. Automated checks only."""
import argparse
import hashlib
import json
import pathlib
import re
import struct
import subprocess
from midi_physical_qa import parse

ROOT = pathlib.Path(__file__).resolve().parents[1]
EXPECTED = {
    "macOS-ARM64": [
        "AU/LA BASSE.component/Contents/MacOS/LA BASSE",
        "VST3/LA BASSE.vst3/Contents/MacOS/LA BASSE",
        "Standalone/LA BASSE.app/Contents/MacOS/LA BASSE",
    ],
    "Windows-x64": [
        "VST3/LA BASSE.vst3/Contents/x86_64-win/LA BASSE.vst3",
        "Standalone/LA BASSE.exe",
    ],
}
CHECKS = {"scan", "routing", "note_capture", "pitch_bend_cc", "keyswitches",
          "stop_seek_loop", "editor_close", "project_recall"}

def require(ok, message):
    if not ok:
        raise ValueError(message)

def sha(data):
    return hashlib.sha256(data).hexdigest()

def architecture(path, arch):
    with path.open("rb") as f:
        header = f.read(64)
        if arch == "macOS-ARM64":
            require(header[:4] == b"\xcf\xfa\xed\xfe" and len(header) >= 8
                    and struct.unpack_from("<I", header, 4)[0] == 0x0100000C,
                    f"Expected thin arm64 Mach-O: {path}")
        else:
            require(header[:2] == b"MZ" and len(header) == 64, f"Invalid PE: {path}")
            offset = struct.unpack_from("<I", header, 60)[0]
            require(64 <= offset <= path.stat().st_size - 6, f"Invalid PE offset: {path}")
            f.seek(offset)
            require(f.read(6) == b"PE\0\0\x64\x86", f"Expected x64 PE: {path}")

def audit(kit, binaries, arch, commit, locked_ref):
    metadata = json.loads((kit / "qualification.json").read_text(encoding="utf-8"))
    require(metadata.get("schema") == 1 and metadata.get("commit") == commit
            and metadata.get("architecture") == arch, f"{arch}: kit provenance mismatch")
    require(metadata.get("physical_approval") is False
            and metadata.get("checks") == {k: "NOT_TESTED" for k in CHECKS},
            f"{arch}: CI kit must not assert physical approval")
    require(all(metadata.get(k) is None for k in ("host", "host_version", "format", "sample_rate", "buffer", "operator")),
            f"{arch}: unexpected physical evidence in CI kit")
    data = (kit / "reference-midi.mid").read_bytes()
    require(sha(data) == locked_ref == metadata.get("reference_sha256"), f"{arch}: reference drift")
    notes = parse(data)
    require(len(notes) == 15 and all(n[0] == 1 for n in notes), f"{arch}: invalid reference notes")
    files = []
    for rel in EXPECTED[arch]:
        path = binaries / rel
        require(path.is_file() and 0 < path.stat().st_size <= 256 * 1024 * 1024, f"Missing/invalid binary: {rel}")
        architecture(path, arch)
        files.append({"path": rel, "size": path.stat().st_size, "sha256": sha(path.read_bytes())})
    return {"architecture": arch, "reference_sha256": sha(data), "reference_notes": len(notes),
            "binaries": files, "physical_approval": False}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("mac-kit", "windows-kit", "mac-bin", "windows-bin", "report"):
        p.add_argument("--" + name, type=pathlib.Path, required=True)
    p.add_argument("--sha", required=True)
    p.add_argument("--g51", action="store_true")
    p.add_argument("--g52", action="store_true")
    p.add_argument("--g53", action="store_true")
    p.add_argument("--g54", action="store_true")
    p.add_argument("--g55", action="store_true")
    p.add_argument("--g56", action="store_true")
    p.add_argument("--g57", action="store_true")
    p.add_argument("--g58", action="store_true")
    p.add_argument("--g59", action="store_true")
    args = p.parse_args()
    if args.g59: args.g58 = True
    if args.g58: args.g57 = True
    if args.g57: args.g56 = True
    if args.g56: args.g55 = True
    if args.g55: args.g54 = True
    require(re.fullmatch(r"[a-f0-9]{40}", args.sha), "Invalid commit SHA")
    lock = json.loads((ROOT / "docs/G411-MIDI-SOURCE-LOCK.json").read_text(encoding="utf-8"))
    require(lock["schema"] == 1 and lock["physical_approval"] is False, "Invalid source lock")
    require(set(lock["source_sha256"]) == {"CMakeLists.txt", "Source/Plugin.cpp",
            "Source/PianoRollMidiExport.h", "Source/RealtimeMidi.h"}, "Incomplete lock")
    for path, digest in lock["source_sha256"].items():
        if args.g51 or args.g52 or args.g53 or args.g54:
            historical = subprocess.check_output(["git","show","51e7ccd716f4de02fb562a6485b33e26cd2b2969:"+path], cwd=ROOT)
            require(sha(historical)==digest, f"Historical G4.11 source drift: {path}")
            if path in ("Source/PianoRollMidiExport.h","Source/RealtimeMidi.h"):
                require(sha((ROOT/path).read_bytes())==digest,f"G4.11 MIDI engine changed: {path}")
        else:
            require(sha((ROOT / path).read_bytes()) == digest, f"Locked source changed: {path}")
    mac = audit(args.mac_kit, args.mac_bin, "macOS-ARM64", args.sha, lock["reference_sha256"])
    win = audit(args.windows_kit, args.windows_bin, "Windows-x64", args.sha, lock["reference_sha256"])
    require((args.mac_kit / "reference-midi.mid").read_bytes() == (args.windows_kit / "reference-midi.mid").read_bytes(),
            "Native references differ")
    report = {"schema": 1, "commit": args.sha, "validated_base_commit": lock["validated_base_commit"],
              "validated_base_run": lock["validated_base_run"], "status": "AUTOMATED_GOLD_MASTER_CANDIDATE",
              "source_sha256": lock["source_sha256"], "reference_byte_identical": True,
              "platforms": [mac, win], "physical_approval": False,
              "commercial_release_authorized": False, "notarization_verified": False}
    if args.g51 or args.g52 or args.g53 or args.g54:
        report["status"]="AUTOMATED_G59_SOUND_CANDIDATE" if args.g59 else "AUTOMATED_G58_SOUND_CANDIDATE" if args.g58 else "AUTOMATED_G57_SOUND_CANDIDATE" if args.g57 else "AUTOMATED_G56_SOUND_CANDIDATE" if args.g56 else "AUTOMATED_G55_SOUND_CANDIDATE" if args.g55 else "AUTOMATED_G54_SOUND_CANDIDATE" if args.g54 else "AUTOMATED_G53_SOUND_CANDIDATE" if args.g53 else "AUTOMATED_G52_SOUND_CANDIDATE" if args.g52 else "AUTOMATED_G51_SOUND_CANDIDATE"
        report["g411_historical_commit"]="51e7ccd716f4de02fb562a6485b33e26cd2b2969"
        report["g411_midi_headers_preserved"]=True
        report["source_sha256"]={path:sha((ROOT/path).read_bytes()) for path in (*lock["source_sha256"],"Source/BassSoundEngine.h")}
        if args.g53 or args.g54:
            for path in ("Source/BassArticulationPlan.h","scripts/bass_articulation_sources.json"):
                report["source_sha256"][path]=sha((ROOT/path).read_bytes())
        if args.g54:
            for path in ("scripts/bass_muted_sources.json","scripts/prepare_bass_performance.py"):
                report["source_sha256"][path]=sha((ROOT/path).read_bytes())
        if args.g56:
            report["source_sha256"]["scripts/prepare_bass_harmonics.py"]=sha((ROOT/"scripts/prepare_bass_harmonics.py").read_bytes())
        if args.g57:
            for path in ("scripts/bass_noise_sources.json","scripts/prepare_bass_noise.py"):
                report["source_sha256"][path]=sha((ROOT/path).read_bytes())
        if args.g58:
            report["source_sha256"]["Source/BassToneEngine.h"]=sha((ROOT/"Source/BassToneEngine.h").read_bytes())
        if args.g59:
            report["source_sha256"]["Source/BassMixerEngine.h"]=sha((ROOT/"Source/BassMixerEngine.h").read_bytes())
    args.report.parent.mkdir(parents=True, exist_ok=True)
    tmp = args.report.with_suffix(".tmp")
    tmp.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    tmp.replace(args.report)
    print(("G5.9: " if args.g59 else "G5.8: " if args.g58 else "G5.7: " if args.g57 else "G5.6: " if args.g56 else "G5.5: " if args.g55 else "G5.4: " if args.g54 else "G5.3: " if args.g53 else "G5.2: " if args.g52 else "G5.1: ")+"historical G4.11 source, preserved MIDI headers, identical native MIDI reference, five binary checks PASS" if args.g51 or args.g52 or args.g53 or args.g54 else "G4.11: locked source, identical native MIDI reference, five binary architecture/hash checks PASS")
    print("Physical DAW approval and commercial release remain pending.")

if __name__ == "__main__":
    main()
