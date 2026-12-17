"""G3.16 exact sample translation of native generated articulation fixtures."""
import argparse
import copy
import json
from pathlib import Path
import tempfile

from di_articulation_compare import EXPECTED, checked, compare
from di_articulation_dynamic import save
from di_articulation_mixed_native import read_pcm, write_pcm, shift_labels
from di_articulation_qualification import (
    KINDS, INTERVAL_KINDS, RATES, POINT_TOLERANCE_MS, evaluate, require, score, sha256, summarize,
)
from di_articulation_qualification_bridge import build_manifest as build_original

SUITE = "G3.16-translated-native"
OFFSETS_MS = (13, 37, 79, 103)
RELATIVE_POINT_LIMIT_MS = 10


def offset_for(ident):
    rate, kind = EXPECTED[ident]
    ms = OFFSETS_MS[(RATES.index(rate) + (KINDS + ("steady", "click")).index(kind)) % len(OFFSETS_MS)]
    return round(rate * ms / 1000) + 1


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
        offset = offset_for(ident)
        path = folder / c["file"]
        write_pcm(path, rate, bytes(offset * 2) + pcm)
        clips.append({**c, "sha256": sha256(path), "original_sha256": c["sha256"],
                      "offset_samples": offset, "annotations": shift_labels(c["annotations"], offset),
                      "annotation_provenance": "exact integer sample translation of G3.8 labels"})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({**source, "clips": clips}, indent=2), encoding="utf-8", newline="\n")
    return manifest, original_path


def strict_gate(report):
    require(report.get("suite") == SUITE, "wrong translated suite")
    clips = checked(report)
    for ident, c in clips.items():
        require(type(c.get("offset_samples")) is int and c["offset_samples"] == offset_for(ident),
                "wrong offset assignment: " + ident)
        if EXPECTED[ident][1] not in KINDS:
            require(not c["fusion_audit"], "negative control produced raw positive: " + ident)
    return clips


def check_pair(base, translated):
    old, new = checked(base), strict_gate(translated)
    require(base["manifest_sha256"] != translated["manifest_sha256"], "reused unchanged manifest")
    require(base["executable_sha256"] == translated["executable_sha256"], "native executable changed")
    max_delta = 0.
    for ident in EXPECTED:
        a, b = old[ident], new[ident]
        offset = b["offset_samples"]
        require(a["sha256"] == b["original_sha256"] and a["sha256"] != b["sha256"],
                "different original or unchanged WAV: " + ident)
        require(a["sample_rate"] == b["sample_rate"] and b["frames"] == a["frames"] + offset and
                b["reference"] == shift_labels(a["reference"], offset), "translation changed reference geometry")
        pa = [r for r in a["fusion_audit"] if r["retained"]]
        pb = [r for r in b["fusion_audit"] if r["retained"]]
        ma, mb = dict(a["matched"]), dict(b["matched"])
        for i, label in enumerate(a["reference"]):
            if label["kind"] in INTERVAL_KINDS:
                continue
            delta = abs(pb[mb[i]]["event_tick"] - pa[ma[i]]["event_tick"] - offset*256)
            delta_ms = delta * 1000 / (a["sample_rate"]*256)
            require(delta_ms <= RELATIVE_POINT_LIMIT_MS, "relative point drift: " + ident)
            max_delta = max(max_delta, delta_ms)
    return max_delta


def native(exe, baseline, report_path):
    with tempfile.TemporaryDirectory() as tmp:
        manifest, original = build_manifest(Path(tmp))
        base = json.loads(baseline.read_text(encoding="utf-8"))
        require(base["manifest_sha256"] == sha256(original), "baseline manifest does not match generator")
        checked(base)
        result = evaluate(manifest, exe)
        entries = {c["id"]: c for c in json.loads(manifest.read_text(encoding="utf-8"))["clips"]}
        for c in result["clips"]:
            c.update({k: entries[c["id"]][k] for k in ("original_sha256", "offset_samples")})
    result["suite"] = SUITE
    save(report_path, result)
    result = json.loads(report_path.read_text(encoding="utf-8"))
    for c in result["clips"]:
        print(f"G3.16 {c['id']} offset={c['offset_samples']} samples retained={c['retained']}"
              f" suppressed={c['suppressed']} FP={len(c['false_positives'])} FN={len(c['missing'])}")
    result["max_relative_point_delta_ms"] = check_pair(base, result)
    save(report_path, result)
    print("G3.16 maximum relative point delta:", result["max_relative_point_delta_ms"], "ms")


def concordance(mac, windows):
    a, b = strict_gate(mac), strict_gate(windows)
    for ident in EXPECTED:
        require(a[ident]["original_sha256"] == b[ident]["original_sha256"], "original WAV hash mismatch")
    for r in (mac, windows):
        value = r.get("max_relative_point_delta_ms")
        require(type(value) in (float, int) and 0 <= value <= RELATIVE_POINT_LIMIT_MS,
                "missing or excessive relative point delta")
    return {**compare(mac, windows), "suite": SUITE, "offsets_ms_plus_one_sample": list(OFFSETS_MS),
            "mac_relative_point_delta_ms": mac["max_relative_point_delta_ms"],
            "windows_relative_point_delta_ms": windows["max_relative_point_delta_ms"]}


def self_test():
    from unittest import TestCase
    t = TestCase()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        manifest, original = build_manifest(folder)
        old = json.loads(original.read_text(encoding="utf-8"))["clips"]
        new = json.loads(manifest.read_text(encoding="utf-8"))["clips"]
        base = {"schema": 1, "corpus_kind": "generated", "human_performance_certified": False,
                "strength_calibrated": False, "point_tolerance_ms": POINT_TOLERANCE_MS,
                "interval_reference_min_coverage": .5, "interval_prediction_min_coverage": .25,
                "manifest_sha256": sha256(original), "executable_sha256": "a"*64, "clips": []}
        transformed = {**base, "manifest_sha256": sha256(manifest), "suite": SUITE, "clips": []}
        detectors = {"vibrato": "vibrato", "slide_up": "slide", "slide_down": "slide",
                     "link_up": "legato", "link_down": "legato", "reattack": "reattack"}
        for a, b in zip(old, new):
            rate, _ = EXPECTED[a["id"]]
            pcm = read_pcm(folder / "original" / a["file"], rate)
            actual = read_pcm(folder / b["file"], rate)
            t.assertEqual(actual, bytes(b["offset_samples"]*2) + pcm)
            t.assertEqual(sha256(folder / b["file"]), b["sha256"])
            t.assertEqual(b["annotations"], shift_labels(a["annotations"], b["offset_samples"]))
            # Fabricate perfect scoring rows to exercise the pair/comparison gates,
            # never report them as actual detector observations.
            for report, c, data in ((base, a, pcm), (transformed, b, actual)):
                labels = c["annotations"]
                rows = []
                for i, label in enumerate(labels):
                    kind = label["kind"]
                    event = label.get("event_sample", 0)*256
                    start = label.get("start_sample", max(0, event//256-1))*256
                    end = label.get("end_sample", event//256+1)*256
                    rows.append({"kind": kind, "detector": detectors.get(kind, "unpitched"),
                                 "source_index": i, "first_origin": 1, "last_origin": 1,
                                 "start_tick": start, "end_tick": end, "event_tick": event,
                                 "strength": 80, "retained": True, "reason": "retained"})
                report["clips"].append({**c, "sample_rate": rate, "frames": len(data)//2,
                                        "reference": labels, "annotations": len(labels), "fusion_audit": rows,
                                        "retained": len(rows), "suppressed": 0, **score(labels, rows, rate)})
        for r in (base, transformed):
            r["metrics"] = summarize(r["clips"])
        base, transformed = (json.loads(json.dumps(r)) for r in (base, transformed))
        t.assertEqual(check_pair(base, transformed), 0.)
        transformed["max_relative_point_delta_ms"] = 0.
        t.assertEqual(concordance(transformed, copy.deepcopy(transformed))["clips_compared"], 44)
        for mutate in (
            lambda r: r["clips"].pop(),
            lambda r: r.update(executable_sha256="b"*64),
            lambda r: r["clips"][0].update(original_sha256="f"*64),
            lambda r: r["clips"][0].update(sha256=r["clips"][0]["original_sha256"]),
            lambda r: r["clips"][0].update(frames=r["clips"][0]["frames"]+1),
            lambda r: r["clips"][0].update(offset_samples=1),
        ):
            bad = copy.deepcopy(transformed)
            mutate(bad)
            with t.assertRaises(ValueError):
                check_pair(base, bad)
    print("G3.16 fixture/pair self-test PASS: 44 exact sample translations; no native recognition measured")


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
    print("G3.16 TRANSLATED GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
