"""G3.14 generated negative native controls; no human-performance certification."""
import argparse
import copy
import json
import math
from pathlib import Path
import struct
import tempfile

from di_articulation_compare import checked, compare
from di_articulation_mixed_native import read_pcm, write_pcm
from di_articulation_qualification import (
    RATES, POINT_TOLERANCE_MS, evaluate, require, score, sha256, summarize,
)
from di_unpitched_origin import make_fixture as make_unpitched

TONAL = ("amplitude-modulation", "slow-fade", "harmonic-shift", "separate-plucks")
NON_TONAL = ("pitched", "click", "noise", "rub")
EXPECTED = {f"{rate}-{kind}": (rate, ()) for rate in RATES for kind in TONAL + NON_TONAL}
SUITE = "G3.14-negative-native"


def make_tonal(path, rate, kind):
    # Fixed pitch within each pluck. The amplitude/timbre modulation is
    # deliberately independent of frequency; no vibrato or renewed excitation.
    spans = ((.15, .65, 40), (1.05, 1.65, 45)) if kind == "separate-plucks" else ((.15, 1.65, 40),)
    pcm = bytearray(rate * 4)
    for begin, end, pitch in spans:
        first, last = round(rate * begin), round(rate * end)
        freq = 440 * 2 ** ((pitch - 69) / 12)
        for i in range(first, last):
            age = (i - first) / rate
            progress = (i - first) / (last - first)
            phase = 2 * math.pi * freq * age
            gain, harmonic = .30, .22
            if kind == "amplitude-modulation":
                gain *= 1 + .32 * math.sin(2 * math.pi * 5 * age)
            elif kind == "slow-fade":
                gain *= 1 - .75 * progress
            elif kind == "harmonic-shift":
                harmonic = .10 + .32 * progress
            envelope = min(1., (i-first+1)/(rate*.006), (last-i)/(rate*.010))
            value = round(32767 * gain * envelope * (math.sin(phase) + harmonic * math.sin(2*phase)))
            struct.pack_into("<h", pcm, i*2, value)
    write_pcm(path, rate, pcm)


def build_manifest(folder):
    clips = []
    for rate in RATES:
        for kind in TONAL + NON_TONAL:
            ident = f"{rate}-{kind}"
            path = folder / (ident + ".wav")
            if kind in TONAL:
                make_tonal(path, rate, kind)
            else:
                make_unpitched(path, rate, kind)
            clips.append({"id": ident, "file": path.name, "sha256": sha256(path),
                          "authorized": True, "complete_annotations": True,
                          "annotation_provenance": "fixed negative signal schedule; no target articulation",
                          "annotations": []})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "corpus_kind": "generated", "clips": clips}, indent=2),
                        encoding="utf-8", newline="\n")
    return manifest


def strict_gate(report):
    require(report.get("suite") == SUITE, "wrong negative suite")
    # A suppressed positive is also an error; arbitration may not conceal it.
    clips = checked(report, EXPECTED, positives=0, points=0)
    for ident, clip in clips.items():
        rate, _ = EXPECTED[ident]
        kind = ident.split("-", 1)[1]
        require(clip["frames"] == (2*rate if kind in TONAL else round(.80*rate)),
                "wrong negative input length: " + ident)
        require(not clip["fusion_audit"] and clip["retained"] == clip["suppressed"] == 0,
                "unexpected raw positive: " + ident)
    return clips


def concordance(mac, windows):
    strict_gate(mac)
    strict_gate(windows)
    result = compare(mac, windows, EXPECTED, positives=0, points=0)
    return {**result, "suite": SUITE, "raw_false_positives": 0}


def self_test():
    from unittest import TestCase
    t = TestCase()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        manifest = build_manifest(folder)
        entries = json.loads(manifest.read_text(encoding="utf-8"))["clips"]
        report = {"schema": 1, "suite": SUITE, "corpus_kind": "generated", "human_performance_certified": False,
                  "strength_calibrated": False, "point_tolerance_ms": POINT_TOLERANCE_MS,
                  "interval_reference_min_coverage": .5, "interval_prediction_min_coverage": .25,
                  "manifest_sha256": sha256(manifest), "executable_sha256": "a"*64, "clips": []}
        for entry in entries:
            ident = entry["id"]
            rate, _ = EXPECTED[ident]
            path = folder / entry["file"]
            data = read_pcm(path, rate)
            require(any(data) and sha256(path) == entry["sha256"] and not entry["annotations"],
                    "invalid negative fixture")
            report["clips"].append({"id": ident, "sha256": entry["sha256"], "sample_rate": rate,
                                    "frames": len(data)//2, "annotations": 0, "reference": [],
                                    "fusion_audit": [], "retained": 0, "suppressed": 0, **score([], [], rate)})
        report["metrics"] = summarize(report["clips"])
        t.assertEqual(concordance(report, copy.deepcopy(report))["clips_compared"], 32)
        for mutation in (
            lambda r: r["clips"].pop(),
            lambda r: r["clips"][0].update(frames=1000),
            lambda r: r["clips"][0].update(sha256="f"*64),
            lambda r: r.update(suite="wrong"),
        ):
            bad = copy.deepcopy(report)
            mutation(bad)
            with t.assertRaises(ValueError):
                concordance(report, bad)
        # Both genuine retained FP and concealed positive raw rows must fail.
        for retained in (True, False):
            bad = copy.deepcopy(report)
            c = bad["clips"][0]
            row = {"detector": "vibrato", "source_index": 0, "kind": "vibrato", "first_origin": 1,
                   "last_origin": 1, "start_tick": 256, "end_tick": 25600, "event_tick": 0,
                   "strength": 80, "retained": retained, "reason": "retained" if retained else "duplicate"}
            c.update(fusion_audit=[row], retained=int(retained), suppressed=int(not retained),
                     **score([], [row] if retained else [], c["sample_rate"]))
            bad["metrics"] = summarize(bad["clips"])
            with t.assertRaises(ValueError):
                strict_gate(bad)
    print("G3.14 self-test PASS: 32 WAVs, rejected retained/suppressed positives, hashes and incomplete reports")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--mac", type=Path)
    parser.add_argument("--windows", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    require(args.report and (bool(args.exe) != bool(args.mac and args.windows)), "choose native or comparison mode")
    if args.exe:
        with tempfile.TemporaryDirectory() as tmp:
            result = evaluate(build_manifest(Path(tmp)), args.exe, include_diagnostics=True)
        result["suite"] = SUITE
    else:
        def load(path):
            return json.loads(path.read_text(encoding="utf-8"))
        result = concordance(load(args.mac), load(args.windows))
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    if args.exe:
        for c in result["clips"]:
            print(f"G3.14 {c['id']}: retained={c['retained']} suppressed={c['suppressed']}")
        strict_gate(result)
    else:
        print(json.dumps(result, indent=2, allow_nan=False))
    print("G3.14 NEGATIVE GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
