"""G3.23 native signed-offset legato qualification, synthetic PCM only."""
import argparse
import copy
import json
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
from di_slide_origin import make_slide
from di_legato_origin import make_picked

SUITE = "G3.23-legato-dc-native"
PITCHES = (23, 24, 25, 26, 27)
KINDS = ("link_up", "link_down", "picked_up", "picked_down")
EXPECTED = {f"{rate}-{pitch}-{kind}": (rate, (kind,)) for rate in RATES for pitch in PITCHES for kind in KINDS}


def pitch_for(ident):
    return int(ident.split("-")[1])


def pitch_pair(ident):
    low = pitch_for(ident)
    return (low+4, low) if ident.endswith("_down") else (low, low+4)


def bias_for(ident):
    rate, _ = EXPECTED[ident]
    return .06 if (RATES.index(rate)+pitch_for(ident)) % 2 else -.06


def add_bias(path, rate, dc):
    with wave.open(str(path), "rb") as stream:
        params = stream.getparams()
        data = stream.readframes(params.nframes)
    pre, count = round(rate*.12), round(rate*.85)
    samples = list(struct.unpack("<"+"h"*params.nframes, data))
    for i in range(count):
        fade = min(1., (i+1)/(rate*.004), (count-i)/(rate*.006))
        samples[pre+i] = max(-32767, min(32767, samples[pre+i]+round(dc*fade*32767)))
    with wave.open(str(path), "wb") as stream:
        stream.setparams(params)
        stream.writeframes(struct.pack("<"+"h"*len(samples), *samples))


def build_manifest(folder):
    clips = []
    for ident, (rate, (kind,)) in EXPECTED.items():
        path = folder / (ident+".wav")
        source, target = pitch_pair(ident)
        linked = kind.startswith("link")
        if linked:
            make_slide(path, rate, source, target, glide=False)
        else:
            make_picked(path, rate, source, target)
        add_bias(path, rate, bias_for(ident))
        labels = [{"kind": kind, "event_sample": round(.52*rate)}] if linked else []
        clips.append({"id": ident, "file": path.name, "sha256": sha256(path), "authorized": True,
                      "complete_annotations": True, "pitch": pitch_for(ident),
                      "source_pitches": [source, target], "dc_offset": bias_for(ident),
                      "annotation_provenance": "independent synthesized signed bias and fixed gesture schedule",
                      "annotations": labels})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "corpus_kind": "generated", "clips": clips}, indent=2),
                        encoding="utf-8", newline="\n")
    return manifest


def strict_gate(report):
    require(report.get("suite") == SUITE, "wrong register suite")
    clips = checked(report, EXPECTED, positives=40, points=40)
    for ident, c in clips.items():
        expected = list(pitch_pair(ident))
        require(c.get("pitch") == pitch_for(ident) and c.get("source_pitches") == expected and c.get("dc_offset") == bias_for(ident),
                "wrong register metadata: " + ident)
        origins = c["source_diagnostics"]["articulation_evidence"]
        by_id = {row["origin"]: row["pitch"] for row in origins}
        require(len(by_id) == len(origins), "duplicate origin IDs: " + ident)
        _, (kind,) = EXPECTED[ident]
        if kind.startswith("picked"):
            require(not c["fusion_audit"] and all(p in by_id.values() for p in expected),
                    "picked control must have both audible pitches and no raw positives: " + ident)
            continue
        row = next(r for r in c["fusion_audit"] if r["retained"])
        actual = [by_id.get(row["first_origin"]), by_id.get(row["last_origin"])]
        require(actual == expected, "retained event bound to wrong pitch origins: " + ident + " " + str(actual))
    return clips


def concordance(mac, windows):
    strict_gate(mac)
    strict_gate(windows)
    return {**compare(mac, windows, EXPECTED, positives=40, points=40),
            "suite": SUITE, "pitches_midi": list(PITCHES)}


def native(exe, report_path):
    with tempfile.TemporaryDirectory() as tmp:
        manifest = build_manifest(Path(tmp))
        result = evaluate(manifest, exe, include_diagnostics=True)
        entries = {c["id"]: c for c in json.loads(manifest.read_text(encoding="utf-8"))["clips"]}
        for c in result["clips"]:
            c.update({k: entries[c["id"]][k] for k in ("pitch", "source_pitches", "dc_offset")})
    result["suite"] = SUITE
    save(report_path, result)
    result = json.loads(report_path.read_text(encoding="utf-8"))
    for c in result["clips"]:
        print(f"G3.23 {c['id']} pitches={c['source_pitches']} retained={c['retained']}"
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
                rows.append({"kind": kind, "detector": detectors[kind], "source_index": 0,
                             "first_origin": 1, "last_origin": len(origins),
                             "start_tick": start, "end_tick": end, "event_tick": event,
                             "strength": 80, "retained": True, "reason": "retained"})
            report["clips"].append({**entry, "sample_rate": rate, "frames": len(data)//2, "reference": labels,
                                    "annotations": len(labels), "fusion_audit": rows, "retained": len(rows),
                                    "suppressed": 0, "source_diagnostics": {"articulation_evidence": origins},
                                    **score(labels, rows, rate)})
        report["metrics"] = summarize(report["clips"])
        report = json.loads(json.dumps(report))
        t.assertEqual(concordance(report, copy.deepcopy(report))["clips_compared"], 80)
        for mutate in (
            lambda r: r["clips"].pop(),
            lambda r: r["clips"][0].update(pitch=0),
            lambda r: r["clips"][0].update(dc_offset=0),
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
    print("G3.23 fixture/gate self-test PASS: 80 signed-offset link/picked WAVs, rejected wrong source pitches; no native recognition measured")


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
    print("G3.23 LEGATO DC GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
