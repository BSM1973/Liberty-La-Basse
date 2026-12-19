"""G3.25 native stable-offset unpitched qualification; generated audio only."""
import argparse
import copy
import json
import struct
import tempfile
import wave
from pathlib import Path

from di_articulation_compare import checked, compare
from di_articulation_dynamic import save
from di_articulation_qualification import (
    RATES, POINT_TOLERANCE_MS, evaluate, require, score, sha256, summarize,
)
from di_unpitched_origin import make_fixture

SUITE = "G3.25-unpitched-dc-native"
POSITIVE = ("ghost_like", "dead_like", "percussive_candidate")
CONTROLS = ("pitched", "click", "noise", "rub", "quiet")
CASES = {f"{rate}-{sign}-{kind}": (rate, sign, kind)
         for rate in RATES for sign in ("minus", "plus") for kind in POSITIVE+CONTROLS}
EXPECTED = {ident: (rate, (kind,)) for ident, (rate, _, kind) in CASES.items()}


def offset(ident):
    return -.015 if CASES[ident][1] == "minus" else .015


def add_bias(path, dc):
    with wave.open(str(path), "rb") as stream:
        params = stream.getparams()
        data = stream.readframes(params.nframes)
    bias = round(dc*32767)
    samples = [max(-32767, min(32767, sample+bias)) for (sample,) in struct.iter_unpack("<h", data)]
    with wave.open(str(path), "wb") as stream:
        stream.setparams(params)
        stream.writeframes(struct.pack("<"+"h"*len(samples), *samples))


def build_manifest(folder):
    clips = []
    for ident, (rate, _, kind) in CASES.items():
        path = folder / (ident+".wav")
        make_fixture(path, rate, kind)
        add_bias(path, offset(ident))
        labels = [{"kind": kind, "event_sample": round(.40*rate)}] if kind in POSITIVE else []
        clips.append({"id": ident, "file": path.name, "sha256": sha256(path), "authorized": True,
                      "complete_annotations": True, "dc_offset": offset(ident),
                      "annotation_provenance": "independent synthetic transient schedule and signed stable offset",
                      "annotations": labels})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "corpus_kind": "generated", "clips": clips}, indent=2),
                        encoding="utf-8", newline="\n")
    return manifest


def strict_gate(report):
    require(report.get("suite") == SUITE, "wrong unpitched suite")
    clips = checked(report, EXPECTED, positives=24, points=24)
    for ident, clip in clips.items():
        kind = CASES[ident][2]
        require(clip.get("dc_offset") == offset(ident), "wrong offset metadata: "+ident)
        rows = clip["fusion_audit"]
        diagnostics = clip["source_diagnostics"]
        origins = diagnostics["articulation_evidence"]
        if kind in CONTROLS:
            require(not rows and not diagnostics["unpitched_evidence"], "raw false positive: "+ident)
            continue
        require(len(rows) == 1 and rows[0]["retained"] and rows[0]["detector"] == "unpitched",
                "unexpected raw or suppressed evidence: "+ident)
        raw = diagnostics["unpitched_evidence"]
        require(len(raw) == 1 and raw[0]["kind"] == kind and "pitch" not in raw[0],
                "incorrect unpitched type or invented pitch: "+ident)
        row = rows[0]
        a, b = row["first_origin"], row["last_origin"]
        require((a,b) == (raw[0]["previous_origin"],raw[0]["next_origin"]) and
                row["event_tick"] == raw[0]["peak_tick"], "raw/fusion origin mismatch: "+ident)
        if kind == "ghost_like":
            require((a,b) == (1,0) and len(origins)==1 and origins[0]["pitch"]==45 and
                    not origins[0]["ambiguous"] and origins[0]["end_tick"] <= row["start_tick"],
                    "missing audible ghost context: "+ident)
        else:
            require((a,b)==(0,0) and not origins, "unexpected pitched origin: "+ident)
    return clips


def concordance(mac, windows):
    strict_gate(mac)
    strict_gate(windows)
    return {**compare(mac, windows, EXPECTED, positives=24, points=24), "suite": SUITE}


def native(exe, report_path):
    with tempfile.TemporaryDirectory() as tmp:
        result = evaluate(build_manifest(Path(tmp)), exe, include_diagnostics=True)
        for clip in result["clips"]:
            clip["dc_offset"] = offset(clip["id"])
    result["suite"] = SUITE
    save(report_path, result)
    result = json.loads(report_path.read_text(encoding="utf-8"))
    for c in result["clips"]:
        print(f"G3.25 {c['id']} retained={c['retained']} suppressed={c['suppressed']}"
              f" FP={len(c['false_positives'])} FN={len(c['missing'])}")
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
        for entry in entries:
            ident = entry["id"]
            rate, _, kind = CASES[ident]
            with wave.open(str(folder/entry["file"]), "rb") as stream:
                frames = stream.getnframes()
                t.assertEqual(stream.getframerate(), rate)
            t.assertEqual(sha256(folder/entry["file"]), entry["sha256"])
            labels, rows, raw, origins = entry["annotations"], [], [], []
            if kind in POSITIVE:
                event = round(.4*rate)*256
                start, end = round(.39*rate)*256, round(.43*rate)*256
                a = int(kind=="ghost_like")
                if a:
                    origins = [{"origin": 1, "pitch": 45, "ambiguous": False,
                                "end_tick": round(.22*rate)*256}]
                rows = [{"kind": kind, "detector": "unpitched", "source_index": 0,
                         "first_origin": a, "last_origin": 0, "start_tick": start, "end_tick": end,
                         "event_tick": event, "strength": 80, "retained": True, "reason": "retained"}]
                raw = [{"kind": kind, "previous_origin": a, "next_origin": 0, "peak_tick": event}]
            report["clips"].append({**entry, "sample_rate": rate, "frames": frames, "reference": labels,
                                    "annotations": len(labels), "fusion_audit": rows, "retained": len(rows),
                                    "suppressed": 0, "source_diagnostics": {"articulation_evidence": origins,
                                                                          "unpitched_evidence": raw},
                                    **score(labels, rows, rate)})
        report["metrics"] = summarize(report["clips"])
        report = json.loads(json.dumps(report))
        t.assertEqual(concordance(report, copy.deepcopy(report))["clips_compared"], 64)
        for mutate in (
            lambda r: r["clips"].pop(),
            lambda r: r["clips"][0].update(dc_offset=0),
            lambda r: r["clips"][0]["source_diagnostics"]["unpitched_evidence"][0].update(pitch=45),
            lambda r: r["clips"][0]["source_diagnostics"]["articulation_evidence"][0].update(pitch=44),
            lambda r: r["clips"][0].update(sha256="f"*64),
        ):
            bad = copy.deepcopy(report)
            mutate(bad)
            with t.assertRaises(ValueError):
                concordance(report, bad)
    print("G3.25 fixture/gate self-test PASS: 64 signed-offset WAVs; no native recognition measured")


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
    print("G3.25 UNPITCHED DC GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
