"""G3.4 native source-bound legato diagnostics; generated audio, not player certification."""
import argparse
import json
import math
import random
import struct
import subprocess
import tempfile
import wave
from pathlib import Path
from di_benchmark import require
from di_resolution_stress import dense_analyse
from di_slide_origin import make_slide


def make_picked(path, rate, source, target):
    count = round(rate * .85)
    pre = round(rate * .12)
    phase = 0.
    rng = random.Random(521)
    data = bytearray(pre * 2)
    for i in range(count):
        t = i / rate
        after = t - .40
        note = source if after < 0 else target
        phase += 2 * math.pi * 440 * 2 ** ((note - 69) / 12) / rate
        fade = min(1., (i + 1) / (rate * .004), (count - i) / (rate * .006))
        gain = .30 * (1. + 1.6 * math.exp(-after / .012)) if after >= 0 else .30
        value = gain * (math.sin(phase) + .28 * math.sin(2 * phase))
        if 0 <= after < .015:
            value += .17 * math.exp(-after / .005) * rng.uniform(-1, 1)
        data.extend(struct.pack("<h", round(max(-.98, min(.98, fade * value)) * 32767)))
    data.extend(bytearray(pre * 2))
    with wave.open(str(path), "wb") as stream:
        stream.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        stream.writeframes(data)


def inspect(exe, path, rate, source, target, expected):
    baseline = dense_analyse(exe, path, 8)
    proc = subprocess.run([str(exe), "--analyse-di", str(path.resolve()), "densearticulation"],
                          capture_output=True, text=True, encoding="utf-8", timeout=120)
    require(proc.returncode == 0, "native legato export failed: " + path.name + " " + proc.stderr)
    report = json.loads(proc.stdout)
    for key in ("analysis_mode", "sample_rate", "duration_ms", "notes", "timeline_notes",
                "short_recovery_notes", "timing_experiment_notes", "timeline_duration_ticks"):
        require(baseline[key] == report[key], "G3.4 changed note recognition: " + key)
    require(report["sample_rate"] == rate and report["legato_evidence_status"] == "mono_offline" and
            report["legato_evidence_truncated"] is False, "native source scan not completed")
    entries = report["articulation_evidence"]
    candidates = report["legato_evidence"]
    seen = set()
    for c in candidates:
        a, b = c["first_origin"], c["last_origin"]
        require(type(a) is int and type(b) is int and 1 <= a < b <= len(entries) and b == a+1,
                "invalid adjacent source identities")
        require((a,b) not in seen, "duplicate link pair")
        seen.add((a,b))
        first, last = entries[a-1], entries[b-1]
        require(c["from_pitch"] == first["pitch"] and c["to_pitch"] == last["pitch"] and
                1 <= abs(c["to_pitch"]-c["from_pitch"]) <= 5, "invalid source pitch")
        require(first["start_tick"] <= c["start_tick"] < c["boundary_tick"] <
                c["end_tick"] <= last["end_tick"], "candidate outside source range")
        require(c["kind"] in ("unavailable", "no_link_evidence", "ascending_link", "descending_link"),
                "unknown candidate kind")
        require(c["reason"] in ("insufficient_evidence", "smooth_glide", "separated", "new_attack",
                                "unstable_pitch", "linked", "slide_overlap"), "invalid reason")
        for key in ("transition_ms", "coverage", "attack_ratio", "energy_ratio"):
            val = c[key]
            require(type(val) in (float, int) and math.isfinite(val) and val >= 0, "invalid " + key)
        require(0 <= c["coverage"] <= 1 and type(c["frames"]) is int and c["frames"] >= 0,
                "invalid frame coverage")
        if c["kind"] in ("ascending_link", "descending_link"):
            require(c["reason"] == "linked" and
                    (c["kind"] == "ascending_link") == (c["to_pitch"] > c["from_pitch"]),
                    "direction/reason mismatch")
            require(not any(s["kind"] in ("ascending", "descending") and s["first_origin"] <= a and
                            s["last_origin"] >= b for s in report["slide_evidence"]),
                    "contradictory link and slide")
    positives = [c for c in candidates if c["kind"] in ("ascending_link", "descending_link")]
    if expected:
        kind = "ascending_link" if target > source else "descending_link"
        require(any(c["kind"] == kind and c["from_pitch"] == source and c["to_pitch"] == target
                    for c in positives), "no matching link: " + path.name + " notes=" +
                str([n["pitch"] for n in report["timing_experiment_notes"]]) +
                " candidates=" + str([(c["from_pitch"],c["to_pitch"],c["kind"],c["reason"]) for c in candidates]))
    else:
        require(not positives, "new attack classified as a low-attack link")
    print(f"G3.4 NATIVE_LEGATO_PASS {rate} {path.name}: {len(candidates)} candidates, {len(positives)} positive")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    exe = parser.parse_args().exe.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        for rate in (44100, 48000, 96000, 192000):
            for source, target, linked in ((40, 44, True), (44, 40, True), (40, 44, False)):
                path = Path(tmp) / f"{rate}-{source}-{target}-{int(linked)}.wav"
                if linked:
                    make_slide(path, rate, source, target, glide=False)
                else:
                    make_picked(path, rate, source, target)
                inspect(exe, path, rate, source, target, linked)
    print("G3.4 NATIVE LEGATO BRIDGE PASS; GENERATED AUDIO ONLY")


if __name__ == "__main__":
    main()
