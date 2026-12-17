"""G3.15: deterministic gain/polarity metamorphic native articulation gate."""
import argparse
import copy
import json
from pathlib import Path
import struct
import tempfile

from di_articulation_compare import EXPECTED, checked, compare
from di_articulation_mixed_native import read_pcm, write_pcm
from di_articulation_qualification import KINDS, RATES, evaluate, require, sha256
from di_articulation_qualification_bridge import build_manifest as build_original

GAINS = (85, -90, 110, -105)
SUITE = "G3.15-dynamic-native"


def gain_for(ident):
    rate, kind = EXPECTED[ident]
    # Latin-square style rotation: every kind sees every transform across rates.
    return GAINS[(RATES.index(rate) + (KINDS + ("steady", "click")).index(kind)) % len(GAINS)]


def scale_pcm(data, gain):
    output = bytearray()
    for (sample,) in struct.iter_unpack("<h", data):
        product = sample * gain
        value = (abs(product) + 50) // 100
        if product < 0:
            value = -value
        require(-32768 <= value <= 32767, "dynamic transform must not clip")
        output.extend(struct.pack("<h", value))
    return bytes(output)


def build_manifest(folder):
    source_dir = folder / "original"
    source_dir.mkdir()
    original_path = build_original(source_dir)
    source = json.loads(original_path.read_text(encoding="utf-8"))
    clips = []
    for c in source["clips"]:
        ident = c["id"]
        rate, _ = EXPECTED[ident]
        origin = source_dir / c["file"]
        require(sha256(origin) == c["sha256"], "source hash changed")
        pcm = read_pcm(origin, rate)
        gain = gain_for(ident)
        converted = scale_pcm(pcm, gain)
        require(len(converted) == len(pcm) and converted != pcm, "empty transform")
        path = folder / c["file"]
        write_pcm(path, rate, converted)
        clips.append({**c, "sha256": sha256(path), "original_sha256": c["sha256"],
                      "gain_percent": gain,
                      "annotation_provenance": "unchanged G3.8 labels under integer gain/polarity transformation"})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({**source, "clips": clips}, indent=2), encoding="utf-8", newline="\n")
    return manifest, original_path


def strict_gate(report):
    require(report.get("suite") == SUITE, "wrong dynamic suite")
    clips = checked(report)
    for ident, c in clips.items():
        require(c.get("gain_percent") == gain_for(ident), "wrong gain assignment: " + ident)
        if EXPECTED[ident][1] not in KINDS:
            require(not c["fusion_audit"], "negative control produced raw positive: " + ident)
    return clips


def check_pair(base, transformed):
    """Check companion report identity and unchanged independent label coordinates."""
    require(base["manifest_sha256"] != transformed["manifest_sha256"], "reused unchanged manifest")
    require(base["executable_sha256"] == transformed["executable_sha256"], "native executable changed")
    old = {c["id"]: c for c in base["clips"]}
    new = {c["id"]: c for c in transformed["clips"]}
    require(set(old) == set(new) == set(EXPECTED) and len(old) == len(base["clips"])
            and len(new) == len(transformed["clips"]), "incomplete paired corpus")
    for ident in EXPECTED:
        a, b = old[ident], new[ident]
        require(a["sha256"] == b["original_sha256"] and a["sha256"] != b["sha256"],
                "different original or unchanged WAV: " + ident)
        for k in ("sample_rate", "frames", "reference"):
            require(a[k] == b[k], "reference geometry changed: " + ident + " " + k)


def native(exe, baseline, report_path):
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        manifest, original = build_manifest(folder)
        base = json.loads(baseline.read_text(encoding="utf-8"))
        require(base["manifest_sha256"] == sha256(original), "baseline manifest does not match generator")
        checked(base)
        result = evaluate(manifest, exe)
        entries = {c["id"]: c for c in json.loads(manifest.read_text(encoding="utf-8"))["clips"]}
        for c in result["clips"]:
            c.update({k: entries[c["id"]][k] for k in ("original_sha256", "gain_percent")})
    result["suite"] = SUITE
    save(report_path, result)
    for c in result["clips"]:
        print(f"G3.15 {c['id']} gain={c['gain_percent']}% retained={c['retained']} suppressed={c['suppressed']}"
              f" FP={len(c['false_positives'])} FN={len(c['missing'])}")
    # Match the persisted JSON representation used by the shared auditor.
    result = json.loads(report_path.read_text(encoding="utf-8"))
    strict_gate(result)
    check_pair(base, result)
    return result


def concordance(mac, windows):
    a, b = strict_gate(mac), strict_gate(windows)
    for ident in EXPECTED:
        require(a[ident]["original_sha256"] == b[ident]["original_sha256"], "original WAV hash mismatch")
    result = compare(mac, windows)
    return {**result, "suite": SUITE, "gain_percentages": list(GAINS)}


def self_test():
    from unittest import TestCase
    t = TestCase()
    t.assertEqual(struct.unpack("<4h", scale_pcm(struct.pack("<4h", -100, 100, -1, 1), -105)),
                  (105, -105, 1, -1))
    with t.assertRaises(ValueError):
        scale_pcm(struct.pack("<h", 32767), 110)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        manifest, original = build_manifest(folder)
        old = json.loads(original.read_text(encoding="utf-8"))["clips"]
        new = json.loads(manifest.read_text(encoding="utf-8"))["clips"]
        base = {"manifest_sha256": sha256(original), "executable_sha256": "a"*64, "clips": []}
        transformed = {"manifest_sha256": sha256(manifest), "executable_sha256": "a"*64, "clips": []}
        for a, b in zip(old, new):
            rate, _ = EXPECTED[a["id"]]
            pcm = read_pcm(folder / "original" / a["file"], rate)
            actual = read_pcm(folder / b["file"], rate)
            t.assertEqual(actual, scale_pcm(pcm, gain_for(a["id"])))
            t.assertEqual(sha256(folder / b["file"]), b["sha256"])
            t.assertEqual(a["annotations"], b["annotations"])
            for report, c in ((base, a), (transformed, b)):
                report["clips"].append({**c, "sample_rate": rate, "frames": len(pcm)//2,
                                        "reference": c["annotations"]})
        check_pair(base, transformed)
        for mutate in (
            lambda r: r["clips"].pop(),
            lambda r: r.update(executable_sha256="b"*64),
            lambda r: r["clips"][0].update(original_sha256="f"*64),
            lambda r: r["clips"][0].update(sha256=r["clips"][0]["original_sha256"]),
            lambda r: r["clips"][0].update(frames=1),
            lambda r: r["clips"][0].update(reference=[{"kind": "changed"}]),
        ):
            bad = copy.deepcopy(transformed)
            mutate(bad)
            with t.assertRaises(ValueError):
                check_pair(base, bad)
        for kind in KINDS + ("steady", "click"):
            t.assertEqual({gain_for(f"{rate}-{kind}") for rate in RATES}, set(GAINS))
    print("G3.15 fixture/pair self-test PASS: 44 transformed WAVs, no clipping, unchanged labels; no native recognition measured")


def save(path, result):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--mac", type=Path)
    parser.add_argument("--windows", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    require(args.report and (bool(args.exe and args.baseline) != bool(args.mac and args.windows)),
            "choose native evaluation with baseline or cross-platform comparison")
    if args.exe:
        native(args.exe, args.baseline, args.report)
    else:
        def load(path):
            return json.loads(path.read_text(encoding="utf-8"))
        result = concordance(load(args.mac), load(args.windows))
        save(args.report, result)
        print(json.dumps(result, indent=2, allow_nan=False))
    print("G3.15 DYNAMIC GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
