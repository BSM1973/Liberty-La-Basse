"""G3.9 cross-platform audit gate for the fixed generated articulation suite.

Compare identical hashed inputs, reference annotations, retained AND suppressed
rows, and bounded time differences. Never certify performed DI.
"""
import argparse
import copy
import json
from pathlib import Path

from di_articulation_qualification import (
    KINDS, INTERVAL_KINDS, RATES, POINT_TOLERANCE_MS, require, score, summarize, validate_labels
)

EXPECTED = {f"{rate}-{kind}": (rate, kind) for rate in RATES for kind in KINDS + ("steady", "click")}
POINT_DELTA_MS = 1
WINDOW_DELTA_MS = 2


def hash_string(s):
    return isinstance(s, str) and len(s) == 64 and all(c in "0123456789abcdef" for c in s)


def checked(report, expected=None, positives=36, points=24):
    expected = expected if expected is not None else {k: (r, (v,)) for k, (r, v) in EXPECTED.items()}
    require(report.get("schema") == 1 and report.get("corpus_kind") == "generated" and
            report.get("human_performance_certified") is False and report.get("strength_calibrated") is False,
            "only explicitly non-certified generated reports are accepted")
    require(report.get("point_tolerance_ms") == POINT_TOLERANCE_MS and
            report.get("interval_reference_min_coverage") == .5 and
            report.get("interval_prediction_min_coverage") == .25, "scorer contract differs")
    require(hash_string(report.get("manifest_sha256")) and hash_string(report.get("executable_sha256")),
            "missing report identity")
    clips = {}
    seen_hashes = set()
    for c in report["clips"]:
        ident = c["id"]
        require(ident in expected and ident not in clips, "unknown or duplicate clip: " + ident)
        rate, sequence = expected[ident]
        frames = c["frames"]
        require(c["sample_rate"] == rate and type(frames) is int and 256 <= frames <= 30 * rate,
                "invalid PCM geometry: " + ident)
        require(hash_string(c["sha256"]) and c["sha256"] not in seen_hashes, "invalid or repeated PCM hash")
        seen_hashes.add(c["sha256"])
        labels = validate_labels(c["reference"], frames)
        require(c["annotations"] == len(labels) and
                [x["kind"] for x in labels] == [kind for kind in sequence if kind in KINDS], "wrong reference: " + ident)
        rows = c["fusion_audit"]
        require(isinstance(rows, list) and len(rows) <= 5120, "invalid audit list")
        keys = set()
        for row in rows:
            key = row["detector"], row["source_index"]
            require(row["detector"] in ("vibrato", "slide", "legato", "reattack", "unpitched") and
                    type(row["source_index"]) is int and row["source_index"] >= 0 and key not in keys,
                    "invalid raw audit key")
            keys.add(key)
            require(row["kind"] in KINDS and type(row["retained"]) is bool and
                    row["reason"] in ("retained", "slide_conflict", "reattack_conflict", "link_conflict", "duplicate") and
                    row["retained"] == (row["reason"] == "retained"), "invalid audit decision")
            a, b, e = (row[k] for k in ("start_tick", "end_tick", "event_tick"))
            require(all(type(v) is int for v in (a, b, e)) and 0 <= a < b <= frames * 256 and
                    (e == 0 if row["kind"] in INTERVAL_KINDS else a < e < b), "invalid audit time")
            require(all(type(row[k]) is int and row[k] >= 0 for k in ("first_origin", "last_origin")) and
                    type(row["strength"]) is int and 50 <= row["strength"] <= 100, "invalid audit metadata")
        preds = [row for row in rows if row["retained"]]
        require(c["retained"] == len(preds) and c["suppressed"] == len(rows) - len(preds), "audit count mismatch")
        recalc = score(labels, preds, rate)
        # JSON normalizes matched tuples to arrays.
        for key, value in recalc.items():
            require(c[key] == json.loads(json.dumps(value)), "inconsistent score: " + ident + " " + key)
        clips[ident] = c
    require(set(clips) == set(expected), "incomplete generated corpus")
    m = summarize(list(clips.values()))
    require(report["metrics"] == m, "aggregate metrics do not match clip scores")
    require(m["tp"] == positives and m["fp"] == m["fn"] == 0 and
            m["localized_matches"] == m["localized_within_10ms"] == points, "strict generated timing gate failed")
    return clips


def compare(mac, windows, expected=None, positives=36, points=24):
    a, b = (checked(report, expected, positives, points) for report in (mac, windows))
    require(mac["manifest_sha256"] == windows["manifest_sha256"], "manifest hashes differ")
    max_point, max_window, rows_checked = 0., 0., 0
    for ident in sorted(a):
        l, r = a[ident], b[ident]
        for k in ("sha256", "sample_rate", "frames", "reference", "by_kind", "retained", "suppressed"):
            require(l[k] == r[k], f"{ident}: {k} differs")
        key = lambda row: (row["detector"], row["source_index"])
        left, right = sorted(l["fusion_audit"], key=key), sorted(r["fusion_audit"], key=key)
        require(len(left) == len(right), ident + ": audit length differs")
        for x, y in zip(left, right):
            for k in ("detector", "source_index", "kind", "first_origin", "last_origin", "retained", "reason"):
                require(x[k] == y[k], f"{ident}: audit {k} differs")
            require(abs(x["strength"] - y["strength"]) <= 1, ident + ": strength drift")
            scale = l["sample_rate"] * 256
            window = max(abs(x[k] - y[k]) for k in ("start_tick", "end_tick")) * 1000 / scale
            point = abs(x["event_tick"] - y["event_tick"]) * 1000 / scale
            require(window <= WINDOW_DELTA_MS and point <= POINT_DELTA_MS, ident + ": cross-platform time drift")
            max_point, max_window = max(point, max_point), max(window, max_window)
            rows_checked += 1
    return {"schema": 1, "corpus_kind": "generated", "human_performance_certified": False,
            "manifest_sha256": mac["manifest_sha256"],
            "mac_executable_sha256": mac["executable_sha256"], "windows_executable_sha256": windows["executable_sha256"],
            "clips_compared": len(a), "audit_rows_compared": rows_checked,
            "point_delta_limit_ms": POINT_DELTA_MS, "window_delta_limit_ms": WINDOW_DELTA_MS,
            "max_point_delta_ms": max_point, "max_window_delta_ms": max_window,
            "mac_metrics": mac["metrics"], "windows_metrics": windows["metrics"], "passed": True}


def self_test():
    from unittest import TestCase
    t = TestCase()
    report = {"schema": 1, "corpus_kind": "generated", "human_performance_certified": False,
              "strength_calibrated": False, "point_tolerance_ms": POINT_TOLERANCE_MS,
              "interval_reference_min_coverage": .5, "interval_prediction_min_coverage": .25,
              "manifest_sha256": "a" * 64, "executable_sha256": "b" * 64, "clips": []}
    for i, (ident, (rate, kind)) in enumerate(EXPECTED.items()):
        labels, rows = [], []
        if kind in KINDS:
            label = {"kind": kind}
            if kind in INTERVAL_KINDS:
                label.update(start_sample=rate//4, end_sample=rate//2)
            else:
                label["event_sample"] = rate//3
            labels.append(label)
            detector = {"vibrato": "vibrato", "slide_up": "slide", "slide_down": "slide",
                        "link_up": "legato", "link_down": "legato", "reattack": "reattack"}.get(kind, "unpitched")
            rows.append({"kind": kind, "detector": detector, "source_index": 0, "first_origin": 1, "last_origin": 1,
                         "start_tick": rate//4*256, "end_tick": rate//2*256,
                         "event_tick": label.get("event_sample", 0)*256, "strength": 80,
                         "reason": "retained", "retained": True})
        report["clips"].append({"id": ident, "sha256": f"{i:064x}", "sample_rate": rate, "frames": rate,
                                "annotations": len(labels), "reference": labels, "fusion_audit": rows,
                                "retained": len(rows), "suppressed": 0, **score(labels, rows, rate)})
    report["metrics"] = summarize(report["clips"])
    report = json.loads(json.dumps(report))
    good = copy.deepcopy(report)
    good["executable_sha256"] = "c"*64
    t.assertEqual(compare(report, good)["audit_rows_compared"], 36)
    for mutate in (
        lambda r: r["clips"].pop(),
        lambda r: r["clips"][0].update(sha256="f"*64),
        lambda r: r["clips"][0]["fusion_audit"][0].update(first_origin=2),
        lambda r: r["clips"][0]["fusion_audit"][0].update(strength=82),
        lambda r: r["clips"][0]["fusion_audit"][0].update(start_tick=0),
        lambda r: r["metrics"].update(fp=1),
        lambda r: r.update(human_performance_certified=True),
    ):
        bad = copy.deepcopy(good)
        mutate(bad)
        with t.assertRaises(ValueError):
            compare(report, bad)
    # Both still pass the 10 ms point gate independently, but 2 ms of drift fails comparison.
    bad = copy.deepcopy(good)
    c = next(c for c in bad["clips"] if c["id"].endswith("-reattack"))
    c["fusion_audit"][0]["event_tick"] += round(c["sample_rate"]*256*.002)
    c.update(json.loads(json.dumps(score(c["reference"], c["fusion_audit"], c["sample_rate"]))))
    bad["metrics"] = summarize(bad["clips"])
    checked(bad)
    with t.assertRaises(ValueError):
        compare(report, bad)
    print("G3.9 comparator self-test PASS: complete corpus, hashes, raw audit, metrics, timing drift, no certification")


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
    result = compare(json.loads(args.mac.read_text(encoding="utf-8")), json.loads(args.windows.read_text(encoding="utf-8")))
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2, allow_nan=False))
    print("G3.9 CROSS-PLATFORM GENERATED AUDIT PASS")


if __name__ == "__main__":
    main()
