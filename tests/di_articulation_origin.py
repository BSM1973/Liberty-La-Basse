"""G3.2: check original-note evidence from the actual refined native engine.
Generated fixtures, not a performed DI qualification.
"""
import argparse
import json
import math
import subprocess
import tempfile
from pathlib import Path
from di_benchmark import require
from di_resolution_stress import make_fixture, dense_analyse


def inspect(exe, audio, rate, channels, vibrato_expected):
    baseline = dense_analyse(exe, audio, 8)
    proc = subprocess.run([str(exe), "--analyse-di", str(audio.resolve()), "densearticulation"],
                          capture_output=True, text=True, encoding="utf-8", timeout=120)
    require(proc.returncode == 0, "native origin evidence failed: " + audio.name + " " + proc.stderr)
    candidate = json.loads(proc.stdout)
    for key in ("analysis_mode", "sample_rate", "duration_ms", "notes", "timeline_notes",
                "short_recovery_notes", "timing_experiment_notes", "timeline_duration_ticks"):
        require(baseline[key] == candidate[key], "G3.2 modified native analysis: " + key)
    require(candidate["sample_rate"] == rate, "wrong sample rate")
    notes = candidate["timing_experiment_notes"]
    entries = candidate["articulation_evidence"]
    status = candidate["articulation_evidence_status"]
    require(candidate["legato_evidence_status"] == status and candidate["legato_evidence_truncated"] is False,
            "unexpected legato scan status")
    require(candidate["slide_evidence_status"] == status and candidate["slide_evidence_truncated"] is False,
            "unexpected slide scan status")
    require(not any(c["kind"] in ("ascending", "descending") for c in candidate["slide_evidence"]),
            "vibrato, steady or separated notes confused with slide")
    if channels != 1:
        require(status == "unsupported_channels" and entries == [] and candidate["slide_evidence"] == [] and candidate["legato_evidence"] == [], "stereo must abstain")
        return
    require(status == "mono_offline" and len(entries) == len(notes), "evidence accounting")
    for k, (entry, note) in enumerate(zip(entries, notes), 1):
        require(entry["origin"] == k and entry["pitch"] == note["pitch"] and
                entry["velocity"] == note["velocity"] and entry["manual_art"] == -1,
                "source provenance mismatch")
        for edge in ("start", "end"):
            tick = entry[edge + "_tick"]
            require(type(tick) is int and abs(tick - note[edge + "_ms"]*rate*256/1000) <= .501,
                    "source timing mismatch")
        require(entry["reason"] in ("analysed", "ambiguous_boundary", "unsupported_pitch", "short_region"),
                "unrecognised evidence reason")
        require(entry["kind"] in ("unavailable", "no_vibrato_evidence", "vibrato"), "unknown kind")
        for key in ("rate_hz", "excursion_cents", "coverage"):
            val = entry[key]
            require(type(val) in (float, int) and math.isfinite(val) and val >= 0, "invalid " + key)
        require(0 <= entry["coverage"] <= 1 and type(entry["frames"]) is int and entry["frames"] >= 0,
                "invalid frame coverage")
        if entry["reason"] != "analysed":
            require(entry["kind"] == "unavailable", "unqualified note received evidence")
    if vibrato_expected:
        require([n["pitch"] for n in notes] == [45, 52], "unexpected native fixture notes")
        require(entries[0]["reason"] == "analysed" and entries[0]["kind"] == "vibrato" and
                abs(entries[0]["rate_hz"] - 5) <= .65, "generated vibrato not recognised")
        require(entries[1]["reason"] == "short_region" and entries[1]["kind"] == "unavailable",
                "short note should abstain")
    else:
        require([n["pitch"] for n in notes] == [45], "unexpected stable fixture notes")
        require(entries[0]["reason"] == "analysed" and entries[0]["kind"] == "no_vibrato_evidence",
                "steady note misclassified")
    print(f"G3.2 NATIVE_ORIGIN_PASS {rate} {audio.name}: {len(entries)} source notes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        for rate in (44100, 48000, 96000, 192000):
            path = folder / f"vibrato-and-short-{rate}.wav"
            make_fixture(path, rate, [(None, 150, ""), (45, 1200, "vibrato"),
                                     (None, 80, ""), (52, 200, ""), (None, 150, "")])
            inspect(exe, path, rate, 1, True)
        path = folder / "steady.wav"
        make_fixture(path, 48000, [(None, 150, ""), (45, 1200, ""), (None, 150, "")])
        inspect(exe, path, 48000, 1, False)
        path = folder / "stereo.wav"
        make_fixture(path, 48000, [(None, 150, ""), (45, 1200, "vibrato"), (None, 150, "")], channels=2)
        inspect(exe, path, 48000, 2, False)
    print("G3.2 NATIVE ORIGIN BRIDGE QA PASS; GENERATED AUDIO ONLY")


if __name__ == "__main__":
    main()
