"""G3.24 native fundamental-vibrato timbre qualification, synthetic PCM only."""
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

SUITE = "G3.24-vibrato-timbre-native"
PITCHES = (23, 24, 25, 26, 27)
KINDS = ("vibrato", "phase", "tremolo")
EXPECTED = {f"{rate}-{pitch}-{kind}": (rate, (kind,)) for rate in RATES for pitch in PITCHES for kind in KINDS}


def pitch_for(ident):
    return int(ident.split("-")[1])


def pitch_pair(ident):
    pitch = pitch_for(ident)
    return (pitch, pitch)


def make_timbre(path, rate, pitch, kind):
    events = [(None, 150), (pitch, 1200)]
    if kind == "vibrato":
        events += [(None, 80), (pitch+7, 200)]
    events += [(None, 150)]
    with wave.open(str(path), "wb") as stream:
        stream.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        for index, (note, ms) in enumerate(events):
            frames = round(rate*ms/1000)
            phase = 0.
            data = bytearray()
            for i in range(frames):
                value = 0.
                if note is not None:
                    t = i/rate
                    osc = math.sin(2*math.pi*(5 if kind=="vibrato" else 4)*t)
                    cents = 40*osc if index==1 and kind=="vibrato" else 0.
                    phase += 2*math.pi*440*2**((note-69+cents/100)/12)/rate
                    gain = min(1., (i+1)/(rate*.004), (frames-i)/(rate*.006))
                    harmonic, shift = .12, 0.
                    if index==1 and kind=="vibrato":
                        harmonic, shift = .12+.09*osc, .3*osc
                    if index==1 and kind=="phase":
                        shift = 1.5*osc
                    if index==1 and kind=="tremolo":
                        gain *= 1.+.4*osc
                    value = gain*(.36*math.sin(phase)+harmonic*math.sin(2*phase+shift))
                data.extend(struct.pack("<h", round(value*32767)))
            stream.writeframesraw(data)


def build_manifest(folder):
    clips = []
    for ident, (rate, (kind,)) in EXPECTED.items():
        path = folder / (ident+".wav")
        source, target = pitch_pair(ident)
        labels = [{"kind": "vibrato", "start_sample": round(.15*rate), "end_sample": round(1.35*rate)}] if kind=="vibrato" else []
        make_timbre(path, rate, source, kind)
        clips.append({"id": ident, "file": path.name, "sha256": sha256(path), "authorized": True,
                      "complete_annotations": True, "pitch": pitch_for(ident),
                      "source_pitches": [source, target],
                      "annotation_provenance": "independent synthesized fundamental pitch and harmonic modulation schedule",
                      "annotations": labels})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "corpus_kind": "generated", "clips": clips}, indent=2),
                        encoding="utf-8", newline="\n")
    return manifest


def strict_gate(report):
    require(report.get("suite") == SUITE, "wrong register suite")
    clips = checked(report, EXPECTED, positives=20, points=0)
    for ident, c in clips.items():
        expected = list(pitch_pair(ident))
        require(c.get("pitch") == pitch_for(ident) and c.get("source_pitches") == expected,
                "wrong register metadata: " + ident)
        origins = c["source_diagnostics"]["articulation_evidence"]
        by_id = {row["origin"]: row["pitch"] for row in origins}
        require(len(by_id) == len(origins), "duplicate origin IDs: " + ident)
        _, (kind,) = EXPECTED[ident]
        if kind in ("phase", "tremolo"):
            require(not c["fusion_audit"] and expected[0] in by_id.values(),
                    "timbre control must be audible and remain negative: " + ident)
            continue
        row = next(r for r in c["fusion_audit"] if r["retained"])
        actual = [by_id.get(row["first_origin"]), by_id.get(row["last_origin"])]
        require(actual == expected, "retained event bound to wrong pitch origins: " + ident + " " + str(actual))
    return clips


def concordance(mac, windows):
    strict_gate(mac)
    strict_gate(windows)
    return {**compare(mac, windows, EXPECTED, positives=20, points=0),
            "suite": SUITE, "pitches_midi": list(PITCHES)}


def native(exe, report_path):
    with tempfile.TemporaryDirectory() as tmp:
        manifest = build_manifest(Path(tmp))
        result = evaluate(manifest, exe, include_diagnostics=True)
        entries = {c["id"]: c for c in json.loads(manifest.read_text(encoding="utf-8"))["clips"]}
        for c in result["clips"]:
            c.update({k: entries[c["id"]][k] for k in ("pitch", "source_pitches")})
    result["suite"] = SUITE
    save(report_path, result)
    result = json.loads(report_path.read_text(encoding="utf-8"))
    for c in result["clips"]:
        print(f"G3.24 {c['id']} pitches={c['source_pitches']} retained={c['retained']}"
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
        t.assertEqual(concordance(report, copy.deepcopy(report))["clips_compared"], 60)
        for mutate in (
            lambda r: r["clips"].pop(),
            lambda r: r["clips"][0].update(pitch=0),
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
    print("G3.24 fixture/gate self-test PASS: 60 timbre-modulated WAVs, rejected wrong source pitches; no native recognition measured")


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
    print("G3.24 VIBRATO TIMBRE GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
