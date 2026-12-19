"""G4.1 local-only, authorized performed-DI articulation qualification.

Never downloads, uploads or alters audio; no automatic human certification.
The frozen G3 scorer/native analyzer are used without modification.
"""
import argparse
from collections import Counter
import copy
import json
import math
import platform as host_platform
from pathlib import Path
import re
import tempfile
import wave

from di_articulation_qualification import (
    KINDS, INTERVAL_KINDS, RATES, edge_error, extract_predictions, native_report,
    require, sha256, validate_labels,
)

GAP_KINDS = {"ghost_like", "dead_like", "percussive_candidate"}
BASE_COMMIT = "06b48a5dadcd5f5a55e774cf6dc7eb8399182469"
POINT_KINDS = set(KINDS) - INTERVAL_KINDS


def number(value):
    return type(value) in (int, float) and math.isfinite(value)


def hash_ok(value):
    return isinstance(value, str) and re.fullmatch(r"[a-f0-9]{64}", value) is not None


def identifier(value):
    return isinstance(value, str) and re.fullmatch(r"[A-Za-z0-9_-]{1,80}", value) is not None


def label_only(annotation):
    return {k: v for k, v in annotation.items() if k not in ("origins", "uncertainty_ms")}


def validate_annotations(annotations, frames):
    require(isinstance(annotations, list), "annotations must be an array")
    validate_labels([label_only(a) for a in annotations], frames)
    for a in annotations:
        require(set(a) == set(label_only(a)) | {"origins", "uncertainty_ms"}, "missing annotation metadata")
        require(number(a["uncertainty_ms"]) and 0 <= a["uncertainty_ms"] <= 35, "invalid annotation uncertainty")
        origins = a["origins"]
        require(isinstance(origins, list) and len(origins) == 2, "two independent origin anchors required")
        for anchor in origins:
            if anchor is None:
                require(a["kind"] in GAP_KINDS, "missing pitched origin")
            else:
                require(isinstance(anchor, dict) and set(anchor) == {"pitch", "anchor_sample"}
                        and type(anchor["pitch"]) is int and 0 <= anchor["pitch"] <= 127
                        and type(anchor["anchor_sample"]) is int and 0 <= anchor["anchor_sample"] < frames,
                        "invalid origin anchor")
        if all(x is not None for x in origins):
            require(origins[0]["anchor_sample"] <= origins[1]["anchor_sample"], "reversed origins")


def intake(manifest_path):
    root = manifest_path.resolve().parent
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    require(data.get("schema") == 1 and data.get("corpus_kind") == "performed_di"
            and data.get("reference_frozen_before_analysis") is True
            and data.get("engine_baseline") == BASE_COMMIT, "performed-only frozen reference manifest required")
    entries = data.get("clips")
    require(isinstance(entries, list) and 1 <= len(entries) <= 256, "no authorized performed clips")
    ids, hashes, splits, output = set(), set(), {}, []
    for c in entries:
        for key in ("id", "performer", "session", "instrument", "annotator"):
            require(identifier(c.get(key)), "pseudonymous ID required: " + key)
        require(c["id"] not in ids, "duplicate clip id")
        ids.add(c["id"])
        require(c.get("source_type") == "performed_di" and c.get("permission") == "commercial_evaluation_authorized"
                and c.get("annotation_independent") is True and c.get("complete_annotations") is True
                and c.get("annotator") != c.get("performer")
                and isinstance(c.get("annotation_method"), str) and bool(c["annotation_method"].strip()),
                "authorization, independent and complete annotations required")
        require(c.get("split") in ("development", "heldout"), "invalid split")
        for key in ("performer", "session"):
            require(splits.setdefault((key, c[key]), c["split"]) == c["split"],
                    "performer/session leakage across splits")
        require(type(c.get("strings")) is int and c["strings"] in (4, 5, 6), "unsupported string count")
        require(type(c.get("sample_rate")) is int and c["sample_rate"] in RATES, "unsupported rate")
        name = c.get("file")
        require(isinstance(name, str) and not Path(name).is_absolute(), "relative WAV path required")
        path = (root / name).resolve()
        require(path.is_relative_to(root) and path.suffix.lower() == ".wav" and path.is_file()
                and path.stat().st_size <= 64 * 1024 * 1024, "WAV outside corpus or invalid")
        digest = sha256(path)
        require(hash_ok(c.get("sha256")) and digest == c["sha256"] and digest not in hashes,
                "changed or duplicate audio")
        hashes.add(digest)
        with wave.open(str(path), "rb") as wav:
            rate, frames = wav.getframerate(), wav.getnframes()
            width = wav.getsampwidth()
            require(wav.getnchannels() == 1 and width in (2, 3) and wav.getcomptype() == "NONE"
                    and rate == c["sample_rate"] and 256 <= frames <= 30 * rate, "unsupported mono PCM geometry")
            require(len(wav.readframes(frames)) == frames * width, "truncated PCM")
        validate_annotations(c.get("annotations"), frames)
        # Exclude private authorization narrative and local filenames from reports.
        public = {k: c[k] for k in ("id", "performer", "session", "instrument", "strings", "split",
                                     "sample_rate", "sha256", "annotations")}
        output.append((path, dict(public, frames=frames)))
    return output


def origin_match(anchor, ident, origins, rate):
    if anchor is None:
        return ident == 0
    row = origins.get(ident)
    if row is None or row.get("ambiguous") is not False or row["pitch"] != anchor["pitch"]:
        return False
    # Anchor is a manually labelled point well inside a source note, not a
    # detector-derived ID. Allow 10 ms source segmentation margin.
    tick = anchor["anchor_sample"] * 256
    margin = rate * 256 / 100
    return row["start_tick"] - margin <= tick <= row["end_tick"] + margin


def pairs(labels, predictions, origins, rate, strict=False, use_origins=True):
    edges = []
    for lab in labels:
        candidates = []
        for j, pred in enumerate(predictions):
            error = edge_error(label_only(lab), pred, rate)
            if error is None:
                continue
            if strict and lab["kind"] in POINT_KINDS and error + lab["uncertainty_ms"] > 10:
                continue
            if use_origins and not all(origin_match(a, pred[k], origins, rate)
                                       for a, k in zip(lab["origins"], ("first_origin", "last_origin"))):
                continue
            candidates.append((error, j))
        edges.append([j for _, j in sorted(candidates)])
    owner = {}
    def augment(i, seen):
        for j in edges[i]:
            if j not in seen:
                seen.add(j)
                if j not in owner or augment(owner[j], seen):
                    owner[j] = i
                    return True
        return False
    for i in sorted(range(len(labels)), key=lambda i: (len(edges[i]), i)):
        augment(i, set())
    return sorted((i, j) for j, i in owner.items())


def measure(clip):
    labels, rate, rows = clip["annotations"], clip["sample_rate"], clip["fusion_audit"]
    origins = {o["origin"]: o for o in clip["origins"]}
    require(len(origins) == len(clip["origins"]) and 0 not in origins, "duplicate/zero source origin")
    for row in rows:
        require(all(row[k] in origins or (row[k] == 0 and row["kind"] in GAP_KINDS)
                    for k in ("first_origin", "last_origin")), "unbound fusion origin")
    preds = [r for r in rows if r["retained"]]
    diagnostic = pairs(labels, preds, origins, rate)
    strict = pairs(labels, preds, origins, rate, strict=True)
    acoustic = pairs(labels, preds, origins, rate, use_origins=False)
    matched = {i for i, _ in diagnostic}
    used = {j for _, j in diagnostic}
    by_kind = {}
    for kind in KINDS:
        tp = sum(labels[i]["kind"] == kind for i, j in diagnostic)
        by_kind[kind] = dict(tp=tp, fp=sum(p["kind"] == kind for p in preds)-tp,
                             fn=sum(a["kind"] == kind for a in labels)-tp)
    timing = [dict(reference=i, prediction=j,
                   error_ms=edge_error(label_only(labels[i]), preds[j], rate),
                   uncertainty_ms=labels[i]["uncertainty_ms"])
              for i, j in diagnostic if labels[i]["kind"] in POINT_KINDS]
    strict_points = sum(labels[i]["kind"] in POINT_KINDS for i, _ in strict)
    return dict(by_kind=by_kind, matches=diagnostic, strict_matches=strict,
                origin_match_deficit=len(acoustic)-len(diagnostic),
                missing=[i for i in range(len(labels)) if i not in matched],
                false_positives=[j for j in range(len(preds)) if j not in used],
                point_timing=timing, robust_points_within_10ms=strict_points,
                point_references=sum(a["kind"] in POINT_KINDS for a in labels),
                raw_negative_positives=len(rows) if not labels else 0,
                unavailable_origin_reasons=dict(Counter(o["reason"] for o in origins.values()
                                                         if o["kind"] == "unavailable")),
                suppressed=len(rows)-len(preds))


def summarize(clips):
    counts = {k: {m: sum(c["metrics"]["by_kind"][k][m] for c in clips) for m in ("tp", "fp", "fn")}
              for k in KINDS}
    totals = {m: sum(v[m] for v in counts.values()) for m in ("tp", "fp", "fn")}
    refs = {k: v["tp"] + v["fn"] for k, v in counts.items()}
    negatives = sum(not c["annotations"] for c in clips)
    performers = {c["performer"] for c in clips}
    rates = {c["sample_rate"] for c in clips}
    instruments = {c["instrument"] for c in clips}
    strings = {c["strings"] for c in clips}
    coverage = dict(performers=len(performers), instruments=len(instruments), rates=sorted(rates),
                    strings=sorted(strings), negative_clips=negatives, references_by_kind=refs)
    sufficient = (len(performers) >= 3 and len(instruments) >= 2 and rates == set(RATES)
                  and {4, 5} <= strings and negatives >= 12 and min(refs.values()) >= 10
                  and all(len({c["performer"] for c in clips if any(a["kind"] == k for a in c["annotations"])}) >= 2
                          for k in KINDS))
    robust = sum(c["metrics"]["robust_points_within_10ms"] for c in clips)
    points = sum(c["metrics"]["point_references"] for c in clips)
    raw_negative = sum(c["metrics"]["raw_negative_positives"] for c in clips)
    uncertainty_ok = all(a["uncertainty_ms"] <= 5 for c in clips for a in c["annotations"])
    tp, fp, fn = (totals[k] for k in ("tp", "fp", "fn"))
    return dict(coverage=coverage, coverage_sufficient=sufficient, annotation_uncertainty_ok=uncertainty_ok,
                by_kind=counts, **totals, precision=tp/(tp+fp) if tp+fp else None,
                recall=tp/(tp+fn) if tp+fn else None, robust_points_within_10ms=robust,
                point_references=points, raw_negative_positives=raw_negative,
                status=("insufficient_coverage" if not sufficient else
                        "criteria_met_on_this_corpus" if not fp and not fn and robust == points
                        and not raw_negative and uncertainty_ok else "criteria_not_met"))


def evaluate(manifest, exe, platform):
    manifest, exe = manifest.resolve(), exe.resolve()
    host = (host_platform.system(), host_platform.machine().lower())
    require((platform == "macOS-ARM64" and host == ("Darwin", "arm64")) or
            (platform == "Windows-x64" and host[0] == "Windows" and host[1] in ("amd64", "x86_64")),
            "platform does not match native host")
    manifest_hash, executable_hash = sha256(manifest), sha256(exe)
    clips = []
    for path, c in intake(manifest):
        report = native_report(exe, path)
        require(sha256(path) == c["sha256"], "audio changed during analysis")
        extract_predictions(report, c["sample_rate"], c["frames"])
        c["origins"] = report["articulation_evidence"]
        c["fusion_audit"] = report["fusion_evidence"]
        c["metrics"] = measure(c)
        clips.append(c)
    require(manifest_hash == sha256(manifest) and executable_hash == sha256(exe), "input changed during analysis")
    return dict(schema=1, gate="G4.1", corpus_kind="performed_di", platform=platform,
                engine_baseline=BASE_COMMIT, manifest_sha256=manifest_hash,
                executable_sha256=executable_hash, human_performance_certified=False,
                global_sub10_certified=False, production_enabled=False, clips=clips,
                splits={s: summarize([c for c in clips if c["split"] == s]) for s in ("development", "heldout")})


def compare(mac, windows):
    for r, platform in ((mac, "macOS-ARM64"), (windows, "Windows-x64")):
        require(r.get("schema") == 1 and r.get("gate") == "G4.1" and r.get("corpus_kind") == "performed_di"
                and r.get("platform") == platform and r.get("engine_baseline") == BASE_COMMIT
                and all(r.get(k) is False for k in ("human_performance_certified", "global_sub10_certified", "production_enabled"))
                and hash_ok(r.get("executable_sha256")) and hash_ok(r.get("manifest_sha256")), "invalid report scope")
        require(r["clips"], "empty report")
        for c in r["clips"]:
            validate_annotations(c["annotations"], c["frames"])
            require(json.dumps(c["metrics"], sort_keys=True) == json.dumps(measure(c), sort_keys=True), "inconsistent scores")
        for s in ("development", "heldout"):
            require(r["splits"][s] == summarize([c for c in r["clips"] if c["split"] == s]), "inconsistent split totals")
    require(mac["manifest_sha256"] == windows["manifest_sha256"], "mismatched manifest")
    require(mac["executable_sha256"] != windows["executable_sha256"], "same executable for distinct platforms")
    require(len(mac["clips"]) == len(windows["clips"]), "missing clips")
    drift = {"point_ms": 0, "window_ms": 0}
    differences = []
    for a, b in zip(mac["clips"], windows["clips"]):
        keys = set(a) - {"origins", "fusion_audit", "metrics"}
        require(all(a[k] == b[k] for k in keys), "different clip/reference")
        if a["metrics"]["by_kind"] != b["metrics"]["by_kind"] or a["metrics"]["strict_matches"] != b["metrics"]["strict_matches"]:
            differences.append(a["id"] + ": scores")
        if len(a["origins"]) != len(b["origins"]):
            differences.append(a["id"] + ": source origin count")
        for x, y in zip(a["origins"], b["origins"]):
            if any(x[k] != y[k] for k in ("origin","pitch","kind","reason","ambiguous")):
                differences.append(a["id"] + ": source origin metadata")
            for key in ("start_tick", "end_tick"):
                delta = abs(x[key]-y[key])*1000/(256*a["sample_rate"])
                drift["window_ms"] = max(drift["window_ms"], delta)
                if delta > 2:
                    differences.append(a["id"] + ": source " + key)
        if len(a["fusion_audit"]) != len(b["fusion_audit"]):
            differences.append(a["id"] + ": raw count")
            continue
        for x, y in zip(a["fusion_audit"], b["fusion_audit"]):
            if any(x[k] != y[k] for k in ("kind","detector","source_index","first_origin","last_origin","retained","reason")):
                differences.append(a["id"] + ": arbitration/origin")
                continue
            if abs(x["strength"] - y["strength"]) > 1:
                differences.append(a["id"] + ": strength")
            for key, limit, category in (("event_tick",1,"point_ms"),("start_tick",2,"window_ms"),("end_tick",2,"window_ms")):
                delta = abs(x[key]-y[key])*1000/(256*a["sample_rate"])
                drift[category] = max(drift[category], delta)
                if delta > limit:
                    differences.append(a["id"] + ": " + key)
    ready = not differences and all(r["splits"]["heldout"]["status"] == "criteria_met_on_this_corpus" for r in (mac, windows))
    return dict(schema=1, gate="G4.1", corpus_kind="performed_di",
                cross_platform_concordant=not differences, candidate_for_manual_review=ready,
                differences=differences, drift=drift, manifest_sha256=mac["manifest_sha256"],
                mac_executable_sha256=mac["executable_sha256"], windows_executable_sha256=windows["executable_sha256"],
                human_performance_certified=False, global_sub10_certified=False, production_enabled=False)


def self_test():
    rate = 48000
    tick = lambda ms: round(ms * rate * 256 / 1000)
    anchor = dict(pitch=40, anchor_sample=rate//2)
    a = dict(kind="reattack", event_sample=rate//2, origins=[anchor, anchor], uncertainty_ms=3)
    origin = dict(origin=1,pitch=40,start_tick=0,end_tick=tick(1000),ambiguous=False,reason="analysed",kind="no_vibrato_evidence")
    row = dict(kind="reattack",event_tick=tick(506),start_tick=tick(450),end_tick=tick(550),
               first_origin=1,last_origin=1,retained=True,detector="reattack",source_index=0,reason="retained",strength=70)
    c = dict(id="fixture",performer="p",session="s",instrument="b",strings=4,split="heldout",
             sha256="a"*64,frames=rate,sample_rate=rate,annotations=[a],origins=[origin],fusion_audit=[row])
    validate_annotations(c["annotations"], rate)
    m = measure(c)
    assert m["robust_points_within_10ms"] == 1 and m["by_kind"]["reattack"]["tp"] == 1
    late = copy.deepcopy(c); late["fusion_audit"][0]["event_tick"] = tick(508)
    assert measure(late)["robust_points_within_10ms"] == 0
    wrong = copy.deepcopy(c); wrong["origins"][0]["pitch"] = 41
    assert measure(wrong)["origin_match_deficit"] == 1 and measure(wrong)["by_kind"]["reattack"]["fn"] == 1
    negative = copy.deepcopy(c); negative["annotations"] = []
    assert measure(negative)["raw_negative_positives"] == 1
    c["metrics"] = m
    assert summarize([c])["status"] == "insufficient_coverage"
    base = dict(schema=1,gate="G4.1",corpus_kind="performed_di",platform="macOS-ARM64",
                engine_baseline=BASE_COMMIT,manifest_sha256="b"*64,executable_sha256="c"*64,
                human_performance_certified=False,global_sub10_certified=False,production_enabled=False,
                clips=[c],splits={"development":summarize([]),"heldout":summarize([c])})
    win = copy.deepcopy(base); win.update(platform="Windows-x64",executable_sha256="d"*64)
    assert compare(base, win)["cross_platform_concordant"] and not compare(base, win)["candidate_for_manual_review"]
    win["clips"][0]["fusion_audit"][0]["event_tick"] = tick(508)
    win["clips"][0]["metrics"] = measure(win["clips"][0])
    win["splits"]["heldout"] = summarize(win["clips"])
    assert not compare(base, win)["cross_platform_concordant"]
    # Test rejection at intake without ever treating synthesized audio as real.
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)/"manifest.json"
        for data in ({}, {"schema":1,"corpus_kind":"generated","clips":[]},
                     {"schema":1,"corpus_kind":"performed_di","engine_baseline":BASE_COMMIT,
                      "reference_frozen_before_analysis":True,"clips":[]}):
            path.write_text(json.dumps(data))
            try: intake(path)
            except ValueError: pass
            else: raise AssertionError("invalid corpus admitted")
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        wav = folder/"test.wav"
        with wave.open(str(wav), "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
            w.writeframes(bytes(2*rate))
        manifest = folder/"manifest.json"
        entry = dict(id="test", performer="p1", session="s1", instrument="b1", annotator="a1",
                     source_type="synthetic_smoke", permission="generated_test_fixture",
                     annotation_independent=True, complete_annotations=True, annotation_method="test only",
                     split="heldout", strings=4, sample_rate=rate, file=wav.name, sha256=sha256(wav), annotations=[])
        data = dict(schema=1, corpus_kind="performed_di", engine_baseline=BASE_COMMIT,
                    reference_frozen_before_analysis=True, clips=[entry])
        manifest.write_text(json.dumps(data))
        try: intake(manifest)
        except ValueError: pass
        else: raise AssertionError("synthetic metadata admitted")
    print("G4.1 self-test PASS: synthetic report logic only; no performed audio qualification")


def native_smoke(exe):
    """Use a generated reference exclusively to verify the new native path."""
    from di_resolution_stress import make_fixture
    rate = 48000
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)/"generated-vibrato.wav"
        make_fixture(path, rate, [(None,150,""),(45,1200,"vibrato"),(None,80,""),(52,200,""),(None,150,"")])
        with wave.open(str(path), "rb") as wav:
            frames = wav.getnframes()
        anchor = dict(pitch=45, anchor_sample=rate*3//4)
        labels = [dict(kind="vibrato", start_sample=round(.15*rate),end_sample=round(1.35*rate),
                       origins=[anchor,anchor], uncertainty_ms=0)]
        validate_annotations(labels, frames)
        report = native_report(exe.resolve(), path)
        extract_predictions(report, rate, frames)
        clip = dict(sample_rate=rate, annotations=labels, origins=report["articulation_evidence"],
                    fusion_audit=report["fusion_evidence"])
        result = measure(clip)
        require(result["by_kind"]["vibrato"] == {"tp":1,"fp":0,"fn":0}
                and not result["missing"] and not result["false_positives"], "generated native smoke failed")
    print("G4.1 generated native smoke PASS; no performed audio qualification")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test", action="store_true")
    p.add_argument("--native-smoke", action="store_true")
    p.add_argument("--manifest", type=Path)
    p.add_argument("--exe", type=Path)
    p.add_argument("--platform", choices=("macOS-ARM64", "Windows-x64"))
    p.add_argument("--compare", nargs=2, type=Path, metavar=("MAC", "WINDOWS"))
    p.add_argument("--report", type=Path)
    p.add_argument("--require-pass", action="store_true")
    args = p.parse_args()
    if args.self_test:
        self_test()
        return
    if args.native_smoke:
        require(args.exe is not None, "--exe required")
        native_smoke(args.exe)
        return
    require(args.report is not None, "--report required")
    args.report.unlink(missing_ok=True)
    if args.compare:
        result = compare(*(json.loads(x.read_text(encoding="utf-8")) for x in args.compare))
        passed = result["candidate_for_manual_review"]
    else:
        require(args.manifest and args.exe and args.platform, "--manifest, --exe, --platform required")
        result = evaluate(args.manifest, args.exe, args.platform)
        passed = result["splits"]["heldout"]["status"] == "criteria_met_on_this_corpus"
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False)+"\n", encoding="utf-8")
    print(json.dumps({k:v for k,v in result.items() if k != "clips"}, indent=2, allow_nan=False))
    if args.require_pass and not passed:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
