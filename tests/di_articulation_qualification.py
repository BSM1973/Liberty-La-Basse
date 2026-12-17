"""G3.8 independent scoring of retained G3.7 acoustic articulation candidates.

Generated fixtures and authorized annotated DI are reported separately.
Scores are diagnostic, never certification or calibrated confidence.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import wave
from pathlib import Path

KINDS = ("vibrato", "slide_up", "slide_down", "link_up", "link_down", "reattack",
         "ghost_like", "dead_like", "percussive_candidate")
INTERVAL_KINDS = frozenset(("vibrato", "slide_up", "slide_down"))
RATES = (44100, 48000, 96000, 192000)
POINT_TOLERANCE_MS = 35
RAW_GROUPS = (
    ("vibrato", "articulation_evidence", {"vibrato": "vibrato"}),
    ("slide", "slide_evidence", {"ascending": "slide_up", "descending": "slide_down"}),
    ("legato", "legato_evidence", {"ascending_link": "link_up", "descending_link": "link_down"}),
    ("reattack", "reattack_evidence", {"renewed_attack": "reattack"}),
    ("unpitched", "unpitched_evidence", {"ghost_like": "ghost_like", "dead_like": "dead_like",
                                      "percussive_candidate": "percussive_candidate"}),
)


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def integer(v):
    return type(v) is int


def validate_labels(labels, frames):
    require(isinstance(labels, list) and len(labels) <= 256, "invalid annotation count")
    seen = set()
    for c in labels:
        require(isinstance(c, dict) and c.get("kind") in KINDS, "unknown annotation kind")
        if c["kind"] in INTERVAL_KINDS:
            require(set(c) == {"kind", "start_sample", "end_sample"}, "invalid interval annotation keys")
            a, b = c["start_sample"], c["end_sample"]
            require(integer(a) and integer(b) and 0 <= a < b <= frames, "invalid interval annotation")
            identity = (c["kind"], a, b)
        else:
            require(set(c) == {"kind", "event_sample"}, "invalid point annotation keys")
            a = c["event_sample"]
            require(integer(a) and 0 <= a < frames, "invalid point annotation")
            identity = (c["kind"], a)
        require(identity not in seen, "duplicate annotation")
        seen.add(identity)
    return labels


def extract_predictions(report, rate, frames):
    # A missing/truncated or unsupported analysis is not a negative result.
    require(report.get("sample_rate") == rate and report.get("timeline_ticks_per_sample") == 256 and
            report.get("timeline_duration_ticks") == frames * 256, "native PCM geometry mismatch")
    require(report.get("fusion_evidence_status") == "mono_offline" and
            report.get("fusion_evidence_incomplete") is False and
            report.get("fusion_evidence_strength_calibrated") is False, "fusion unavailable/incomplete")
    raw = {}
    for detector, key, kinds in RAW_GROUPS:
        require(report.get(key + "_status") == "mono_offline", "invalid detector status: " + key)
        if detector != "vibrato":
            require(report.get(key + "_truncated") is False, "truncated detector: " + key)
        group = report.get(key)
        require(isinstance(group, list) and len(group) <= 1024, "missing or excessive raw evidence: " + key)
        for i, c in enumerate(group):
            if c["kind"] not in kinds:
                continue
            if detector == "vibrato":
                a = b = c["origin"]
                event = 0
            elif detector == "unpitched":
                a, b = c["previous_origin"], c["next_origin"]
                event = c["peak_tick"]
            else:
                a, b = c["first_origin"], c["last_origin"]
                event = c.get("event_tick", c.get("boundary_tick", 0))
            raw[(detector, i)] = (kinds[c["kind"]], a, b, c["start_tick"], c["end_tick"], event)
    rows = report.get("fusion_evidence")
    require(isinstance(rows, list) and len(rows) == len(raw), "incomplete positive raw accounting")
    seen, preds = set(), []
    for c in rows:
        key = (c["detector"], c["source_index"])
        require(integer(c["source_index"]) and key in raw and key not in seen, "duplicate or unknown raw row")
        seen.add(key)
        vals = tuple(c[k] for k in ("kind", "first_origin", "last_origin", "start_tick", "end_tick", "event_tick"))
        require(vals == raw[key], "fusion/raw provenance mismatch")
        kind, first, last, start, end, event = vals
        require(all(integer(x) for x in (first, last, start, end, event)) and
                0 <= start < end <= frames * 256 and
                ((kind in INTERVAL_KINDS and event == 0) or
                 (kind not in INTERVAL_KINDS and start < event < end)), "invalid fusion geometry")
        require(integer(c["strength"]) and 50 <= c["strength"] <= 100 and
                c["reason"] in ("retained", "slide_conflict", "reattack_conflict", "link_conflict", "duplicate") and
                type(c["retained"]) is bool and c["retained"] == (c["reason"] == "retained"),
                "invalid arbitration metadata")
        if c["retained"]:
            preds.append(c)
    require(seen == set(raw), "raw evidence lost")
    return preds, len(rows) - len(preds)


def edge_error(label, pred, rate):
    if label["kind"] != pred["kind"]:
        return None
    if label["kind"] in INTERVAL_KINDS:
        a, b = label["start_sample"] * 256, label["end_sample"] * 256
        c, d = pred["start_tick"], pred["end_tick"]
        overlap = max(0, min(b, d) - max(a, c))
        # The detector provides a support window, NOT precise gesture edges.
        # Require >= 50% reference coverage and >= 25% prediction coverage.
        if overlap * 2 < b - a or overlap * 4 < d - c:
            return None
        return 1 - overlap / (max(b, d) - min(a, c))
    delta_ticks = abs(label["event_sample"] * 256 - pred["event_tick"])
    if delta_ticks * 1000 > POINT_TOLERANCE_MS * rate * 256:
        return None
    return delta_ticks * 1000 / (rate * 256)


def match(labels, preds, rate):
    # Maximum cardinality bipartite matching. Deterministic closest-first
    # candidate ordering; timing errors are diagnostic (not global min-cost).
    edges = []
    for lab in labels:
        options = [(err, j) for j, p in enumerate(preds)
                   if (err := edge_error(lab, p, rate)) is not None]
        edges.append([j for _, j in sorted(options)])
    owner = {}
    def augment(i, visited):
        for j in edges[i]:
            if j in visited:
                continue
            visited.add(j)
            if j not in owner or augment(owner[j], visited):
                owner[j] = i
                return True
        return False
    for i in sorted(range(len(labels)), key=lambda i: (len(edges[i]), i)):
        augment(i, set())
    return sorted((i, j) for j, i in owner.items())


def score(labels, preds, rate):
    pairs = match(labels, preds, rate)
    li, pi = {a for a, _ in pairs}, {b for _, b in pairs}
    kinds = {}
    for kind in KINDS:
        tp = sum(labels[a]["kind"] == kind for a, _ in pairs)
        fn = sum(c["kind"] == kind and i not in li for i, c in enumerate(labels))
        fp = sum(c["kind"] == kind and i not in pi for i, c in enumerate(preds))
        kinds[kind] = {"tp": tp, "fp": fp, "fn": fn}
    errors = [edge_error(labels[a], preds[b], rate) for a, b in pairs
              if labels[a]["kind"] not in INTERVAL_KINDS]
    return {"by_kind": kinds, "matched": pairs, "missing": [labels[i] for i in range(len(labels)) if i not in li],
            "false_positives": [preds[i] for i in range(len(preds)) if i not in pi],
            "point_errors_ms": errors}


def summarize(clips):
    counts = {kind: {k: sum(c["by_kind"][kind][k] for c in clips) for k in ("tp", "fp", "fn")} for kind in KINDS}
    total = {k: sum(c[k] for c in counts.values()) for k in ("tp", "fp", "fn")}
    tp, fp, fn = (total[k] for k in ("tp", "fp", "fn"))
    errors = sorted(e for c in clips for e in c["point_errors_ms"])
    return {"by_kind": counts, **total,
            "precision": tp / (tp + fp) if tp + fp else None,
            "recall": tp / (tp + fn) if tp + fn else None,
            "f1": 2 * tp / (2 * tp + fp + fn) if 2 * tp + fp + fn else None,
            "localized_matches": len(errors), "localized_within_10ms": sum(e <= 10 for e in errors),
            "localized_max_error_ms": max(errors) if errors else None}


def native_report(exe, path):
    def run(mode):
        proc = subprocess.run([str(exe), "--analyse-di", str(path.resolve()), mode],
                              capture_output=True, text=True, encoding="utf-8", timeout=120)
        require(proc.returncode == 0, "native analyzer failed: " + path.name + " " + proc.stderr[-1000:])
        return json.loads(proc.stdout)
    baseline, report = run("densefast"), run("densearticulation")
    require(baseline.get("analysis_mode") == "adaptive_blocks_fast_qa", "unexpected baseline mode")
    for k in ("analysis_mode", "sample_rate", "duration_ms", "notes", "timeline_notes",
              "short_recovery_notes", "timing_experiment_notes", "timeline_duration_ticks",
              "timeline_midi_bridge_notes", "timeline_song_editor_verified",
              "qa_quiet_partition", "qa_core_boundaries_samples"):
        require(baseline[k] == report[k], "note/MIDI regression: " + k)
    return report


def evaluate(manifest_path, exe, include_diagnostics=False):
    manifest_path = Path(manifest_path).resolve()
    exe = Path(exe).resolve()
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    require(manifest.get("schema") == 1 and manifest.get("corpus_kind") in ("generated", "performed_di"),
            "invalid manifest schema/corpus")
    clips = manifest.get("clips")
    require(isinstance(clips, list) and 1 <= len(clips) <= 256, "invalid clips")
    results, seen_ids, seen_hashes = [], set(), set()
    for entry in clips:
        ident = entry.get("id")
        require(isinstance(ident, str) and ident.strip() and ident not in seen_ids, "invalid/duplicate clip id")
        seen_ids.add(ident)
        require(entry.get("authorized") is True and entry.get("complete_annotations") is True and
                isinstance(entry.get("annotation_provenance"), str) and entry["annotation_provenance"].strip(),
                "authorization and complete annotation provenance required: " + ident)
        path = (manifest_path.parent / entry["file"]).resolve()
        require(path.suffix.lower() == ".wav" and path.is_file() and path.stat().st_size <= 64 * 1024 * 1024,
                "invalid WAV: " + ident)
        digest = sha256(path)
        require(digest == entry.get("sha256") and digest not in seen_hashes, "hash mismatch or duplicate audio: " + ident)
        seen_hashes.add(digest)
        with wave.open(str(path), "rb") as stream:
            rate, frames = stream.getframerate(), stream.getnframes()
            require(stream.getnchannels() == 1 and stream.getsampwidth() in (2, 3) and
                    rate in RATES and 256 <= frames <= 30 * rate, "unsupported WAV: " + ident)
        labels = validate_labels(entry["annotations"], frames)
        report = native_report(exe, path)
        require(sha256(path) == digest, "audio changed during analysis: " + ident)
        preds, suppressed = extract_predictions(report, rate, frames)
        metrics = score(labels, preds, rate)
        results.append({"id": ident, "sha256": digest, "sample_rate": rate, "frames": frames,
                        "annotations": len(labels), "reference": labels, "fusion_audit": report["fusion_evidence"],
                        "retained": len(preds), "suppressed": suppressed, **metrics})
        if include_diagnostics:
            results[-1]["source_diagnostics"] = {k: report[k] for k in (
                "qa_quiet_partition", "qa_core_boundaries_samples", "blocks", "max_bin_ms",
                "timing_experiment_notes", "articulation_evidence", "slide_evidence",
                "legato_evidence", "reattack_evidence", "unpitched_evidence")}

    return {"schema": 1, "corpus_kind": manifest["corpus_kind"], "manifest_sha256": sha256(manifest_path),
            "executable_sha256": sha256(exe), "point_tolerance_ms": POINT_TOLERANCE_MS,
            "interval_reference_min_coverage": .5, "interval_prediction_min_coverage": .25,
            "human_performance_certified": False, "strength_calibrated": False,
            "metrics": summarize(results), "clips": results}


def self_test():
    from unittest import TestCase
    t = TestCase()
    rate = 48000
    tick = lambda ms: round(ms * rate * 256 / 1000)
    sample = lambda ms: round(ms * rate / 1000)
    def label(kind, ms): return {"kind": kind, "event_sample": sample(ms)}
    def pred(kind, ms): return {"kind": kind, "event_tick": tick(ms), "start_tick": tick(ms-10), "end_tick": tick(ms+10)}
    # Greedy first choice could miss one valid match; augmenting path must not.
    labels = [label("reattack", 100), label("reattack", 140)]
    preds = [pred("reattack", 110), pred("reattack", 75), pred("ghost_like", 140)]
    s = score(labels, preds, rate)
    t.assertEqual(s["by_kind"]["reattack"], {"tp": 2, "fp": 0, "fn": 0})
    t.assertEqual(s["by_kind"]["ghost_like"]["fp"], 1)
    t.assertEqual(len(s["point_errors_ms"]), 2)
    s = score([label("link_up", 100)], [pred("link_down", 100)], rate)
    t.assertEqual((len(s["missing"]), len(s["false_positives"])), (1, 1))
    s = score([label("reattack", 100)], [pred("reattack", 136)], rate)
    t.assertEqual((len(s["missing"]), len(s["false_positives"])), (1, 1))
    s = score([label("reattack", 100)], [pred("reattack", 110), pred("reattack", 120)], rate)
    t.assertEqual((len(s["matched"]), len(s["false_positives"])), (1, 1))
    interval = {"kind": "slide_up", "start_sample": sample(100), "end_sample": sample(300)}
    p = {"kind": "slide_up", "start_tick": tick(50), "end_tick": tick(350), "event_tick": 0}
    t.assertEqual(len(score([interval], [p], rate)["matched"]), 1)
    p["end_tick"] = tick(140)
    t.assertEqual(len(score([interval], [p], rate)["matched"]), 0)
    t.assertIsNone(summarize([score([], [], rate)])["precision"])
    t.assertEqual(summarize([score([], [pred("reattack", 100)], rate)])["fp"], 1)
    for bad in ([label("reattack", 100)]*2, [{"kind": "unknown", "event_sample": 1}],
                [{"kind": "reattack", "event_sample": True}], [{"kind": "slide_up", "start_sample": 5, "end_sample": 4}]):
        with t.assertRaises(ValueError): validate_labels(bad, rate)
    with t.assertRaises(ValueError): extract_predictions({}, rate, rate)
    # Exercise complete raw accounting, suppression and fail-closed paths
    # without invoking a native analyzer or treating the report as audio.
    report = {"sample_rate": rate, "timeline_ticks_per_sample": 256, "timeline_duration_ticks": rate*256,
              "fusion_evidence_status": "mono_offline", "fusion_evidence_incomplete": False,
              "fusion_evidence_strength_calibrated": False}
    for detector, key, _ in RAW_GROUPS:
        report[key], report[key + "_status"] = [], "mono_offline"
        if detector != "vibrato":
            report[key + "_truncated"] = False
    source = {"kind": "renewed_attack", "first_origin": 1, "last_origin": 1,
              "start_tick": tick(80), "end_tick": tick(120), "event_tick": tick(100)}
    report["reattack_evidence"] = [source, dict(source)]
    row = {**source, "kind": "reattack", "detector": "reattack", "source_index": 0,
           "strength": 70, "reason": "retained", "retained": True}
    suppressed = {**row, "source_index": 1, "reason": "duplicate", "retained": False}
    report["fusion_evidence"] = [row, suppressed]
    t.assertEqual(extract_predictions(report, rate, rate), ([row], 1))
    report["fusion_evidence"] = [row, row]
    with t.assertRaises(ValueError): extract_predictions(report, rate, rate)
    report["fusion_evidence"] = [row, {**suppressed, "event_tick": tick(105)}]
    with t.assertRaises(ValueError): extract_predictions(report, rate, rate)
    report["fusion_evidence"] = [row, suppressed]
    report["reattack_evidence_truncated"] = True
    with t.assertRaises(ValueError): extract_predictions(report, rate, rate)
    print("G3.8 evaluator self-test PASS: one-to-one matching, wrong labels, timing, intervals, duplicate/empty controls, malformed input")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    require(args.manifest and args.exe and args.report, "--manifest, --exe and --report are required")
    result = evaluate(args.manifest, args.exe)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    print(json.dumps(result["metrics"], indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
