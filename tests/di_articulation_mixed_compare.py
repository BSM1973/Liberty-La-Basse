"""G3.13: lock native mixed and robust generated articulation evidence across OSes."""
import argparse
import copy
import json
from pathlib import Path

from di_articulation_compare import compare
from di_articulation_mixed_native import EXPECTED, POINTS, POSITIVES
from di_articulation_qualification import KINDS, INTERVAL_KINDS, POINT_TOLERANCE_MS, require, score, summarize

SUITES = {
    "G3.11-mixed-native": "di-articulation-mixed-native-generated.json",
    "G3.12-robust-native": "di-articulation-robust-native-generated.json",
}


def partition(clip):
    d = clip["source_diagnostics"]
    cores, blocks, moved, max_bin = (d[k] for k in (
        "qa_core_boundaries_samples", "blocks", "qa_quiet_partition", "max_bin_ms"))
    n, rate = clip["frames"], clip["sample_rate"]
    expected_blocks = 1 if n <= 2 * rate else (2 * n + 3 * rate - 1) // (3 * rate)
    require(type(blocks) is int and blocks == expected_blocks and
            isinstance(cores, list) and len(cores) == blocks + 1 and
            all(type(x) is int for x in cores) and cores[0] == 0 and cores[-1] == n and
            all(a < b for a, b in zip(cores, cores[1:])), "invalid core geometry: " + clip["id"])
    uniform = [n * i // blocks for i in range(blocks + 1)]
    require(type(moved) is bool and moved == (cores != uniform), "partition flag differs")
    margin = rate // 4
    expected_bin = max(min(n, b + margin) - max(0, a - margin)
                       for a, b in zip(cores, cores[1:])) * 1000 / (256 * rate)
    require(type(max_bin) in (float, int) and 0 < max_bin <= 8 and
            abs(max_bin - expected_bin) <= 1e-6, "invalid bin budget: " + clip["id"])
    return (blocks, moved, cores), max_bin


def compare_suite(mac, windows, suite):
    require(suite in SUITES and all(r.get("suite") == suite for r in (mac, windows)),
            "wrong native suite")
    result = compare(mac, windows, EXPECTED, sum(POSITIVES.values()), POINTS)
    right = {c["id"]: c for c in windows["clips"]}
    max_bin, moved = 0., 0
    for clip in mac["clips"]:
        a, am = partition(clip)
        b, bm = partition(right[clip["id"]])
        require(a == b, "cross-platform core partition differs: " + clip["id"])
        max_bin = max(max_bin, am, bm)
        moved += int(a[1])
    return {**result, "suite": suite, "partition_clips_compared": len(right),
            "quiet_repartitioned_clips": moved, "max_bin_ms": max_bin}


def compare_both(mac, windows):
    results = [compare_suite(mac[s], windows[s], s) for s in SUITES]
    require(results[0]["manifest_sha256"] != results[1]["manifest_sha256"],
            "mixed and robust manifests must be distinct")
    for reports in (mac, windows):
        a, b = (reports[s] for s in SUITES)
        require(a["executable_sha256"] == b["executable_sha256"], "native executable changed between suites")
        require(not ({c["sha256"] for c in a["clips"]} & {c["sha256"] for c in b["clips"]}),
                "mixed and robust WAVs must be distinct")
    return {"schema": 1, "human_performance_certified": False, "corpus_kind": "generated",
            "passed": True, "suites": results}


def self_test():
    from unittest import TestCase
    t = TestCase()
    suites = {}
    for j, suite in enumerate(SUITES):
        report = {"schema": 1, "suite": suite, "corpus_kind": "generated",
                  "human_performance_certified": False, "strength_calibrated": False,
                  "point_tolerance_ms": POINT_TOLERANCE_MS, "interval_reference_min_coverage": .5,
                  "interval_prediction_min_coverage": .25, "manifest_sha256": str(j)*64,
                  "executable_sha256": "b"*64, "clips": []}
        for i, (ident, (rate, sequence)) in enumerate(EXPECTED.items()):
            labels, rows = [], []
            for k, kind in enumerate(sequence):
                if kind not in KINDS:
                    continue
                a, b = rate * k + rate//4, rate * k + rate//2
                label = {"kind": kind}
                if kind in INTERVAL_KINDS:
                    label.update(start_sample=a, end_sample=b)
                else:
                    label["event_sample"] = (a+b)//2
                labels.append(label)
                detector = {"vibrato": "vibrato", "slide_up": "slide", "slide_down": "slide",
                            "link_up": "legato", "link_down": "legato", "reattack": "reattack"}.get(kind, "unpitched")
                rows.append({"kind": kind, "detector": detector, "source_index": k,
                             "first_origin": k+1, "last_origin": k+1, "start_tick": a*256,
                             "end_tick": b*256, "event_tick": label.get("event_sample", 0)*256,
                             "strength": 80, "retained": True, "reason": "retained"})
            suppressed = [{**rows[0], "source_index": 100, "retained": False, "reason": "duplicate"}] if rows else []
            report["clips"].append({"id": ident, "sha256": f"{j*100+i:064x}", "sample_rate": rate,
                                    "frames": rate*3, "annotations": len(labels), "reference": labels,
                                    "fusion_audit": rows+suppressed, "retained": len(rows),
                                    "suppressed": len(suppressed), **score(labels, rows, rate),
                                    "source_diagnostics": {"blocks": 2, "qa_quiet_partition": False,
                                        "qa_core_boundaries_samples": [0, rate*3//2, rate*3],
                                        "max_bin_ms": 1750/256}})
        report["metrics"] = summarize(report["clips"])
        suites[suite] = json.loads(json.dumps(report))
    good = copy.deepcopy(suites)
    for r in good.values():
        r["executable_sha256"] = "c"*64
    t.assertEqual(len(compare_both(suites, good)["suites"]), 2)
    first = next(iter(SUITES))
    for mutation in (
        lambda r: r["clips"].pop(),
        lambda r: r.update(suite="wrong"),
        lambda r: r["clips"][0].update(sha256="f"*64),
        lambda r: r["clips"][0]["fusion_audit"][-1].update(first_origin=42),
        lambda r: r["clips"][0]["source_diagnostics"].update(max_bin_ms=9),
        lambda r: r["clips"][0]["source_diagnostics"].update(qa_quiet_partition=True),
        lambda r: r["metrics"].update(localized_within_10ms=27),
    ):
        bad = copy.deepcopy(good)
        mutation(bad[first])
        with t.assertRaises(ValueError):
            compare_both(suites, bad)
    for ms in (2, 11):
        bad = copy.deepcopy(good)
        r = bad[first]
        c = next(c for c in r["clips"] if c["id"].endswith("repeated-excitation"))
        c["fusion_audit"][1]["event_tick"] += round(c["sample_rate"]*256*ms/1000)
        c.update(json.loads(json.dumps(score(c["reference"], [p for p in c["fusion_audit"] if p["retained"]],
                                           c["sample_rate"]))))
        r["metrics"] = summarize(r["clips"])
        with t.assertRaises(ValueError):
            compare_both(suites, bad)
    print("G3.13 comparator self-test PASS: mixed/robust identities, repeated attacks, suppressed audit, partition, timing")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--mac", type=Path)
    parser.add_argument("--windows", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    require(args.mac and args.windows and args.report, "--mac, --windows and --report are required")
    def load(folder):
        return {s: json.loads((folder / f).read_text(encoding="utf-8")) for s, f in SUITES.items()}
    result = compare_both(load(args.mac), load(args.windows))
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2, allow_nan=False))
    print("G3.13 MIXED NATIVE CROSS-PLATFORM PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
