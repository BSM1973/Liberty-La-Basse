"""G3.7 native fusion checks: raw evidence accountability and unchanged note arrays."""
import argparse
import json
import subprocess
import tempfile
from pathlib import Path
from di_benchmark import require
from di_resolution_stress import dense_analyse, make_fixture
from di_slide_origin import make_slide
from di_reattack_origin import make_fixture as make_reattack
from di_unpitched_origin import make_fixture as make_unpitched


def inspect(exe, path, rate, expected, supported=True):
    baseline = dense_analyse(exe, path, 8)
    proc = subprocess.run([str(exe), "--analyse-di", str(path.resolve()), "densearticulation"],
                          capture_output=True, text=True, encoding="utf-8", timeout=120)
    require(proc.returncode == 0, "native fusion export failed: " + path.name + " " + proc.stderr)
    report = json.loads(proc.stdout)
    for k in ("analysis_mode", "sample_rate", "duration_ms", "notes", "timeline_notes",
              "short_recovery_notes", "timing_experiment_notes", "timeline_duration_ticks",
              "timeline_midi_bridge_notes", "timeline_song_editor_verified"):
        require(baseline[k] == report[k], "G3.7 modified note recognition: " + k)
    rows = report["fusion_evidence"]
    status = report["fusion_evidence_status"]
    require(report["sample_rate"] == rate and report["fusion_evidence_strength_calibrated"] is False,
            "wrong sample rate or misleading calibrated strength")
    if not supported:
        require(status == "unsupported_channels" and rows == [] and
                report["fusion_evidence_incomplete"] is False, "unsupported source must abstain")
        return
    require(status == "mono_offline" and report["fusion_evidence_incomplete"] is False, "fusion unavailable")
    raw = {}
    groups = (
        ("vibrato", "articulation_evidence", {"vibrato": "vibrato"}),
        ("slide", "slide_evidence", {"ascending": "slide_up", "descending": "slide_down"}),
        ("legato", "legato_evidence", {"ascending_link": "link_up", "descending_link": "link_down"}),
        ("reattack", "reattack_evidence", {"renewed_attack": "reattack"}),
        ("unpitched", "unpitched_evidence", {"ghost_like": "ghost_like", "dead_like": "dead_like",
                                              "percussive_candidate": "percussive_candidate"}),
    )
    for detector, key, kinds in groups:
        for i, c in enumerate(report[key]):
            if c["kind"] in kinds:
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
    seen = set()
    retained = []
    for c in rows:
        key = (c["detector"], c["source_index"])
        require(key in raw and key not in seen, "fusion lost provenance or duplicated raw row")
        seen.add(key)
        require(tuple(c[k] for k in ("kind", "first_origin", "last_origin", "start_tick", "end_tick", "event_tick")) == raw[key],
                "fusion changed raw evidence geometry")
        require(type(c["strength"]) is int and 50 <= c["strength"] <= 100, "invalid heuristic strength")
        require(c["reason"] in ("retained", "slide_conflict", "reattack_conflict", "link_conflict", "duplicate") and
                c["retained"] == (c["reason"] == "retained"), "invalid arbitration")
        if c["retained"]:
            retained.append(c["kind"])
    require(seen == set(raw), "not every positive raw candidate is accounted for")
    if expected:
        require(expected in retained, "expected retained evidence missing: " + expected + " " + str(rows))
    else:
        require(not retained, "negative fixture gained positive fused articulation: " + str(rows))
    print(f"G3.7 NATIVE_FUSION_PASS {rate} {path.name}: {len(rows)} raw, {len(retained)} retained")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    exe = parser.parse_args().exe.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        for rate in (44100, 48000, 96000, 192000):
            for kind in ("vibrato", "slide_up", "link_down", "reattack", "ghost_like",
                         "dead_like", "percussive_candidate", "steady"):
                path = folder / f"{rate}-{kind}.wav"
                if kind in ("vibrato", "steady"):
                    events = [(None, 150, ""), (45, 1200, "vibrato" if kind == "vibrato" else "")]
                    if kind == "vibrato":
                        events += [(None, 80, ""), (52, 200, "")]
                    make_fixture(path, rate, events + [(None, 150, "")])
                elif kind == "slide_up":
                    make_slide(path, rate, 40, 44, glide=True)
                elif kind == "link_down":
                    make_slide(path, rate, 44, 40, glide=False)
                elif kind == "reattack":
                    make_reattack(path, rate, "repeat")
                else:
                    make_unpitched(path, rate, kind)
                inspect(exe, path, rate, None if kind == "steady" else kind)
        path = folder / "unsupported-stereo.wav"
        make_unpitched(path, 48000, "percussive_candidate", 2)
        inspect(exe, path, 48000, None, False)
    print("G3.7 NATIVE FUSION BRIDGE PASS; GENERATED AUDIO ONLY")


if __name__ == "__main__":
    main()
