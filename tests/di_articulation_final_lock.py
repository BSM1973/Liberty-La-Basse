"""G3.26: fail closed on missing/regressed generated-articulation evidence."""
import argparse
import copy
import hashlib
import json
import math
from pathlib import Path
import re
import tempfile

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "tests/g3_articulation_final_lock.json"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def exact(a, b):
    # Reject bools in integer counters and distinguish null/missing fields.
    return type(a) is type(b) and a == b


def hash_string(value):
    return isinstance(value, str) and re.fullmatch(r"[0-9a-f]{64}", value) is not None


def bounded(value, limit):
    return type(value) in (int, float) and math.isfinite(value) and 0 <= value <= limit


def expected_metrics(spec):
    by_kind = {k: {"tp": n, "fp": 0, "fn": 0} for k, n in spec["tp_by_kind"].items()}
    tp = sum(spec["tp_by_kind"].values())
    ratio = 1.0 if tp else None
    local = spec["localized_matches"]
    return dict(by_kind=by_kind, tp=tp, fp=0, fn=0, precision=ratio, recall=ratio,
                f1=ratio, localized_matches=local, localized_within_10ms=local)


def envelope(report):
    require(isinstance(report, dict) and exact(report.get("schema"), 1)
            and report.get("passed") is True
            and report.get("human_performance_certified") is False
            and report.get("corpus_kind") == "generated",
            "invalid generated-only report envelope")


def check_suite(report, spec, executables):
    envelope(report)
    for k in ("manifest_sha256", "clips_compared", "audit_rows_compared", "suite"):
        if k in spec:
            require(exact(report.get(k), spec[k]), "changed " + k)
        elif k == "suite":
            require(k not in report, "unexpected suite identity")
    for platform in ("mac", "windows"):
        key = platform + "_executable_sha256"
        value = report.get(key)
        require(hash_string(value), "invalid " + key)
        require(executables.setdefault(key, value) == value, "mixed executable identity: " + key)
        metrics = report[platform + "_metrics"]
        expected = expected_metrics(spec)
        # Compare canonical JSON to prevent bool/int confusion inside by_kind.
        for key, value in expected.items():
            require(key in metrics and json.dumps(metrics[key], sort_keys=True) ==
                    json.dumps(value, sort_keys=True), "regression in " + platform + " " + key)
        require("localized_max_error_ms" in metrics, "missing localization statistic")
        error = metrics["localized_max_error_ms"]
        require(bounded(error, 10) if spec["localized_matches"] else error is None,
                "invalid localized error")
    for kind, limit in (("point", 1), ("window", 2)):
        require(exact(report.get(kind + "_delta_limit_ms"), limit), "relaxed " + kind + " limit")
        require(bounded(report.get("max_" + kind + "_delta_ms"), limit), "cross-platform drift")
    return {"suite": spec.get("suite", "G3.9"), "clips": spec["clips_compared"],
            "tp": sum(spec["tp_by_kind"].values()), "fp": 0, "fn": 0,
            "localized_matches": spec["localized_matches"],
            "worst_localized_error_ms": max((report[p + "_metrics"]["localized_max_error_ms"] or 0
                                             for p in ("mac", "windows")), default=0),
            "max_point_delta_ms": report["max_point_delta_ms"],
            "max_window_delta_ms": report["max_window_delta_ms"]}


def validate(manifest, root, reports_root, commit, run_id):
    require(exact(manifest.get("schema"), 1), "unknown lock schema")
    require(re.fullmatch(r"[0-9a-f]{40}", commit) is not None and
            re.fullmatch(r"[0-9]+", run_id) is not None, "invalid CI identity")
    require(len(manifest["frozen_files"]) == 38 and len(manifest["reports"]) == 14,
            "incomplete lock inventory")
    for path, sha in manifest["frozen_files"].items():
        require(hash_string(sha) and digest(root / path) == sha, "frozen file changed: " + path)
    executables, results, evidence = {}, [], []
    for group in manifest["reports"]:
        path = reports_root / group["path"]
        try:
            report = read(path)
            envelope(report)
            specs = group["suites"]
            if len(specs) == 1:
                require("suites" not in report, "unexpected nested suites")
                suites = [report]
            else:
                suites = report["suites"]
            require(isinstance(suites, list) and len(suites) == len(specs), "incomplete suites")
            results.extend(check_suite(s, spec, executables) for s, spec in zip(suites, specs))
            evidence.append({"path": group["path"], "sha256": digest(path)})
        except (ValueError, KeyError, TypeError, OSError) as exc:
            raise ValueError(f"{group['path']}: {exc}") from exc
    require(len(results) == 15 and len({s["suite"] for s in results}) == 15, "missing/duplicate suite")
    totals = {k: sum(s[k] for s in results) for k in ("clips", "tp", "fp", "fn", "localized_matches")}
    return dict(schema=1, gate="G3.26", passed=True, corpus_kind="generated",
                human_performance_certified=False, global_sub10_certified=False,
                production_enabled=False, commit=commit, run_id=run_id,
                baseline_commit=manifest["baseline_commit"], baseline_run_id=manifest["baseline_run_id"],
                frozen_file_count=len(manifest["frozen_files"]), reports=evidence,
                executable_sha256=executables, suites=results,
                totals_per_platform=totals, totals_note="Summed suite executions, not independent human notes.",
                worst_localized_error_ms=max(s["worst_localized_error_ms"] for s in results),
                max_cross_platform_point_delta_ms=max(s["max_point_delta_ms"] for s in results),
                max_cross_platform_window_delta_ms=max(s["max_window_delta_ms"] for s in results))


def self_test(manifest):
    common = dict(schema=1, corpus_kind="generated", passed=True, human_performance_certified=False)
    commit, run = "a" * 40, "123"
    with tempfile.TemporaryDirectory() as tmp:
        reports = Path(tmp)
        for group in manifest["reports"]:
            suites = []
            for spec in group["suites"]:
                metrics = expected_metrics(spec)
                metrics["localized_max_error_ms"] = 1.0 if spec["localized_matches"] else None
                suite = dict(common, **{k: v for k, v in spec.items() if k not in
                                      ("tp_by_kind", "localized_matches")},
                             mac_executable_sha256="b"*64, windows_executable_sha256="c"*64,
                             point_delta_limit_ms=1, window_delta_limit_ms=2,
                             max_point_delta_ms=0, max_window_delta_ms=0,
                             mac_metrics=metrics, windows_metrics=metrics)
                suites.append(suite)
            target = reports / group["path"]
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(json.dumps(suites[0] if len(suites) == 1 else dict(common, suites=suites)))
        validate(manifest, ROOT, reports, commit, run)
        target = reports / manifest["reports"][0]["path"]
        original = read(target)
        mutations = [
            lambda r: r.update(passed=False),
            lambda r: r.update(human_performance_certified=True),
            lambda r: r.update(corpus_kind="real_di"),
            lambda r: r.update(manifest_sha256="d"*64),
            lambda r: r.update(clips_compared=0),
            lambda r: r.update(audit_rows_compared=0),
            lambda r: r.update(mac_executable_sha256="d"*64),
            lambda r: r.update(windows_executable_sha256="invalid"),
            lambda r: r["mac_metrics"].update(fp=1),
            lambda r: r["windows_metrics"].update(fn=1),
            lambda r: r["mac_metrics"].update(localized_matches=0),
            lambda r: r["mac_metrics"].update(localized_max_error_ms=10.01),
            lambda r: r["windows_metrics"]["by_kind"]["vibrato"].update(tp=0),
            lambda r: r.update(max_point_delta_ms=1.01),
            lambda r: r.update(max_window_delta_ms=float("nan")),
            lambda r: r.update(window_delta_limit_ms=3),
        ]
        def rejects(lock):
            try:
                validate(lock, ROOT, reports, commit, run)
            except ValueError:
                return
            raise AssertionError("invalid input accepted")
        for mutation in mutations:
            edited = copy.deepcopy(original)
            mutation(edited)
            target.write_text(json.dumps(edited))
            rejects(manifest)
        target.unlink()
        rejects(manifest)
        target.write_text(json.dumps(original))
        mixed_target = reports / next(g["path"] for g in manifest["reports"] if len(g["suites"]) == 2)
        mixed = read(mixed_target)
        mixed_target.write_text(json.dumps(dict(mixed, suites=mixed["suites"][:1])))
        rejects(manifest)
        mixed_target.write_text(json.dumps(mixed))
        changed = copy.deepcopy(manifest)
        changed["frozen_files"][next(iter(changed["frozen_files"]))] = "f"*64
        rejects(changed)
        validate(manifest, ROOT, reports, commit, run)
    print(f"G3.26 self-test passed: {len(mutations) + 3} rejected regressions")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--reports-root", type=Path, default=ROOT)
    parser.add_argument("--commit")
    parser.add_argument("--run-id")
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    manifest = read(MANIFEST)
    if args.self_test:
        self_test(manifest)
        return
    if not all((args.commit, args.run_id, args.report)):
        parser.error("--commit, --run-id and --report are required")
    # Do not leave a stale success report after a failed run.
    args.report.unlink(missing_ok=True)
    result = validate(manifest, ROOT, args.reports_root, args.commit, args.run_id)
    result["lock_manifest_sha256"] = digest(MANIFEST)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    print(json.dumps({k: result[k] for k in ("gate", "passed", "totals_per_platform",
                                           "worst_localized_error_ms")}, indent=2))


if __name__ == "__main__":
    main()
