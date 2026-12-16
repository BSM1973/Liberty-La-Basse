"""G3.8 strict native qualification gate. Generated signals; no human recordings."""
import argparse
import json
import tempfile
from pathlib import Path

from di_articulation_qualification import KINDS, RATES, evaluate, require, sha256
from di_resolution_stress import make_fixture
from di_slide_origin import make_slide
from di_reattack_origin import make_fixture as make_reattack
from di_unpitched_origin import make_fixture as make_unpitched


def build_manifest(folder):
    clips = []
    for rate in RATES:
        def point(kind, seconds):
            return {"kind": kind, "event_sample": round(rate * seconds)}
        def interval(kind, begin, end):
            return {"kind": kind, "start_sample": round(rate * begin), "end_sample": round(rate * end)}
        for kind in KINDS + ("steady", "click"):
            ident = f"{rate}-{kind}"
            path = folder / (ident + ".wav")
            # Ground truth comes from the generator's fixed gesture schedule,
            # never from detected notes, evidence windows or fusion output.
            labels = []
            if kind in ("vibrato", "steady"):
                events = [(None, 150, ""), (45, 1200, "vibrato" if kind == "vibrato" else "")]
                if kind == "vibrato":
                    events += [(None, 80, ""), (52, 200, "")]
                    labels = [interval(kind, .15, 1.35)]
                make_fixture(path, rate, events + [(None, 150, "")])
            elif kind in ("slide_up", "slide_down", "link_up", "link_down"):
                source, target = (40, 44) if kind.endswith("_up") else (44, 40)
                glide = kind.startswith("slide")
                make_slide(path, rate, source, target, glide=glide)
                labels = [interval(kind, .36, .68) if glide else point(kind, .52)]
            elif kind == "reattack":
                make_reattack(path, rate, "repeat")
                labels = [point(kind, .52)]
            else:
                make_unpitched(path, rate, kind)
                if kind != "click":
                    labels = [point(kind, .40)]
            clips.append({"id": ident, "file": path.name, "sha256": sha256(path), "authorized": True,
                          "complete_annotations": True, "annotation_provenance": "fixed synthetic gesture schedule",
                          "annotations": labels})
    manifest = folder / "manifest.json"
    manifest.write_text(json.dumps({"schema": 1, "corpus_kind": "generated", "clips": clips}, indent=2),
                        encoding="utf-8", newline="\n")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--report", required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        result = evaluate(build_manifest(Path(tmp)), args.exe)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    for clip in result["clips"]:
        print(f"G3.8 {clip['id']}: reference={clip['annotations']} matched={len(clip['matched'])} "
              f"FP={len(clip['false_positives'])} FN={len(clip['missing'])} suppressed={clip['suppressed']}")
        if clip["false_positives"] or clip["missing"]:
            print(json.dumps({"false_positives": clip["false_positives"], "missing": clip["missing"]}))
    m = result["metrics"]
    print(json.dumps(m, indent=2))
    require(len(result["clips"]) == 44 and all(m["by_kind"][kind]["tp"] == len(RATES) for kind in KINDS)
            and m["tp"] == 36 and m["fp"] == m["fn"] == 0,
            "G3.8 strict one-to-one generated gate failed; inspect report")
    require(m["localized_matches"] == m["localized_within_10ms"] == 24,
            "G3.9 regression: all 24 generated point references must remain within 10 ms")
    print("G3.9 GENERATED POINT TIMING PASS (24/24 within 10 ms; not SUB-10 certification)")
    print("G3.8 GENERATED QUALIFICATION PASS; NO HUMAN PERFORMANCE CERTIFICATION")


if __name__ == "__main__":
    main()
