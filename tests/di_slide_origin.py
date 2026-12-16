"""Check source-bound slide diagnostics on the refined native QA path.
Generated mono PCM only; not a real-player or production certification.
"""
import argparse
import json
import math
import struct
import subprocess
import tempfile
import wave
from pathlib import Path
from di_benchmark import require
from di_resolution_stress import dense_analyse


def make_slide(path, rate, source, target, glide=True):
    # A continuous phase trajectory or abrupt pitch change, with identical
    # endpoint pitches, duration, and envelope.
    count = round(rate * .85)
    pre = round(rate * .12)
    phase = 0.0
    data = bytearray(pre * 2)
    for i in range(count):
        t = i / rate
        progress = max(0., min(1., (t - .24) / .32)) if glide else float(t >= .40)
        note = source + (target - source) * progress
        phase += 2 * math.pi * 440 * 2 ** ((note - 69) / 12) / rate
        gain = min(1., (i + 1) / (rate * .004), (count - i) / (rate * .006))
        value = gain * (.36 * math.sin(phase) + .1 * math.sin(2 * phase))
        data.extend(struct.pack("<h", round(value * 32767)))
    data.extend(bytearray(pre * 2))
    with wave.open(str(path), "wb") as stream:
        stream.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        stream.writeframes(data)


def inspect(exe, path, rate, expected_from, expected_to, is_glide):
    baseline = dense_analyse(exe, path, 8)
    proc = subprocess.run([str(exe), "--analyse-di", str(path.resolve()), "densearticulation"],
                          capture_output=True, text=True, encoding="utf-8", timeout=120)
    require(proc.returncode == 0, "native slide export failed: " + path.name + " " + proc.stderr)
    report = json.loads(proc.stdout)
    for key in ("analysis_mode", "sample_rate", "duration_ms", "notes", "timeline_notes",
                "short_recovery_notes", "timing_experiment_notes", "timeline_duration_ticks"):
        require(baseline[key] == report[key], "G3.3 changed note recognition: " + key)
    require(report["sample_rate"] == rate and report["articulation_evidence_status"] == "mono_offline",
            "source audio not analysed")
    require(report["slide_evidence_status"] == "mono_offline" and report["slide_evidence_truncated"] is False,
            "source scan unexpectedly unavailable or truncated")
    entries = report["articulation_evidence"]
    candidates = report["slide_evidence"]
    notes = report["timing_experiment_notes"]
    require(len(entries) == len(notes), "origin accounting")
    seen = set()
    for c in candidates:
        a, b = c["first_origin"], c["last_origin"]
        require(type(a) is int and type(b) is int and 1 <= a < b <= len(entries) and b-a <= 7,
                "invalid slide source identities")
        require((a, b) not in seen, "duplicate source pair")
        seen.add((a,b))
        first, last = entries[a-1], entries[b-1]
        require(c["from_pitch"] == first["pitch"] and c["to_pitch"] == last["pitch"] and
                2 <= abs(c["to_pitch"]-c["from_pitch"]) <= 7, "candidate pitch identity")
        require(first["start_tick"] <= c["start_tick"] < c["end_tick"] <= last["end_tick"],
                "candidate outside source range")
        require(c["kind"] in ("unavailable", "no_slide_evidence", "ascending", "descending"),
                "unknown candidate kind")
        for key in ("excursion_cents", "transition_ms", "coverage"):
            val = c[key]
            require(type(val) in (float, int) and math.isfinite(val), "invalid " + key)
        require(0 <= c["coverage"] <= 1 and c["transition_ms"] >= 0 and
                type(c["frames"]) is int and c["frames"] >= 0, "invalid descriptor dimensions")
        if c["kind"] in ("ascending", "descending"):
            require((c["kind"] == "ascending") == (c["to_pitch"] > c["from_pitch"]) and
                    (c["excursion_cents"] > 0) == (c["to_pitch"] > c["from_pitch"]) and
                    100 <= c["transition_ms"] <= 500.01, "direction/timing mismatch")
    positives = [c for c in candidates if c["kind"] in ("ascending", "descending")]
    for link in report["legato_evidence"]:
        if link["kind"] in ("ascending_link", "descending_link"):
            require(not any(c["first_origin"] <= link["first_origin"] and c["last_origin"] >= link["last_origin"]
                            for c in positives), "link conflicts with positive slide")
    if is_glide:
        expected_kind = "ascending" if expected_to > expected_from else "descending"
        require(any(c["kind"] == expected_kind and c["from_pitch"] == expected_from and
                    c["to_pitch"] == expected_to for c in positives),
                "no full source slide: " + path.name + " notes=" + str([n["pitch"] for n in notes]) +
                " candidates=" + str([(c["from_pitch"],c["to_pitch"],c["kind"]) for c in candidates]))
    else:
        require(not positives, "abrupt pitch jump classified as a slide")
    print(f"G3.3 NATIVE_SLIDE_PASS {rate} {path.name}: {len(candidates)} candidates, {len(positives)} positive")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    exe = parser.parse_args().exe.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        for rate in (44100, 48000, 96000, 192000):
            for source, target, slide in ((40, 44, True), (44, 40, True), (40, 44, False)):
                path = Path(tmp) / f"{rate}-{source}-{target}-{int(slide)}.wav"
                make_slide(path, rate, source, target, slide)
                inspect(exe, path, rate, source, target, slide)
    print("G3.3 NATIVE SLIDE BRIDGE PASS; GENERATED AUDIO ONLY")


if __name__ == "__main__":
    main()
