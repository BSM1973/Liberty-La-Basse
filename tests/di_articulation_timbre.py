"""G3.21 native low-register timbre qualification, synthetic PCM only."""
import argparse
import copy
import json
import math
import struct
import wave
from pathlib import Path
import tempfile

from di_articulation_compare import checked, compare
from di_articulation_dynamic import save
from di_articulation_mixed_native import read_pcm
from di_articulation_qualification import (
    INTERVAL_KINDS, RATES, POINT_TOLERANCE_MS, evaluate, require, score, sha256, summarize,
)

SUITE = "G3.21-low-register-timbre-native"
PITCHES = (23, 24, 25, 26, 27)
KINDS = ("slide_up", "slide_down", "steady")
EXPECTED = {f"{rate}-{pitch}-{kind}": (rate, (kind,)) for rate in RATES for pitch in PITCHES for kind in KINDS}
PROFILES = ((.10, 0., 0.), (.38, .10, 0.), (.38, .10, .12),
            (.42, .15, -.12), (.55, .25, .08), (.72, .25, 0.))


def pitch_for(ident):
    return int(ident.split("-")[1])


def pitch_pair(ident):
    low = pitch_for(ident)
    if ident.endswith("steady"):
        return (low, low)
    return (low+4, low) if ident.endswith("slide_down") else (low, low+4)


def profile_for(ident):
    rate, (kind,) = EXPECTED[ident]
    return (RATES.index(rate)*5 + PITCHES.index(pitch_for(ident)) + KINDS.index(kind)) % len(PROFILES)


def make_timbre(path, rate, source, target, profile):
    h2, h3, dc = PROFILES[profile]
    count, pre = round(rate*.85), round(rate*.12)
    phase = profile*.55
    data = bytearray(pre*2)
    for i in range(count):
        t = i/rate
        progress = max(0., min(1., (t-.24)/.32))
        pitch = source+(target-source)*progress
        phase += 2*math.pi*440*2**((pitch-69)/12)/rate
        fade = min(1., (i+1)/(rate*.004), (count-i)/(rate*.006))
        value = .28*(math.sin(phase)+h2*math.sin(2*phase+.3*profile)+h3*math.sin(3*phase-.2*profile))+dc
        data.extend(struct.pack("<h", round(value*fade*32767)))
    data.extend(bytearray(pre*2))
    with wave.open(str(path), "wb") as stream:
        stream.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        stream.writeframes(data)


def build_manifest(folder):
    clips = []
    for ident, (rate, (kind,)) in EXPECTED.items():
        path = folder / (ident+".wav")
        source, target = pitch_pair(ident)
        glide = kind != "steady"
        make_timbre(path, rate, source, target, profile_for(ident))
        labels = [{"kind": kind, "start_sample": round(.36*rate), "end_sample": round(.68*rate)}] if glide else []
        clips.append({"id": ident, "file": path.name, "sha256": sha256(path), "authorized": True,
                      "complete_annotations": True, "pitch": pitch_for(ident),
                      "source_pitches": [source, target], "profile": profile_for(ident),
                      "annotation_provenance": "independent synthesized register and fixed gesture schedule",
                      "annotations": labels})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "corpus_kind": "generated", "clips": clips}, indent=2),
                        encoding="utf-8", newline="\n")
    return manifest


def strict_gate(report):
    require(report.get("suite") == SUITE, "wrong register suite")
    clips = checked(report, EXPECTED, positives=40, points=0)
    for ident, c in clips.items():
        expected = list(pitch_pair(ident))
        require(c.get("pitch") == pitch_for(ident) and c.get("source_pitches") == expected and c.get("profile") == profile_for(ident),
                "wrong register metadata: " + ident)
        origins = c["source_diagnostics"]["articulation_evidence"]
        by_id = {row["origin"]: row["pitch"] for row in origins}
        require(len(by_id) == len(origins), "duplicate origin IDs: " + ident)
        _, (kind,) = EXPECTED[ident]
        if kind == "steady":
            require(not c["fusion_audit"] and expected[0] in by_id.values(),
                    "steady timbre control must be audible and have no raw positives: " + ident)
            continue
        row = next(r for r in c["fusion_audit"] if r["retained"])
        actual = [by_id.get(row["first_origin"]), by_id.get(row["last_origin"])]
        require(actual == expected, "retained event bound to wrong pitch origins: " + ident + " " + str(actual))
    return clips


def concordance(mac, windows):
    strict_gate(mac)
    strict_gate(windows)
    return {**compare(mac, windows, EXPECTED, positives=40, points=0),
            "suite": SUITE, "pitches_midi": list(PITCHES)}


def native(exe, report_path):
    with tempfile.TemporaryDirectory() as tmp:
        manifest = build_manifest(Path(tmp))
        result = evaluate(manifest, exe, include_diagnostics=True)
        entries = {c["id"]: c for c in json.loads(manifest.read_text(encoding="utf-8"))["clips"]}
        for c in result["clips"]:
            c.update({k: entries[c["id"]][k] for k in ("pitch", "source_pitches", "profile")})
    result["suite"] = SUITE
    save(report_path, result)
    result = json.loads(report_path.read_text(encoding="utf-8"))
    for c in result["clips"]:
        print(f"G3.21 {c['id']} pitches={c['source_pitches']} retained={c['retained']}"
              f" suppressed={c['suppressed']} FP={len(c['false_positives'])} FN={len(c['missing'])}")
    strict_gate(result)


def self_test():
    from unittest import TestCase
    t = TestCase()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        manifest = build_manifest(folder)
        entries = json.loads(manifest.read_text(encoding="utf-8"))["clips"]
        report = {"schema": 1, "suite": SUITE, "corpus_kind": "generated",
                  "human_performance_certified": False, "strength_calibrated": False,
                  "point_tolerance_ms": POINT_TOLERANCE_MS, "interval_reference_min_coverage": .5,
                  "interval_prediction_min_coverage": .25, "manifest_sha256": sha256(manifest),
                  "executable_sha256": "a"*64, "clips": []}
        detectors = {"vibrato": "vibrato", "slide_up": "slide", "slide_down": "slide",
                     "link_up": "legato", "link_down": "legato", "reattack": "reattack"}
        for entry in entries:
            ident = entry["id"]
            rate, (kind,) = EXPECTED[ident]
            data = read_pcm(folder / entry["file"], rate)
            t.assertTrue(any(data))
            t.assertEqual(sha256(folder / entry["file"]), entry["sha256"])
            labels = entry["annotations"]
            rows = []
            source, target = pitch_pair(ident)
            origins = [{"origin": 1, "pitch": source}]
            if source != target:
                origins.append({"origin": 2, "pitch": target})
            for label in labels:
                event = label.get("event_sample", 0)*256
                start = label.get("start_sample", max(0, event//256-1))*256
                end = label.get("end_sample", event//256+1)*256
                rows.append({"kind": label["kind"], "detector": detectors[label["kind"]], "source_index": 0,
                             "first_origin": 1, "last_origin": len(origins),
                             "start_tick": start, "end_tick": end, "event_tick": event,
                             "strength": 80, "retained": True, "reason": "retained"})
            report["clips"].append({**entry, "sample_rate": rate, "frames": len(data)//2, "reference": labels,
                                    "annotations": len(labels), "fusion_audit": rows, "retained": len(rows),
                                    "suppressed": 0, "source_diagnostics": {"articulation_evidence": origins},
                                    **score(labels, rows, rate)})
        report["metrics"] = summarize(report["clips"])
        report = json.loads(json.dumps(report))
        t.assertEqual(concordance(report, copy.deepcopy(report))["clips_compared"], 60)
        for mutate in (
            lambda r: r["clips"].pop(),
            lambda r: r["clips"][0].update(pitch=0),
            lambda r: r["clips"][0].update(profile=999),
            lambda r: r["clips"][0].update(source_pitches=[1, 1]),
            lambda r: r["clips"][0]["source_diagnostics"]["articulation_evidence"][0].update(pitch=1),
            lambda r: r["clips"][0].update(sha256="f"*64),
        ):
            bad = copy.deepcopy(report)
            mutate(bad)
            with t.assertRaises(ValueError):
                concordance(report, bad)
        for rate in RATES:
            for kind in KINDS:
                t.assertEqual({pitch_for(f"{rate}-{pitch}-{kind}") for pitch in PITCHES}, set(PITCHES))
    print("G3.21 fixture/gate self-test PASS: 60 low-register timbre WAVs, rejected wrong source pitches; no native recognition measured")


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
        native(args.exe, args.report)
    else:
        def load(path):
            return json.loads(path.read_text(encoding="utf-8"))
        result = concordance(load(args.mac), load(args.windows))
        save(args.report, result)
        print(json.dumps(result, indent=2, allow_nan=False))
    print("G3.21 LOW REGISTER TIMBRE GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
