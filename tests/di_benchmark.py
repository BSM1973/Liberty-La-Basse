"""Offline acoustic qualification. No audio shipped or fetched. Python standard library only."""
import argparse
import collections
import json
import math
import pathlib
import statistics
import struct
import subprocess
import tempfile
import wave

def require(ok, message):
    if not ok:
        raise ValueError(message)

def validate_notes(notes, duration, reference=False):
    require(isinstance(notes, list) and len(notes) <= 256, "invalid note list")
    last = 0.0
    for n in notes:
        start, end, pitch = n["start_ms"], n["end_ms"], n["pitch"]
        require(type(start) in (float, int) and type(end) in (float, int)
                and math.isfinite(start) and math.isfinite(end)
                and last <= start < end <= duration + 1, "invalid or overlapping note times")
        require(type(pitch) is int and 0 <= pitch <= 127, "invalid MIDI pitch")
        if reference and "hint" in n:
            require(type(n["hint"]) is int and 0 <= n["hint"] <= 7, "invalid hint label")
        last = end

def match(ref, pred, eligible):
    """Maximum cardinality one-to-one matching, with deterministic closest-onset preference.
    Preference is not a globally minimum-error assignment.
    """
    edges = [sorted((j for j, p in enumerate(pred) if eligible(r, p)),
                    key=lambda j: (abs(r["start_ms"] - pred[j]["start_ms"]), j))
             for r in ref]
    owner = {}
    def augment(i, seen):
        for j in edges[i]:
            if j in seen:
                continue
            seen.add(j)
            if j not in owner or augment(owner[j], seen):
                owner[j] = i
                return True
        return False
    for i in range(len(ref)):
        augment(i, set())
    return sorted((i, j) for j, i in owner.items())

def mean(values):
    return sum(values) / len(values) if values else None

def measure(ref, pred, tolerance=50.0):
    # Standard pitched note precision/recall at exact MIDI pitch and onset tolerance.
    onset = lambda r, p: abs(r["start_ms"] - p["start_ms"]) <= tolerance
    exact = match(ref, pred, lambda r, p: onset(r, p) and r["pitch"] == p["pitch"])
    remaining_r = [i for i in range(len(ref)) if i not in {a for a, _ in exact}]
    remaining_p = [j for j in range(len(pred)) if j not in {b for _, b in exact}]
    residual = match([ref[i] for i in remaining_r], [pred[j] for j in remaining_p], onset)
    temporal = exact + [(remaining_r[i], remaining_p[j]) for i, j in residual]
    errors = [pred[j]["pitch"] - ref[i]["pitch"] for i, j in temporal]
    attack = [abs(pred[j]["start_ms"] - ref[i]["start_ms"]) for i, j in exact]
    length = [abs((pred[j]["end_ms"] - pred[j]["start_ms"])
                  - (ref[i]["end_ms"] - ref[i]["start_ms"])) for i, j in exact]
    cents = [abs(pred[j]["median_cents"] - ref[i]["pitch"] * 100)
             for i, j in exact if "median_cents" in pred[j] and ref[i].get("hint") == 0]
    offset_ok = sum(abs(pred[j]["end_ms"] - ref[i]["end_ms"])
                    <= max(tolerance, .2 * (ref[i]["end_ms"] - ref[i]["start_ms"]))
                    for i, j in exact)
    hints = collections.Counter()
    for i, j in exact:
        if "hint" in ref[i]:
            hints[(ref[i]["hint"], pred[j].get("hint", 0))] += 1
    tp = len(exact)
    precision = tp / len(pred) if pred else (0.0 if ref else None)
    recall = tp / len(ref) if ref else None
    return dict(reference=len(ref), predicted=len(pred), true_positive=tp,
                false_positive=len(pred)-tp, false_negative=len(ref)-tp,
                precision=precision, recall=recall,
                f1=(2*tp/(len(ref)+len(pred)) if ref or pred else None),
                onset_and_offset_true_positive=offset_ok,
                onset_mae_ms=mean(attack), onset_median_abs_ms=statistics.median(attack) if attack else None,
                duration_mae_ms=mean(length), pitch_temporally_matched=len(errors),
                pitch_errors=sum(e != 0 for e in errors),
                octave_errors=sum(e != 0 and e % 12 == 0 for e in errors),
                pitch_mae_semitones=mean([abs(e) for e in errors]),
                stable_pitch_mae_cents=mean(cents),
                hint_confusion=[dict(expected=a, predicted=b, count=n) for (a,b),n in sorted(hints.items())])

def analyse(exe, audio, window_ms=120, expected_default=120):
    require(window_ms in (-1,0,1,2,3,4,5,100,120), "unsupported QA window")
    require(expected_default in (2,120),"unsupported default mode")
    command=[str(exe), "--analyse-di", str(audio.resolve())]
    if window_ms==100:
        command.append("100")
    elif window_ms==0:
        command.append("adaptive")
    elif window_ms==1:
        command.append("adaptive100")
    elif window_ms==2:
        command.append("adaptive100fast")
    elif window_ms==3:
        command.append("recovery70")
    elif window_ms==4:
        command.append("recovery50")
    elif window_ms==5:
        command.append("recovery40")
    elif window_ms==-1:
        command.append("default")
    result = subprocess.run(command,
                            capture_output=True, text=True, encoding="utf-8", timeout=120)
    require(result.returncode == 0, f"import failed ({result.returncode}): {audio.name}")
    output=json.loads(result.stdout)
    if window_ms==-1:
        window_ms=expected_default
    require(output["pitch_window_ms"]==window_ms,"analysis window mismatch")
    require(output["analysis_mode"]=={0:"adaptive_120_80_qa",1:"adaptive_100_80_qa",2:"adaptive_100_80_pruned_qa",3:"adaptive_100_80_recovery_qa",4:"adaptive_100_80_recovery50_qa",5:"adaptive_100_80_recovery40_qa",100:"fixed",120:"fixed"}[window_ms],"analysis mode mismatch")
    require(type(output["short_frames_selected"]) is int and 0<=output["short_frames_selected"]<=256,"invalid selection count")
    require(window_ms in (0,1,2,3,4,5) or output["short_frames_selected"]==0,"fixed analysis changed mode")
    for key in ("short_frames_evaluated","rescued_frames","recovery_tried_frames","recovery_accepted_frames"):
        require(type(output[key]) is int and 0<=output[key]<=256,"invalid frame count")
    require(output["short_frames_selected"]<=output["short_frames_evaluated"],"selection exceeds evaluations")
    require(window_ms in (3,4,5) or output["recovery_tried_frames"]==0,"unexpected recovery")
    require(0<=output["rescued_frames"]<=output["recovery_accepted_frames"]<=output["recovery_tried_frames"],"inconsistent recovery counters")
    require(isinstance(output["pitch_bins"],list) and len(output["pitch_bins"])==256,"invalid bin export")
    wall=output["analysis_wall_ms"]
    cpu=output["analysis_process_cpu_ms"]
    require(type(wall) in (float,int) and math.isfinite(wall) and wall>=0,"invalid wall timing")
    require(cpu is None or (type(cpu) in (float,int) and math.isfinite(cpu) and cpu>=0),"invalid CPU timing")
    return output


def require_equivalent_hybrid(original,pruned):
    for key in ("duration_ms","bin_ms","sample_rate","pitch_bins","notes","unpitched_candidates","short_frames_selected"):
        require(original[key]==pruned[key],"pruned hybrid differs: "+key)
    require(pruned["short_frames_evaluated"]<=original["short_frames_evaluated"],"pruning increased evaluations")

def timing(result):
    return dict(wall_ms=result["analysis_wall_ms"],process_cpu_ms=result["analysis_process_cpu_ms"])

def timing_summary(values):
    wall=[v["wall_ms"] for v in values]
    cpu=[v["process_cpu_ms"] for v in values if v["process_cpu_ms"] is not None]
    return dict(measurements=len(values),cpu_measurements=len(cpu),
                wall_total_ms=sum(wall),wall_median_ms=statistics.median(wall) if wall else None,
                wall_max_ms=max(wall) if wall else None,
                process_cpu_total_ms=sum(cpu) if cpu else None,
                process_cpu_median_ms=statistics.median(cpu) if cpu else None)

def run_manifest(path, exe, tolerance):
    data = json.loads(path.read_text(encoding="utf-8"))
    require(data.get("schema") == 1, "manifest schema 1 required")
    require(isinstance(data.get("clips"), list) and data["clips"], "no real DI clips")
    base = path.parent.resolve()
    rows, seen = [], set()
    for clip in data["clips"]:
        strings = clip["strings"]
        require(type(strings) is int and strings in (4,5,6), "strings must be 4/5/6")
        require(clip.get("source_type") == "real_di" and clip.get("permission") == "commercial_evaluation_authorized",
                "explicit DI provenance and commercial evaluation permission required")
        require(isinstance(clip.get("source"), str) and clip["source"].strip(), "source required")
        audio = (base / clip["audio"]).resolve()
        require(audio.is_relative_to(base) and audio.is_file() and audio not in seen,
                "audio missing, repeated or outside manifest directory")
        seen.add(audio)
        pred = analyse(exe, audio)
        ref = clip["notes"]
        validate_notes(ref, pred["duration_ms"], True)
        validate_notes(pred["notes"], pred["duration_ms"])
        rows.append(dict(audio=clip["audio"], strings=strings, source=clip["source"],
                         duration_ms=pred["duration_ms"], bin_ms=pred["bin_ms"],
                         unpitched_candidates=len(pred["unpitched_candidates"]),
                         metrics=measure(ref, pred["notes"], tolerance)))
    groups = {}
    for strings in (4,5,6):
        group = [r["metrics"] for r in rows if r["strings"] == strings]
        if not group:
            groups[str(strings)] = {"clips": 0, "status": "NOT_TESTED"}
            continue
        sums = {k:sum(m[k] for m in group) for k in ("reference","predicted","true_positive",
                  "false_positive","false_negative","pitch_errors","octave_errors","pitch_temporally_matched")}
        tp = sums["true_positive"]
        groups[str(strings)] = dict(clips=len(group), **sums,
            precision=tp/sums["predicted"] if sums["predicted"] else None,
            recall=tp/sums["reference"] if sums["reference"] else None,
            f1=2*tp/(sums["reference"]+sums["predicted"]) if sums["reference"]+sums["predicted"] else None)
    return dict(status="MEASURED_NOT_CERTIFIED", onset_tolerance_ms=tolerance,
                source="operator-declared real DI (not independently authenticated)",
                by_string_count=groups, clips=rows)

def self_test(exe):
    def n(a,b,p,**kw):
        return dict(start_ms=a,end_ms=b,pitch=p,**kw)
    ref = [n(100,300,40,hint=0),n(500,700,43,hint=2)]
    pred = [n(120,310,40,hint=0,median_cents=4010),n(510,710,55),n(900,990,45)]
    m = measure(ref,pred)
    require(m["true_positive"]==1 and m["false_positive"]==2 and m["false_negative"]==1,"note matching")
    require(m["octave_errors"]==1 and m["pitch_errors"]==1,"octave diagnostic")
    require(m["onset_mae_ms"]==20 and m["duration_mae_ms"]==10 and m["stable_pitch_mae_cents"]==10,"timing and cents")
    require(m["hint_confusion"]==[dict(expected=0,predicted=0,count=1)],"hint confusion")
    require(measure([],[])["f1"] is None,"empty input")
    require(len(match([n(0,20,40),n(30,50,40)],[n(15,25,40),n(45,55,40)],lambda r,p:abs(r["start_ms"]-p["start_ms"])<=20))==2,"one-to-one")
    try:
        validate_notes([n(0,100,40),n(90,120,40)],200,True)
    except ValueError:
        pass
    else:
        raise AssertionError("overlap accepted")
    with tempfile.TemporaryDirectory() as tmp:
        audio=pathlib.Path(tmp)/"synthetic-e.wav"
        with wave.open(str(audio),"wb") as w:
            w.setparams((1,2,8000,0,"NONE","not compressed"))
            w.writeframes(b"".join(struct.pack("<h",int(16000*math.sin(2*math.pi*82.4069*i/8000)) if 2400<=i<9600 else 0) for i in range(12000)))
        p=analyse(exe,audio)
        validate_notes(p["notes"],p["duration_ms"])
        require(p["duration_ms"]==1500 and any(x["pitch"]==40 for x in p["notes"]),"native importer smoke")
    return {"status":"PASS_SYNTHETIC_ONLY","real_di_status":"NOT_TESTED",
            "checks":["note matching","octave diagnostic","timing/cents","hint confusion","empty input","one-to-one","invalid overlap","native synthetic WAV import"]}

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",type=pathlib.Path,required=True)
    parser.add_argument("--manifest",type=pathlib.Path)
    parser.add_argument("--report",type=pathlib.Path)
    parser.add_argument("--self-test",action="store_true")
    parser.add_argument("--onset-tolerance-ms",type=float,default=50)
    args=parser.parse_args()
    require(args.self_test != bool(args.manifest),"choose self-test or manifest")
    require(math.isfinite(args.onset_tolerance_ms) and 1<=args.onset_tolerance_ms<=250,"invalid tolerance")
    exe=args.exe.resolve()
    if args.self_test:
        result=self_test(exe)
        output=args.report or pathlib.Path("style-ui-qa/di-synthetic-metrics.json")
    else:
        result=run_manifest(args.manifest.resolve(),exe,args.onset_tolerance_ms)
        output=args.report
        require(output is not None,"--report required for real DI")
    output.parent.mkdir(parents=True,exist_ok=True)
    output.write_text(json.dumps(result,indent=2,ensure_ascii=False,allow_nan=False)+"\n",encoding="utf-8")
    print(result["status"])

if __name__ == "__main__":
    main()
