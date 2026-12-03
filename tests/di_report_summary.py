"""Expose actual measured DI diagnostics in CI without downloading binary artifacts."""
import json
import pathlib
import sys
from di_benchmark import timing_summary

def main():
    report = json.loads(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8"))
    print("DI_REPORT_STATUS", report["status"])
    if report["status"] != "MEASURED_ISOLATED_NOT_CERTIFIED":
        print("DI_REPORT_ERROR", report.get("error", "incomplete"))
        return 1
    clips = report["clips"]
    expected = report.get("expected_count", 8)
    if type(expected) is not int or expected < 1 or expected > 32 or len(clips) != expected or len({c["path"] for c in clips}) != expected:
        raise ValueError("Unexpected number of distinct measured clips")
    print("DI_REPORT_SCOPE", report.get("scope","unknown"))
    summary = dict(samples=len(clips),
                   with_detection=sum(c["metrics"]["detected_dominant_midi"] is not None for c in clips),
                   nominal_mapping_matches=sum(c["metrics"]["dominant_minus_sfz_semitones"] == 0 for c in clips),
                   octave_disparities=sum(c["metrics"]["octave_disparity"] is True for c in clips),
                   spectral_lower_supported=sum(c["metrics"]["spectral_reference"]["status"]=="LOWER_REGISTER_SUPPORTED" for c in clips),
                   native_matches_spectral_lower=sum(c["metrics"]["native_minus_spectral_midi"]==0 for c in clips),
                   baseline_segments=sum(c["metrics"]["note_segments"] for c in clips),
                   experimental_segments=sum(c["metrics"]["attack_experiment"]["candidate_segments"] for c in clips),
                   experimental_changes=sum(c["metrics"]["attack_experiment"]["changed"] for c in clips),
                   window_100ms_matches_spectral=sum(c["metrics"]["window_100ms"]["native_minus_spectral_midi"]==0 for c in clips),
                   window_100ms_segments=sum(c["metrics"]["window_100ms"]["note_segments"] for c in clips),
                   window_adaptive_matches_spectral=sum(c["metrics"]["window_adaptive"]["native_minus_spectral_midi"]==0 for c in clips),
                   window_adaptive_segments=sum(c["metrics"]["window_adaptive"]["note_segments"] for c in clips),
                   window_hybrid_matches_spectral=sum(c["metrics"]["window_hybrid"]["native_minus_spectral_midi"]==0 for c in clips),
                   window_hybrid_segments=sum(c["metrics"]["window_hybrid"]["note_segments"] for c in clips),
                   window_recovery_matches_spectral=sum(c["metrics"]["window_recovery"]["native_minus_spectral_midi"]==0 for c in clips),
                   window_recovery_segments=sum(c["metrics"]["window_recovery"]["note_segments"] for c in clips),
                   window_short_matches_spectral=sum(c["metrics"]["window_short"]["native_minus_spectral_midi"]==0 for c in clips),
                   window_short_segments=sum(c["metrics"]["window_short"]["note_segments"] for c in clips),
                   pruning={k:sum(c["metrics"]["pruning"][k] for c in clips) for k in ("hybrid_evaluations","pruned_evaluations","recovered_frames")},
                   timings={key:timing_summary([c["metrics"]["timings"][key] for c in clips]) for key in ("fixed120","fixed100","adaptive120_80","adaptive100_80","pruned","recovery70","recovery50")})
    if summary != report["summary"]:
        raise ValueError("Report summary inconsistent with measured clips")
    print("DI_REPORT_SUMMARY", json.dumps(summary, sort_keys=True))
    for clip in clips:
        m = clip["metrics"]
        print("DI_REPORT_CLIP", json.dumps(dict(path=clip["path"], nominal=m["nominal_sfz_midi"],
              dominant=m["detected_dominant_midi"], delta=m["dominant_minus_sfz_semitones"],
              segments=m["note_segments"], voiced_fraction=m["nominal_voiced_duration_fraction"],
              unpitched=m["unpitched_candidates"], spectral_status=m["spectral_reference"]["status"],
              spectral_delta=m["native_minus_spectral_midi"], windows=m["spectral_reference"]["windows"],
              detected_notes=m["detected_notes"], attack_experiment=m["attack_experiment"], window_100ms=m["window_100ms"], window_adaptive=m["window_adaptive"],window_hybrid=m["window_hybrid"],window_recovery=m["window_recovery"],window_short=m["window_short"],pruning=m["pruning"],timings=m["timings"]), sort_keys=True, allow_nan=False))
    print("DI_REPORT_LIMITATION nominal SFZ mapping only; no annotated phrase certification")
    return 0

if __name__ == "__main__":
    sys.exit(main())
