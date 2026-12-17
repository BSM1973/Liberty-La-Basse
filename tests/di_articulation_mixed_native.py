"""G3.11 end-to-end native mixed-phrase regression, generated PCM only.

Unlike G3.10 source-level tests, no note timeline is supplied to the
native importer. Reference gesture labels come from fixed sample offsets
in the fixture construction and are never inferred from Tracker output.
"""
import argparse
from collections import Counter
import json
import struct
from pathlib import Path
import tempfile
import wave

from di_articulation_qualification import (
    INTERVAL_KINDS, KINDS, RATES, evaluate, require, sha256, validate_labels
)
from di_articulation_qualification_bridge import build_manifest as build_single_manifest

# Deliberately isolated gestures within the same native import session.
# Use separate fixtures in both directions, repeated same-kind events,
# and a negative-only phrase. No new detector thresholds are introduced.
SCENARIOS = {
    "modulation-percussion": ("vibrato", "click", "percussive_candidate"),
    "ascending-descending-link": ("slide_up", "link_down"),
    "descending-ascending-link": ("link_up", "slide_down"),
    "repeated-excitation": ("reattack", "click", "reattack"),
    "muted-transients": ("ghost_like", "dead_like"),
    "negative-control": ("steady", "click"),
}
GAP_SECONDS = .65
LEAD_SECONDS = .12

EXPECTED = {f"{rate}-{name}": (rate, sequence)
            for rate in RATES for name, sequence in SCENARIOS.items()}
POSITIVES = Counter(kind for _, sequence in EXPECTED.values() for kind in sequence if kind in KINDS)
POINTS = sum(n for kind, n in POSITIVES.items() if kind not in INTERVAL_KINDS)


def read_pcm(path, rate):
    with wave.open(str(path), "rb") as stream:
        require((stream.getnchannels(), stream.getsampwidth(), stream.getframerate()) == (1, 2, rate),
                "mixed component PCM format mismatch")
        frames = stream.getnframes()
        data = stream.readframes(frames)
        require(len(data) == frames * 2, "truncated PCM component")
    return data


def write_pcm(path, rate, pcm):
    require(len(pcm) % 2 == 0, "unaligned mixed PCM")
    with wave.open(str(path), "wb") as stream:
        stream.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        stream.writeframes(pcm)


def shift_labels(labels, offset):
    shifted = []
    for label in labels:
        if label["kind"] in INTERVAL_KINDS:
            shifted.append({"kind": label["kind"], "start_sample": offset + label["start_sample"],
                            "end_sample": offset + label["end_sample"]})
        else:
            shifted.append({"kind": label["kind"], "event_sample": offset + label["event_sample"]})
    return shifted


ROBUST_GAP_SECONDS = .50


def perturb_pcm(data, ordinal):
    """Integer PCM gain and bounded deterministic noise; no timing changes."""
    gain = (90, 110, 100)[ordinal % 3]
    seed = 31211 + ordinal
    out = bytearray()
    for (sample,) in struct.iter_unpack("<h", data):
        seed = (1664525 * seed + 1013904223) & 0xffffffff
        noise = (seed >> 16) % 11 - 5
        value = (sample * gain + 50) // 100 + noise
        require(-32768 <= value <= 32767, "robust PCM would clip")
        out.extend(struct.pack("<h", value))
    return bytes(out)


def build_mixed_manifest(folder, robust=False):
    folder.mkdir(parents=True, exist_ok=True)
    source_folder = folder / "components"
    source_folder.mkdir()
    original = json.loads(build_single_manifest(source_folder).read_text(encoding="utf-8"))
    by_id = {c["id"]: c for c in original["clips"]}
    clips = []
    for ident, (rate, sequence) in EXPECTED.items():
        pcm = bytearray(round(rate * LEAD_SECONDS) * 2)
        gap = bytes(round(rate * (ROBUST_GAP_SECONDS if robust else GAP_SECONDS)) * 2)
        annotations = []
        segments = []
        for ordinal, kind in enumerate(sequence):
            source = by_id[f"{rate}-{kind}"]
            source_path = source_folder / source["file"]
            require(sha256(source_path) == source["sha256"], "component hash mismatch")
            data = read_pcm(source_path, rate)
            if robust:
                data = perturb_pcm(data, ordinal)
            offset = len(pcm) // 2
            annotations.extend(shift_labels(source["annotations"], offset))
            segments.append({"kind": kind, "component_sha256": source["sha256"],
                             "start_sample": offset, "frames": len(data) // 2,
                             **({"gain_percent": (90, 110, 100)[ordinal % 3], "noise_peak_pcm16": 5} if robust else {})})
            pcm.extend(data)
            pcm.extend(gap)
        path = folder / (ident + ".wav")
        write_pcm(path, rate, pcm)
        validate_labels(annotations, len(pcm) // 2)
        clips.append({"id": ident, "file": path.name, "sha256": sha256(path), "authorized": True,
                      "complete_annotations": True,
                      "annotation_provenance": "fixed synthetic component labels shifted by exact PCM sample offsets",
                      "annotations": annotations, "components": segments})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "corpus_kind": "generated", "clips": clips}, indent=2),
                        encoding="utf-8", newline="\n")
    return manifest


def strict_gate(result):
    require(result["corpus_kind"] == "generated" and result["human_performance_certified"] is False,
            "G3.11 accepts generated reports only")
    clips = result["clips"]
    require(len(clips) == len(EXPECTED) and {c["id"] for c in clips} == set(EXPECTED),
            "missing or repeated mixed phrases")
    for clip in clips:
        rate, sequence = EXPECTED[clip["id"]]
        kinds = [kind for kind in sequence if kind in KINDS]
        require(clip["sample_rate"] == rate and [c["kind"] for c in clip["reference"]] == kinds and
                clip["annotations"] == len(kinds), "mixed reference mismatch: " + clip["id"])
        require(len(clip["matched"]) == len(kinds) and not clip["false_positives"] and not clip["missing"] and
                clip["retained"] == len(kinds), "mixed articulation mismatch: " + clip["id"])
    m = result["metrics"]
    require(m["tp"] == sum(POSITIVES.values()) and m["fp"] == m["fn"] == 0 and
            m["localized_matches"] == m["localized_within_10ms"] == POINTS and
            all(m["by_kind"][kind]["tp"] == POSITIVES[kind] for kind in KINDS),
            "mixed articulation aggregate mismatch")


def self_test(robust=False):
    # Verify the generated input/annotation geometry, not acoustic performance.
    from di_articulation_qualification import score, summarize
    import copy
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        manifest = json.loads(build_mixed_manifest(folder, robust).read_text(encoding="utf-8"))
        require(len(manifest["clips"]) == 24 and sum(len(c["annotations"]) for c in manifest["clips"]) == 40
                and POINTS == 28, "unexpected fixture count")
        require(len({c["sha256"] for c in manifest["clips"]}) == 24, "duplicate WAVs")
        components = json.loads((folder / "components" / "manifest.json").read_text(encoding="utf-8"))
        source = {c["id"]: c for c in components["clips"]}
        results = []
        for c in manifest["clips"]:
            rate, sequence = EXPECTED[c["id"]]
            path = folder / c["file"]
            data = read_pcm(path, rate)
            require(sha256(path) == c["sha256"] and len(data) < 30 * rate * 2, "mixed audio hash/length")
            ref = []
            offset = round(rate * LEAD_SECONDS)
            require([s["kind"] for s in c["components"]] == list(sequence), "component order mismatch")
            require(not any(data[:offset*2]), "initial silence corrupted")
            for ordinal, segment in enumerate(c["components"]):
                src = source[f"{rate}-{segment['kind']}"]
                pcm = read_pcm(folder / "components" / src["file"], rate)
                require(segment["start_sample"] == offset and segment["frames"] == len(pcm) // 2 and
                        segment["component_sha256"] == src["sha256"], "component offset/hash mismatch")
                end = offset + len(pcm) // 2
                expected_pcm = perturb_pcm(pcm, ordinal) if robust else pcm
                if robust:
                    require(expected_pcm != pcm and segment["gain_percent"] == (90, 110, 100)[ordinal % 3], "robust transform missing")
                require(data[offset*2:end*2] == expected_pcm, "component PCM altered")
                ref.extend(shift_labels(src["annotations"], offset))
                offset = end + round(rate * (ROBUST_GAP_SECONDS if robust else GAP_SECONDS))
                require(not any(data[end*2:offset*2]), "gap not silent")
            require(offset * 2 == len(data) and c["annotations"] == ref, "annotation or duration drift")
            validate_labels(ref, len(data)//2)
            # Exercise strict gate with fabricated perfect predictions and
            # deliberate missing/duplicate predictions; never call this native evidence.
            preds = []
            for label in ref:
                if label["kind"] in INTERVAL_KINDS:
                    preds.append({"kind": label["kind"], "start_tick": label["start_sample"]*256,
                                  "end_tick": label["end_sample"]*256, "event_tick": 0})
                else:
                    preds.append({"kind": label["kind"], "event_tick": label["event_sample"]*256})
            results.append({"id": c["id"], "sample_rate": rate, "reference": ref, "annotations": len(ref),
                            "retained": len(preds), **score(ref, preds, rate)})
        perfect = {"corpus_kind": "generated", "human_performance_certified": False,
                   "clips": results, "metrics": summarize(results)}
        strict_gate(perfect)
        for key in ("missing", "false_positives"):
            bad = copy.deepcopy(perfect)
            bad["clips"][0][key].append({"kind": "vibrato"})
            try:
                strict_gate(bad)
            except ValueError:
                pass
            else:
                raise AssertionError("strict gate accepted " + key)
    print(("G3.12" if robust else "G3.11") + " fixture/gate self-test PASS: 24 mixed WAVs, 40 references, 28 point events; no native recognition measured")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--robust", action="store_true")
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.self_test:
        self_test(args.robust)
        return
    require(args.exe and args.report, "--exe and --report are required")
    with tempfile.TemporaryDirectory() as tmp:
        result = evaluate(build_mixed_manifest(Path(tmp), args.robust), args.exe, include_diagnostics=True)
    stage = "G3.12" if args.robust else "G3.11"
    result["suite"] = stage + ("-robust-native" if args.robust else "-mixed-native")
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    for c in result["clips"]:
        print(f"{stage} {c['id']}: reference={c['annotations']} matched={len(c['matched'])} "
              f"FP={len(c['false_positives'])} FN={len(c['missing'])} suppressed={c['suppressed']}")
        print(stage + " partition", c["id"], c["source_diagnostics"]["qa_quiet_partition"], c["source_diagnostics"]["qa_core_boundaries_samples"])
        if c["false_positives"] or c["missing"]:
            print(json.dumps({"false_positives": c["false_positives"], "missing": c["missing"]}))
            print(json.dumps(c["source_diagnostics"], separators=(",", ":")))
    print(json.dumps(result["metrics"], indent=2))
    strict_gate(result)
    print(stage + " NATIVE MIXED GENERATED PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
