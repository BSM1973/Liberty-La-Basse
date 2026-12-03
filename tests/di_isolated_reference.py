"""Supplementary real isolated-note diagnostics, NOT acoustic certification."""
import argparse
import collections
import hashlib
import json
import pathlib
import tempfile
import urllib.parse
import urllib.request

from di_benchmark import analyse, require, validate_notes, timing, timing_summary, require_equivalent_hybrid
from di_spectral_reference import analyse_wave, self_test
from di_attack_experiment import compare_isolated, self_test as attack_self_test

def download_verified(url, size, sha):
    require(type(size) is int and 0 < size <= 2_000_000, "invalid declared size")
    req = urllib.request.Request(url, headers={"User-Agent": "Liberty-AudioTracker-QA/1"})
    with urllib.request.urlopen(req, timeout=30) as response:
        payload = response.read(size + 1)
    require(len(payload) == size, "unexpected file size")
    git_blob = b"blob " + str(size).encode("ascii") + b"\0" + payload
    require(hashlib.sha1(git_blob).hexdigest() == sha, "source blob mismatch")
    require(payload[:4] == b"RIFF" and payload[8:12] == b"WAVE", "not a WAV file")
    return payload

def measure_isolated(pred, nominal):
    validate_notes(pred["notes"], pred["duration_ms"])
    duration_by_pitch = collections.defaultdict(float)
    for note in pred["notes"]:
        duration_by_pitch[note["pitch"]] += note["end_ms"] - note["start_ms"]
    total = sum(duration_by_pitch.values())
    ranked = sorted(duration_by_pitch.items(), key=lambda p: (-p[1], p[0]))
    dominant = ranked[0][0] if ranked else None
    difference = dominant - nominal if dominant is not None else None
    return dict(duration_ms=pred["duration_ms"], bin_ms=pred["bin_ms"],
                nominal_sfz_midi=nominal, detected_dominant_midi=dominant,
                dominant_minus_sfz_semitones=difference,
                nominal_voiced_duration_fraction=duration_by_pitch[nominal]/total if total else None,
                dominant_voiced_duration_fraction=ranked[0][1]/total if total else None,
                octave_disparity=(difference != 0 and difference % 12 == 0) if difference is not None else None,
                note_segments=len(pred["notes"]), unpitched_candidates=len(pred["unpitched_candidates"]),
                pitch_duration_ms={str(k):v for k,v in ranked}, detected_notes=pred["notes"])

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=pathlib.Path)
    parser.add_argument("--report", required=True, type=pathlib.Path)
    parser.add_argument("--manifest", type=pathlib.Path, default=pathlib.Path(__file__).with_name("di-isolated-reference.json"))
    args = parser.parse_args()
    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    expected_count = manifest.get("expected_count", 8)
    report = dict(status="INCOMPLETE", license=manifest["license"], source=manifest["source"],
                  revision=manifest["revision"], scope=manifest.get("scope","four_string_direct_isolated"),
                  expected_count=expected_count, strings=manifest.get("strings",4), recording=manifest["recording"],
                  reference="SFZ mapping; nominal pitch only, no independent timing or octave calibration",
                  real_phrase_status="NOT_TESTED", six_string_status="NOT_TESTED",
                  five_string_status="NOT_TESTED", clips=[])
    try:
        self_test()
        report["attack_experiment_self_checks"] = attack_self_test()
        require(manifest["schema"] == 1 and type(expected_count) is int and 1 <= expected_count <= 32
                and len(manifest["clips"]) == expected_count
                and len({c["path"] for c in manifest["clips"]}) == expected_count, "invalid source manifest")
        with tempfile.TemporaryDirectory() as tmp:
            for clip in manifest["clips"]:
                path = clip["path"]
                url = ("https://raw.githubusercontent.com/" + manifest["repository"] + "/" +
                       manifest["revision"] + "/" + urllib.parse.quote(path, safe="/"))
                payload = download_verified(url, clip["bytes"], clip["git_blob_sha1"])
                audio = pathlib.Path(tmp) / pathlib.PurePosixPath(path).name
                audio.write_bytes(payload)
                native = analyse(args.exe.resolve(), audio)
                metrics = measure_isolated(native, clip["sfz_keycenter"])
                reference = analyse_wave(audio, clip["sfz_keycenter"])
                measured = reference.get("reference_midi_if_lower_supported")
                metrics["spectral_reference"] = reference
                metrics["native_minus_spectral_midi"] = (metrics["detected_dominant_midi"]-measured
                    if measured is not None and metrics["detected_dominant_midi"] is not None else None)
                metrics["attack_experiment"] = compare_isolated(native["notes"], measured, report["scope"])
                candidate=analyse(args.exe.resolve(),audio,100)
                require(candidate["duration_ms"]==native["duration_ms"],"candidate duration mismatch")
                cm=measure_isolated(candidate,clip["sfz_keycenter"])
                cm["native_minus_spectral_midi"]=(cm["detected_dominant_midi"]-measured
                    if measured is not None and cm["detected_dominant_midi"] is not None else None)
                metrics["window_100ms"]=cm
                adaptive=analyse(args.exe.resolve(),audio,0)
                require(adaptive["duration_ms"]==native["duration_ms"],"adaptive duration mismatch")
                am=measure_isolated(adaptive,clip["sfz_keycenter"])
                am["native_minus_spectral_midi"]=(am["detected_dominant_midi"]-measured
                    if measured is not None and am["detected_dominant_midi"] is not None else None)
                am["short_frames_selected"]=adaptive["short_frames_selected"]
                metrics["window_adaptive"]=am
                hybrid=analyse(args.exe.resolve(),audio,1)
                require(hybrid["duration_ms"]==native["duration_ms"],"hybrid duration mismatch")
                hm=measure_isolated(hybrid,clip["sfz_keycenter"])
                hm["native_minus_spectral_midi"]=(hm["detected_dominant_midi"]-measured
                    if measured is not None and hm["detected_dominant_midi"] is not None else None)
                hm["short_frames_selected"]=hybrid["short_frames_selected"]
                metrics["window_hybrid"]=hm
                pruned=analyse(args.exe.resolve(),audio,2)
                require_equivalent_hybrid(hybrid,pruned)
                recovery=analyse(args.exe.resolve(),audio,3)
                require(recovery["duration_ms"]==native["duration_ms"],"recovery duration mismatch")
                rm=measure_isolated(recovery,clip["sfz_keycenter"])
                rm["native_minus_spectral_midi"]=(rm["detected_dominant_midi"]-measured if measured is not None and rm["detected_dominant_midi"] is not None else None)
                metrics["window_recovery"]=rm
                short=analyse(args.exe.resolve(),audio,4)
                require(short["duration_ms"]==native["duration_ms"],"short recovery duration mismatch")
                sm=measure_isolated(short,clip["sfz_keycenter"])
                sm["native_minus_spectral_midi"]=(sm["detected_dominant_midi"]-measured if measured is not None and sm["detected_dominant_midi"] is not None else None)
                sm["counters"]={k:short[k] for k in ("recovery_tried_frames","recovery_accepted_frames","rescued_frames")}
                metrics["window_short"]=sm
                for before,after in zip(pruned["pitch_bins"],short["pitch_bins"]):
                    if before[0]>0 and before[1]>=90 and before[2]>=1000*10**(-52/20):
                        require(before==after,"short recovery changed visible isolated bin")
                metrics["pruning"]={"equivalent":True,"hybrid_evaluations":hybrid["short_frames_evaluated"],"pruned_evaluations":pruned["short_frames_evaluated"],"recovered_frames":recovery["rescued_frames"]}
                metrics["timings"]={key:timing(value) for key,value in (("fixed120",native),("fixed100",candidate),("adaptive120_80",adaptive),("adaptive100_80",hybrid),("pruned",pruned),("recovery70",recovery),("recovery50",short))}
                report["clips"].append(dict(path=path, git_blob_sha1=clip["git_blob_sha1"], metrics=metrics))
        report["status"] = "MEASURED_ISOLATED_NOT_CERTIFIED"
        report["five_string_status"] = ("ISOLATED_MEASURED_DI_CHAIN_UNVERIFIED" if report["scope"]=="five_string_electric_bass_isolated" else "NOT_TESTED")
        report["bass_vi_status"] = ("ISOLATED_MEASURED_DI_CHAIN_UNVERIFIED" if report["scope"]=="bass_vi_isolated_not_modern_six_string" else "NOT_TESTED")
        report["summary"] = dict(samples=len(report["clips"]),
            with_detection=sum(c["metrics"]["detected_dominant_midi"] is not None for c in report["clips"]),
            nominal_mapping_matches=sum(c["metrics"]["dominant_minus_sfz_semitones"] == 0 for c in report["clips"]),
            octave_disparities=sum(c["metrics"]["octave_disparity"] is True for c in report["clips"]),
            spectral_lower_supported=sum(c["metrics"]["spectral_reference"]["status"]=="LOWER_REGISTER_SUPPORTED" for c in report["clips"]),
            native_matches_spectral_lower=sum(c["metrics"]["native_minus_spectral_midi"]==0 for c in report["clips"]),
            baseline_segments=sum(c["metrics"]["note_segments"] for c in report["clips"]),
            experimental_segments=sum(c["metrics"]["attack_experiment"]["candidate_segments"] for c in report["clips"]),
            experimental_changes=sum(c["metrics"]["attack_experiment"]["changed"] for c in report["clips"]),
            window_100ms_matches_spectral=sum(c["metrics"]["window_100ms"]["native_minus_spectral_midi"]==0 for c in report["clips"]),
            window_100ms_segments=sum(c["metrics"]["window_100ms"]["note_segments"] for c in report["clips"]),
            window_adaptive_matches_spectral=sum(c["metrics"]["window_adaptive"]["native_minus_spectral_midi"]==0 for c in report["clips"]),
            window_adaptive_segments=sum(c["metrics"]["window_adaptive"]["note_segments"] for c in report["clips"]),
            window_hybrid_matches_spectral=sum(c["metrics"]["window_hybrid"]["native_minus_spectral_midi"]==0 for c in report["clips"]),
            window_hybrid_segments=sum(c["metrics"]["window_hybrid"]["note_segments"] for c in report["clips"]),
            window_recovery_matches_spectral=sum(c["metrics"]["window_recovery"]["native_minus_spectral_midi"]==0 for c in report["clips"]),
            window_recovery_segments=sum(c["metrics"]["window_recovery"]["note_segments"] for c in report["clips"]),
            window_short_matches_spectral=sum(c["metrics"]["window_short"]["native_minus_spectral_midi"]==0 for c in report["clips"]),
            window_short_segments=sum(c["metrics"]["window_short"]["note_segments"] for c in report["clips"]),
            pruning={k:sum(c["metrics"]["pruning"][k] for c in report["clips"]) for k in ("hybrid_evaluations","pruned_evaluations","recovered_frames")},
            timings={key:timing_summary([c["metrics"]["timings"][key] for c in report["clips"]]) for key in ("fixed120","fixed100","adaptive120_80","adaptive100_80","pruned","recovery70","recovery50")})
    except Exception as exc:
        report["status"] = "SOURCE_OR_MEASUREMENT_FAILED"
        report["error"] = str(exc)
    finally:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2, ensure_ascii=False, allow_nan=False)+"\n", encoding="utf-8")
    print(report["status"])
    if report["status"] != "MEASURED_ISOLATED_NOT_CERTIFIED":
        raise SystemExit(1)

if __name__ == "__main__":
    main()
